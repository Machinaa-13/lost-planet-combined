"""Merge trains and the merge queue (Train, 2026-11-24). Called by gate.py; guide: notes\\merge.md "Merge trains".

  python work\\merge\\gate.py <Name> --queue [--scenarios TAGS] [--note "..."]   ask to be in the next train (no lock,
                                                                                 returns at once; records the tip)
  python work\\merge\\gate.py --queue-list                                       the queue + the running train
  python work\\merge\\gate.py <Name> --unqueue                                   take the request back
  python work\\merge\\gate.py --train [Name ...] [--no-smoke] [--scenarios TAGS] [--hud] [--serial-builds] ...

A train (holds the gate lock once):
  1. members: the names given (their branch tips, in the order given), or with no names every team/* branch that
     asked (--queue; the commit recorded then) plus every branch whose last gate result is READY within
     --ready-hours (default 24; the commit that was READY; --queue-only: requests only), oldest request / result first. Only branch flow: a
     mark-flow teammate (no team/<name>) is refused and stays on the single path (gate.py <Name> --marks).
  2. merges them one after another onto main, each one a --no-ff merge commit like a single gate run makes
     ("Merge team/x (X): n commit(s)"), built in git's object store (git merge-tree + commit-tree: no checkout per
     merge). A branch that conflicts is dropped at once (NOT READY, the files, and whether it conflicts with main
     itself or only with an earlier member). A branch adding a forbidden file type is dropped too.
  3. checks the combined result once: hooks --diff against main, build default + split (in parallel by default),
     one smoke (+ the union of the members' --scenarios tags, + --hud if asked).
     Before the smoke, the members' --data converters (--queue --data "<cmd>") run from the merge result with --out
     an empty folder of the smoke copy; their files are then copied into <copy>\\nativePC\\lpc (never through the
     copy's hard links into game\\LP2). A failing one drops its member at once. merge.ps1 lists them for game\\LP2.
     Pipeline2 2026-12-02 (merge\\steps.py): the --manual steps run too, with the --data ones in install.py's order,
     all from a clean full checkout of the merge result (<project>\\work-trainsteps, no scratch\\); manual ones in
     merge\\stepbox.py's write sandbox straight into the primary smoke copy (copy-on-write for its hard links). A step
     that fails drops its member (missing inputs named); one the sandbox can't run is flagged, the member stays.
     Smoke failures are judged per stop / per scenario: a prefix without a scenario can't fail it, and a scenario
     main itself fails is left out (WARN) instead of stopping the train.
  4. a failing check -> bisect over the chain's prefixes (each prefix = main + the first k members, already merged:
     nothing is merged again) to the first member whose prefix fails; it is dropped with the reason, the members after
     it are merged again onto the last good prefix, and the checks run again on the new tip. Results are cached by
     tree, so a prefix already built / smoked isn't done twice (also across runs: a stopped train resumes).
  5. READY -> ONE command for the lead: git merge --ff-only <train tip>, pinned to main's sha, with every member and
     its commits listed; also in scratch\\merge\\train\\<id>\\merge.ps1, the tip kept as refs/gate-train/<id> + refs/gate-train/last.
Exit code: 0 READY (dropped members are listed NOT READY), 1 nothing could go in / main itself fails a check,
2 nothing to merge / refused, 3 STOP file.
"""
import datetime
import json
import os
import re
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "gamecopy"))  # pool.py
sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "scenarios"))  # depmap.py
import mergelib as ml  # noqa: E402
import hooks  # noqa: E402

QUEUE = os.path.join(ml.SCRATCH, "queue")
TRAIN_DIR = os.path.join(ml.SCRATCH, "train")
STATUS = os.path.join(TRAIN_DIR, "current.json")      # the running train's members (read by waiting single runs)
CACHE = os.path.join(TRAIN_DIR, "cache.json")         # results by tree sha (builds kept, smoke PASS for 3 h)
BUILDS = os.path.join(TRAIN_DIR, "builds")
KEEP_BUILDS = 12
SMOKE_TTL = 3 * 3600
TRAILER = "Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
# Pipeline 2026-11-29: sharded smokes, retries, flakes, per-scenario memo (notes\merge-and-install.md)
FLAKES = os.path.join(ml.SCRATCH, "flakes.json")      # scenarios that failed and then passed on a fresh copy
CLAIMANT = "merge-train"                             # CLAIM.txt name on the copies a train uses
SHARD_COPIES = ("LP2q",)                             # tried after --copy; then gamecopy\pool.py picks idle copies
AUTO_BROAD = 20                                      # Turbo 2026-11-29: an explicit tag with more scenarios is "broad"
AUTO_BUDGET = 180.0                                  # s of past median scenario time for auto's scored picks per smoke
WARM_KEEP = ("LP2p", "LP2q")                         # Turbo 2026-11-29: reserved smoke copies left running (warm) after a train
WARM_IDLE_MIN = 15.0                                 # warm copies idle this long are closed (warm.py reap) at a train's start / end
STOP_SECONDS = 25.0                                  # a level stop's usual time (for the shard balance)
BOOT_SECONDS = 45.0                                  # one copy start until gameplay (retries cost one each)


def scenario_durations():
    """{scenario file: median seconds} from the newest smoke / train scenario results (scratch\\merge\\scenarios-*)."""
    import glob
    import statistics
    files = sorted(glob.glob(os.path.join(ml.SCRATCH, "scenarios-*.json")), key=os.path.getmtime)[-200:]
    seen = {}
    for p in files:
        d = _read_json(p) or {}
        for r in d.get("results", []):
            if r.get("scenario") and isinstance(r.get("seconds"), (int, float)):
                seen.setdefault(r["scenario"], []).append(r["seconds"])
    return {k: statistics.median(v[-10:]) for k, v in seen.items()}


def balance(files, n, durations, first_load=0.0):
    """LPT split of scenario files over n shards (shard 0 also does the level stops: first_load s). Each shard keeps
    the suite's order (what one scenario leaves is where the next starts). Returns [[files]] (empty shards kept)."""
    order = {f: i for i, f in enumerate(files)}
    loads = [first_load] + [0.0] * (n - 1)
    out = [[] for _ in range(n)]
    for f in sorted(files, key=lambda f: -durations.get(f, 60.0)):
        i = min(range(n), key=lambda k: loads[k])
        out[i].append(f)
        loads[i] += durations.get(f, 60.0) + 3.0
    return [sorted(o, key=lambda f: order[f]) for o in out]


def record_flake(train_id, tree, scen, first, retry):
    fl = _read_json(FLAKES, {}) or {}
    fl.setdefault("scenarios", {})
    e = fl["scenarios"].setdefault(scen, {"count": 0, "confirmed_fails": 0, "events": []})
    ev = {"at": now(), "train": train_id, "tree": tree[:12], "first": first, "retry": retry}
    if retry.get("verdict") in ("PASS", "XPASS", "XFAIL"):
        e["count"] += 1
        ev["kind"] = "flake"
    else:
        e["confirmed_fails"] += 1
        ev["kind"] = "failed twice"
    e["events"] = (e["events"] + [ev])[-20:]
    e["last"] = ev["at"]
    fl["updated"] = now()
    _write_json(FLAKES, fl)


def recent_flakes(days=7):
    """[(scenario, flakes in the last days)] most first."""
    fl = (_read_json(FLAKES, {}) or {}).get("scenarios", {})
    horizon = (datetime.datetime.now() - datetime.timedelta(days=days)).isoformat(timespec="seconds")
    out = []
    for k, e in fl.items():
        n = sum(1 for ev in e.get("events", []) if ev.get("kind") == "flake" and ev.get("at", "") >= horizon)
        if n:
            out.append((k, n))
    return sorted(out, key=lambda x: (-x[1], x[0]))


def flakes_list(a=None):
    """gate.py --flakes"""
    fl = (_read_json(FLAKES, {}) or {}).get("scenarios", {})
    if not fl:
        print("no flaky scenario recorded yet (%s)" % FLAKES)
        return 0
    print("scenarios that failed in a train smoke and were retried once on a fresh copy (%s):" % FLAKES)
    print("  %-40s %6s %13s  %s" % ("scenario", "flakes", "failed twice", "last"))
    for k, e in sorted(fl.items(), key=lambda kv: (-kv[1].get("count", 0), kv[0])):
        print("  %-40s %6d %13d  %s" % (k, e.get("count", 0), e.get("confirmed_fails", 0), e.get("last", "")))
        for ev in e.get("events", [])[-3:]:
            print("      %s train %s: %s on %s -> retry %s on %s" % (
                ev.get("at"), ev.get("train"), (ev.get("first") or {}).get("verdict"), (ev.get("first") or {}).get("copy"),
                (ev.get("retry") or {}).get("verdict"), (ev.get("retry") or {}).get("copy")))
    return 0


def lpc_dir(copy):
    return os.path.join(ml.GAME, copy, "nativePC", "lpc")


def placed_path(copy):
    return os.path.join(TRAIN_DIR, "placed-%s.json" % copy)


def put_file(src, dst):
    """A train's file into a copy: copy + os.replace (a new file; never writes through the copy's hard link into
    game\\LP2)."""
    import shutil
    os.makedirs(os.path.dirname(dst), exist_ok=True)
    tmp = dst + ".train-tmp"
    shutil.copyfile(src, tmp)
    os.replace(tmp, dst)


def link_from_lp2(copy, rel):
    """The copy's lpc\\rel back to a hard link to game\\LP2's file (or removed when game\\LP2 has none)."""
    a, b = os.path.join(lpc_dir("LP2"), rel), os.path.join(lpc_dir(copy), rel)
    if os.path.exists(b):
        os.remove(b)
    if os.path.exists(a):
        os.makedirs(os.path.dirname(b), exist_ok=True)
        os.link(a, b)
        return "linked"
    return "removed"


def local_files(copy):
    """{rel: (mtime, game\\LP2 mtime or None)} of the copy's lpc files that are NOT hard links to game\\LP2's."""
    src, dst = lpc_dir("LP2"), lpc_dir(copy)
    out = {}
    for dp, _, fs in os.walk(dst):
        for f in fs:
            b = os.path.join(dp, f)
            rel = os.path.relpath(b, dst)
            if rel.endswith(".train-tmp"):
                continue
            a = os.path.join(src, rel)
            try:
                sb = os.stat(b)
                sa = os.stat(a) if os.path.exists(a) else None
            except OSError:
                continue
            if sa is None or sa.st_ino != sb.st_ino:
                out[rel] = (sb.st_mtime, sa.st_mtime if sa else None)
    return out


def relink(copy):
    """relink.py's job in-process: every stale / missing lpc file of the copy becomes a link to game\\LP2's.
    Returns (stale, new)."""
    src, dst = lpc_dir("LP2"), lpc_dir(copy)
    n = new = 0
    for dp, _, fs in os.walk(src):
        for f in fs:
            a = os.path.join(dp, f)
            b = os.path.join(dst, os.path.relpath(a, src))
            if not os.path.exists(b):
                os.makedirs(os.path.dirname(b), exist_ok=True)
                os.link(a, b)
                new += 1
            elif os.stat(a).st_ino != os.stat(b).st_ino:
                os.remove(b)
                os.link(a, b)
                n += 1
    return n, new


def now():
    return datetime.datetime.now().isoformat(timespec="seconds")


def _read_json(p, default=None):
    try:
        with open(p, encoding="utf-8") as f:
            return json.load(f)
    except (OSError, ValueError):
        return default


def _write_json(p, obj):
    os.makedirs(os.path.dirname(p), exist_ok=True)
    tmp = p + ".tmp%d" % os.getpid()
    with open(tmp, "w", encoding="utf-8") as f:
        json.dump(obj, f, indent=1, default=str)
    os.replace(tmp, p)


def is_ancestor(a, b):
    return ml.git_rc(ml.WORK, "merge-base", "--is-ancestor", a, b)[0] == 0


def count(a, b):
    return int(ml.git(ml.WORK, "rev-list", "--count", "%s..%s" % (a, b)).strip() or 0)


def subjects(a, b):
    return [l for l in ml.git(ml.WORK, "log", "--reverse", "--format=%h %s", "%s..%s" % (a, b)).splitlines() if l]


def tree_of(c):
    return ml.git(ml.WORK, "rev-parse", c + "^{tree}").strip()


def proper_name(name_or_branch):
    """Teammate name as people write it ('Crumble'): the queue entry, the gate result folder, the brief / notes."""
    low = name_or_branch.lower()
    if low.startswith(ml.TEAM_PREFIX):
        low = low[len(ml.TEAM_PREFIX):]
    q = _read_json(os.path.join(QUEUE, low + ".json"))
    if q and q.get("name"):
        return q["name"]
    gd = os.path.join(ml.SCRATCH, "gate")
    if os.path.isdir(gd):
        for d in os.listdir(gd):
            if d.lower() == low:
                return d
    return ml.canon(low) or (low[:1].upper() + low[1:])


# ---------------------------------------------------------------- the queue
def queue_entries():
    out = []
    if os.path.isdir(QUEUE):
        for f in sorted(os.listdir(QUEUE)):
            if f.endswith(".json"):
                q = _read_json(os.path.join(QUEUE, f))
                if q and q.get("branch") and q.get("sha"):
                    q["_file"] = os.path.join(QUEUE, f)
                    out.append(q)
    return out


def merges_onto_main(sha):
    """(ok, conflicting files) of merging sha onto main, in memory (git merge-tree)."""
    main = ml.rev(ml.WORK, "refs/heads/" + ml.MAIN_BRANCH)
    rc, out, err = ml.git_rc(ml.WORK, "merge-tree", "--write-tree", "--name-only", "--no-messages", main, sha)
    if rc == 0:
        return True, []
    lines = [l for l in out.splitlines()[1:] if l.strip()]
    return False, lines or [err.strip()[:200]]


def queue_add(a):
    """gate.py <Name> --queue: record the request (the branch's tip now) and return at once. No lock: one file per
    teammate. Refuses a branch that has nothing to merge or that conflicts with main right now."""
    branch = a.branch or ml.team_branch(a.name)
    if not branch.startswith(ml.TEAM_PREFIX):
        branch = ml.TEAM_PREFIX + branch
    name = a.name or branch[len(ml.TEAM_PREFIX):]
    tip = ml.rev(ml.WORK, "refs/heads/" + branch)
    if not tip:
        print("gate.py --queue: no branch %s. Trains take only branch-flow teammates; mark flow stays on "
              "gate.py %s --marks." % (branch, name))
        return 2
    main = ml.rev(ml.WORK, "refs/heads/" + ml.MAIN_BRANCH)
    ahead = count(main, tip)
    if ahead == 0:
        print("gate.py --queue: %s has no commit that main doesn't have: nothing to merge." % branch)
        return 2
    ok, files = merges_onto_main(tip)
    if not ok:
        print("gate.py --queue: NOT queued: %s conflicts with main now in %s.\nRun team.ps1 update -Name %s, resolve "
              "on your branch, commit, queue again." % (branch, ", ".join(files), name))
        return 2
    data = []
    for c in (getattr(a, "data", None) or []):
        why = data_cmd_problem(c)
        if why:
            print("gate.py --queue: NOT queued: --data \"%s\": %s" % (c, why))
            return 2
        data.append(c.strip())
    manual = []
    for c in (getattr(a, "manual", None) or []):
        why = manual_cmd_problem(c)
        if why:
            print("gate.py --queue: NOT queued: --manual \"%s\": %s" % (c, why))
            return 2
        manual.append(c.strip())
    notes = []
    # Pipeline2 2026-12-02: what a --data / --manual step shows already now (its script in the branch, --out, inputs)
    try:
        import steps as stp
        for kind, cmds in (("data", data), ("manual", manual)):
            for c in cmds:
                for lvl, txt in stp.queue_check(tip, c, kind):
                    if lvl == "ERROR":
                        print("gate.py --queue: NOT queued: --%s \"%s\": %s" % (kind, c, txt))
                        return 2
                    notes.append("--%s \"%s\": %s" % (kind, c, txt))
    except Exception as e:  # noqa: BLE001  (a courtesy check never blocks the queue)
        notes.append("(step check failed: %s)" % e)
    wt = ml.worktree_of(branch)
    if wt and os.path.isdir(wt):
        dirty = [l for l in ml.git(wt, "status", "--porcelain", "--untracked-files=no").splitlines() if l.strip()]
        if dirty:
            notes.append("%d uncommitted tracked file(s) in %s are NOT part of the request (commit them and queue "
                         "again if they belong to it)" % (len(dirty), wt))
    p = os.path.join(QUEUE, branch[len(ml.TEAM_PREFIX):] + ".json")
    old = _read_json(p)
    entry = {"name": ml.canon(name) or name, "branch": branch, "sha": tip, "requested": now(), "status": "queued",
             "ahead": ahead, "commits": subjects(main, tip), "scenarios": a.scenarios or "", "note": a.note or "",
             "data": data, "manual": manual}
    _write_json(p, entry)
    print("queued %s at %s (%d commit(s) not in main%s). The next train (gate.py --train) takes exactly this "
          "commit; later commits need --queue again." % (branch, tip[:7], ahead,
                                                          ", replaces the request for %s" % old["sha"][:7] if old else ""))
    for s in entry["commits"]:
        print("  " + s)
    for c in data:
        print("  data: %s --out <smoke copy>\\nativePC\\lpc   (run by the train before the smoke, from the merge "
              "result; the lead runs it into game\\LP2 at install)" % c)
    for c in manual:
        print("  manual: %s   (the train runs it in its sandbox into the smoke copy, from a clean checkout of the "
              "merge result, in install.py's order; the lead's install.py runs it into game\\LP2)" % c)
    if data or manual:
        print("  Inputs of these steps must be in git or in %s (the train and the install run them from a clean "
              "checkout: an empty scratch\\)" % os.path.join(ml.ROOT, "shared-inputs"))
    for n in notes:
        print("NOTE " + n)
    # Pipeline2 2026-12-02: other unmerged branches touching the same files / lines / hook addresses (merge\overlap.py)
    try:
        import overlap
        ores = overlap.run(branch, with_hooks=True)
        olines = overlap.lines(ores, branch)
        if olines:
            print("\nOverlaps with other unmerged branches (talk to them before the train; a CONFLICT drops the later "
                  "one; python merge\\overlap.py --branch %s):" % branch)
            for l in olines[:40]:
                print("  " + l)
            if len(olines) > 40:
                print("  ... (%d more lines)" % (len(olines) - 40))
        else:
            print("No overlaps with other unmerged branches.")
    except Exception as e:  # noqa: BLE001  (a courtesy check never blocks the queue)
        print("(overlap check failed: %s)" % e)
    st = _read_json(STATUS)
    if st and _pid_alive(st.get("pid")):
        print("A train is running now (pid %s, started %s); this request goes into the next one." % (
            st.get("pid"), st.get("started")))
    return 0


def queue_remove(a):
    low = (a.branch or a.name or "").lower()
    if low.startswith(ml.TEAM_PREFIX):
        low = low[len(ml.TEAM_PREFIX):]
    p = os.path.join(QUEUE, low + ".json")
    if not os.path.exists(p):
        print("no queue request for %s" % low)
        return 2
    os.remove(p)
    print("removed the queue request of team/%s" % low)
    return 0


def queue_list(a=None):
    main = ml.rev(ml.WORK, "refs/heads/" + ml.MAIN_BRANCH)
    es = queue_entries()
    print("merge queue (%s): %d request(s); main at %s" % (QUEUE, len(es), main[:7]))
    for q in sorted(es, key=lambda q: q.get("requested", "")):
        st = q.get("status")
        if ml.rev(ml.WORK, q["sha"]) and is_ancestor(q["sha"], main):
            st = "in main"
        tip = ml.rev(ml.WORK, "refs/heads/" + q["branch"])
        newer = count(q["sha"], tip) if tip and ml.rev(ml.WORK, q["sha"]) else 0
        print("  %-10s %-18s %s  requested %s  %s%s%s" % (
            q.get("name"), q["branch"], q["sha"][:7], q.get("requested"), st,
            (": " + q["reason"]) if q.get("reason") and st == "dropped" else "",
            ("  (branch has %d newer commit(s): --queue again to take them)" % newer) if newer else ""))
        for c in q.get("data") or []:
            print("             data: %s" % c)
        for c in q.get("manual") or []:
            print("             manual: %s" % c)
        if q.get("last_train"):
            print("             last train %s: %s" % (q["last_train"], q.get("last_result", "")))
    st = _read_json(STATUS)
    if st and _pid_alive(st.get("pid")):
        print("running train %s (pid %s, started %s, %s): %s" % (
            st.get("id"), st.get("pid"), st.get("started"), st.get("stage"),
            ", ".join("%s@%s" % (m["branch"], m["sha"][:7]) for m in st.get("members", []))))
    last = _read_json(os.path.join(TRAIN_DIR, "last.json"))
    if last:
        print("last train %s: %s" % (last.get("id"), last.get("verdict")))
    fl = recent_flakes(days=3)
    if fl:
        print("flaky scenarios (failed, then passed on a retry) in the last 3 days: %s   (gate.py --flakes)" % ", ".join(
            "%s x%d" % (k, n) for k, n in fl[:8]))
    return 0


def _pid_alive(pid):
    if not pid:
        return False
    import subprocess
    out = subprocess.run(["tasklist", "/FI", "PID eq %d" % int(pid), "/NH"], capture_output=True, text=True, encoding="utf-8", errors="replace").stdout
    return str(pid) in out


def running_train_with(branch):
    """For a single run waiting for the lock: (status, member) when a running train includes branch, else None."""
    st = _read_json(STATUS)
    if not st or not _pid_alive(st.get("pid")):
        return None
    for m in st.get("members", []):
        if m.get("branch") == branch and m.get("status", "in") == "in":
            return st, m
    return None


# ---------------------------------------------------------------- members
def data_cmd_problem(c):
    """Why a --data command can't be taken (None = fine). The train appends --out <smoke copy>\\nativePC\\lpc itself,
    so the command must not choose its own output, and never names Chris's game\\LP2."""
    c = (c or "").strip()
    if not c:
        return "empty"
    if re.search(r"(^|\s)--out\b", c):
        return "leave --out away: the train adds --out <smoke copy>\\nativePC\\lpc (and the lead game\\LP2's at install)"
    if re.search(r"game[\\/]+LP2(?![A-Za-z0-9])", c, re.I):
        return "names game\\LP2 (Chris's copy)"
    if re.search(r"[&|<>^]", c):
        return "one plain command please (no &, |, <, >, ^)"
    return None


def manual_cmd_problem(c):
    """Why a --manual command can't be taken (None = fine). Manual steps run only at install, into game\\LP2, from
    the lead's clean checkout (work\\merge\\install.py decides --out per converter), never by the train."""
    c = (c or "").strip()
    if not c:
        return "empty"
    if re.search(r"(^|\s)--out\b", c):
        return "leave --out away: install.py adds it where a converter needs it"
    if re.search(r"game[\\/]+LP2", c, re.I):
        return "names a game folder: install.py runs it into game\\LP2 itself"
    if re.search(r"[&|<>^]", c):
        return "one plain command please (no &, |, <, >, ^)"
    if not re.match(r"^(python3?|py)(\.exe)?\s+\S+\.py\b", c, re.I):
        return "write it as run from the work folder: python lp1-port/<converter>.py <args>"
    return None


def data_cmdline(c, out):
    """The command as run: a leading 'python' becomes this Python; --out appended."""
    c = c.strip()
    m = re.match(r"^(python3?|py)(\.exe)?\s+", c, re.I)
    if m:
        c = '"%s" %s' % (sys.executable, c[m.end():])
    return '%s --out "%s"' % (c, out)


class Member:
    def __init__(self, name, branch, sha, source, when, scenarios="", data=None, manual=None):
        self.name, self.branch, self.sha, self.source, self.when = name, branch, sha, source, when
        self.scenarios = scenarios or ""
        self.data = list(data or [])   # --data converter commands (queue); run before the smoke
        self.manual = list(manual or [])   # --manual install steps (Pipeline 2026-11-29); run in a sandbox (Pipeline2)
        self.status = "in"          # in / dropped / skipped
        self.reason = ""
        self.merge = None           # this member's merge commit in the current chain
        self.commits = []
        self.files = []

    def d(self):
        return {"name": self.name, "branch": self.branch, "sha": self.sha, "source": self.source, "when": self.when,
                "status": self.status, "reason": self.reason, "merge": self.merge, "commits": self.commits,
                "files": len(self.files), "scenarios": self.scenarios, "data": self.data, "manual": self.manual}


def pick_members(a, main):
    """[Member], [skipped lines]."""
    skipped = []
    out = []
    if a.train:
        for n in a.train:
            br = n if n.startswith(ml.TEAM_PREFIX) else ml.team_branch(n)
            tip = ml.rev(ml.WORK, "refs/heads/" + br)
            if not tip:
                skipped.append("%s: no branch %s (mark flow stays on gate.py %s --marks)" % (n, br, n))
                continue
            q = _read_json(os.path.join(QUEUE, br[len(ml.TEAM_PREFIX):] + ".json")) or {}
            out.append(Member(proper_name(n), br, tip, "named", now(), q.get("scenarios", ""), q.get("data"),
                              q.get("manual")))
    else:
        cands = {}
        for q in queue_entries():
            if q.get("status") == "dropped":
                skipped.append("%s: dropped by train %s (%s); queue again after the fix" % (
                    q["branch"], q.get("last_train"), q.get("reason", "")[:120]))
                continue
            cands[q["branch"]] = Member(q.get("name") or proper_name(q["branch"]), q["branch"], q["sha"], "queue",
                                        q.get("requested", ""), q.get("scenarios", ""), q.get("data"), q.get("manual"))
        horizon = time.time() - a.ready_hours * 3600
        gd = os.path.join(ml.SCRATCH, "gate")
        for d in (os.listdir(gd) if os.path.isdir(gd) and not getattr(a, "queue_only", False) else []):
            g = _read_json(os.path.join(gd, d, "gate.json"))
            if not g or g.get("flow") not in ("branch", "train") or not str(g.get("verdict", "")).startswith("READY"):
                continue
            br, tip = g.get("branch"), g.get("tip")
            if not br or not tip or br in cands:
                continue
            try:
                t = datetime.datetime.fromisoformat(g.get("started")).timestamp()
            except (TypeError, ValueError):
                continue
            if t < horizon:
                continue
            cands[br] = Member(g.get("name") or d, br, tip, "ready", g.get("started"), g.get("scenarios") or "",
                                g.get("data"), g.get("manual"))
        out = sorted(cands.values(), key=lambda m: (m.when or "", m.name.lower()))
    keep = []
    for m in out:
        tip = ml.rev(ml.WORK, "refs/heads/" + m.branch)
        if not ml.rev(ml.WORK, m.sha):
            skipped.append("%s: commit %s not found" % (m.branch, m.sha[:7]))
            continue
        if is_ancestor(m.sha, main):
            if m.source != "ready":    # old READY results the lead already merged: not worth a line
                skipped.append("%s: %s is already in main" % (m.branch, m.sha[:7]))
            if m.source == "queue":
                _queue_done(m.branch)
            continue
        if not tip:
            skipped.append("%s: the branch is gone" % m.branch)
            continue
        if not is_ancestor(m.sha, tip):
            skipped.append("%s: %s is no longer on the branch (rewritten): gate / queue it again" % (m.branch, m.sha[:7]))
            continue
        newer = count(m.sha, tip)
        if newer:
            m.note = "branch has %d newer commit(s), not in this train" % newer
        keep.append(m)
    return keep, skipped


def _queue_done(branch):
    p = os.path.join(QUEUE, branch[len(ml.TEAM_PREFIX):] + ".json")
    q = _read_json(p)
    if q:
        d = os.path.join(QUEUE, "done")
        os.makedirs(d, exist_ok=True)
        q["done"] = now()
        _write_json(os.path.join(d, "%s-%s.json" % (branch[len(ml.TEAM_PREFIX):], q["sha"][:7])), q)
        try:
            os.remove(p)
        except OSError:
            pass


# ---------------------------------------------------------------- the train
class Train:
    def __init__(self, a):
        self.a = a
        self.t0 = time.time()
        self.id = datetime.datetime.now().strftime("%Y%m%d-%H%M%S")
        self.out = os.path.join(TRAIN_DIR, self.id)
        os.makedirs(self.out, exist_ok=True)
        self.main = ml.rev(ml.WORK, a.base if a.base != ml.MAIN_BRANCH else "refs/heads/" + ml.MAIN_BRANCH)
        self.members = []
        self.memo = {}          # (check, tree) -> (ok, detail)
        self.cache = _read_json(CACHE, {}) or {}
        self.stats = {"merges": 0, "hook_checks": 0, "builds": 0, "build_s": 0.0, "build_wall_s": 0.0,
                      "smokes": 0, "smoke_s": 0.0, "bisect_steps": 0, "rounds": 0}
        self.log = []
        self.verdict = None
        self.main_fails = set()  # smoke failure keys main itself has (its own failing scenarios): not counted
        self.stage = "start"
        self.warns = []
        # Pipeline 2026-11-29
        self.copies = None       # smoke copies of this train: [--copy, LP2q, pool copies...] (acquire_copies)
        self.claimed = []        # copies this train wrote a CLAIM.txt into (released at the end)
        self.bad_copies = []     # copies that couldn't start a smoke (left out for the rest of the train)
        self.unit = {}           # (kind, tree, data, "stop:x" | "scen:x" | "crash") -> (ok, detail): per-scenario memo
        self.scen_lists = {}     # (tree, tags) -> [scenario files] of that tree's suite
        self.flaky = []          # this train's flakes: (scenario, first copy, retry copy)
        self.durations = None
        self.stats.update(shard_runs=0, retries=0, flakes=0, units_cached=0)
        # Turbo2 2026-12-02: exact phase times (trainstats.py), quarantined scenarios (flaketrack.py), light copies
        self.phases = []
        self.quarantine_hits = []
        self._light = []
        self.quarantine = set()
        self.known_main = {}     # Turbo2 2026-12-03: scenarios failing ON MAIN now (flaketrack.known_failing)
        self.main_checked = set()   # failure keys this train already ran on main (the pre-bisect check)
        if getattr(a, "quarantine", False) or not getattr(a, "no_known_main", False):
            try:
                import flaketrack
                _st = flaketrack.update()
                self.quarantine = flaketrack.quarantined(_st) if getattr(a, "quarantine", False) else set()
                if not getattr(a, "no_known_main", False):
                    self.known_main = flaketrack.known_failing(_st)
            except Exception as e:  # noqa: BLE001
                self.warns.append("flaketrack: %s" % e)

    # -- bookkeeping
    def say(self, s):
        print(s, flush=True)
        self.log.append(s)

    def active(self):
        return [m for m in self.members if m.status == "in"]

    def status(self, stage=None):
        if stage:
            self.stage = stage
        _write_json(STATUS, {"pid": os.getpid(), "id": self.id, "started": datetime.datetime.fromtimestamp(
            self.t0).isoformat(timespec="seconds"), "stage": self.stage, "main": self.main,
            "members": [{"name": m.name, "branch": m.branch, "sha": m.sha, "status": m.status} for m in self.members],
            # Turbo2: what --speculate needs
            "phase": (self.phases[-1]["name"] if getattr(self, "phases", None) and self.phases[-1].get("end") is None
                      else None), "copies": self.copies, "tip": (self.active()[-1].merge if self.active() else None)})
        self.save()

    def save(self):
        res = {"id": self.id, "main": self.main, "verdict": self.verdict, "stage": self.stage, "copies": self.copies,
               "seconds": round(time.time() - self.t0, 1), "members": [m.d() for m in self.members],
               "stats": self.stats, "warnings": self.warns, "args": {k: v for k, v in vars(self.a).items()},
               "phases": getattr(self, "phases", []), "quarantined": sorted(getattr(self, "quarantine", set())),
               "quarantine_hits": getattr(self, "quarantine_hits", []), "light_copies": getattr(self, "_light", [])}
        if self.active():
            res["tip"] = self.active()[-1].merge
        _write_json(os.path.join(self.out, "train.json"), res)
        return res

    def step(self, title):
        ml.check_stop(title)
        self.status(title)
        self.phase_mark(title)
        self.say("\n==== %s" % title)

    # -- merging
    def chain_base(self, idx):
        """Commit the idx-th active member merges onto (main for the first)."""
        act = self.active()
        return act[idx - 1].merge if idx > 0 else self.main

    def merge_from(self, idx):
        """(Re)merge active members idx.. onto the chain; a conflict or forbidden file drops the member at once."""
        import gate
        while True:
            act = self.active()
            if idx >= len(act):
                return
            m = act[idx]
            prev = self.chain_base(idx)
            n = count(prev, m.sha)
            if n == 0:
                m.status, m.reason = "skipped", "nothing new: its commits are already in the train through an " \
                                                 "earlier member"
                self.say("  skip %s: %s" % (m.branch, m.reason))
                continue
            subj = subjects(prev, m.sha)
            rc, out, err = ml.git_rc(ml.WORK, "merge-tree", "--write-tree", "--name-only", "--no-messages", prev, m.sha)
            self.stats["merges"] += 1
            if rc != 0:
                files = [l for l in out.splitlines()[1:] if l.strip()] if rc == 1 else []
                alone_ok, alone_files = merges_onto_main(m.sha)
                if not files:
                    why = "git merge-tree failed (%d): %s" % (rc, (err or out).strip()[:200])
                elif not alone_ok:
                    why = "merge conflict with main in %s (team.ps1 update -Name %s, resolve, commit, queue again)" % (
                        ", ".join(files), m.name)
                else:
                    earlier = [e.branch for e in act[:idx] if set(files) & set(
                        ml.git(ml.WORK, "diff", "--name-only", self.main, e.sha).splitlines())]
                    why = ("merge conflict in %s with %s (earlier in this train); it merges cleanly onto main alone: "
                           "after %s lands, team.ps1 update -Name %s and queue again" % (
                               ", ".join(files), ", ".join(earlier) or "an earlier member", " / ".join(earlier) or
                               "it", m.name))
                self.drop(m, why)
                continue
            tree = out.splitlines()[0].strip()
            msg = "Merge %s (%s): %d commit(s)\n\n%s\n\n%s\n" % (
                m.branch, m.name, n, "\n".join("- " + s.split(" ", 1)[1][:200] for s in subj), TRAILER)
            c = ml.git(ml.WORK, "commit-tree", tree, "-p", prev, "-p", m.sha, "-F", "-",
                       input=msg.encode("utf-8")).strip()
            files = []
            for l in ml.git(ml.WORK, "diff", "--name-status", "--no-renames", prev, c).splitlines():
                st, p = l.split("\t", 1)
                files.append((st, p))
            bad = [p for st, p in files if st != "D" and p.lower().endswith(gate.FORBIDDEN_EXT)]
            if bad:
                self.drop(m, "forbidden file type(s) (never in git): %s" % ", ".join(bad))
                continue
            for st, p in files:
                if st != "D":
                    size = int(ml.git(ml.WORK, "cat-file", "-s", "%s:%s" % (c, p)).strip() or 0)
                    if size > gate.BIG_FILE:
                        self.warns.append("%s: %s is %.1f MB" % (m.branch, p, size / 1048576.0))
            m.merge, m.commits, m.files = c, subj, files
            self.say("  merged %-20s %s -> %s (%d commit(s), %d file(s))%s" % (
                m.branch, m.sha[:7], c[:7], n, len(files), ("  [" + m.note + "]") if getattr(m, "note", "") else ""))
            idx += 1

    def drop(self, m, why):
        m.status, m.reason = "dropped", why
        m.merge = None
        self.say("  DROP %s: %s" % (m.branch, why))
        self.status()

    # -- checks (each: commit -> (ok, detail); env problems raise Abort)
    def checkout(self, commit):
        ml.reset_worktree(self.a.wt, commit)

    def check_hooks(self, commit, report=False):
        import gate
        key = ("hooks", tree_of(commit))
        if key in self.memo and not report:
            return self.memo[key]
        self.checkout(commit)
        self.stats["hook_checks"] += 1
        hr = hooks.run(self.a.wt, diff=True, base=self.main)
        nconf = sum(1 for f in hr["flags"] if f["level"] == "CONFLICT")
        if report:
            hooks.print_report(hr)
        clash = gate.clash_with_main(hr["new_sites"], None)
        for c in clash:
            self.say("  CONFLICT (with the main checkout) " + c)
        if report:
            try:
                bcl = gate.branch_hook_clashes(hr["new_sites"], {m.branch for m in self.members}, self.main)
            except Exception as e:
                bcl = ["(branch check failed: %s)" % e]
            for c in bcl:
                self.say("  WARN (another teammate's branch) " + c)
            if bcl:
                self.warns.append("%d hook address(es) also hooked on another unmerged branch" % len(bcl))
            self.hooks_report = {"new_sites": [hooks.site_ref(s) for s in hr["new_sites"]], "conflicts": nconf,
                                 "flags": hr["flags"], "clash_with_main": clash, "clash_with_branches": bcl}
        detail = "; ".join([f["message"] for f in hr["flags"] if f["level"] == "CONFLICT"][:3] + clash[:3])
        res = (nconf == 0 and not clash, "hook conflict: " + detail if (nconf or clash) else "")
        self.memo[key] = res
        return res

    def build_dirs(self, tree):
        d = os.path.join(BUILDS, tree[:12])
        return {"default": os.path.join(d, "default"), "split": os.path.join(d, "split")}

    def check_build(self, commit, kinds=("default", "split")):
        tree = tree_of(commit)
        need = [k for k in kinds if ("build-" + k, tree) not in self.memo]
        outs = self.build_dirs(tree)
        for k in list(need):
            c = self.cache.get(tree, {}).get("build-" + k)
            if c and c.get("ok") and os.path.exists(os.path.join(outs[k], "dinput8.dll")):
                self.memo[("build-" + k, tree)] = (True, "")
                need.remove(k)
                try:
                    os.utime(os.path.dirname(outs[k]))   # newest = kept by save_cache's pruning
                except OSError:
                    pass
                self.say("  build %s of %s: ok (cached, %s)" % (k, tree[:7], c.get("at")))
        if need:
            self.checkout(commit)
            import shutil
            for k in need:
                if os.path.isdir(outs[k]):
                    shutil.rmtree(outs[k])
            fast = not self.a.serial_builds          # cl /MP, and both kinds at once
            if fast and len(need) == 2:
                both, wall = ml.build_both(self.a.wt, outs, parallel=True, mp=True)
            else:
                both, wall = {}, 0.0
                for k in need:
                    both[k] = ml.build(self.a.wt, outs[k], k == "split", log=outs[k] + ".log", mp=fast)
                    wall += both[k][1]
            for k in need:      # the .obj files (~130 MB a build) aren't needed to install or debug
                for dp, _, fs in os.walk(outs[k]):
                    for f in fs:
                        if f.lower().endswith(".obj"):
                            try:
                                os.remove(os.path.join(dp, f))
                            except OSError:
                                pass
            self.stats["build_wall_s"] += wall
            for k in need:
                ok, dt, tail = both[k]
                self.stats["builds"] += 1
                self.stats["build_s"] += dt
                errs = [l.strip() for l in tail.splitlines() if "FAILED" not in l and l.strip()] or [tail.strip()]
                self.memo[("build-" + k, tree)] = (ok, "" if ok else "%s build failed: %s" % (k, " | ".join(errs)[:500]))
                self.cache.setdefault(tree, {})["build-" + k] = {"ok": ok, "at": now(), "s": round(dt)}
                self.say("  build %s of %s: %s in %d s%s" % (k, commit[:7], "ok" if ok else "FAILED", dt,
                                                            "" if ok else "\n    " + tail.replace("\n", "\n    ")))
            if fast and len(need) == 2:
                self.say("  (both at once, cl /MP: %d s wall)" % wall)
            self.save_cache()
        oks = [self.memo[("build-" + k, tree)] for k in kinds]
        return all(o[0] for o in oks), "; ".join(o[1] for o in oks if not o[0])

    def scenario_tags(self):
        tags = []
        for t in [self.a.scenarios or ""] + ([] if self.a.no_branch_scenarios else [m.scenarios for m in self.active()]):
            for x in (t or "").split(","):
                if x.strip() and x.strip() not in tags:
                    tags.append(x.strip())
        # Turbo 2026-11-29: `auto` is the trains' default (scenarios/depmap.py: what the members' diff can affect +
        # the core); --no-auto = only the tags asked for, as before
        if not getattr(self.a, "no_auto", False) and "auto" not in tags:
            tags.append("auto")
        return ",".join(tags)

    def members_in(self, commit):
        """Active members whose merge is part of commit (a prefix of the chain, or the tip)."""
        return [m for m in self.active() if m.merge and (m.merge == commit or is_ancestor(m.merge, commit))]

    # -- smoke copies (Pipeline 2026-11-29)
    def _take(self, copy, run, required=False):
        """Claims copy for this train (CLAIM.txt 'merge-train ...'). A stale merge-train claim (a train that died: the
        gate lock means only one train runs) is taken over. Returns True when the copy is ours to use."""
        import pool
        import smoke
        why = None
        claim = pool.read_claim(copy)
        if run.get(copy) and not self.warm_running(copy, run[copy]):
            why = "runs (pid %s)" % run[copy]
        elif claim and not claim.lower().startswith(CLAIMANT):
            why = "claimed: %s" % claim[:100]
        if why is None:
            if not claim:
                if not pool.write_claim(copy, CLAIMANT, "train %s" % self.id):
                    why = "claimed just now by someone else"
                else:
                    self.claimed.append(copy)
            elif copy not in self.claimed:
                self.claimed.append(copy)   # our own stale claim: released at the end
        if why is None:
            sm0 = smoke.Smoke(copy)
            sm0.warm = bool(run.get(copy))   # Turbo: a warm copy passes the "already runs" check (its pid is recorded)
            pre = sm0.preflight()
            if pre:
                why = pre
        if why:
            if copy in self.claimed:
                pool.release(copy, CLAIMANT, force=True)
                self.claimed.remove(copy)
            if required:
                raise Abort("smoke copy game\\%s can't be used: %s" % (copy, why))
            self.say("  shard copy game\\%s not used: %s" % (copy, why))
            return False
        return True

    # -- warm copies (Turbo 2026-11-29, gamecopy/warm.py)
    def warm_on(self):
        return bool(getattr(self.a, "warm", False))   # opt-in (gate.py --warm) until it has run in a real train

    def warm_running(self, copy, pids):
        """The copy's game was started by warm.py (pid recorded in LPC.build.json): ours to reuse, not someone's."""
        if not self.warm_on():
            return False
        import warm
        return list(pids) == [warm.read_state(copy).get("pid")] and warm.read_state(copy).get("pid") is not None

    def warm_fp(self, commit):
        if not hasattr(self, "_fps"):
            self._fps = {}
        if commit not in self._fps:
            import warm
            self._fps[commit] = warm.fp_commit(self.a.wt, commit)
        return self._fps[commit]

    def warm_reap(self):
        if not self.warm_on():
            return
        try:
            import warm
            for c in warm.reap(WARM_IDLE_MIN, log=lambda s: self.say("  " + s), copies=list(WARM_KEEP)):
                self.say("  warm copy game\\%s closed (idle > %d min)" % (c, WARM_IDLE_MIN))
        except Exception as e:  # noqa: BLE001
            self.say("  WARN warm reap: %s" % e)

    def acquire_copies(self):
        """The train's smoke copies, once: --copy (required), then LP2q, then idle copies from gamecopy\\pool.py,
        up to --shards. Each one claimed (CLAIM.txt), its lpc data made the same as --copy's (refresh_data)."""
        if self.copies is not None:
            return [c for c in self.copies if c not in self.bad_copies]
        import pool
        a = self.a
        want = max(1, int(getattr(a, "shards", 1) or 1))
        nlight = max(0, int(getattr(a, "light_shards", 0) or 0))   # Turbo2: extra light copies (novisual only)
        want += nlight
        # Pipeline2 2026-12-02: the machine-wide copy budget (pool.py slot). The train reserves its shards' slots for
        # its whole run: teammates' NEW starts wait while it still needs them, its own starts go first. Running copies
        # are never closed, so when the budget is full the shard starts wait for teammates' copies to end (median
        # copy session 5 min, measured 2026-12-02); never more shards than the cap itself
        try:
            budget, sst = pool.train_budget([a.copy] + list(SHARD_COPIES))
            if sst["cap"] < want:
                want = max(1, sst["cap"])
            self.say("  copy budget: cap %d (%s), %d test copies running, %d slot(s) free for the train now%s" % (
                sst["cap"], sst["cap_from"], len(sst["running"]), budget,
                "" if budget >= want else ": its shard starts wait for teammates' copies to end (new teammate "
                "starts wait for the train)"))
        except Exception as e:  # noqa: BLE001  (an old pool.py / no slots: shards as asked)
            self.say("  copy budget: not read (%s)" % e)
        run = pool.running()
        copies = []
        self._take(a.copy, run, required=True)
        copies.append(a.copy)
        extra = [c.strip() for c in (getattr(a, "shard_copies", None) or "").split(",") if c.strip()] or list(SHARD_COPIES)
        for c in extra:
            if len(copies) >= want:
                break
            if c in copies or c == "LP2" or c == "LP2z":
                continue
            if os.path.exists(os.path.join(ml.GAME, c, "LP2DX11.exe")) and self._take(c, run):
                copies.append(c)
        while len(copies) < want:
            try:
                c = pool.claim(CLAIMANT, "train %s" % self.id, exclude=tuple(copies))
            except pool.PoolBusy as e:
                self.say("  pool: %s" % e)
                c = None
            if not c:
                self.say("  no more idle copies in the pool (gamecopy\\pool.py list)")
                break
            self.claimed.append(c)
            if self._take(c, pool.running()):
                copies.append(c)
        self.copies = copies
        if nlight and len(copies) > 1:   # Turbo2: the last ones (never --copy, which runs the install steps)
            self._light = copies[-min(nlight, len(copies) - 1):]
        self.say("  smoke copies: %s (%d shard(s)%s)" % (", ".join("game\\" + c for c in copies), len(copies),
                                                        "" if len(copies) >= want else ", %d asked" % want))
        try:   # Pipeline2: hold these slots for the train (released in release_copies or when this process ends)
            pool.train_reserve(self.id, os.getpid(), copies, len(copies))
        except Exception as e:  # noqa: BLE001
            self.say("  copy budget: no reservation (%s)" % e)
        self.refresh_data()
        self.status()
        return list(copies)

    def release_copies(self):
        import pool
        try:
            pool.train_release(self.id)   # Pipeline2: the train's copy slots go back to everyone
        except Exception:  # noqa: BLE001
            pass
        if self.warm_on():   # Turbo 2026-11-29: borrowed pool copies are closed; LP2p / LP2q stay warm, parked (~30 fps, paused)
            import warm
            for c in list(self.copies or []):
                pids = warm.copy_pids(c)
                if not pids or not self.warm_running(c, pids):
                    continue
                if c in WARM_KEEP:
                    self.say("  game\\%s stays warm for the next train (%s)" % (c, warm.park(c)))
                else:
                    self.say("  game\\%s (pool copy) closed: %s" % (c, warm.stop(c, pid=pids[0])))
        for c in list(self.claimed):
            if c != self.a.copy and os.path.isdir(lpc_dir(c)):
                try:   # a shard copy goes back to game\LP2's data (the next user of a pool copy expects that)
                    n, new = relink(c)
                    if n or new:
                        self.say("  game\\%s relinked to game\\LP2's data (%d stale, %d new)" % (c, n, new))
                except OSError as e:
                    self.say("  WARN relink game\\%s: %s" % (c, e))
            ok, msg = pool.release(c, CLAIMANT, force=True)
            if not ok:
                self.say("  WARN " + msg)
            self.claimed.remove(c)

    def refresh_data(self):
        """Every shard copy gets --copy's lpc data: game\\LP2's files (hard links) + what earlier trains put into --copy
        and isn't in game\\LP2 yet (merged, not installed). In --copy itself, a train file older than game\\LP2's
        (installed since) or placed by a member that is neither in main nor in this train (dropped) goes back to
        game\\LP2's file first."""
        prim = self.a.copy
        man = _read_json(placed_path(prim), {}) or {}
        branches = {m.branch for m in self.members}
        main = self.main
        undone = []
        loc = local_files(prim)
        for rel, (mt, lp2mt) in list(loc.items()):
            info = man.get(rel.replace("\\", "/")) or {}
            why = None
            if lp2mt is not None and lp2mt > mt:
                why = "game\\LP2's is newer"
            elif info.get("sha") and info.get("branch") not in branches and ml.rev(ml.WORK, info["sha"]) and \
                    not is_ancestor(info["sha"], main):
                why = "from %s (not in main)" % info.get("branch")
            if why:
                link_from_lp2(prim, rel)
                man.pop(rel.replace("\\", "/"), None)
                loc.pop(rel)
                undone.append(why)
        if undone:
            _write_json(placed_path(prim), man)
            self.say("  game\\%s: %d earlier train file(s) back to game\\LP2's (%s)" % (
                prim, len(undone), ", ".join(sorted(set(undone)))[:200]))
        for c in self.copies[1:]:
            n, new = relink(c)
            for rel in loc:
                put_file(os.path.join(lpc_dir(prim), rel), os.path.join(lpc_dir(c), rel))
            self.say("  game\\%s: data = game\\%s's (relinked %d stale / %d new, %d train file(s) copied)" % (
                c, prim, n, new, len(loc)))

    def run_data(self, commit, stage=None):
        """The members' --data AND --manual install steps (Pipeline2 2026-12-02: merge\\steps.py), in install.py's
        order, from a clean full checkout of commit (<project>\\work-trainsteps: no scratch\\), into the smoke copies.
        --data: --out an empty folder of the copy, its files then put into every smoke copy (never through the copies'
        hard links into game\\LP2). --manual (and install.py's auto steps): merge\\stepbox.py's write sandbox with --out
        = the primary smoke copy (copy-on-write for its hard links; writes only there), its outputs then put into the
        other copies. Returns {"data:<branch>": detail} of the steps that failed (that member's own fault: dropped
        without a bisect). A step the sandbox can't run is flagged in the warnings, its member stays."""
        import subprocess
        import smoke
        import steps as stp
        members = self.members_in(commit)
        if not any(m.data or m.manual for m in members):
            # Turbo2 2026-12-03: a prefix without steps (main itself: the pre-check, the bisect's 'main alone') runs on
            # game\LP2's data, not on what this train placed for its members
            man = _read_json(placed_path(self.a.copy), {}) or {}
            undo = [rel for rel, info in man.items() if info.get("train") == self.id]
            if undo:
                for cp in self.acquire_copies():
                    for rel in undo:
                        try:
                            link_from_lp2(cp, rel.replace("/", os.sep))
                        except OSError as e:
                            self.say("  WARN couldn't put back game\\%s lpc\\%s: %s" % (cp, rel, e))
                for rel in undo:
                    man.pop(rel, None)
                _write_json(placed_path(self.a.copy), man)
                self._steps_staged = None
                self.say("  %d file(s) this train placed for its members: back to game\\LP2's for %s" % (
                    len(undo), commit[:7]))
            return {}
        copies = self.acquire_copies()
        for cp in copies:
            if smoke.copy_pids(cp):
                raise Abort("game\\%s runs: no --data run into it" % cp)
        import shutil
        prim = self.a.copy
        man = _read_json(placed_path(prim), {}) or {}
        # files this train placed for another prefix go back first: the steps of exactly these members run again
        undo = [rel for rel, info in man.items() if info.get("train") == self.id]
        for rel in undo:
            for cp in copies:
                try:
                    link_from_lp2(cp, rel.replace("/", os.sep))
                except OSError as e:
                    self.say("  WARN couldn't put back game\\%s lpc\\%s: %s" % (cp, rel, e))
            man.pop(rel, None)
        if undo:
            self.say("  %d file(s) this train placed for another prefix: back to game\\LP2's" % len(undo))
        if getattr(self, "_steps_staged", None) != commit:
            self.checkout(commit)
            sdir = stp.stage_full(self.a.wt)
            self._steps_staged = commit
        else:
            sdir = stp.STAGE
        plan = stp.plan(members)
        self.say("  install steps of %s: %d (%s), from the clean checkout %s" % (
            commit[:7], len(plan), ", ".join("%s %s" % (s.kind, s.key) for s in plan)[:400], sdir))
        out = os.path.join(ml.GAME, prim, "nativePC", "lpc-train-data")
        fails = {}
        failed_br = set()
        for i, s in enumerate(plan):
            ml.check_stop("install step %d" % (i + 1))
            brs = [b for b in s.branches if b not in failed_br] or s.branches
            tag = "%s step %d/%d (%s)" % (s.kind, i + 1, len(plan), ", ".join(brs))
            if all(b in failed_br for b in s.branches):
                self.say("  %s: skipped (its member already failed a step)" % tag)
                continue
            lp = os.path.join(self.out, "step-%02d-%s.log" % (i + 1, os.path.splitext(os.path.basename(s.script))[0]))
            cmdtext = "python " + s.key
            if s.kind == "data":
                why = data_cmd_problem(cmdtext)
                if why:
                    for b in brs:
                        fails["data:" + b] = "--data \"%s\": %s" % (cmdtext, why)
                        failed_br.add(b)
                    continue
                if os.path.isdir(out):
                    shutil.rmtree(out)
                os.makedirs(out)
                line = data_cmdline(cmdtext, out)
                t = time.time()
                try:
                    r = subprocess.run(line, shell=True, cwd=sdir, capture_output=True, text=True, encoding="utf-8",
                                       errors="replace", timeout=1800, creationflags=0x08000000)  # CREATE_NO_WINDOW
                    rc, text = r.returncode, (r.stdout or "") + (r.stderr or "")
                    said = ([l for l in (r.stdout or "").splitlines() if l.strip()] or
                            [l for l in (r.stderr or "").splitlines() if l.strip() and "Warning" not in l])
                except subprocess.TimeoutExpired:
                    rc, text = -1, "timed out after 30 min"
                    said = [text]
                with open(lp, "w", encoding="utf-8") as f:
                    f.write(line + "\n\n" + text)
                self.stats["data_runs"] = self.stats.get("data_runs", 0) + 1
                self.say("  %s: %s -> exit %d in %.0f s (%s)" % (tag, line, rc, time.time() - t, lp))
                if rc != 0:
                    last = said[-3:]   # its own last words (stdout), not Python warnings
                    for b in brs:
                        fails["data:" + b] = "--data \"%s\" failed (exit %d): %s" % (cmdtext, rc, " | ".join(last)[:300])
                        failed_br.add(b)
                    continue
                placed = 0
                for dp, _, fs in os.walk(out):
                    for f in fs:
                        src = os.path.join(dp, f)
                        rel = os.path.relpath(src, out)
                        for cp in copies:
                            put_file(src, os.path.join(lpc_dir(cp), rel))
                        man[rel.replace("\\", "/")] = {"branch": brs[0], "sha": self._sha_of(brs[0]), "train": self.id,
                                                       "at": now(), "step": s.key}
                        placed += 1
                self.say("    %d file(s) put into %s" % (placed, ", ".join("game\\%s\\nativePC\\lpc" % cp for cp in copies)))
                continue
            # --manual / auto: in the sandbox, into the primary copy
            rep = os.path.join(self.out, "step-%02d.box.json" % (i + 1))
            res = stp.run_boxed(sdir, s.script, s.args, prim, lp, rep)
            self.stats["manual_runs"] = self.stats.get("manual_runs", 0) + 1
            why = stp.explain(res, sdir)
            if res["lp2_changed"]:
                raise Abort("game\\LP2's lpc changed while the sandboxed step '%s' ran (%s): stopped. Check game\\LP2 "
                            "(install.py running at the same time?)" % (s.key, ", ".join(res["lp2_changed"][:5])))
            if res["rc"] is None or (res["rc"] != 0 and stp.sandbox_limited(res)):
                msg = "%s %s: NOT tested by the train (%s); the lead's install runs it" % (
                    s.kind, s.key, "; ".join([res["text"].strip()[:200]] if res["rc"] is None else why)[:300])
                self.say("  %s: FLAG %s" % (tag, msg))
                self.warns.append("%s: %s" % (", ".join(brs), msg))
                continue
            self.say("  %s: python %s --out %s -> exit %d in %.0f s, %d output(s)%s (%s)" % (
                tag, s.key, prim if res["style"] == "copy" else "game\\%s\\nativePC\\lpc" % prim, res["rc"],
                res["seconds"], len(res["outputs"]), (", %d copy-on-write" % len(res["rep"].get("cow") or []))
                if res["rep"].get("cow") else "", lp))
            if res["rc"] != 0:
                last = [l for l in res["text"].splitlines() if l.strip()][-2:]
                for b in brs:
                    fails["data:" + b] = "--%s \"%s\" failed (exit %s) in the clean checkout: %s" % (
                        "manual" if s.kind == "manual" else "auto step", cmdtext, res["rc"],
                        " | ".join(why + last)[:500])
                    failed_br.add(b)
                for w in why:
                    self.say("    " + w)
                continue
            for w in why:
                if not w.startswith("missing input"):   # optional files a step looks for are normal
                    self.say("    NOTE " + w)
            for rel in res["outputs"]:
                src = os.path.join(lpc_dir(prim), rel)
                for cp in copies[1:]:
                    put_file(src, os.path.join(lpc_dir(cp), rel))
                man[rel.replace("\\", "/")] = {"branch": brs[0], "sha": self._sha_of(brs[0]), "train": self.id,
                                               "at": now(), "step": s.key, "manual": True}
            if res["outputs"] and len(copies) > 1:
                self.say("    %d output(s) also put into %s" % (len(res["outputs"]), ", ".join(
                    "game\\%s" % cp for cp in copies[1:])))
        _write_json(placed_path(prim), man)
        if os.path.isdir(out):
            shutil.rmtree(out)
        return fails

    def stops_for(self, commit):
        """Turbo2: --stops as given; --full-stops: all 5; else smoke.pick_stops on the TIP's diff against main (one
        stop set for the whole train, so the bisect's prefixes run the same stops and reuse their results)."""
        import smoke
        if self.a.stops:
            return self.a.stops
        if not getattr(self.a, "pick_stops", False):   # opt-in until benched (lead 2026-12-03)
            return smoke.DEFAULT_STOPS
        if not hasattr(self, "_stops"):
            act = self.active()
            tip = act[-1].merge if act and act[-1].merge else commit
            try:
                files = ml.git(ml.WORK, "diff", "--name-only", "--no-renames", self.main, tip).splitlines()
                self._stops, why = smoke.pick_stops(files)
            except Exception as e:  # noqa: BLE001
                self._stops, why = smoke.DEFAULT_STOPS, "couldn't read the diff (%s): all stops" % e
            self.say("  level stops: %s (%s)" % (self._stops, why))
        return self._stops

    def _sha_of(self, branch):
        m = next((x for x in self.members if x.branch == branch), None)
        return m.sha if m else None

    def scenario_list(self, tree, tags, stage, commit=None):
        """The scenario files of the staged tree's suite that the tags pick (run.py --list; a tree whose run.py has no
        --list yet is listed by this tool's own run.py). Tag `auto` (Turbo 2026-11-29): scenarios/depmap.py's pick
        for commit's diff against main, with the explicit tags: a narrow tag (<= AUTO_BROAD scenarios) runs in full,
        a broad one ('lp1', 's223', ...) only where the diff links its scenarios; the rest waits for the nightly run."""
        key = (tree, tags)
        if key in self.scen_lists:
            return self.scen_lists[key]
        if not tags:
            self.scen_lists[key] = []
            return []
        tl = [t for t in tags.split(",") if t]
        if "auto" in tl:
            explicit = [t for t in tl if t != "auto"]
            narrow, broad = [], []
            for t in explicit:
                fs = self._list_tags(tree, t, stage)
                (broad if len(fs) > AUTO_BROAD else narrow).extend(f for f in fs if f not in narrow and f not in broad)
            try:
                import depmap
                dm = depmap.DepMap(self.a.wt, os.path.join(stage, "scenarios", "suite"))
                files, hunks = depmap.changed_files(self.a.wt, self.main, commit or "HEAD")
                sel = dm.select(files, hunks, getattr(self.a, "auto_budget", AUTO_BUDGET), must=narrow, within=broad)
            except Exception as e:  # noqa: BLE001  never let the picker break a train: the tags as before
                self.say("  WARN scenarios auto failed (%s: %s): only the tags %s" % (type(e).__name__, e, explicit))
                lst = self.nightly_filter(narrow + [b for b in broad if b not in narrow], stage)
                self.scen_lists[key] = lst
                return lst
            lst = depmap.ordered(dm, sel)
            lst = self.nightly_filter(lst, stage)
            for f in self.nightly_filter(narrow, stage):   # an explicit tag's scenario the depmap doesn't know (OPT_IN etc.)
                if f not in lst:
                    lst.append(f)
            self.say("  scenarios auto for %s: %d changed file(s) -> %d scenario(s), ~%d s by past medians (core %s; "
                     "tags %s in full%s); %d linked but deferred to the nightly full run" % (
                         (commit or "HEAD")[:7], sel["changed"], len(lst), sel["estimate_s"], ", ".join(sel["core"]) or "-",
                         len(narrow), ", %d of %d broad-tag scenarios linked" % (
                             len([b for b in broad if b in sel["pick"]]), len(broad)) if broad else "",
                         len(sel["deferred"])))
            for b in lst[:40]:
                if b in sel["pick"]:
                    self.say("    %-40s %s" % (b, sel["pick"][b][0][:110]))
            self.auto_sel = {"commit": commit, "run": lst, "deferred": sel["deferred"], "unmapped": sel["unmapped"]}
            self.scen_lists[key] = lst
            return lst
        lst = self.nightly_filter(self._list_tags(tree, tags, stage), stage)
        self.scen_lists[key] = lst
        return lst

    def nightly_filter(self, lst, stage):
        """Turbo2 2026-12-03: scenarios with NIGHTLY_ONLY = True (lp1_look_match: 1,942 s) never run in a train smoke
        (tags or auto); the nightly full run still runs them."""
        out, skip = [], []
        for f in lst:
            try:
                with open(os.path.join(stage, "scenarios", "suite", f), encoding="utf-8", errors="replace") as fh:
                    txt = fh.read()
            except OSError:
                txt = ""
            (skip if re.search(r"^NIGHTLY_ONLY\s*=\s*True", txt, re.M) else out).append(f)
        if skip:
            self.say("  nightly only (NIGHTLY_ONLY = True), not in this smoke: %s" % ", ".join(skip))
        return out

    def _list_tags(self, tree, tags, stage):
        import subprocess
        suite = os.path.join(stage, "scenarios", "suite")
        mine = os.path.join(os.path.dirname(ml.HERE), "scenarios", "run.py")
        lst = None
        for run in (os.path.join(stage, "scenarios", "run.py"), mine):
            r = subprocess.run([sys.executable, run, suite, "--tags", tags, "--list"], capture_output=True, text=True,
                               encoding="utf-8", errors="replace", cwd=stage, creationflags=0x08000000)
            try:
                lst = json.loads((r.stdout or "").strip().splitlines()[-1])
                if isinstance(lst, list):
                    break
            except (ValueError, IndexError):
                lst = None
        if lst is None:
            raise Abort("couldn't list the scenarios of %s for tags %s" % (tree[:7], tags))
        return lst

    def smoke_fails(self, commit, kind="default", only=None):
        """({failure keys}, {key: detail}) of a smoke of commit. Keys: 'stop:<stop>', 'scen:<file>' (one per failed
        scenario of the tree under test: a scenario the tree doesn't have can't fail in it), 'stop:scenarios' (the
        runner failed without a per-scenario verdict), 'crash', 'data:<branch>', 'build'.
        only (the bisect): run just those stops / scenarios. Every stop / scenario result is memoised per
        (tree, data commands), so a prefix the bisect checked before isn't run again for the same stop / scenario
        even when the train's tag set changed after a drop (Pipeline 2026-11-29). A whole clean result is also
        cached for 3 h across runs."""
        import gate
        import smoke
        tree = tree_of(commit)
        tags = self.scenario_tags()
        data = "|".join(["%s:%s" % (m.branch, c) for m in self.members_in(commit) for c in m.data] +
                        ["%s:manual:%s" % (m.branch, c) for m in self.members_in(commit) for c in m.manual])
        stops_s = self.stops_for(commit)
        stops = [s.strip() for s in stops_s.split(",") if s.strip()]
        key = ("smoke-%s|%s|%s|%s|%s" % (kind, self.a.copy, stops_s, tags, data), tree)
        if only is None:
            if key in self.memo:
                return self.memo[key]
            c = self.cache.get(tree, {}).get(key[0])
            if c and c.get("ok") and time.time() - c.get("t", 0) < SMOKE_TTL:
                self.say("  smoke %s of %s: PASS (cached, %s)" % (kind, tree[:7], c.get("at")))
                self.memo[key] = (set(), {})
                return self.memo[key]
        ok, why = self.check_build(commit, (kind,))
        if not ok:
            return {"build"}, {"build": why}
        pids = gate.chris_playing()
        if pids:
            raise Abort("smoke not run (game\\LP2 running, pid %s): run the train again when it's closed, or "
                        "--no-smoke for a build-only train" % pids)
        stage = None

        def staged():   # the scenario suite (and the --data converters) of this tree, staged once per call
            self.checkout(commit)
            return smoke.stage_scenarios(self.a.wt)
        if (tree, tags) not in self.scen_lists and tags:
            stage = staged()
        scens = self.scenario_list(tree, tags, stage, commit)
        if only is not None:
            # Turbo2 2026-12-03: the failing scenarios run on main / a prefix whenever that tree HAS them, even when
            # `auto` on its own (smaller) diff wouldn't pick them: main's empty diff picked nothing, so the pre-check
            # (and a bisect prefix) would have "passed" a scenario it never ran
            stage = stage or staged()
            extra = [k[5:] for k in sorted(only) if k.startswith("scen:") and k[5:] not in scens and
                     os.path.exists(os.path.join(stage, "scenarios", "suite", k[5:]))]
            scens = list(scens) + extra
            force_all = "crash" in only
            if not force_all:
                if "stop:scenarios" not in only:
                    scens = [f for f in scens if "scen:" + f in only]
                stops = [s for s in stops if "stop:" + s in only]
        else:
            force_all = False
        ukey = lambda u: (kind, tree, data, u)  # noqa: E731
        if not force_all and getattr(self.a, "unit_cache", False):   # Turbo2: passes that outlive a train (opt-in)
            uc = unit_cache_get()
            reused = []
            for u in ["stop:" + s for s in stops] + ["scen:" + f for f in scens]:
                k = ukey(u)
                if k not in self.unit and unit_key(k) in uc:
                    self.unit[k] = (True, "")
                    reused.append("%s (%s)" % (u, uc[unit_key(k)].get("by")))
            if reused:
                self.stats["units_reused"] = self.stats.get("units_reused", 0) + len(reused)
                self.say("  smoke %s of %s: %d pass(es) reused from unit-cache.json (same tree + data): %s" % (
                    kind, tree[:7], len(reused), ", ".join(reused)[:400]))
        todo_stops = [s for s in stops if force_all or ukey("stop:" + s) not in self.unit]
        todo_scens = [f for f in scens if force_all or ukey("scen:" + f) not in self.unit]
        cached = len(stops) + len(scens) - len(todo_stops) - len(todo_scens)
        if cached:
            self.stats["units_cached"] += cached
            self.say("  smoke %s of %s: %d stop(s) / scenario(s) already known for this tree, not run again" % (
                kind, tree[:7], cached))
        if todo_stops or todo_scens:
            stage = stage or staged()
            dfails = self.run_data(commit, stage)
            if dfails:
                return set(dfails), dfails
            self.run_sharded(commit, kind, tree, data, stage, todo_stops, todo_scens, tags)
        fails = {}
        for u in ["stop:" + s for s in stops] + ["scen:" + f for f in scens] + ["stop:scenarios", "crash"]:
            r = self.unit.get(ukey(u))
            if r and not r[0]:
                fails[u] = r[1]
        try:   # Turbo2: this tree's passes for a later run (the next train after a speculation, a re-run)
            unit_cache_put({unit_key(ukey(u)): (True, ("spec " if isinstance(self, SpecTrain) else "train ") + self.id)
                            for u in ["stop:" + s for s in stops] + ["scen:" + f for f in scens]
                            if self.unit.get(ukey(u)) and self.unit[ukey(u)][0] and u not in
                            ["scen:" + q for q in self.quarantine_hits]})
        except Exception as e:  # noqa: BLE001
            self.say("  WARN unit-cache.json: %s" % e)
        res = (set(fails), fails)
        if only is None:
            self.memo[key] = res
            self.cache.setdefault(tree, {})[key[0]] = {"ok": not fails, "at": now(), "t": time.time()}
            self.save_cache()
        return res

    def _shard_smoke(self, copy, build, stops, files, stage, label, commit=None, data=None, fresh=False):
        import smoke
        sm = smoke.Smoke(copy, build, True, ",".join(stops))
        if commit and self.warm_on():   # Turbo 2026-11-29: reuse the copy if it already runs this build (warm.py)
            import warm
            pids = warm.copy_pids(copy)
            if fresh:   # retries run on a freshly started copy on purpose (flake check): close a warm one first
                if pids and self.warm_running(copy, pids):
                    self.say("  game\\%s: fresh start for the retry: %s" % (copy, warm.stop(copy, pid=pids[0])))
            else:
                sm.warm = True
                sm.warm_fp = self.warm_fp(commit)
                sm.data_changed = bool(data) and warm.read_state(copy).get("data") != repr(data)
        sm.scenarios = label if files else None
        sm.scenario_files = list(files) or None
        sm.scenario_stage = stage
        sm.scenario_tree = self.a.wt
        sm.claimant = CLAIMANT
        sm.tag = "[%s] " % copy
        sm.run_args = list(getattr(self, "run_args", []))   # Turbo2 (trainbench)
        return sm

    def _run_smokes(self, jobs):
        """jobs: [Smoke]; runs them at once (one thread each). Returns [(sm, rc)]."""
        import threading
        out = [None] * len(jobs)

        def go(i, sm):
            try:
                rc = sm.run()
            except SystemExit as e:      # check_stop inside a stop: the STOP file
                rc = 3 if e.code == 3 else 2
                sm.res["reason"] = "stopped (%s)" % e
            except Exception as e:  # noqa: BLE001
                rc = 2
                sm.res["reason"] = "smoke died: %s: %s" % (type(e).__name__, e)
                try:
                    sm.quit()
                except Exception:  # noqa: BLE001
                    pass
            sm.res["events"] = sm.events
            out[i] = (sm, rc)
        th = [threading.Thread(target=go, args=(i, sm), daemon=True) for i, sm in enumerate(jobs)]
        for t in th:
            t.start()
            time.sleep(2.0)   # start_copy calls a few seconds apart (each watches the foreground at its start)
        for t in th:
            t.join()
        self.stats["shard_runs"] += len(jobs)
        if any(rc == 3 for _, rc in out):
            ml.check_stop("smoke")
        return out

    def run_sharded(self, commit, kind, tree, data, stage, stops, scens, tags):
        """Turbo2: the shared-queue round (run_pulled), the default since the bench of 2026-12-03 (30 scenarios, 2
        copies, a hung copy: 1,812 s vs the fixed shards' 3,594 s round alone); --static-shards = Pipeline's fixed
        shards."""
        if getattr(self.a, "static_shards", False) and not getattr(self.a, "pull_queue", False):
            return self.run_sharded_static(commit, kind, tree, data, stage, stops, scens, tags)
        return self.run_pulled(commit, kind, tree, data, stage, stops, scens, tags)

    def classify(self, stage, files):
        """{file: visual?} of the staged suite (run.py --list --classify); everything visual when unknown"""
        import subprocess
        key = ("cls", stage)
        if key not in self.scen_lists:
            out = {}
            try:
                r = subprocess.run([sys.executable, os.path.join(stage, "scenarios", "run.py"),
                                    os.path.join(stage, "scenarios", "suite"), "--list", "--classify"],
                                   capture_output=True, text=True, encoding="utf-8", errors="replace", cwd=stage,
                                   creationflags=0x08000000)
                for x in json.loads((r.stdout or "").strip().splitlines()[-1]):
                    # Turbo2: a light copy (LightFps 60) takes only scenarios their owners tagged `novisual`; the
                    # source-text guess (`--light-guess`) put s223_ge_moves on one, and its 15 cm joint check
                    # failed at 60 fps (15.6 cm; lightcheck 2026-12-02)
                    guess = getattr(self.a, "light_guess", False)
                    out[x["file"]] = bool(x["visual"]) if guess else not x.get("tagged", False)
            except Exception:  # noqa: BLE001  (an older run.py: no --classify)
                pass
            self.scen_lists[key] = out
        cl = self.scen_lists[key]
        return {f: cl.get(f, True) for f in files}

    def run_pulled(self, commit, kind, tree, data, stage, stops, scens, tags):
        """Turbo2 2026-12-02: one round = one shared queue folder (scenarios\\run.py --pull). Every copy of the train
        starts once and pulls the next scenario when it is free, longest first (by past medians): no copy waits for a
        slow shard any more (train 20261202-154834: 6,500 s of idle tails in its first round). Copy 0 does the level
        stops first. A copy that wedges (run.py exit 4: a warp / settle timeout with no game updates) gives its
        current scenario's result and is restarted fresh while the queue still has work; one that can't start is left
        out and the others carry on. Light copies (--light-shards) start in light mode and take only novisual items.
        Every failed scenario is then retried once on a freshly started copy (retry_pulled: no batches), except
        quarantined ones (merge\\flaketrack.py): their failure is a WARN."""
        import threading
        build = self.build_dirs(tree)[kind]
        if self.durations is None:
            self.durations = scenario_durations()
        t0 = time.time()
        ukey = lambda u: (kind, tree, data, u)  # noqa: E731
        first = {}
        copies = self.acquire_copies()
        if not copies:
            raise Abort("no smoke copy could start (left out: %s)" % ", ".join(self.bad_copies))
        self._rounds = getattr(self, "_rounds", 0) + 1
        qdir = os.path.join(self.out, "q%02d-%s-%s" % (self._rounds, kind, tree[:7]))
        import shutil
        if os.path.isdir(qdir):
            shutil.rmtree(qdir, ignore_errors=True)
        os.makedirs(qdir)
        vis = self.classify(stage, scens) if self.light_copies() else {f: True for f in scens}
        order = sorted(scens, key=lambda f: -self.durations.get(f, 60.0))
        for i, f in enumerate(order):
            with open(os.path.join(qdir, "%04d_%s_%s.todo" % (i, "v" if vis.get(f, True) else "n", f)), "w") as fh:
                fh.write(f)
        lock = threading.Lock()
        pend_stops = list(stops)
        light = set(self.light_copies())
        self.say("  smoke %s of %s: %d stop(s) + %d scenario(s) in one queue (%s; ~%d s by past medians) pulled by %d "
                 "copies (%s)" % (kind, commit[:7], len(stops), len(scens), os.path.basename(qdir),
                                  sum(self.durations.get(f, 60.0) for f in scens), len(copies), ", ".join(
                                      c + (" light" if c in light else "") for c in copies)))
        self.phase_mark("round %s %s: %d scenarios on %d copies" % (kind, tree[:7], len(scens), len(copies)))

        def left():
            try:
                return [f for f in os.listdir(qdir) if f.endswith(".todo")]
            except OSError:
                return []

        def worker(copy):
            nonlocal pend_stops
            starts = 0
            while True:
                with lock:
                    st = pend_stops if copy not in light else []
                    if st:
                        pend_stops = []
                todo = [f for f in left() if copy not in light or f.split("_", 2)[1] == "n"]
                if not st and not todo:
                    return
                if starts >= 3:
                    self.say("  game\\%s: started 3 times this round: leaving the rest to the other copies" % copy)
                    with lock:
                        pend_stops = pend_stops + st
                    return
                starts += 1
                sm = self._shard_smoke(copy, build, st, [], stage, "%s pull %s" % (tags or "stops", os.path.basename(
                    qdir)), commit, data, fresh=copy in light)
                sm.pull = qdir
                sm.light = copy in light
                sm.scenarios = (tags or "queue") if (todo or not st) else None
                sm.run_context = "%s %s %s first" % (getattr(self, "ctx_kind", "train"), self.id, tree[:12])
                try:
                    rc = sm.run()
                except Exception as e:  # noqa: BLE001
                    rc = 2
                    sm.res["reason"] = "smoke died: %s: %s" % (type(e).__name__, e)
                    try:
                        sm.quit()
                    except Exception:  # noqa: BLE001
                        pass
                sm.res["events"] = sm.events
                with lock:
                    self.stats["shard_runs"] += 1
                    _write_json(os.path.join(self.out, "smoke-%s-%s-%s%s.json" % (
                        kind, tree[:7], copy, "" if starts == 1 else "-%d" % starts)), sm.res)
                    self.say(sm.summary())
                    if sm.warm and rc != 2:
                        try:
                            import warm
                            warm.touch(sm.copy, data=repr(data))
                        except Exception:  # noqa: BLE001
                            pass
                    if rc == 2:
                        self.bad_copies.append(copy)
                        self.warns.append("game\\%s couldn't run a smoke (%s): left out of this train" % (
                            copy, sm.res.get("reason") or sm.res.get("verdict")))
                        self.say("  game\\%s couldn't run (%s): left out; the queue goes on with the others" % (
                            copy, sm.res.get("reason") or sm.res.get("verdict")))
                        pend_stops = pend_stops + list(sm.stops)
                        return
                    wedged = [s_.get("wedged") for s_ in sm.res.get("stops", []) if s_.get("wedged")]
                    if wedged and sm.res.get("exit_crash") and all(
                            "hang" in f for f in sm.res.get("crash_files_at_end") or []):
                        # the hang report of the wedge itself: judged through the scenario that hung (it is retried
                        # on a fresh copy; a second hang there counts), not as a crash of the whole tree
                        sm.res["exit_crash"] = False
                        self.warns.append("game\\%s hung after %s (%s): its hang report is judged through that "
                                          "scenario's retry" % (copy, wedged[0].get("after"), ", ".join(
                                              sm.res.get("crash_files_at_end") or [])))
                    self._take_results(sm, ukey, first)
                if wedged:
                    self.stats["wedged"] = self.stats.get("wedged", 0) + 1
                    self.say("  game\\%s WEDGED (%s): restarting it fresh for the rest of the queue" % (
                        copy, wedged[0].get("why")))
                    continue
                if not left():
                    return
                # the copy ended its run.py with items left (STOP, or it died): one more start if items remain

        for rnd in range(3):
            copies = self.acquire_copies()
            if not copies:
                raise Abort("smoke couldn't run on any copy (%s): not a branch's fault, nothing dropped" % (
                    ", ".join(self.bad_copies)))
            if not [c for c in copies if c not in light]:   # only light copies left: they take every item now
                light.clear()
                for f in left():
                    if f.split("_", 2)[1] == "v":
                        os.rename(os.path.join(qdir, f), os.path.join(qdir, f.replace("_v_", "_n_", 1)))
            th = []
            for c in copies:
                t = threading.Thread(target=worker, args=(c,), daemon=True)
                t.start()
                th.append(t)
                time.sleep(2.0)   # start_copy calls a few seconds apart
            for t in th:
                t.join()
            ml.check_stop("smoke")
            # items a copy took and never finished (run.py itself died mid-scenario): back into the queue
            stuck = [f for f in os.listdir(qdir) if f.endswith(".run")]
            for f in stuck:
                os.rename(os.path.join(qdir, f), os.path.join(qdir, f.split(".")[0] + ".todo"))
            if stuck:
                self.say("  %d scenario(s) were taken by a copy that died: back into the queue" % len(stuck))
            if not left() and not pend_stops:
                break
            self.say("  queue not empty after pass %d (%d item(s), %d stop(s)): once more" % (
                rnd + 1, len(left()), len(pend_stops)))
        if left() or pend_stops:
            raise Abort("smoke round couldn't finish (%d scenario(s) / %d stop(s) left; copies left out: %s): not a "
                        "branch's fault, nothing dropped" % (len(left()), len(pend_stops), ", ".join(self.bad_copies)))
        self.phase_mark(None)
        failed = [f for f in scens if ukey("scen:" + f) in self.unit and not self.unit[ukey("scen:" + f)][0]]
        failed = self.known_main_filter(failed, ukey)
        failed = self.quarantine_filter(failed, ukey)
        if failed and not getattr(self.a, "no_retry", False) and not getattr(self, "_main_check", False):
            self.retry_pulled(commit, kind, tree, data, stage, build, failed, first, ukey)
        self.stats["smokes"] += 1
        self.stats["smoke_s"] += time.time() - t0

    def light_copies(self):
        return list(getattr(self, "_light", []) or [])

    def known_main_filter(self, failed, ukey):
        """Turbo2 2026-12-03: a failed scenario that fails ON MAIN now (flaketrack: its latest result on a main tree
        failed, or `flaketrack.py mainfail`) is main's failure, not the members': left out of the verdict (main_fails,
        a WARN), no retry, no bisect. It blocks again once a run on main passes."""
        if getattr(self, "_main_check", False):
            return failed
        keep = []
        for f in failed:
            info = (getattr(self, "known_main", {}) or {}).get(f)
            if info:
                self.main_fails.add("scen:" + f)
                self.warns.append("%s fails on main too (since %s, %s): left out of this train's verdict (no retry, "
                                  "no bisect; flaketrack.py report)" % (f, info.get("since"), info.get("ctx", "")[:80]))
                self.say("  KNOWN FAILING ON MAIN %s: non-blocking (no retry, no bisect)" % f)
            else:
                keep.append(f)
        return keep

    def main_precheck(self, kind, keys):
        """Turbo2 2026-12-03: before any bisect, the tip's failed scenarios run ONCE on main, in parallel on the train's
        copies (main's build and main's data: the members' placed files go back first; no retry). Those that fail on
        main too are main's (main_fails, WARN; flaketrack records them as failing on main). Returns the keys left."""
        scen = frozenset(k for k in keys if k.startswith("scen:") and k not in self.main_checked)
        if not scen:
            return keys
        self.main_checked |= scen
        self.step("main pre-check: %d failed scenario(s) once on main %s before any bisect" % (len(scen), self.main[:7]))
        self._main_check = True
        try:
            mk, _ = self.smoke_fails(self.main, kind, only=scen)
        finally:
            self._main_check = False
        on_main = {k for k in mk if k in scen}
        if on_main:
            self.main_fails |= on_main
            self.warns.append("main %s itself fails %s (pre-check): left out of this train's verdict" % (
                self.main[:7], ", ".join(sorted(x[5:] for x in on_main))))
            self.say("  main itself fails %s: non-blocking; %d failure(s) left for the bisect" % (
                ", ".join(sorted(x[5:] for x in on_main)), len(set(keys) - on_main)))
        else:
            self.say("  all %d pass on main: the members' doing; bisecting" % len(scen))
        return set(keys) - on_main

    def quarantine_filter(self, failed, ukey):
        """Turbo2: failed scenarios that merge\\flaketrack.py has quarantined don't block: ok with a WARN, no retry."""
        q = getattr(self, "quarantine", set())
        keep = []
        for f in failed:
            if f in q:
                det = self.unit[ukey("scen:" + f)][1]
                self.unit[ukey("scen:" + f)] = (True, "")
                self.quarantine_hits.append(f)
                self.warns.append("quarantined %s failed (non-blocking; flaketrack.py report): %s" % (f, det[:200]))
                self.say("  QUARANTINED %s failed: non-blocking (no retry; merge\\flaketrack.py report)" % f)
            else:
                keep.append(f)
        return keep

    def retry_pulled(self, commit, kind, tree, data, stage, build, failed, first, ukey):
        """Turbo2: the failed scenarios once more, each on a freshly started copy, pulled by every copy of the train
        (no batches: a copy that is done takes the next one at once; another copy than the one it failed on when
        there is one). A pass then = a flake (flakes.json + flaketrack); a second failure counts."""
        import threading
        copies = self.acquire_copies()
        light = set(self.light_copies())
        vis = self.classify(stage, failed) if light else {f: True for f in failed}
        queue = sorted(failed, key=lambda f: -self.durations.get(f, 60.0))
        lock = threading.Lock()
        self.say("  retry: %d failed scenario(s) once more, each on a fresh start, pulled by %d copies: %s" % (
            len(failed), len(copies), ", ".join(failed)))
        self.phase_mark("retries %s: %d" % (tree[:7], len(failed)))

        def take(copy):
            with lock:
                ok = [f for f in queue if (copy not in light or not vis.get(f, True))]
                pick = [f for f in ok if first.get(f, {}).get("copy") != copy] or (ok if len(copies) == 1 else [])
                if not pick and ok and all(first.get(f, {}).get("copy") == copy for f in ok):
                    # only this copy's own failures are left: take one if no other copy can (all busy is fine)
                    others = [c for c in copies if c != copy and c not in self.bad_copies]
                    pick = ok if not others else []
                if not pick:
                    return None
                queue.remove(pick[0])
                return pick[0]

        def worker(copy):
            idle = 0
            while True:
                f = take(copy)
                if f is None:
                    with lock:
                        if not queue:
                            return
                    idle += 1
                    if idle > 600:   # only items for another copy left for 10 min: take them anyway
                        with lock:
                            if queue:
                                f = queue.pop(0)
                    if f is None:
                        time.sleep(1.0)
                        continue
                sm = self._shard_smoke(copy, build, [], [f], stage, "retry %s" % f, commit, data, fresh=True)
                sm.light = copy in light
                sm.run_context = "%s %s %s retry" % (getattr(self, "ctx_kind", "train"), self.id, tree[:12])
                try:
                    rc = sm.run()
                except Exception as e:  # noqa: BLE001
                    rc = 2
                    sm.res["reason"] = "smoke died: %s" % e
                sm.res["events"] = sm.events
                v = None
                for st in sm.res.get("stops", []):
                    for r in st.get("results") or []:
                        if r.get("scenario") == f:
                            v = r.get("verdict")
                with lock:
                    self.stats["retries"] += 1
                    _write_json(os.path.join(self.out, "retry-%s-%s-%s.json" % (kind, tree[:7], os.path.splitext(f)[0])),
                                sm.res)
                    if rc == 2 or v is None:
                        self.say("  retry %s on game\\%s: couldn't run (%s): the first result counts" % (
                            f, copy, sm.res.get("reason") or sm.res.get("verdict")))
                        if rc == 2:
                            self.bad_copies.append(copy)
                            return
                        continue
                    retry = {"verdict": v, "copy": copy}
                    record_flake(self.id, tree, f, first.get(f, {}), retry)
                    if v in ("PASS", "XPASS", "XFAIL"):
                        self.unit[ukey("scen:" + f)] = (True, "")
                        self.stats["flakes"] += 1
                        self.flaky.append((f, first.get(f, {}).get("copy"), copy))
                        self.say("  FLAKY %s: %s on game\\%s, %s on a fresh game\\%s -> counts as passed" % (
                            f, first.get(f, {}).get("verdict"), first.get(f, {}).get("copy"), v, copy))
                    else:
                        old = self.unit[ukey("scen:" + f)][1]
                        self.unit[ukey("scen:" + f)] = (False, old + "; again %s on a fresh game\\%s" % (v, copy))
                        self.say("  retry %s: %s again on a fresh game\\%s -> counts" % (f, v, copy))

        th = [threading.Thread(target=worker, args=(c,), daemon=True) for c in copies]
        for t in th:
            t.start()
            time.sleep(2.0)
        for t in th:
            t.join()
        self.phase_mark(None)

    def phase_mark(self, name):
        """Turbo2: exact phase times into train.json 'phases' (trainstats.py reads them): name = a new phase starts
        (the open one ends), None = the open one ends."""
        ph = self.__dict__.setdefault("phases", [])
        now_t = time.time()
        if ph and ph[-1].get("end") is None:
            ph[-1]["end"] = round(now_t - self.t0, 1)
            ph[-1]["s"] = round(ph[-1]["end"] - ph[-1]["start"], 1)
        if name:
            ph.append({"name": name, "start": round(now_t - self.t0, 1), "end": None})
        if type(self) is Train and name and name.startswith("retries") and getattr(self.a, "speculate_next", False):
            self.spawn_speculation()

    def spawn_speculation(self):
        """Turbo2: --speculate-next: when this train reaches its retries, start `gate.py --speculate` (detached, no
        window) for the next train on spare copies. Once per train."""
        if getattr(self, "_spec_spawned", False):
            return
        self._spec_spawned = True
        import subprocess
        try:
            log = open(os.path.join(self.out, "speculate.log"), "w", encoding="utf-8")
            subprocess.Popen([sys.executable, os.path.join(ml.HERE, "gate.py"), "--speculate"] +
                             (["--queue-only"] if getattr(self.a, "queue_only", False) else []),
                             stdout=log, stderr=subprocess.STDOUT, cwd=ml.WORK, creationflags=0x08000000)
            self.say("  speculation for the next train started (speculate.log)")
        except Exception as e:  # noqa: BLE001
            self.say("  WARN speculation not started: %s" % e)

    def run_sharded_static(self, commit, kind, tree, data, stage, stops, scens, tags):
        """Runs these level stops + scenarios of commit over the train's copies at once (shard 0 does the stops),
        retries every failed scenario once on a freshly started copy, records the results per stop / scenario in
        self.unit. A copy that can't start is left out and its share is run again on the others; when none can
        start: Abort (environment, not a branch's fault)."""
        build = self.build_dirs(tree)[kind]
        if self.durations is None:
            self.durations = scenario_durations()
        t0 = time.time()
        ukey = lambda u: (kind, tree, data, u)  # noqa: E731
        pend_stops, pend_scens = list(stops), list(scens)
        first = {}      # scenario -> {"verdict", "copy", "json"} of its first run
        while pend_stops or pend_scens:
            copies = self.acquire_copies()
            if not copies:
                raise Abort("no smoke copy could start (left out: %s)" % ", ".join(self.bad_copies))
            n = max(1, min(len(copies), len(pend_scens) + (1 if pend_stops else 0)))
            split = balance(pend_scens, n, self.durations, STOP_SECONDS * len(pend_stops))
            jobs = []
            for i in range(n):
                st = pend_stops if i == 0 else []
                if not st and not split[i]:
                    continue
                jobs.append(self._shard_smoke(copies[i], build, st, split[i], stage,
                                              "%s shard %d/%d" % (tags or "stops", i + 1, n), commit, data))
            self.say("  smoke %s of %s on %d copy(ies) at once: %s" % (kind, commit[:7], len(jobs), "; ".join(
                "%s: %d stop(s) + %d scenario(s)" % (sm.copy, len(sm.stops), len(sm.scenario_files or []))
                for sm in jobs)))
            results = self._run_smokes(jobs)
            pend_stops, pend_scens = [], []
            for sm, rc in results:
                if sm.warm and rc != 2:   # Turbo: the data set this warm copy now has (a change restarts it next time)
                    try:
                        import warm
                        warm.touch(sm.copy, data=repr(data))
                    except Exception:  # noqa: BLE001
                        pass
                jp = os.path.join(self.out, "smoke-%s-%s-%s.json" % (kind, tree[:7], sm.copy))
                _write_json(jp, sm.res)
                self.say(sm.summary())
                if rc == 2:
                    self.bad_copies.append(sm.copy)
                    self.warns.append("game\\%s couldn't run a smoke (%s): left out of this train" % (
                        sm.copy, sm.res.get("reason") or sm.res.get("verdict")))
                    self.say("  game\\%s couldn't run its share (%s): left out; its share goes to the other copies" % (
                        sm.copy, sm.res.get("reason") or sm.res.get("verdict")))
                    pend_stops += list(sm.stops)
                    pend_scens += list(sm.scenario_files or [])
                    continue
                self._take_results(sm, ukey, first)
            if not self.acquire_copies() and (pend_stops or pend_scens):
                raise Abort("smoke couldn't run on any copy (%s): not a branch's fault, nothing dropped" % (
                    ", ".join(self.bad_copies)))
        # retries: every failed scenario once more, each on a freshly started copy (another copy when there is one)
        failed = [f for f in scens if ukey("scen:" + f) in self.unit and not self.unit[ukey("scen:" + f)][0]]
        failed = self.known_main_filter(failed, ukey)    # Turbo2 2026-12-03: main's failures: no retry
        failed = self.quarantine_filter(failed, ukey)    # (empty unless --quarantine)
        if failed and not getattr(self.a, "no_retry", False) and not getattr(self, "_main_check", False):
            self.retry(commit, kind, tree, data, stage, build, failed, first, ukey)
        self.stats["smokes"] += 1
        self.stats["smoke_s"] += time.time() - t0

    def _take_results(self, sm, ukey, first):
        for st in sm.res.get("stops", []):
            if st["stop"] == "scenarios":
                for r in st.get("results") or []:
                    f = r.get("scenario")
                    ok = r.get("verdict") in ("PASS", "XPASS", "XFAIL")
                    self.unit[ukey("scen:" + f)] = (ok, "" if ok else "scenario %s %s (%s, game\\%s)" % (
                        f, r.get("verdict"), (r.get("name") or "")[:80], sm.copy))
                    first.setdefault(f, {"verdict": r.get("verdict"), "copy": sm.copy, "json": st.get("json")})
                    if isinstance(r.get("seconds"), (int, float)):
                        self.durations[f] = r["seconds"]
                if st["verdict"] != "PASS" and not st.get("results") and not st.get("no_scenarios"):
                    self.unit[ukey("stop:scenarios")] = (False, "scenarios on game\\%s: %s" % (
                        sm.copy, "; ".join(st.get("reasons") or [])[:300]))
                elif st.get("no_scenarios"):
                    self.say("  (no scenario of this tree has the tags %s)" % sm.scenarios)
                continue
            ok = st["verdict"] == "PASS"
            self.unit[ukey("stop:" + st["stop"])] = (ok, "" if ok else "%s: %s" % (st["stop"], "; ".join(st["reasons"])))
        if sm.res.get("exit_crash"):
            self.unit[ukey("crash")] = (False, "crash file at exit on game\\%s: %s" % (
                sm.copy, ", ".join(sm.res.get("crash_files_at_end") or [])))

    def retry(self, commit, kind, tree, data, stage, build, failed, first, ukey):
        """Each failed scenario once more on a freshly started copy (Pipeline 2026-11-29: a scenario that passes
        then is a flake: it doesn't count, it goes into flakes.json; one that fails again counts)."""
        copies = self.acquire_copies()
        self.say("  retry: %d failed scenario(s) once more, each on a fresh start: %s" % (len(failed), ", ".join(failed)))
        queue = list(failed)
        while queue:
            jobs = []
            used = set()
            for f in list(queue):
                if len(jobs) >= len(copies):
                    break
                # prefer a copy other than the one it failed on
                pick = [c for c in copies if c not in used and c != first.get(f, {}).get("copy")] or \
                       [c for c in copies if c not in used]
                if not pick:
                    break
                used.add(pick[0])
                jobs.append(self._shard_smoke(pick[0], build, [], [f], stage, "retry %s" % f, commit, data, fresh=True))
                queue.remove(f)
            if not jobs:
                break
            for sm, rc in self._run_smokes(jobs):
                f = sm.scenario_files[0]
                self.stats["retries"] += 1
                _write_json(os.path.join(self.out, "retry-%s-%s-%s.json" % (kind, tree[:7], os.path.splitext(f)[0])),
                            sm.res)
                v = None
                for st in sm.res.get("stops", []):
                    for r in st.get("results") or []:
                        if r.get("scenario") == f:
                            v = r.get("verdict")
                if rc == 2 or v is None:
                    self.say("  retry %s on game\\%s: couldn't run (%s): the first result counts" % (
                        f, sm.copy, sm.res.get("reason") or sm.res.get("verdict")))
                    continue
                retry = {"verdict": v, "copy": sm.copy}
                record_flake(self.id, tree, f, first.get(f, {}), retry)
                if v in ("PASS", "XPASS", "XFAIL"):
                    self.unit[ukey("scen:" + f)] = (True, "")
                    self.stats["flakes"] += 1
                    self.flaky.append((f, first.get(f, {}).get("copy"), sm.copy))
                    self.say("  FLAKY %s: %s on game\\%s, %s on a fresh game\\%s -> counts as passed (flakes.json)" % (
                        f, first.get(f, {}).get("verdict"), first.get(f, {}).get("copy"), v, sm.copy))
                else:
                    old = self.unit[ukey("scen:" + f)][1]
                    self.unit[ukey("scen:" + f)] = (False, old + "; again %s on a fresh game\\%s" % (v, sm.copy))
                    self.say("  retry %s: %s again on a fresh game\\%s -> counts" % (f, v, sm.copy))

    def check_smoke(self, commit, kind="default", only=None):
        """(ok, detail). only: judge just these failure keys (the bisect: the tip's failures; main's own scenario
        failures left out); only those stops / scenarios are run."""
        keys, det = self.smoke_fails(commit, kind, only=only)
        keys = keys - self.main_fails
        if only is not None:
            keys = keys & only
        return not keys, "smoke %s FAIL (%s)" % (kind, "; ".join(det[k] for k in sorted(keys))[:600]) if keys else ""

    def check_hud(self, commit):
        import smoke
        tree = tree_of(commit)
        key = ("hud|%s" % self.a.copy, tree)
        if key in self.memo:
            return self.memo[key]
        ok, why = self.check_build(commit, ("default",))
        if not ok:
            return False, why
        sm = smoke.Smoke(self.a.copy, self.build_dirs(tree)["default"], True)
        rc = sm.hud_run(smoke.HUD_RES)
        self.stats["smokes"] += 1
        self.say(sm.hud_summary())
        if rc == 2:
            raise Abort("HUD check couldn't run on %s" % self.a.copy)
        res = (rc == 0, "" if rc == 0 else "HUD check %s" % sm.res["verdict"])
        self.memo[key] = res
        return res

    def save_cache(self):
        # keep only the newest builds (by folder time) and the cache rows of trees still recent
        try:
            dirs = sorted((os.path.join(BUILDS, d) for d in os.listdir(BUILDS)), key=os.path.getmtime, reverse=True)
        except OSError:
            dirs = []
        import shutil
        for d in dirs[KEEP_BUILDS:]:
            shutil.rmtree(d, ignore_errors=True)
        keep = {os.path.basename(d) for d in dirs[:KEEP_BUILDS]}
        disk = _read_json(CACHE, {}) or {}   # Turbo2: another process (a speculation) may have added trees
        for t, v in disk.items():
            if t not in self.cache:
                self.cache[t] = v
            else:
                for k2, v2 in v.items():
                    self.cache[t].setdefault(k2, v2)
        self.cache = {t: v for t, v in self.cache.items() if t[:12] in keep or t in self.cache_recent()}
        _write_json(CACHE, self.cache)

    def cache_recent(self):
        return {tree_of(m.merge) for m in self.active() if m.merge}

    # -- bisect
    def prefix(self, k):
        return self.chain_base(k)       # k = 0: main, k = i: main + the first i active members

    def bisect(self, name, check):
        """The chain's tip fails check. Returns the 1-based index of the first active member whose prefix fails,
        and that prefix's detail, or (None, detail) when main itself fails."""
        n = len(self.active())
        lo, hi = 0, n
        bad_detail = check(self.prefix(n))[1]
        while hi - lo > 1:
            mid = (lo + hi) // 2
            self.stats["bisect_steps"] += 1
            ml.check_stop("bisect")
            self.say("  bisect %s: main + %d of %d member(s) (up to %s)" % (name, mid, n, self.active()[mid - 1].branch))
            ok, det = check(self.prefix(mid))
            self.say("    -> %s" % ("ok" if ok else "FAILS: " + det[:200]))
            if ok:
                lo = mid
            else:
                hi, bad_detail = mid, det
        if hi == 1:
            self.stats["bisect_steps"] += 1
            self.say("  bisect %s: main alone" % name)
            ok, det = check(self.main)
            if not ok:
                return None, det
        return hi, bad_detail

    def run_checks(self):
        """One round over the current chain. Returns True when everything passed, False after a drop (run again)."""
        a = self.a
        self.stats["rounds"] += 1
        tip = self.active()[-1].merge
        checks = [("hooks", lambda c: self.check_hooks(c))]
        checks.append(("build", None))
        if not a.no_smoke:
            for kind in (["default", "split"] if a.smoke_split else ["default"]):
                checks.append(("smoke " + kind, (lambda k: lambda c: self.check_smoke(c, k))(kind)))
            if a.hud:
                checks.append(("hud", lambda c: self.check_hud(c)))
        for name, fn in checks:
            self.step("%s of the train tip %s (main %s + %d member(s))" % (name, tip[:7], self.main[:7],
                                                                           len(self.active())))
            if name == "hooks":
                ok, det = self.check_hooks(tip, report=True)
            elif name == "build":
                ok, det = self.check_build(tip)
                if not ok:
                    failing = tuple(k for k in ("default", "split") if not self.memo[("build-" + k, tree_of(tip))][0])
                    fn = lambda c, f=failing: self.check_build(c, f)  # noqa: E731
                    name = "build " + "+".join(failing)
            elif name.startswith("smoke"):
                kind = name.split()[1]
                keys, dets = self.smoke_fails(tip, kind)
                keys = keys - self.main_fails
                data = sorted(k for k in keys if k.startswith("data:"))
                if data:   # a member's own --data command failed: its fault, no bisect
                    first = min(i for i, m in enumerate(self.active()) if "data:" + m.branch in data)
                    for m in list(self.active()):
                        if "data:" + m.branch in data:
                            self.drop(m, dets["data:" + m.branch])
                    self.merge_from(first)
                    return False
                if keys and not getattr(a, "no_main_precheck", False):
                    keys = self.main_precheck(kind, keys)
                ok = not keys
                det = "smoke %s FAIL (%s)" % (kind, "; ".join(dets[k] for k in sorted(keys))[:600]) if keys else ""
                # the bisect judges only the tip's failures, and a scenario a prefix doesn't have can't fail there
                fn = lambda c, k_=kind, f=frozenset(keys): self.check_smoke(c, k_, only=f)  # noqa: E731
            else:
                ok, det = fn(tip)
            if ok:
                self.say("  %s: ok" % name)
                continue
            self.say("FAILED on the train tip: %s" % det[:300])
            k, why = self.bisect(name, fn)
            if k is None and name.startswith("smoke"):
                mkeys = (self.smoke_fails(self.main, kind, only=frozenset(keys))[0] - self.main_fails) & set(keys)
                scen = {x for x in mkeys if x.startswith("scen:")}
                if scen and scen == mkeys:
                    # main itself fails these scenarios: not the train's doing. Leave them out and judge the rest.
                    self.main_fails |= scen
                    self.warns.append("main %s itself fails %s: left out of this train's verdict" % (
                        self.main[:7], ", ".join(sorted(x[5:] for x in scen))))
                    self.say("main itself fails %s: those don't count against any member; checking the rest" %
                             ", ".join(sorted(x[5:] for x in scen)))
                    return False
            if k is None:
                raise Abort("main itself (%s) fails the %s check: %s. Nothing dropped." % (self.main[:7], name, why[:300]))
            m = self.active()[k - 1]
            good = [x.branch for x in self.active()[:k - 1]]
            self.drop(m, "%s fails with it (%s); main%s passes without it" % (
                name, why[:400], (" + " + ", ".join(good)) if good else ""))
            self.say("re-merging the %d member(s) after it onto %s" % (len(self.active()) - (k - 1),
                                                                        self.prefix(k - 1)[:7]))
            self.merge_from(k - 1)
            return False
        return True

    # -- result
    def finish(self):
        a = self.a
        act = self.active()
        tip = act[-1].merge if act else None
        res = self.save()
        main_tip = ml.rev(ml.WORK, "refs/heads/" + ml.MAIN_BRANCH)
        blockers = []
        head_ref = ml.git_rc(ml.WORK, "symbolic-ref", "--short", "-q", "HEAD")[1].strip()
        if head_ref != ml.MAIN_BRANCH:
            blockers.append("the main checkout is on '%s', not %s" % (head_ref or "a detached HEAD", ml.MAIN_BRANCH))
        if main_tip != self.main and not is_ancestor(main_tip, tip):
            blockers.append("main is at %s now, the train merged onto %s: run the train again" % (
                main_tip[:7], self.main[:7]))
        touched = set(ml.git(ml.WORK, "diff", "--name-only", "--no-renames", self.main, tip).splitlines())
        dirty = []
        for l in ml.git(ml.WORK, "status", "--porcelain", "--untracked-files=all", "--no-renames").splitlines():
            p = l[3:].strip().strip('"')
            if p in touched:
                dirty.append("%s %s" % (l[:2].strip(), p))
        if dirty:
            blockers.append("uncommitted edits in the main checkout in file(s) this train changes (git would refuse): "
                            + ", ".join(dirty))
        ncommits = count(self.main, tip)
        lines = ["# %s: merge train %s: %d branch(es) into %s, one fast-forward (work\\merge\\gate.py --train)" % (
            datetime.datetime.now().strftime("%Y-%m-%d %H:%M"), self.id, len(act), ml.MAIN_BRANCH)]
        for m in act:
            lines.append("#   %s (%s) at %s: %d commit(s)" % (m.branch, m.name, m.sha[:7], len(m.commits)))
            for s in m.commits:
                lines.append("#     " + s[:150])
        for m in self.members:
            if m.status == "dropped":
                lines.append("#   NOT in it: %s: %s" % (m.branch, m.reason[:200]))
        lines += ["$w = \"%s\"" % ml.WORK,
                  "if ((git -C $w symbolic-ref --short HEAD) -ne \"%s\") { throw \"the main checkout isn't on %s\" }" % (
                      ml.MAIN_BRANCH, ml.MAIN_BRANCH),
                  "if ((git -C $w rev-parse %s) -ne \"%s\") { throw \"%s moved since the train: run gate.py --train "
                  "again\" }" % (ml.MAIN_BRANCH, self.main, ml.MAIN_BRANCH),
                  "git -C $w merge --ff-only %s" % tip,
                  "git -C $w log --oneline --first-parent -%d" % (len(act) + 1)]
        import gate
        lines += gate.regress_lines(a, tip, "train-" + self.id)   # --regress (Nightly): the check after the ff
        # --data converters of the members (the train ran them into the smoke copy): for game\LP2 at install
        data = [{"branch": m.branch, "cmd": c,
                 "for_lp2": data_cmdline(c, os.path.join(ml.GAME, "LP2", "nativePC", "lpc")).replace(
                     '"%s"' % sys.executable, "python", 1)} for m in act for c in m.data]
        if data:
            lines += ["# data for game\\LP2 when you install this main (the train ran them into game\\%s from the merge "
                      "result; run them from the main checkout after the fast-forward):" % a.copy,
                      "#   cd \"%s\"" % ml.WORK] + ["#   %s    # %s" % (d["for_lp2"], d["branch"]) for d in data]
        manual = [{"branch": m.branch, "cmd": c} for m in act for c in m.manual]
        if manual:
            lines += ["# manual install steps (--queue --manual; the train ran them into game\\%s in its sandbox, from a "
                      "clean checkout): work\\merge\\install.py runs them into game\\LP2 in its order" % a.copy] + ["#   %s    # %s" % (d["cmd"], d["branch"]) for d in manual]
        lines += ["# then the install (build, DLL, data, relink, smoke): python \"%s\" --dry-run, then without "
                  "--dry-run" % os.path.join(ml.WORK, "merge", "install.py")]
        cmds = "\n".join(lines)
        mp = os.path.join(self.out, "merge.ps1")
        with open(mp, "w", encoding="utf-8") as f:
            f.write(cmds + "\n")
        # not refs/gate/train: refs/gate/<name> belongs to single runs, and team/train is a teammate's branch
        ml.git(ml.WORK, "update-ref", "refs/gate-train/" + self.id, tip)
        ml.git(ml.WORK, "update-ref", "refs/gate-train/last", tip)
        self.verdict = "READY: %d branch(es), %d dropped" % (len(act), sum(m.status == "dropped" for m in self.members))
        res = self.save()
        res.update(merge_ps1=mp, ff_blockers=blockers, ncommits=ncommits, data=data, manual=manual,
                   main_fails=sorted(self.main_fails), flaky=self.flaky, copies=self.copies or [a.copy])
        _write_json(os.path.join(self.out, "train.json"), res)
        _write_json(os.path.join(TRAIN_DIR, "last.json"), res)
        self.member_results(tip)
        s = self.stats
        self.say("\n==== merge train %s: %s (%.0f s; %d build(s) = %.0f s cpu / %.0f s wall, %d smoke(s) = %.0f s "
                 "on %d copies, %d bisect step(s), %d retry(ies), %d flake(s), %d result(s) reused)" % (
                     self.id, self.verdict, time.time() - self.t0, s["builds"], s["build_s"], s["build_wall_s"],
                     s["smokes"], s["smoke_s"], len(self.copies or [a.copy]), s["bisect_steps"], s.get("retries", 0),
                     s.get("flakes", 0), s.get("units_cached", 0)))
        self.print_members()
        for w_ in self.warns:
            self.say("WARN " + w_)
        for f, c1, c2 in self.flaky:
            self.say("FLAKY %s: failed on game\\%s, passed on a fresh game\\%s (not counted; gate.py --flakes)" % (
                f, c1, c2))
        if blockers:
            self.say("\nREADY, but the fast-forward is blocked right now:")
            for b in blockers:
                self.say("  - " + b)
            self.say("When that's cleared (PowerShell; nothing has been merged or installed):")
        else:
            self.say("\nFor the lead (PowerShell; nothing has been merged or installed):")
        self.say(cmds)
        self.say("\n(also in %s; the train tip is kept as refs/gate-train/%s and refs/gate-train/last)" % (mp, self.id))
        return 0

    def print_members(self):
        for m in self.members:
            if m.status == "in":
                self.say("  READY     %-20s %s  %d commit(s)" % (m.branch, m.sha[:7], len(m.commits)))
                for c in m.commits:
                    self.say("              " + c[:140])
            elif m.status == "dropped":
                self.say("  NOT READY %-20s %s  %s" % (m.branch, m.sha[:7], m.reason))
            else:
                self.say("  skipped   %-20s %s  %s" % (m.branch, m.sha[:7], m.reason))

    def member_results(self, tip):
        """Each member's own gate result (gate\\<Name>\\gate.json, flow 'train') and its queue entry."""
        for m in self.members:
            if m.status == "skipped":
                continue
            ready = m.status == "in" and tip
            g = {"name": m.name, "flow": "train", "train": self.id, "branch": m.branch, "tip": m.sha,
                 "base": self.main, "started": datetime.datetime.fromtimestamp(self.t0).isoformat(timespec="seconds"),
                 "verdict": ("READY (merge train %s)" % self.id) if ready else "NOT READY: " + m.reason,
                 "merge": tip if ready else None, "commits": m.commits, "scenarios": m.scenarios, "data": m.data,
                 "manual": m.manual,
                 "merge_ps1": os.path.join(self.out, "merge.ps1") if ready else None,
                 "seconds": round(time.time() - self.t0, 1)}
            _write_json(os.path.join(ml.SCRATCH, "gate", m.name, "gate.json"), g)
            p = os.path.join(QUEUE, m.branch[len(ml.TEAM_PREFIX):] + ".json")
            q = _read_json(p)
            if q and q.get("sha") == m.sha:
                q["last_train"] = self.id
                if ready:
                    q["last_result"] = "READY, waiting for the lead's fast-forward"
                else:
                    q.update(status="dropped", reason=m.reason, last_result="NOT READY")
                _write_json(p, q)

    def fail_all(self, why, code=1):
        self.verdict = "NOT READY: " + why
        self.save()
        _write_json(os.path.join(TRAIN_DIR, "last.json"), self.save())
        self.say("\n==== merge train %s: %s (%.0f s)" % (self.id, self.verdict, time.time() - self.t0))
        self.print_members()
        return code


class Abort(Exception):
    pass


# ---------------------------------------------------------------- Turbo2 2026-12-02: results that outlive a train
UNIT_CACHE = os.path.join(TRAIN_DIR, "unit-cache.json")   # "kind|tree|data|unit" -> {ok, at, t, by}
UNIT_TTL = 6 * 3600
SPEC_STATUS = os.path.join(TRAIN_DIR, "spec-current.json")


def unit_cache_get():
    c = _read_json(UNIT_CACHE, {}) or {}
    t = time.time()
    return {k: v for k, v in c.items() if t - v.get("t", 0) < UNIT_TTL}


def unit_cache_put(rows):
    """rows: {key: (ok, by)}. Only passes are kept (a failure is always run again). Read-modify-write: a train and a
    speculation may both write; the newest file wins per key."""
    if not rows:
        return
    c = unit_cache_get()
    t = time.time()
    for k, (ok, by) in rows.items():
        if ok:
            c[k] = {"ok": True, "at": now(), "t": t, "by": by}
    _write_json(UNIT_CACHE, c)


def unit_key(u):
    kind, tree, data, unit = u
    return "%s|%s|%s|%s" % (kind, tree, data, unit)


class SpecTrain(Train):
    """Turbo2: the next train, run ahead on the running train's predicted result. Never the gate lock, never the
    queue / gate.json / refs/gate-train / merge.ps1; its own worktree, scenario stage, steps stage, claim name
    (merge-spec) and status file; no slot reservation (it is a guest: teammates' starts don't wait for it)."""

    def status(self, stage=None):
        if stage:
            self.stage = stage
        _write_json(SPEC_STATUS, {"pid": os.getpid(), "id": self.id, "stage": self.stage, "base": self.main,
                                  "members": [{"name": m.name, "branch": m.branch, "sha": m.sha, "status": m.status}
                                              for m in self.members]})
        self.save()

    def member_results(self, tip):
        pass


def _predicted_base(st, log):
    """main + the running train's active members, merged in its order (git merge-tree + commit-tree, as the train
    does): the same TREES the lead's fast-forward will give main, so the next train's merges give the same trees."""
    base = st["main"]
    for m in st.get("members", []):
        if m.get("status") != "in":
            continue
        rc, out, err = ml.git_rc(ml.WORK, "merge-tree", "--write-tree", "--name-only", "--no-messages", base, m["sha"])
        if rc != 0:
            log("  predicted base: %s doesn't merge cleanly onto the chain (%s): no speculation" % (m["branch"],
                                                                                                    (err or out)[:120]))
            return None
        tree = out.splitlines()[0].strip()
        base = ml.git(ml.WORK, "commit-tree", tree, "-p", base, "-p", m["sha"], "-m",
                      "speculative: %s onto the running train's chain" % m["branch"]).strip()
    return base


def run_speculative(a):
    """gate.py --speculate (Turbo2 2026-12-02): see SpecTrain. Exit 0 = ran (its results are in unit-cache.json for
    the next train), 2 = nothing to do / refused."""
    import pool
    import smoke
    import steps
    global CLAIMANT, SHARD_COPIES, _queue_done
    sp = _read_json(SPEC_STATUS)
    if sp and _pid_alive(sp.get("pid")) and sp.get("pid") != os.getpid():
        print("gate.py --speculate: another speculation runs (pid %s)" % sp.get("pid"))
        return 2
    t_wait = time.time()
    while True:
        st = _read_json(STATUS)
        if not st or not _pid_alive(st.get("pid")):
            print("gate.py --speculate: no train is running: nothing to run ahead of (a plain --train is the same)")
            return 2
        ph = (st.get("phase") or "") + " " + (st.get("stage") or "")
        if a.spec_wait <= 0 or "retr" in ph or "bisect" in ph or time.time() - t_wait > a.spec_wait:
            break
        time.sleep(20)
    print("speculating on train %s (stage: %s)" % (st.get("id"), st.get("stage")), flush=True)
    base = _predicted_base(st, print)
    if not base:
        return 2
    ml.git(ml.WORK, "update-ref", "refs/gate-spec/base", base)   # keeps the synthetic commit alive while it's used
    # isolation: this process's copies / folders / names
    CLAIMANT = "merge-spec"
    SHARD_COPIES = ()
    _queue_done = lambda branch: None  # noqa: E731
    smoke.SCEN_STAGE = smoke.SCEN_STAGE + "-spec"
    steps.STAGE = steps.STAGE + "-spec"
    pool.train_reserve = lambda *x, **k: None
    pool.train_release = lambda *x, **k: None
    a.wt = os.path.join(ml.SCRATCH, "wt-spec")
    a.base = base
    a.queue_only = True if a.queue_only is None else a.queue_only
    running = {m["branch"] for m in st.get("members", [])}
    try:
        c = pool.claim(CLAIMANT, "speculative next train (Turbo2)",
                       exclude=tuple(st.get("copies") or ()) + ("LP2p", "LP2q"))
    except Exception as e:  # noqa: BLE001
        print("gate.py --speculate: no copy (%s)" % e)
        return 2
    if not c:
        print("gate.py --speculate: no idle copy in the pool")
        return 2
    a.copy = c
    a.shard_copies = None
    t = SpecTrain(a)
    t.claimed.append(c)
    import shutil
    shutil.rmtree(t.out, ignore_errors=True)
    t.out = os.path.join(TRAIN_DIR, "spec-" + t.id)
    os.makedirs(t.out, exist_ok=True)
    try:
        t.step("1. members: the queue after train %s (predicted base %s = main %s + %d member(s))" % (
            st.get("id"), base[:7], st["main"][:7], len([m for m in st["members"] if m.get("status") == "in"])))
        t.members, skipped = pick_members(a, base)
        t.members = [m for m in t.members if m.branch not in running or m.sha not in
                     {x["sha"] for x in st["members"]}]
        for s in skipped:
            t.say("  not taken: " + s)
        if not t.members:
            t.say("nothing queued beyond the running train")
            return 2
        for m in t.members:
            t.say("  %-20s %s" % (m.branch, m.sha[:7]))
        import gate
        gate.ensure_wt(a.wt, base)
        t.step("2. merge onto the predicted base")
        t.merge_from(0)
        if not t.active():
            t.say("every member conflicted")
            return 2
        tip = t.active()[-1].merge
        t.step("3. build of the speculative tip %s" % tip[:7])
        ok, det = t.check_build(tip)
        if not ok:
            t.say("build failed: %s (the real train will bisect it)" % det[:300])
            return 0
        if not a.no_smoke:
            t.step("4. smoke of the speculative tip %s (results -> unit-cache.json)" % tip[:7])
            keys, dets = t.smoke_fails(tip, "default")
            t.say("speculative smoke: %d failure(s)%s" % (len(keys), ": " + "; ".join(
                dets[k][:120] for k in sorted(keys))[:600] if keys else ""))
        t.verdict = "SPECULATED"
        t.save()
        t.say("\n==== speculation %s done in %.0f s: %d unit result(s) cached for the next train (tree %s)" % (
            t.id, time.time() - t.t0, sum(1 for k, v in t.unit.items() if v[0]), tree_of(tip)[:12]))
        return 0
    except Abort as e:
        t.say("speculation stopped: %s" % e)
        return 2
    finally:
        try:
            t.release_copies()
        except Exception as e:  # noqa: BLE001
            print("WARN releasing: %s" % e)
        try:
            os.remove(SPEC_STATUS)
        except OSError:
            pass


def run_train(a):
    t = Train(a)
    try:
        return _run(t)
    finally:
        try:
            t.release_copies()
        except Exception as e:  # noqa: BLE001
            print("WARN releasing the train's copies: %s (gamecopy\\pool.py list)" % e)
        try:
            st = _read_json(STATUS)
            if st and st.get("pid") == os.getpid():
                os.remove(STATUS)
        except OSError:
            pass


def _run(t):
    a = t.a
    if not t.main:
        print("gate.py --train: base %s not found" % a.base)
        return 2
    t.step("1. members (main %s)" % t.main[:7])
    t.members, skipped = pick_members(a, t.main)
    for s in skipped:
        t.say("  not taken: " + s)
    if not t.members:
        t.verdict = "NOTHING TO MERGE"
        t.save()
        t.say("nothing to merge: no named branch with new commits, no queue request, no recent READY result "
              "(gate.py <Name> --queue asks for the next train)")
        return 2
    for m in t.members:
        t.say("  %-20s %s  (%s %s)" % (m.branch, m.sha[:7], m.source, m.when))
    t.warm_reap()   # Turbo 2026-11-29: warm copies nobody used for a while are closed first
    t.status()
    ml.check_stop("merging")
    import gate
    gate.ensure_wt(a.wt, t.main)
    t.step("2. merge %d branch(es) onto main %s (in memory: git merge-tree)" % (len(t.members), t.main[:7]))
    t.merge_from(0)
    try:
        while t.active():
            if t.run_checks():
                return t.finish()
        return t.fail_all("every member was dropped")
    except Abort as e:
        return t.fail_all(str(e))
