"""One-command install of main into Chris's game (Pipeline, 2026-11-29). The lead's tool; guide: notes\\merge-and-install.md

    python work\\merge\\install.py --dry-run          the plan only: what would be built, installed, run, relinked
    python work\\merge\\install.py                    build main, install the DLL, run the data steps, relink, smoke
    python work\\merge\\install.py --mark-installed <sha>   once: "game\\LP2's data is main <sha>'s" (no other action)

  --since <sha>          data steps of everything that landed after <sha> (default: the record's last install)
  --no-build / --no-dll / --no-data / --no-relink / --no-smoke     leave that part out
  --staged [--wait MIN]  (Turbo3 2026-12-24) the converters run beside the game (merge\\staged.py: a linked clone, the train's
                         write sandbox); DLL and finished files go in at the end, in seconds, once the game is closed.
                         A step that can't run that way: the whole data part falls back to the old way, and says so
  --steps REGEX / --skip-steps REGEX                               only / not the data steps whose command matches
  --scenarios TAGS       the smoke also runs these scenario tags (default: the 5 level stops only)
  --target LP2<x>        TEST mode: everything into that (claimed) copy instead of game\\LP2 (data written train-style:
                         an empty --out folder, files copied in; no relink); --claimant <You> for its CLAIM.txt

What it does, in order (stops cleanly between steps when work\\STOP exists; a run stopped half-way resumes):
 1. refuses when game\\LP2's LP2DX11.exe runs (Chris is playing), or when another install.py runs
 2. builds main (the main checkout's branch) in the lead's build worktree work\\scratch\\lead-m01\\wt (checked out
    detached at main; refuses tracked edits there) into its dll\\build-inst (cl /MP)
 3. installs it with gamecopy\\install_build.ps1 -Copy LP2
 4. runs every data step needed since the last install, from the lead's clean checkout D:\\Lost Planet Combined\\work-lead
    (checked out detached at main): the --data lines and the --manual steps of every queue / train / gate record whose
    commit landed in main since then (git rev-list <last>..main), plus the steps that failed last time. Order:
      stage_mod / build_stage -> env_mod -> lp1_doors -> lp1_hkx_floor -> everything else -> lp1_char -> lp1_demo build
      -> lp1_demo_fx -> lp1_demo build again -> lp1_demo_fog -> lp1_demo_post -> lp1_effects -> lp1_event_fx -> other *_fx
    (stable inside a rank: the order the commits landed, then as the teammate listed them). Identical steps run once.
    Added on their own (marked "auto"): env_mod --stage S --merge-only after a stage_mod / build_stage of S without
    one; lp1_doors S after an env_mod of a door stage S (env_mod rewrites redirect_env_full_S.txt); lp1_hkx_floor S
    after build_stage S. --out: never passed (the converters' default is game\\LP2; lp1_demo / lp1_demo_fx refuse an
    explicit game\\LP2 --out), except for converters whose --out is required (lp1_basemaps, lp1_vsboard: read from the
    converter's own argparse line). Each step's output: work\\scratch\\merge\\install\\<id>\\step-NN.log.
    Recorded in game\\LP2\\LPC.installed_data.json (what main's data is installed, what ran, what failed).
 5. relinks every idle copy (not running, no CLAIM.txt, not LP2z) to game\\LP2's data (relink.py's job)
 6. smoke on LP2q (merge\\smoke.py: Chris's gameplay ini keys first, the new build, 5 level stops [+ --scenarios])
 7. one short summary. Exit code: 0 all ok, 1 a step failed, 2 refused, 3 STOP file.
"""
import argparse
import ast
import datetime
import json
import os
import re
import subprocess
import sys
import time
import warnings

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(os.path.dirname(HERE), "gamecopy"))
import mergelib as ml  # noqa: E402
import pool  # noqa: E402
import staged  # noqa: E402
import train  # noqa: E402
import xlive_step  # noqa: E402

LEAD_WT = os.path.join(ml.WORK, "scratch", "lead-m01", "wt")
LEAD_BUILD = os.path.join(LEAD_WT, "dll", "build-inst")
DATA_CHECKOUT = os.path.join(ml.ROOT, "work-lead")
RECORD = "LPC.installed_data.json"
OUT_DIR = os.path.join(ml.SCRATCH, "install")
LOCK = os.path.join(ml.SCRATCH, "install.lock")
NEVER_RELINK = ("LP2", "LP2z")
DEFAULT_DOOR_STAGES = ("s111", "s223")      # lp1_doors.py with no stage arguments

# rank of a step by its converter (lower runs first); default 50
RANKS = [(r"stage_mod|build_stage", 10), (r"env_mod", 20), (r"lp1_doors", 30), (r"lp1_hkx_floor", 40),
         (r"lp1_char", 70), (r"lp1_demo_scenery", 71), (r"lp1_demo", 72), (r"lp1_demo_fx", 73),
         (r"lp1_demo_fog", 75), (r"lp1_demo_post", 76), (r"lp1_effects", 80), (r"lp1_event_fx", 81), (r".*_fx", 82)]


def now():
    return datetime.datetime.now().isoformat(timespec="seconds")


# ---------------------------------------------------------------- steps
class Step:
    def __init__(self, cmd, kind, src, seq, why=""):
        self.script, self.args = split_cmd(cmd)
        self.kind, self.seq, self.why = kind, seq, why
        self.src = [src] if src else []
        self.rank = rank_of(self.script, self.args)
        self.rc, self.seconds, self.log = None, None, None

    @property
    def key(self):
        return " ".join([self.script] + self.args)

    def d(self):
        return {"cmd": self.key, "kind": self.kind, "from": self.src, "rank": self.rank, "why": self.why,
                "rc": self.rc, "seconds": self.seconds, "log": self.log}


def split_cmd(c):
    """'python lp1-port\\x.py a  b' -> ('lp1-port/x.py', ['a', 'b'])"""
    parts = c.strip().split()
    if parts and re.match(r"^(python3?|py)(\.exe)?$", parts[0], re.I):
        parts = parts[1:]
    if not parts:
        return "", []
    s = parts[0].replace("\\", "/")
    s = re.sub(r"^(\./|work/)", "", s)
    return s, parts[1:]


def base(script):
    return os.path.splitext(os.path.basename(script))[0]


def rank_of(script, args):
    b = base(script)
    if b == "lp1_demo" and (not args or args[0] != "build"):
        return 50
    for rx, r in RANKS:
        if re.fullmatch(rx, b):
            return r
    return 50


def has_rank(script):
    return any(re.fullmatch(rx, base(script)) for rx, _ in RANKS)


def order_warnings(requests, ordered):
    """requests: [(name, [command, ...] as its --data (or --manual) lines listed them)]; ordered: order_steps' result.
    One line for every two steps of a request that run the other way round while one of them has no rank here (the order is
    then nobody's decision: lp1_demo_post ran before lp1_demo build and lp1_demo_fog in train 38, 2026-12-24)."""
    at, out = {}, []
    for i, s in enumerate(ordered):
        at.setdefault(s.key, i)
    for name, cmds in requests:
        ks = []
        for c in cmds or []:
            k = Step(c, "", None, 0)
            if k.key in at and k.key not in [x.key for x in ks]:
                ks.append(k)
        for i, first in enumerate(ks):
            for later in ks[i + 1:]:
                none = sorted({base(x.script) for x in (first, later) if not has_rank(x.script)})
                if none and at[later.key] < at[first.key]:
                    t = "ORDER %s: \"%s\" runs before \"%s\", its request names them the other way round (no rank for %s: " \
                        "install.py RANKS)" % (name, later.key, first.key, ", ".join(none))
                    if t not in out:
                        out.append(t)
    return out


def stage_arg(args, default="s112"):
    for i, x in enumerate(args):
        if x == "--stage" and i + 1 < len(args):
            return args[i + 1]
        if x.startswith("--stage="):
            return x.split("=", 1)[1]
    return default


def positional(args):
    out, skip = [], False
    for x in args:
        if skip:
            skip = False
            continue
        if x.startswith("--"):
            skip = "=" not in x and x not in ("--dry", "--merge-only")
            continue
        out.append(x)
    return out


def door_stages():
    d = os.path.join(ml.GAME, "LP2", "nativePC", "lpc")
    try:
        return {s for s in os.listdir(d) if re.match(r"^s\d{3}$", s) and os.path.exists(os.path.join(d, s, "doors.txt"))}
    except OSError:
        return set(DEFAULT_DOOR_STAGES)


def order_steps(steps):
    """Dedupe identical steps, add the chain's own steps, sort by rank (stable: seq), repeat lp1_demo build after
    lp1_demo_fx. Returns [Step]."""
    uniq = {}
    for s in steps:
        if not s.script:
            continue
        if s.key in uniq:
            for x in s.src:
                if x not in uniq[s.key].src:
                    uniq[s.key].src.append(x)
            continue
        uniq[s.key] = s
    steps = list(uniq.values())
    doors = door_stages()
    seq = max([s.seq for s in steps] + [0]) + 1

    def has(pred):
        return any(pred(s) for s in steps)
    for s in list(steps):
        b = base(s.script)
        if b in ("stage_mod", "build_stage"):
            st = stage_arg(s.args)
            if not has(lambda x: base(x.script) == "env_mod" and stage_arg(x.args) == st):
                steps.append(Step("lp1-port/env_mod.py --stage %s --merge-only" % st, "auto", ", ".join(s.src) or None, seq,
                                  "%s rebuilt %s's tables: merge them into redirect_env_full" % (b, st)))
                seq += 1
        if b == "build_stage":
            st = stage_arg(s.args)
            if not has(lambda x: base(x.script) == "lp1_hkx_floor" and st in positional(x.args)):
                steps.append(Step("lp1-port/lp1_hkx_floor.py %s" % st, "auto", ", ".join(s.src) or None, seq,
                                  "build_stage %s: the LP1 Havok floor again" % st))
                seq += 1
    for s in list(steps):
        if base(s.script) == "env_mod":
            st = stage_arg(s.args)
            covered = has(lambda x: base(x.script) == "lp1_doors" and st in (positional(x.args) or DEFAULT_DOOR_STAGES))
            if st in doors and not covered:
                steps.append(Step("lp1-port/lp1_doors.py %s" % st, "auto", ", ".join(s.src) or None, seq,
                                  "env_mod rewrites redirect_env_full_%s.txt: the door lines again" % st))
                seq += 1
    steps.sort(key=lambda s: (s.rank, s.seq))
    if any(base(s.script) == "lp1_demo_fx" for s in steps):
        builds = [s for s in steps if base(s.script) == "lp1_demo" and s.rank == 72]
        out = []
        for s in steps:
            out.append(s)
        idx = max(i for i, s in enumerate(out) if base(s.script) == "lp1_demo_fx") + 1
        for k, b in enumerate(builds):
            # Turbo3 2026-12-24: these run back to back, so one whose demos a later one builds again anyway is left out
            # (the later one reads nothing of its output and writes all of it again: train 20261224-174800, 60 s)
            mine, plain = b.args[1:], lambda x: x.args[1:] and not any(y.startswith("-") for y in x.args)
            if plain(b) and any(plain(x) and set(mine) <= set(x.args[1:]) for x in builds[k + 1:]):
                continue
            again = Step(b.key, "auto", None, b.seq, "lp1_demo_fx.py's order: build -> fx -> build (writes the effect "
                                                     "records)")
            again.src = list(b.src)
            again.rank = 74
            out.insert(idx, again)
            idx += 1
        steps = out
    return steps


def needs_out(script, checkout):
    """The one rule for a converter's target (Room1 2026-12-23): it either has game\\LP2 as its default, or declares --out as
    required, and then the install names game\\LP2\\nativePC\\lpc on the command line (the train names its own folder for both
    kinds). True = required: argparse required=True, or a help text with "required unless" (a tool with a --dry / --list).
    Read from the converter's source; --queue tries the call (steps.install_call_problem)."""
    try:
        with open(os.path.join(checkout, script.replace("/", os.sep)), encoding="utf-8", errors="replace") as f:
            with warnings.catch_warnings():
                warnings.simplefilter("ignore")   # a converter's own "\L" in a docstring
                tree = ast.parse(f.read())
    except (OSError, SyntaxError, ValueError):
        return False
    for n in ast.walk(tree):
        if isinstance(n, ast.Call) and getattr(n.func, "attr", "") == "add_argument" and any(
                isinstance(x, ast.Constant) and x.value == "--out" for x in n.args):
            kw = {k.arg: k.value for k in n.keywords}
            req = kw.get("required")
            text = " ".join(str(x.value) for x in ast.walk(kw["help"]) if isinstance(x, ast.Constant)) if "help" in kw else ""
            return bool(isinstance(req, ast.Constant) and req.value) or "required unless" in text
    return False


# ---------------------------------------------------------------- what landed since the last install
def records():
    """{(branch, sha): {...data, manual, src}} of every queue request, train member and gate result."""
    out = {}

    def add(branch, name, sha, data, manual, src):
        if not branch or not sha or not (data or manual):
            return
        r = out.setdefault((branch, sha), {"branch": branch, "name": name or branch, "sha": sha, "data": [],
                                           "manual": [], "src": src})
        for c in data or []:
            if c not in r["data"]:
                r["data"].append(c)
        for c in manual or []:
            if c not in r["manual"]:
                r["manual"].append(c)
    for d in (train.QUEUE, os.path.join(train.QUEUE, "done")):
        if os.path.isdir(d):
            for f in sorted(os.listdir(d)):
                if f.endswith(".json"):
                    q = train._read_json(os.path.join(d, f)) or {}
                    add(q.get("branch"), q.get("name"), q.get("sha"), q.get("data"), q.get("manual"), "queue")
    if os.path.isdir(train.TRAIN_DIR):
        for d in sorted(os.listdir(train.TRAIN_DIR)):
            t = train._read_json(os.path.join(train.TRAIN_DIR, d, "train.json"))
            for m in (t or {}).get("members", []):
                add(m.get("branch"), m.get("name"), m.get("sha"), m.get("data"), m.get("manual"), "train " + d)
    gd = os.path.join(ml.SCRATCH, "gate")
    if os.path.isdir(gd):
        for d in sorted(os.listdir(gd)):
            g = train._read_json(os.path.join(gd, d, "gate.json")) or {}
            add(g.get("branch"), g.get("name"), g.get("tip"), g.get("data"), g.get("manual"), "gate")
    return out


def plan_steps(since, main, record, a):
    landed = set(ml.git(ml.WORK, "rev-list", "%s..%s" % (since, main)).split())
    recs = [r for r in records().values() if r["sha"] in landed]
    times = {}
    if recs:
        for l in ml.git(ml.WORK, "log", "--no-walk=unsorted", "--format=%H %ct", *[r["sha"] for r in recs]).splitlines():
            h, t = l.split()
            times[h] = int(t)
    recs.sort(key=lambda r: (times.get(r["sha"], 0), r["branch"]))
    steps, seq = [], 0
    for f in (record.get("failed") or []):
        steps.append(Step(f["cmd"], "retry", "failed at the install of %s" % (f.get("main") or "?")[:7], seq,
                          "failed last time (exit %s)" % f.get("rc")))
        seq += 1
    for r in recs:
        for c in r["data"]:
            steps.append(Step(c, "data", "%s %s" % (r["name"], r["sha"][:7]), seq))
            seq += 1
        for c in r["manual"]:
            steps.append(Step(c, "manual", "%s %s" % (r["name"], r["sha"][:7]), seq))
            seq += 1
    steps = order_steps(steps)
    keep = [s for s in steps if (not a.steps or re.search(a.steps, s.key)) and
            not (a.skip_steps and re.search(a.skip_steps, s.key))]
    left_out = [s for s in steps if s not in keep]   # --steps / --skip-steps: offered again at the next install
    return keep, left_out, recs, len(landed)


# ---------------------------------------------------------------- the record in game\<target>
def record_path(target):
    return os.path.join(ml.GAME, target, RECORD)


def load_record(target):
    return train._read_json(record_path(target), {}) or {}


def save_record(target, rec):
    rec["updated"] = now()
    rec["history"] = (rec.get("history") or [])[-30:]
    train._write_json(record_path(target), rec)


# ---------------------------------------------------------------- the run
class Install:
    def __init__(self, a):
        self.a = a
        self.t0 = time.time()
        self.id = datetime.datetime.now().strftime("%Y%m%d-%H%M%S")
        self.out = os.path.join(OUT_DIR, self.id)
        self.lines = []
        self.summary = []
        self.failed = False

    def say(self, s):
        print(s, flush=True)
        self.lines.append(s)

    def stop_check(self, where):
        if ml.stop_requested():
            self.say("STOP file found (%s): stopping cleanly before %s (run install.py again to go on)" % (
                ml.STOP_FILE, where))
            self.finish()
            sys.exit(3)

    def finish(self):
        if self.a.dry_run:
            return
        os.makedirs(self.out, exist_ok=True)
        with open(os.path.join(self.out, "install.log"), "w", encoding="utf-8") as f:
            f.write("\n".join(self.lines) + "\n")

    # 2
    def build(self, main):
        a = self.a
        wt, out = a.wt, a.build_dir
        dirty = [l for l in ml.git(wt, "status", "--porcelain", "--untracked-files=no").splitlines() if l.strip()]
        if dirty and not a.force:
            return False, "tracked edits in %s (%s): not checking it out (--force discards them)" % (wt, ", ".join(dirty[:5]))
        ml.git(wt, "checkout", "-q", "-f", "--detach", main)
        ml.prepare_worktree(wt)
        self.say("  %s at %s; building default (cl /MP) into %s" % (wt, main[:7], out))
        ok, dt, tail = ml.build(wt, out, False, log=out + ".log", mp=True)
        if ok and not os.path.exists(os.path.join(out, "dinput8.dll")):
            ok, tail = False, "no dinput8.dll in %s" % out
        return ok, "build %s in %.0f s%s" % ("ok" if ok else "FAILED", dt, "" if ok else ":\n" + tail)

    # 3
    def install_dll(self):
        a = self.a
        r = subprocess.run(["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File",
                            os.path.join(ml.WORK, "gamecopy", "install_build.ps1"), "-Build", a.build_dir, "-Copy",
                            a.target] + (["-Claimant", a.claimant] if a.claimant else []),
                           capture_output=True, text=True, encoding="utf-8", errors="replace")
        msg = (r.stdout.strip() or r.stderr.strip()).splitlines()
        return r.returncode == 0, (msg[-1] if msg else "exit %d" % r.returncode)

    # 4
    def run_step(self, i, s, checkout):
        a = self.a
        test = a.target != "LP2"
        lpc = train.lpc_dir(a.target)
        cmd = [sys.executable, os.path.join(checkout, s.script.replace("/", os.sep))] + s.args
        tmp = None
        if test:
            import shutil
            tmp = os.path.join(ml.GAME, a.target, "nativePC", "lpc-install-data")
            if os.path.isdir(tmp):
                shutil.rmtree(tmp)
            os.makedirs(tmp)
            cmd += ["--out", tmp]
        elif needs_out(s.script, checkout):
            cmd += ["--out", lpc]
        env = dict(os.environ, PYTHONUTF8="1")
        t = time.time()
        log = os.path.join(self.out, "step-%02d-%s.log" % (i + 1, base(s.script)))
        os.makedirs(self.out, exist_ok=True)
        try:
            r = subprocess.run(cmd, cwd=checkout, capture_output=True, text=True, encoding="utf-8", errors="replace",
                               env=env, timeout=7200, creationflags=0x08000000)   # CREATE_NO_WINDOW
            rc, text = r.returncode, (r.stdout or "") + (r.stderr or "")
        except subprocess.TimeoutExpired:
            rc, text = -1, "timed out after 2 h"
        with open(log, "w", encoding="utf-8") as f:
            f.write(" ".join('"%s"' % c if " " in c else c for c in cmd) + "\n\n" + text)
        s.rc, s.seconds, s.log = rc, round(time.time() - t, 1), log
        placed = 0
        if test and rc == 0:
            for dp, _, fs in os.walk(tmp):
                for f in fs:
                    src = os.path.join(dp, f)
                    train.put_file(src, os.path.join(lpc, os.path.relpath(src, tmp)))
                    placed += 1
        if tmp:
            import shutil
            shutil.rmtree(tmp, ignore_errors=True)
        last = [l for l in text.splitlines() if l.strip()][-2:]
        return rc, last, placed

    # 5
    def relink_all(self, dry=False):
        run = pool.running()
        done, skipped = [], []
        for c in pool.copies():
            if c in NEVER_RELINK or c == self.a.target:
                continue
            if run.get(c):
                skipped.append("%s (running)" % c)
                continue
            cl = pool.read_claim(c)
            if cl:
                skipped.append("%s (claimed: %s)" % (c, cl.split("(")[0].strip()[:40]))
                continue
            if dry:
                done.append(c)
                continue
            try:
                n, new = train.relink(c)
                done.append("%s (%d/%d)" % (c, n, new) if n or new else c)
            except OSError as e:
                skipped.append("%s (relink failed: %s)" % (c, e))
        return done, skipped


def main_sha():
    return ml.rev(ml.WORK, "refs/heads/" + ml.MAIN_BRANCH)


def take_lock():
    os.makedirs(ml.SCRATCH, exist_ok=True)
    try:
        fd = os.open(LOCK, os.O_CREAT | os.O_EXCL | os.O_WRONLY)
        os.write(fd, ("%d %s" % (os.getpid(), now())).encode())
        os.close(fd)
        return True
    except FileExistsError:
        try:
            pid = int(open(LOCK).read().split()[0])
            if not train._pid_alive(pid):
                os.remove(LOCK)
                return take_lock()
        except (OSError, ValueError, IndexError):
            pass
        return False


def run(a):
    I = Install(a)
    say = I.say
    main = main_sha()
    target = a.target
    if not re.match(r"^LP2[a-z]?$", target) or target == "LP2z":
        say("install.py: --target %s refused" % target)
        return 2
    gdir = os.path.join(ml.GAME, target)
    if not os.path.exists(os.path.join(gdir, "LP2DX11.exe")):
        say("install.py: game\\%s not found" % target)
        return 2
    rec = load_record(target)
    if a.mark_installed:
        sha = ml.rev(ml.WORK, a.mark_installed)
        if not sha:
            say("install.py: %s is no commit" % a.mark_installed)
            return 2
        rec.update(data_main=sha, dll_main=rec.get("dll_main") or sha, failed=[])
        rec.setdefault("history", []).append({"at": now(), "mark_installed": sha})
        save_record(target, rec)
        say("recorded: game\\%s's data = main %s (%s). The next install.py runs the data steps of what landed after it." % (
            target, sha[:7], record_path(target)))
        return 0
    running = pool.running()
    mode = "DRY RUN (nothing is built, installed, run or relinked)" if a.dry_run else "install"
    say("==== install.py %s: main %s into game\\%s%s" % (mode, main[:7], target,
                                                        "" if target == "LP2" else "  (TEST target)"))
    if not a.dry_run:
        train.notes_snapshot.auto(say)   # Doors1 2026-12-24: notes is in no repo
    if running.get(target) and a.staged and not a.dry_run:
        say("NOTE: game\\%s runs: building and converting beside it; the swap waits until it is closed" % target)
    elif running.get(target):
        say("REFUSED: game\\%s runs (pid %s)%s. Nothing done." % (
            target, running[target], ": Chris is playing" if target == "LP2" else ""))
        if not a.dry_run:
            return 2
    if target != "LP2":
        cl = pool.read_claim(target)
        if not cl or not a.claimant or a.claimant.lower() not in cl.lower():
            say("REFUSED: a test target must be claimed by you (CLAIM.txt with your name; --claimant <You>)")
            return 2
    st = train._read_json(train.STATUS)
    if st and train._pid_alive(st.get("pid")):
        say("NOTE: merge train %s is running (copies %s): data written into game\\LP2 now is seen by its copies' links" % (
            st.get("id"), ", ".join(st.get("copies") or []) or "?"))
    since = a.since or rec.get("data_main")
    if a.since and not ml.rev(ml.WORK, a.since):
        say("REFUSED: --since %s is no commit" % a.since)
        return 2
    since = ml.rev(ml.WORK, since) if since else None
    # ---- plan
    steps, left_out, nland, done_before = [], [], 0, set()
    if not a.no_data:
        if not since:
            say("REFUSED: no install record in game\\%s (%s) and no --since: which main's data is in game\\%s? "
                "Once: install.py --mark-installed <sha> (lead-handover: the last main installed with its data), or "
                "this run with --since <sha>." % (target, RECORD, target))
            return 2
        steps, left_out, recs, nland = plan_steps(since, main, rec, a)
        ip = rec.get("in_progress") or {}
        if ip.get("main") == main:
            done_before = set(ip.get("done") or [])
    say("1. build   main %s in %s -> %s%s" % (main[:7], a.wt, a.build_dir, "  (--no-build: as it is)" if a.no_build else ""))
    say("2. DLL     install_build.ps1 -Build %s -Copy %s%s" % (a.build_dir, target, "  (--no-dll)" if a.no_dll else ""))
    # XliveSetup 2026-12-24: our xlive.dll too, when xlive\src changed (merge\xlive_step.py)
    xch, xwhy, xprob, xlines = xlive_step.plan(target, main, rec)
    a.xlive_plan = (xch, xprob)
    if not a.xlive:   # the lead turns it on for game\LP2 once the save round trip is shown (XliveSetup)
        say("2b. xlive  %s" % ("xlive: newer build available, not installed (--xlive installs it: %s)" % xwhy
                               if xch else "nothing to do (%s)" % xwhy))
    else:
        say("2b. xlive  %s: %s" % ("build + install" if xch and not xprob else "REFUSED" if xch else "nothing to do", xwhy))
        for l in xlines:
            say("           " + l)
        for p in xprob:
            say("           PROBLEM: " + p)
    if a.no_data:
        say("3. data    --no-data")
    else:
        say("3. data    %d step(s): %d commit(s) landed in main since %s, from %s at main" % (
            len(steps), nland, since[:7], a.data_checkout))
        for i, s in enumerate(steps):
            outn = ("--out <%s lpc-install-data> (test)" % target) if target != "LP2" else (
                "--out game\\LP2\\nativePC\\lpc (required)" if needs_out(s.script, a.data_checkout) else "")
            say("   %2d. [%s] python %s%s%s%s" % (i + 1, s.kind, s.key, ("  " + outn) if outn else "",
                                               "   <- " + ", ".join(s.src) if s.src else "",
                                               ("   (%s)" % s.why) if s.why else ""))
            if s.key in done_before:
                say("       (done in the stopped run of this main: skipped)")
        if not steps:
            say("       (none: nothing landed with --data / --manual since %s)" % since[:7])
        for t in order_warnings([(r["name"], r[k]) for r in recs for k in ("data", "manual")], steps):
            say("   WARN " + t)
        for s in left_out:
            say("   left out (--steps / --skip-steps; offered again next time): python %s" % s.key)
    relink_done, relink_skip = I.relink_all(dry=True) if not a.no_relink and target == "LP2" else ([], [])
    if a.no_relink or target != "LP2":
        say("4. relink  %s" % ("--no-relink" if a.no_relink else "not in test mode"))
    else:
        say("4. relink  %d idle copies now: %s" % (len(relink_done), ", ".join(relink_done)))
        if relink_skip:
            say("           skipped: " + ", ".join(relink_skip))
    sc = a.smoke_copy
    smoke_why = None
    if a.no_smoke:
        smoke_why = "--no-smoke"
    elif running.get(sc):
        smoke_why = "game\\%s runs (pid %s)" % (sc, running[sc])
    elif pool.read_claim(sc) and not (a.claimant and a.claimant.lower() in pool.read_claim(sc).lower()):
        smoke_why = "game\\%s is claimed: %s" % (sc, pool.read_claim(sc)[:80])
    say("5. smoke   %s%s" % (("game\\%s, stops %s%s" % (sc, a.stops, (" + scenarios " + a.scenarios) if a.scenarios else ""))
                             if not smoke_why else "SKIPPED: " + smoke_why, ""))
    if a.xlive and xch and xprob:   # Turbo3 2026-12-25: known now, so before the first change and not after the DLL
        say("REFUSED: --xlive can't be done (2b. above). Nothing done; without --xlive the rest installs")
        if not a.dry_run:
            return 2
    if a.dry_run:
        say("(dry run: nothing done)")
        return 0
    if running.get(target) and not a.staged:
        return 2
    if not take_lock():
        say("REFUSED: another install.py runs (%s)" % LOCK)
        return 2
    guard = target == "LP2"
    try:
        if staged.put_back(target, say):     # before the guard looks: a killed swap's files are nobody's accident
            I.summary.append("an earlier install had stopped inside its swap: put back first")
        if guard and lpc_changed(I, rec):
            guard = False
            return 2
        return _do(I, a, main, rec, steps, done_before, sc, smoke_why, left_out)
    finally:
        if guard and not getattr(I, "untouched", False):
            lpc_reference(I)
        try:
            os.remove(LOCK)
        except OSError:
            pass
        I.finish()


def data_checkout_ready(I, a, main):
    """The data checkout at main. False (said why) when it has tracked edits."""
    if a.keep_data_checkout:
        I.say("  (--keep-data-checkout: converters run from %s as it is, at %s)" % (
            a.data_checkout, ml.head_commit(a.data_checkout)[:7]))
        return True
    dirty = [l for l in ml.git(a.data_checkout, "status", "--porcelain", "--untracked-files=no").splitlines()
             if l.strip()]
    if dirty and not a.force:
        I.say("REFUSED: tracked edits in %s (%s)" % (a.data_checkout, ", ".join(dirty[:5])))
        return False
    ml.git(a.data_checkout, "checkout", "-q", "--detach", main)
    return True


def stage_data(I, a, main, steps, done_before):
    """--staged: the steps into the clone (staged.py). Returns {before, new, changed, gone, expect} or None (not
    possible: the old way, nothing in the target touched)."""
    say, target = I.say, a.target
    say("\n==== data: %d step(s) from %s into game\\%s (game\\%s stays as it is until they are done)" % (
        len(steps), a.data_checkout, staged.STAGE, target))
    t0 = time.time()
    try:
        expect = staged.clone(staged.lpc(target), staged.lpc(staged.STAGE), os.path.join(I.out, "clone-extras"))
        say("  clone: %d file(s) in %.0f s" % (len(expect), time.time() - t0))
        staged.run_steps(I, steps, a.data_checkout, target, done_before, say, I.stop_check)
    except staged.NotStaged as e:
        say("  NOT STAGED: %s. The old way instead, straight into game\\%s" % (e, target))
        I.summary.append("data: not staged (%s)" % str(e)[:200])
        for s in steps:
            s.rc = s.seconds = s.log = None
        return None
    new, changed, gone = staged.compare(staged.lpc(target), staged.lpc(staged.STAGE), expect)
    say("  ready after %.0f s: %d new, %d changed, %d gone file(s)" % (time.time() - t0, len(new), len(changed), len(gone)))
    return {"new": new, "changed": changed, "gone": gone, "expect": expect, "before": os.path.join(I.out, "before")}


def lpc_changed(I, rec):
    """Before anything is written: is game\\LP2's lpc still what the last install left (gamecopy\\saveguard.py)? Otherwise
    this install would make somebody's accident the new reference."""
    try:
        import saveguard
        changed, note = saveguard.lpc_check(own_install=True)
    except Exception as e:  # noqa: BLE001
        I.say("WARN lpc guard: %s: %s" % (type(e).__name__, e))
        return False
    if note:
        I.say("lpc guard: " + note)
    if not changed:
        return False
    # an install that was killed (not stopped by STOP) wrote files and no reference: those are its own
    started = str((rec.get("in_progress") or {}).get("started") or "").replace("T", " ")
    if started > saveguard.lpc_reference_at():
        I.say("lpc guard: %d file(s) changed since the reference, by the install that began %s and never ended: going on" % (
            len(changed), started))
        return False
    I.say(saveguard.lpc_alarm("before install.py", changed))
    I.say("REFUSED: nothing installed")
    return True


def lpc_reference(I):
    try:
        import saveguard
        n, h = saveguard.lpc_reference("install.py " + I.id)
        I.say("lpc guard: reference written (%d files, %d read)" % (n, h))
    except Exception as e:  # noqa: BLE001
        I.say("WARN lpc guard: no reference written: %s: %s" % (type(e).__name__, e))


def _do(I, a, main, rec, steps, done_before, sc, smoke_why, left_out=()):
    say = I.say
    target = a.target
    res = {"id": I.id, "main": main, "target": target, "started": now()}
    I.untouched = bool(a.staged)     # nothing in the target written yet: its guard reference stays the old one
    # 2
    if not a.no_build:
        I.stop_check("the build")
        say("\n==== build")
        ok, msg = I.build(main)
        say("  " + msg)
        I.summary.append("build main %s: %s" % (main[:7], "ok" if ok else "FAILED"))
        if not ok:
            say("build FAILED: nothing installed")
            I.failed = True
            return summary(I, res, 1)
    st = None
    if a.staged and steps:
        if not data_checkout_ready(I, a, main):
            return summary(I, res, 2)
        st = stage_data(I, a, main, steps, done_before)
    if a.staged and not staged.wait_closed(target, pool.running, say, I.stop_check, a.wait):
        say("REFUSED: game\\%s still runs after %d min: nothing installed" % (target, a.wait))
        return summary(I, res, 2)
    if st:
        d = staged.moved(target, st["new"] + st["changed"] + st["gone"], st["expect"], lambda s: None)
        if d:
            say("REFUSED: %d file(s) of game\\%s changed while the steps ran, not by the game: %s. Nothing installed" % (
                len(d), target, ", ".join(d[:6])))
            I.failed = True
            return summary(I, res, 2)
    I.untouched = False
    t_block = time.time()
    if not a.no_dll:
        I.stop_check("the DLL install")
        if pool.running().get(target):
            say("REFUSED: game\\%s started meanwhile" % target)
            return 2
        ok, msg = I.install_dll()
        say("\n==== DLL: %s" % msg)
        I.summary.append("DLL: %s" % ("installed" if ok else "FAILED: " + msg))
        if not ok:
            I.failed = True
            return summary(I, res, 1)
        rec["dll_main"] = main
        rec["dll_build"] = a.build_dir
        rec["dll_at"] = now()
        save_record(target, rec)
    xch, xprob = getattr(a, "xlive_plan", (False, []))
    if xch and a.xlive:
        I.stop_check("the xlive install")
        say("\n==== xlive")
        if xprob:
            say("  REFUSED: " + "; ".join(xprob))
            I.summary.append("xlive: REFUSED (%s)" % "; ".join(xprob))
            I.failed = True
        elif pool.running().get(target):
            say("  REFUSED: game\\%s started meanwhile" % target)
            I.summary.append("xlive: not installed (game started)")
            I.failed = True
        else:
            os.makedirs(I.out, exist_ok=True)
            dll, msg = xlive_step.build(a.wt, os.path.join(I.out, "xlive-build.log"))
            say("  " + msg)
            ok = bool(dll) and xlive_step.install(target, dll, I.out, say)
            I.summary.append("xlive: %s" % ("installed, save unchanged" if ok else
                                             "FAILED: " + ("see the xlive part above" if dll else msg)))
            if ok:
                rec["xlive_main"] = main
                rec["xlive_at"] = now()
                save_record(target, rec)
            else:
                I.failed = True
    # 4
    if steps:
        if st is None:
            say("\n==== data: %d step(s) from %s" % (len(steps), a.data_checkout))
            if not data_checkout_ready(I, a, main):
                return summary(I, res, 2)
        ip = rec.get("in_progress") if (rec.get("in_progress") or {}).get("main") == main else None
        ip = ip or {"main": main, "started": now(), "done": [], "failed": []}
        rec["in_progress"] = ip
        save_record(target, rec)
        fails = []
        if st is not None:
            if pool.running().get(target):
                say("REFUSED: game\\%s started meanwhile: its data stays as it was" % target)
                return summary(I, res, 2)
            say("\n==== swap into game\\%s" % target)
            try:
                dt = staged.swap(target, st["new"], st["changed"], st["gone"], st["before"], say, st["expect"])
            except OSError as e:
                I.untouched = True      # the guard compares with the old reference next time
                say("  FAILED: %s. The data is as it was%s" % (e, "" if a.no_dll else ", but the DLL is the new one"))
                I.summary.append("data: NOT installed, the swap failed (%s); run install.py again" % str(e)[:200])
                I.failed = True
                return summary(I, res, 1)
            say("  %d file(s) in %.1f s; the old ones are in %s" % (
                len(st["new"]) + len(st["changed"]) + len(st["gone"]), dt, st["before"]))
            I.summary.append("staged: %d new, %d changed, %d gone; game\\%s was busy for %.0f s" % (
                len(st["new"]), len(st["changed"]), len(st["gone"]), target, time.time() - t_block))
            for s in steps:
                if s.key in done_before:
                    continue
                if s.rc == 0:
                    ip["done"].append(s.key)
                else:
                    fails.append({"cmd": s.key, "rc": s.rc, "main": main, "log": s.log})
                    ip["failed"] = fails
            save_record(target, rec)
        for i, s in enumerate(steps if st is None else ()):
            if s.key in done_before:
                say("  %2d. done before: %s" % (i + 1, s.key))
                continue
            I.stop_check("data step %d (%s)" % (i + 1, s.key))
            if pool.running().get(target):
                say("REFUSED: game\\%s started meanwhile: stopping before step %d" % (target, i + 1))
                return summary(I, res, 2)
            rc, last, placed = I.run_step(i, s, a.data_checkout)
            say("  %2d. [%d] %s (%.0f s)%s  %s" % (i + 1, rc, s.key, s.seconds,
                                                  (", %d file(s) put in" % placed) if target != "LP2" else "",
                                                  " | ".join(last)[:160]))
            if rc == 0:
                ip["done"].append(s.key)
            else:
                fails.append({"cmd": s.key, "rc": rc, "main": main, "log": s.log})
                ip["failed"] = fails
            save_record(target, rec)
        res["steps"] = [s.d() for s in steps]
        rec["history"] = (rec.get("history") or []) + [{"at": now(), "main": main, "since": rec.get("data_main"),
                                                        "steps": [s.d() for s in steps], "install": I.id}]
        rec["data_main"] = main
        rec["failed"] = fails + [{"cmd": s.key, "rc": "left out", "main": main} for s in left_out]
        rec.pop("in_progress", None)
        save_record(target, rec)
        nok = sum(1 for s in steps if s.rc == 0 or s.key in done_before)
        I.summary.append("data: %d/%d step(s) ok%s" % (nok, len(steps), ("; FAILED: " + "; ".join(
            "%s (exit %s, %s)" % (f["cmd"], f["rc"], f["log"]) for f in fails)) if fails else ""))
        if fails:
            I.failed = True
    elif not a.no_data:
        rec["data_main"] = main
        rec["failed"] = [{"cmd": s.key, "rc": "left out", "main": main} for s in left_out]
        save_record(target, rec)
        I.summary.append("data: nothing to run since the last install")
    # 5
    if not a.no_relink and target == "LP2":
        I.stop_check("the relink")
        done, skipped = I.relink_all()
        say("\n==== relink: %d copies%s" % (len(done), (": " + ", ".join(done)) if done else ""))
        if skipped:
            say("  skipped: " + ", ".join(skipped))
        I.summary.append("relinked %d idle copies%s" % (len(done), (" (skipped %s)" % ", ".join(
            x.split(" ")[0] for x in skipped)) if skipped else ""))
    # 6
    if smoke_why:
        I.summary.append("smoke: skipped (%s)" % smoke_why)
    else:
        I.stop_check("the smoke")
        import smoke
        os.environ.setdefault("LPC_SLOT_PRIO", "train")   # Pipeline2: the lead's install smoke starts before teammates
        say("\n==== smoke game\\%s" % sc)
        sm = smoke.Smoke(sc, a.build_dir, True, a.stops)
        sm.scenarios = a.scenarios
        sm.claimant = a.claimant
        rc = sm.run()
        sm.res["events"] = sm.events
        os.makedirs(I.out, exist_ok=True)
        jp = os.path.join(I.out, "smoke-%s.json" % sc)
        train._write_json(jp, sm.res)
        say(sm.summary())
        n = len(sm.res.get("stops") or [])
        npass = sum(1 for s in sm.res.get("stops") or [] if s["verdict"] == "PASS")
        I.summary.append("smoke %s: %s %d/%d (%s)" % (sc, sm.res.get("verdict"), npass, n, jp))
        if rc != 0:
            I.failed = True
    return summary(I, res, 1 if I.failed else 0)


def summary(I, res, code):
    res.update(seconds=round(time.time() - I.t0), summary=I.summary, exit=code)
    os.makedirs(I.out, exist_ok=True)
    train._write_json(os.path.join(I.out, "install.json"), res)
    I.say("\n==== install.py: %s in %.0f s (main %s -> game\\%s)" % ("OK" if code == 0 else "NOT OK (exit %d)" % code,
                                                                     time.time() - I.t0, res["main"][:7], res["target"]))
    for l in I.summary:
        I.say("  - " + l)
    I.say("  log: %s" % os.path.join(I.out, "install.log"))
    return code


def _args(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--dry-run", action="store_true", help="print the plan only")
    ap.add_argument("--since", help="data of everything that landed after this commit (default: the record)")
    ap.add_argument("--mark-installed", metavar="SHA", help="record that the target's data is this main's; nothing else")
    ap.add_argument("--no-build", action="store_true")
    ap.add_argument("--no-dll", action="store_true")
    ap.add_argument("--xlive", action="store_true", help="also build + install our xlive.dll when it changed "
                    "(merge\\xlive_step.py; off by default: the lead turns it on)")
    ap.add_argument("--no-data", action="store_true")
    ap.add_argument("--staged", action="store_true", help="convert into game\\%s first and only swap the finished files "
                    "in at the end (merge\\staged.py); Chris can play until then" % staged.STAGE)
    ap.add_argument("--wait", type=int, default=240, metavar="MIN", help="--staged: wait this long for a running game to "
                    "close before the swap (default 240)")
    ap.add_argument("--no-relink", action="store_true")
    ap.add_argument("--no-smoke", action="store_true")
    ap.add_argument("--steps", metavar="REGEX", help="only the data steps whose command matches")
    ap.add_argument("--skip-steps", metavar="REGEX", help="not the data steps whose command matches")
    ap.add_argument("--scenarios", metavar="TAGS", help="the smoke also runs these scenario tags")
    ap.add_argument("--stops", default=None, help="smoke stops (default smoke.py's 5)")
    ap.add_argument("--smoke-copy", default=None, help="default LP2q (test mode: the target)")
    ap.add_argument("--target", default="LP2", help="TEST mode: a claimed copy instead of game\\LP2")
    ap.add_argument("--claimant", help="your name in the target's / smoke copy's CLAIM.txt (test mode)")
    ap.add_argument("--wt", default=LEAD_WT, help="build worktree (default the lead's %s)" % LEAD_WT)
    ap.add_argument("--build-dir", default=None, help="build folder (default <wt>\\dll\\build-inst)")
    ap.add_argument("--data-checkout", default=DATA_CHECKOUT, help="clean checkout the converters run from "
                                                                   "(default %s)" % DATA_CHECKOUT)
    ap.add_argument("--force", action="store_true", help="check out over tracked edits in the build / data checkout")
    ap.add_argument("--keep-data-checkout", action="store_true", help="run the converters from --data-checkout as it "
                    "is (no checkout of main there; tests from a teammate worktree)")
    a = ap.parse_args(argv)
    a.build_dir = a.build_dir or os.path.join(a.wt, "dll", "build-inst")
    if a.smoke_copy is None:
        a.smoke_copy = "LP2q" if a.target == "LP2" else a.target
    if a.stops is None:
        import smoke
        a.stops = smoke.DEFAULT_STOPS
    return a


if __name__ == "__main__":
    sys.exit(run(_args()))
