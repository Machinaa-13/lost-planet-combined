r"""Replays a merge train without a game (Turbo3, 2026-12-22): the real train.py, a made-up game and a made-up clock.

    python work\merge\trainreplay.py [TRAIN_ID ...] [--last N] [--old REV] [--json out.json] [--log DIR]

For each finished train (scratch\merge\train\<id>): the same members in the same order, the scenarios with their real
times and verdicts, the real build / data-step times; once with the train tool of --old (default main) and once with
this folder's. The old replay next to the real time says how good the model is; old against new is what a change to
the rules saves, and whether it drops the same branches. No game, no copy, no queue, no lock, nothing outside a
temporary folder (the train's own files are only read). test_train_rules.py uses the same lab for made-up trains.

How: a small git repo is made in a temp folder (LPC_MERGE_WORK points the merge tools at it), one branch per member
with the member's real scenario files and a placeholder for each other changed file. smoke.Smoke, the builds, the data
steps, the hook scan and the copy pool are replaced; merging, rounds, retries, bisect, drops and the report are
train.py's own code. Time is virtual (VClock): it only moves when every thread waits, so a 30 min train takes seconds
and the result doesn't depend on how busy the PC is.

A verdict comes from rules: {"unit": "scen:x.py" | "stop:lp1 223", "needs": [members], "lacks": [members],
"runs": ["FAIL", ...], "crash": true, "why": text}. A rule applies when all of needs and none of lacks are in the tested
commit; with runs only its first runs have those verdicts (a flake), without it always fails (a regression).
"""
import argparse
import glob
import heapq
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import threading
import time as real_time

HERE = os.path.dirname(os.path.abspath(__file__))
START_S = 26.0          # one copy start: install, boot to gameplay, quit (20261222-135010: 34-35 s with one 8 s stop)
STOP_S = {"lp1 223": 8.0, "lp1 104": 6.0, "lp1 111": 6.0, "dev": 6.0, "lp2 1 1": 45.0}
LIST_S = 14.0           # scenario pick of one commit (depmap) ...
STAGE_S = 8.0           # ... and checkout + staging of its suite (together 22-24 s per prefix in 20261222-135010)


class VClock:
    """Virtual time for every thread of this process: sleep() parks the thread; when no thread runs, the clock jumps to
    the next wake-up. A thread that joins another one counts as parked."""

    def __init__(self):
        self.cv = threading.Condition(threading.Lock())
        self.now, self.running, self.seq, self.heap = 1.7e9, 1, 0, []
        self.t0 = self.now
        T, me = threading.Thread, self
        start, join, run = T.start, T.join, T._bootstrap_inner

        def start_(th):
            me.add(1)
            try:
                start(th)
            except BaseException:
                me.add(-1)
                raise

        def boot(th):
            try:
                run(th)
            finally:
                me.add(-1)

        def join_(th, timeout=None):
            me.add(-1)
            try:
                join(th, timeout)
            finally:
                me.add(1)
        T.start, T.join, T._bootstrap_inner = start_, join_, boot

    def add(self, n):
        with self.cv:
            self.running += n
            self._jump()

    def _jump(self):
        if self.running <= 0 and self.heap:
            self.now = max(self.now, self.heap[0][0])
            while self.heap and self.heap[0][0] <= self.now:
                heapq.heappop(self.heap)[2].append(1)
                self.running += 1
            self.cv.notify_all()

    def sleep(self, s):
        with self.cv:
            self.seq += 1
            woken = []
            heapq.heappush(self.heap, (self.now + max(0.0, s), self.seq, woken))
            self.running -= 1
            self._jump()
            while not woken:
                self.cv.wait()

    def time(self):
        return self.now


def git(repo, *a, **k):
    r = subprocess.run(["git", "-C", repo, "-c", "user.name=lab", "-c", "user.email=lab@example.invalid", "-c",
                        "core.autocrlf=false", "-c", "commit.gpgsign=false"] + list(a), capture_output=True, **k)
    if r.returncode:
        raise RuntimeError("git %s: %s" % (" ".join(a)[:200], r.stderr.decode("utf-8", "replace")[:400]))
    return r.stdout.decode("utf-8", "replace")


def put(root, rel, text):
    p = os.path.join(root, *rel.split("/"))
    os.makedirs(os.path.dirname(p), exist_ok=True)
    with open(p, "w", encoding="utf-8", newline="\n") as f:
        f.write(text)


def wipe(root):
    """rmtree of a lab folder (git's object files are read-only)"""
    def force(fn, p, _):
        try:
            os.chmod(p, 0o700)
            fn(p)
        except OSError:
            pass
    shutil.rmtree(root, onerror=force)


def make_repo(root, spec):
    """<root>\\work: main = the scenarios every tree has; one team/<member> branch each"""
    w = os.path.join(root, "work")
    os.makedirs(w)
    git(root, "init", "-q", "-b", "main", w)
    for f in spec["main_scenarios"]:
        put(w, "scenarios/suite/" + f, spec.get("texts", {}).get("main:" + f, 'TAGS = ("lab",)\n'))
    base = {"dll/build.bat": "rem lab\n", "dll/src/main.cpp": "// main\n", ".gitignore": "scratch/\n__pycache__/\n*.pyc\n",
            "door/door.py": "def call(*a, **k):\n    return {}\n"}
    base.update(spec.get("main_files", {}))
    for f, t in base.items():
        put(w, f, t)
    git(w, "add", "-A")
    git(w, "commit", "-q", "-m", "main")
    claimed = {}
    for m in spec["members"]:
        git(w, "checkout", "-q", "-b", "team/" + m["name"].lower(), "main")
        for f in m["files"]:
            if claimed.setdefault(f, m["name"]) != m["name"] and not m.get("exact"):
                f += "." + m["name"]      # a file two members changed: no made-up conflict
            old = os.path.join(w, *f.split("/"))
            text = m.get("texts", {}).get(f)
            if text is None:
                text = (open(old, encoding="utf-8").read() if os.path.exists(old) else "") + "%s\n" % m["name"]
            put(w, f, text)
        if not m.get("plain"):            # the lab reads who is in a commit from notes\\members\\ (no game run reads notes)
            put(w, "notes/members/" + m["name"], "x\n")
        git(w, "add", "-A")
        git(w, "commit", "-q", "-m", "%s: work" % m["name"])
        m["_sha"] = git(w, "rev-parse", "HEAD").strip()
        if m.get("wip"):                  # a commit after the queue request
            put(w, "notes/members/" + m["wip"], "x\n")
            git(w, "add", "-A")
            git(w, "commit", "-q", "-m", "%s: work in progress" % m["name"])
        git(w, "checkout", "-q", "main")
    return w


def run_lab(spec, tool=None):
    """Runs one train in THIS process (its imports and threading are patched for good: one lab per process).
    tool: a folder with merge\\, gamecopy\\, scenarios\\ (default: this checkout). Returns the result dict."""
    tool = tool or os.path.dirname(HERE)
    root = tempfile.mkdtemp(prefix="trainlab-")
    try:
        w = make_repo(root, spec)
        os.environ["LPC_MERGE_WORK"] = w
        os.environ["GIT_COMMITTER_NAME"] = os.environ["GIT_AUTHOR_NAME"] = "lab"
        os.environ["GIT_COMMITTER_EMAIL"] = os.environ["GIT_AUTHOR_EMAIL"] = "lab@example.invalid"
        sys.path[:0] = [os.path.join(tool, "merge"), os.path.join(tool, "gamecopy"), os.path.join(tool, "scenarios")]
        import mergelib as ml
        import gate
        import hooks
        import smoke
        import train as T
        import run as R
        assert os.path.normcase(T.__file__).startswith(os.path.normcase(tool)), T.__file__
        assert ml.WORK == os.path.normpath(w), ml.WORK
        clock = VClock()
        T.time = clock
        state = {"runs": [], "starts": 0, "hooks": 0, "n": {}, "by": {}, "placed": None}
        lock = threading.Lock()
        inside = {}

        def members_of(commit):
            if commit not in inside:
                inside[commit] = {l.split("/", 2)[2] for l in git(w, "ls-tree", "-r", "--name-only", commit,
                                                                  "notes/members/").splitlines()}
            return inside[commit]

        def verdict(unit, commit, copy):
            have = members_of(commit)
            v, crash, why = "PASS", False, ""
            with lock:
                for i, r in enumerate(spec["rules"]):
                    if r["unit"] != unit or not set(r.get("needs", ())) <= have or set(r.get("lacks", ())) & have:
                        continue
                    k = state["n"][i] = state["n"].get(i, 0) + 1
                    x = "FAIL" if "runs" not in r else r["runs"][k - 1] if k <= len(r["runs"]) else "PASS"
                    if x != "PASS":
                        v, crash, why = x, bool(r.get("crash")), r.get("why", "made up")
                state["runs"].append((round(clock.time() - clock.t0), unit, "+".join(sorted(have)) or "main", copy, v))
            return v, crash, why

        class FakeSmoke:
            def __init__(self, copy, build=None, install=True, stops="", *a, **k):
                self.copy, self.stops = copy, [x for x in stops.split(",") if x]
                self.pull = self.scenarios = self.scenario_files = self.run_context = None
                self.warm = self.light = False
                self.events, self.commit = [], None
                self.res = {"copy": copy, "stops": [], "verdict": "PASS", "crash_files_at_end": [],
                            "started": "2026-01-01T00:00:00"}

            def one(self, f):
                clock.sleep(spec["times"].get(f, 60.0))
                v, _, why = verdict("scen:" + f, self.commit, self.copy)
                return {"scenario": f, "verdict": v, "seconds": spec["times"].get(f, 60.0), "name": why}

            def run(self):
                t = clock.time()
                state["starts"] += 1
                with lock:
                    n = state["by"][self.copy] = state["by"].get(self.copy, 0) + 1
                if n in spec.get("refused_starts", ()) or n in spec.get("refused", {}).get(self.copy, ()):   # n-th start (Turbo3)
                    self.res.update(verdict="REFUSED", reason="refused: already runs (lab)")
                    return 2
                if self.copy in spec.get("broken_copies", []):
                    self.res["reason"] = "start-up failed (lab)"
                    return 2
                clock.sleep(START_S)
                if state["starts"] > spec.get("stop_from", 1 << 30):     # work\\STOP, gone again when the train looks
                    if spec.get("stop_in_level"):
                        sys.exit(3)                                     # smoke.run_stop's check_stop
                    self.res["stops"].append({"stop": "scenarios", "verdict": "STOPPED", "stopped": True, "results": [],
                                              "reasons": ["stopped by work\\STOP"]})
                    self.res.update(verdict="STOPPED", reason="stopped (lab)")
                    return 3
                dead = False
                for x in self.stops:
                    if dead:
                        self.res["stops"].append({"stop": x, "verdict": "FAIL", "reasons": ["not run: the game had ended"]})
                        continue
                    clock.sleep(STOP_S.get(x, 6.0))
                    v, crash, why = verdict("stop:" + x, self.commit, self.copy)
                    s = {"stop": x, "verdict": v, "reasons": [why] if v != "PASS" else [], "crash_files": []}
                    if v != "PASS" and crash:
                        s["crash_files"] = ["crash-lab.txt"]
                        s["reasons"] = ["the game process ended"]
                        self.res["crash_files_at_end"].append("crash-lab.txt")
                        dead = True
                    self.res["stops"].append(s)
                res = []
                if self.pull and not dead:
                    q = R.PullQueue(self.pull, self.copy, self.light)
                    while True:
                        it = q.take()
                        if not it:
                            break
                        r = self.one(it[1])
                        res.append(r)
                        q.done(it[0], r["verdict"])
                elif self.scenario_files and not dead:
                    res = [self.one(f) for f in self.scenario_files]
                if (self.pull or self.scenario_files) and not dead:
                    bad = [r for r in res if r["verdict"] != "PASS"]
                    self.res["stops"].append({"stop": "scenarios", "verdict": "FAIL" if bad else "PASS", "reasons": [],
                                              "results": res, "no_scenarios": not res})
                ok = all(s["verdict"] == "PASS" for s in self.res["stops"])
                if not dead and self.stops and verdict("exit", self.commit, self.copy)[0] != "PASS":
                    self.res["crash_files_at_end"].append("crash-exit.txt")
                    if ok:
                        self.res["exit_crash"], ok = True, False
                self.res.update(verdict="PASS" if ok else "FAIL", seconds=round(clock.time() - t, 1))
                return 0 if ok else 1

            def summary(self):
                return "  lab game %s: %s" % (self.copy, "; ".join("%s %s" % (r["scenario"], r["verdict"]) for s in
                                                                  self.res["stops"] for r in s.get("results") or []) or
                                              "; ".join("%s %s" % (s["stop"], s["verdict"]) for s in self.res["stops"]))

            def preflight(self):
                return None

            def quit(self):
                return "lab"

        smoke.Smoke = FakeSmoke
        smoke.copy_pids = lambda c: []
        gate.chris_playing = lambda: []
        gate.clash_with_main = lambda *a, **k: []
        gate.branch_hook_clashes = lambda *a, **k: []

        def fake_hooks(*a, **k):
            state["hooks"] += 1
            clock.sleep(spec.get("setup_s", 5.0) if state["hooks"] == 1 else 5.0)
            return {"new_sites": [], "changed_sites": [], "flags": []}
        hooks.run = fake_hooks
        hooks.print_report = lambda hr: 0

        def build(checkout, out, split=False, log=None, mp=False, wait=True):
            if wait:
                clock.sleep(spec.get("build_s", 20.0))
            os.makedirs(out, exist_ok=True)
            bad = [m["name"] for m in spec["members"] if m.get("bad_build") and os.path.exists(os.path.join(
                checkout, "notes", "members", m["name"]))]
            if not bad:
                open(os.path.join(out, "dinput8.dll"), "w").close()
            return not bad, spec.get("build_s", 20.0), "error C2059: lab" if bad else "built"
        ml.build = build

        def both(checkout, outs, parallel=False, logs=None, mp=False):
            clock.sleep(spec.get("build2_s", spec.get("build_s", 20.0)))
            return {k: build(checkout, d, wait=False) for k, d in outs.items()}, spec.get("build2_s", 20.0)
        ml.build_both = both

        def stage(checkout):
            clock.sleep(STAGE_S)
            return checkout
        smoke.stage_scenarios = stage

        class Lab(T.Train):
            def acquire_copies(self):
                self.copies = self.copies or list(spec.get("copies", ["LP2p", "LP2q", "LP2m"]))
                return [c for c in self.copies if c not in self.bad_copies]

            def release_copies(self):
                pass

            def copy_data(self, c):
                return 0, 0, 0

            def scenario_list(self, tree, tags, stage_, commit=None):
                key = (tree, tags)
                if key not in self.scen_lists:
                    clock.sleep(LIST_S)
                    have = members_of(commit)
                    self.scen_lists[key] = [f for f in spec["scenarios"] if os.path.exists(os.path.join(
                        stage_ or self.a.wt, "scenarios", "suite", f)) and (not spec.get("picked_by", {}).get(f) or set(
                            spec["picked_by"][f]) & have)]
                return self.scen_lists[key]

            def run_data(self, commit, stage_=None):
                have = members_of(commit)
                if state["placed"] != have:
                    clock.sleep(sum(m.get("data_s", 0.0) for m in spec["members"] if m["name"] in have))
                    state["placed"] = set(have)
                return {}

            def _shard_smoke(self, copy, build_, stops, files, stage_, label, commit=None, data=None, fresh=False):
                sm = FakeSmoke(copy, build_, True, ",".join(stops))
                sm.scenario_files, sm.commit = list(files) or None, commit
                sm.scenarios = label if files else None
                return sm

        T.scenario_durations = lambda: dict(spec["times"])
        old_argv = sys.argv
        sys.argv = ["gate.py", "--train"] + (spec.get("names") or [m["name"] for m in spec["members"]]) + list(
            spec.get("args", []))
        try:
            a = gate._args()
        finally:
            sys.argv = old_argv
        for m in spec["members"]:     # the queue request: tags and steps
            if m.get("unqueued"):
                continue
            T._write_json(os.path.join(T.QUEUE, m["name"].lower() + ".json"), {
                "name": m["name"], "branch": "team/" + m["name"].lower(), "sha": m["_sha"], "requested": "2026-01-01",
                "status": m.get("queue_status", "queued"), "scenarios": m.get("tags", ""), "data": m.get("data", []),
                "manual": m.get("manual", [])})
        a.wt = os.path.join(root, "wt")
        t = Lab(a)
        if spec.get("main_built"):      # main's own build is in the cache (the last train's tip)
            tr = T.tree_of("main")
            for k, d in t.build_dirs(tr).items():
                build(w, d, wait=False)
                t.cache.setdefault(tr, {})["build-" + k] = {"ok": True, "at": "lab", "s": 1}
        try:
            rc = T._run(t)
        except SystemExit as e:
            rc = e.code
        mp = os.path.join(t.out, "merge.ps1")
        return {"rc": rc, "verdict": t.verdict, "total_s": round(clock.time() - clock.t0), "stats": t.stats,
                "members": {m.name: m.status for m in t.members}, "reasons": {m.name: m.reason for m in t.members
                                                                             if m.status != "in"},
                "taken": {m.name: m.sha == next(x["_sha"] for x in spec["members"] if x["name"] == m.name)
                          for m in t.members}, "warnings": t.warns, "flaky": t.flaky, "lane": getattr(t, "lane", None),
                "starts": state["starts"], "stop_notes": getattr(t, "stop_notes", []), "main_fails": sorted(t.main_fails),
                "smoke_cache": [k for v in (T._read_json(T.CACHE, {}) or {}).values() for k, x in v.items()
                                if k.startswith("smoke") and x.get("ok")],
                "runs": state["runs"], "merge_ps1": open(mp, encoding="utf-8").read() if os.path.exists(mp) else "",
                "kept": getattr(t, "kept", []), "flakes_json": (T._read_json(T.FLAKES, {}) or {}).get("scenarios", {}), "log": t.log}
    finally:
        os.chdir(HERE)
        wipe(root)


def run_one(spec, tool=None, timeout=240):
    """run_lab in its own hidden process; its result, or {"error": text}"""
    p = subprocess.Popen([sys.executable, "-X", "utf8", os.path.abspath(__file__), "--child"] + (["--tool", tool] if tool
                         else []), stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                         creationflags=0x08004000 if os.name == "nt" else 0)   # no window, BELOW_NORMAL: many of these at
    #                                     once must not starve a running game (smoke.steady_rate)
    try:
        out = p.communicate(json.dumps(spec).encode("utf-8"), timeout=timeout)[0].decode("utf-8", "replace")
    except subprocess.TimeoutExpired:
        p.kill()
        return {"error": "timed out after %d s: %s" % (timeout, p.communicate()[0].decode("utf-8", "replace")[-1500:])}
    m = re.search(r"^@@RESULT (.*)$", out, re.M)
    return json.loads(m.group(1)) if m else {"error": "the lab died:\n" + out[-3000:]}


def run_all(jobs, width=10):
    """[(spec, tool folder or None)] -> [result], width processes at a time"""
    from concurrent.futures import ThreadPoolExecutor
    with ThreadPoolExecutor(width) as ex:
        return list(ex.map(lambda j: run_one(*j), jobs))


# ---------------------------------------------------------------- recorded trains
def tool_of(rev, repo):
    """The merge tools of another commit in a temp folder (what they import: merge, gamecopy, scenarios\\*.py)"""
    d = tempfile.mkdtemp(prefix="traintool-")
    tar = os.path.join(d, "t.tar")
    more = [f for f in ("scenarios/pcload.py",) if git(repo, "ls-tree", "--name-only", rev, "--", f)]   # run.py needs it since 12-24
    git(repo, "archive", "-o", tar, rev, "merge", "gamecopy", "scenarios/run.py", "scenarios/depmap.py",
        "scenarios/lib.py", *more)
    import tarfile
    with tarfile.open(tar) as f:
        f.extractall(d, filter="data")
    os.remove(tar)
    return d


def recorded(tid):
    """The spec of a finished train, from its folder, its log (scratch\\train-*.log) and the member branches"""
    import mergelib as ml
    import trainstats as ts
    d = os.path.join(ts.TRAIN_DIR, tid)
    tj = ts._j(os.path.join(d, "train.json"))
    ph = ts.train_phases(tid)
    log = ""
    for p in sorted(glob.glob(os.path.join(ml.WORK, "scratch", "train-*.log")), key=os.path.getmtime, reverse=True):
        t = open(p, encoding="utf-8", errors="replace").read()
        if "merge train %s:" % tid in t:
            log = t
            break
    if not log:
        raise RuntimeError("no log of train %s in scratch\\train-*.log" % tid)
    main = tj["main"]

    def show(rev, f):
        rc, out, _ = ml.git_rc(ml.WORK, "show", "%s:%s" % (rev, f))
        return out if rc == 0 else None
    spec = {"id": tid, "members": [], "rules": [], "times": {}, "texts": {}, "copies": tj.get("copies") or ["LP2p"],
            "main_built": True}
    results = []          # (start, order, unit, tree, verdict, copy, why)
    for kind in ("smoke", "retry"):
        for p in glob.glob(os.path.join(d, kind + "-*.json")):
            m = re.match(r"(?:smoke|retry)-\w+-([0-9a-f]+)-", os.path.basename(p))
            sj = ts._j(p, {}) or {}
            for st in sj.get("stops", []):
                if st.get("stop") == "scenarios":
                    for i, r in enumerate(ts._scen_json(st).get("results") or st.get("results") or []):
                        spec["times"].setdefault(r["scenario"], float(r.get("seconds") or 0) + float(
                            (r.get("settle") or {}).get("waited_s") or 0) + 1.0)
                        results.append((sj["started"], i, "scen:" + r["scenario"], m.group(1), r["verdict"], sj["copy"],
                                        r.get("name") or ""))
                else:
                    results.append((sj["started"], -1, "stop:" + st["stop"], m.group(1), st["verdict"], sj["copy"],
                                    "; ".join(st.get("reasons") or [])))
    results.sort()
    if not results:
        raise RuntimeError("train %s ran no game" % tid)
    tip = results[0][3]
    seen = sorted({r[2][5:] for r in results if r[2].startswith("scen:")})
    spec["scenarios"] = seen
    two = [float(x) for x in re.findall(r"both at once, cl /MP: (\d+) s wall", log)]
    spec["build2_s"] = two[0] if two else 20.0
    one = [float(x) for x in re.findall(r"build default of \w+: ok in (\d+) s\n(?!  build split)", log)]
    spec["build_s"] = one[0] if one else 15.0
    part = log.split("install steps of", 1)[1].split("in one queue", 1)[0] if "install steps of" in log else ""
    data = {}             # data steps: seconds per member, from the tip's first plan
    for br, sec in re.findall(r"step \d+/\d+ \(team/([^,)]+)[^)]*\): .*? -> exit \S+ in (\d+) s", part):
        data[br] = data.get(br, 0.0) + float(sec) + 1.0
    names = [m["name"] for m in tj["members"]]
    for m in tj["members"]:               # 20261224-145113: two branches of one teammate (Squad7): the branch names tell them apart
        if names.count(m["name"]) > 1:
            m["name"] = m["branch"][5:].capitalize()
    for m in tj["members"]:
        rc, out, _ = ml.git_rc(ml.WORK, "diff", "--name-only", "--no-renames", "%s...%s" % (main, m["sha"]))
        fs = [f for f in out.splitlines() if f]
        texts = {f: show(m["sha"], f) for f in fs if f.startswith("scenarios/suite/")}
        # (the train runs these for real; a placeholder line in one failed and dropped Flakes in the replay of 20261224-145113)
        texts.update({f: "print('ok')\n" for f in fs if re.match(r"merge/test_\w+\.py$", f)})
        spec["members"].append({"name": m["name"], "files": fs, "texts": {k: v for k, v in texts.items() if v is not None},
                                "tags": m.get("scenarios") or "", "data": m.get("data") or [], "manual": m.get("manual") or [],
                                "data_s": data.get(m["branch"][5:], 0.0)})
    spec["main_scenarios"] = [f for f in seen if show(main, "scenarios/suite/" + f) is not None]
    for f in spec["main_scenarios"]:
        spec["texts"]["main:" + f] = show(main, "scenarios/suite/" + f)
    spec["setup_s"] = max(5.0, ph["setup_s"] - (spec["build2_s"] + sum(data.values()) + LIST_S + STAGE_S))
    # verdicts: failed every time on a tree = a regression that needs the member the train dropped for it (nobody: it
    # fails everywhere); passed once on the same tree, or a stop the old tool ran once = a flake
    by = {}
    for r in results:
        by.setdefault((r[2], r[3]), []).append(r)
    hard = set()
    for (unit, tree), rs in sorted(by.items(), key=lambda x: x[1][0][0]):
        if all(r[4] == "PASS" for r in rs) or unit in hard:
            continue
        rule = {"unit": unit, "why": rs[0][6][:100]}
        culprit = [m["name"] for m in tj["members"] if m["status"] == "dropped" and unit[5:] in m["reason"]]
        if any(r[4] == "PASS" for r in rs) or (unit.startswith("stop:") and len(rs) == 1):
            old = next((r for r in spec["rules"] if r["unit"] == unit and "runs" in r), None)
            if old:               # flaky on a later tip too: its runs there come after these
                old["runs"] += [r[4] for r in rs]
                continue
            rule["runs"] = [r[4] for r in rs]
            rule["guess"] = "PASS" not in [r[4] for r in rs]      # ran once only: flake or fault isn't known
            rule["culprit"] = culprit[:1]
        else:
            hard.add(unit)
            rule["needs"] = culprit[:1]
        spec["rules"].append(rule)
    spec["real"] = {"seconds": tj["seconds"], "members": {m["name"]: m["status"] for m in tj["members"]}, "tip": tip,
                    "retries": tj["stats"].get("retries"), "bisect_steps": tj["stats"].get("bisect_steps")}
    return spec


def variants(spec):
    """A train with a failure that ran only once is replayed both ways: as a bad reading, and as the dropped member's
    real fault"""
    out = [(spec["id"], spec)]
    if any(r.get("guess") for r in spec["rules"]):
        s2 = json.loads(json.dumps(spec))
        for r in s2["rules"]:
            if r.get("guess"):
                r.pop("runs")
                r["needs"] = r["culprit"]
        out = [(spec["id"] + " (bad reading)", spec), (spec["id"] + " (real fault)", s2)]
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("ids", nargs="*")
    ap.add_argument("--last", type=int, default=12)
    ap.add_argument("--old", default="main", help="the train tool to compare with (a commit)")
    ap.add_argument("--json")
    ap.add_argument("--log", metavar="DIR", help="write both replays' train logs here")
    ap.add_argument("--child", action="store_true", help=argparse.SUPPRESS)
    ap.add_argument("--tool", help=argparse.SUPPRESS)
    a = ap.parse_args()
    if a.child:
        r = run_lab(json.loads(sys.stdin.buffer.read().decode("utf-8")), a.tool)
        print("\n@@RESULT " + json.dumps(r, default=str))
        return 0
    sys.path.insert(0, HERE)
    import mergelib as ml
    import trainstats as ts
    ids = a.ids
    if not ids:
        ids = [x for x in sorted(os.listdir(ts.TRAIN_DIR), reverse=True) if re.match(r"\d{8}-\d{6}$", x)]
        ids = [x for x in ids if glob.glob(os.path.join(ts.TRAIN_DIR, x, "smoke-*.json")) and (ts._j(os.path.join(
            ts.TRAIN_DIR, x, "train.json")) or {}).get("verdict")][:a.last]
    t0 = real_time.time()
    specs = []
    for x in ids:
        try:
            specs += variants(recorded(x))
        except Exception as e:  # noqa: BLE001
            print("train %s left out: %s" % (x, e))
    old = tool_of(a.old, ml.WORK)
    try:
        rs = run_all([(s, old) for _, s in specs] + [(s, None) for _, s in specs])
    finally:
        shutil.rmtree(old, ignore_errors=True)
    rows = []
    print("%-30s %7s %7s %7s   %-8s %s" % ("train", "real s", "old s", "new s", "starts", "dropped: real / old tool / "
                                          "new tool"))
    for (name, s), o, n in zip(specs, rs[:len(specs)], rs[len(specs):]):
        if "error" in o or "error" in n:
            print("%-30s FAILED: %s" % (name, (o.get("error") or n.get("error"))[-900:]))
            continue
        dr = [",".join(k for k, v in x["members"].items() if v == "dropped") or "-" for x in (s["real"], o, n)]
        print("%-30s %7.0f %7.0f %7.0f   %2d > %-3d %s" % (name, s["real"]["seconds"], o["total_s"], n["total_s"],
                                                          o["starts"], n["starts"], " / ".join(dr)))
        rows.append({"id": name, "real": s["real"], "rules": s["rules"], "old": {k: v for k, v in o.items() if k != "log"},
                     "new": {k: v for k, v in n.items() if k != "log"}})
        if a.log:
            os.makedirs(a.log, exist_ok=True)
            for nm, x in (("old", o), ("new", n)):
                with open(os.path.join(a.log, "%s-%s.log" % (re.sub(r"\W+", "-", name), nm)), "w", encoding="utf-8") as f:
                    f.write("\n".join(x["log"]) + "\n\nruns:\n" + "\n".join(map(str, x["runs"])))
    one = [r for r in rows if "(real fault)" not in r["id"]]
    print("%-30s %7.0f %7.0f %7.0f   (%d trains%s; replayed in %.0f s)" % (
        "sum", sum(r["real"]["seconds"] for r in one), sum(r["old"]["total_s"] for r in one), sum(
            r["new"]["total_s"] for r in one), len(one), ", without the 'real fault' variants" if len(one) < len(rows) else "",
        real_time.time() - t0))
    if a.json:
        with open(a.json, "w", encoding="utf-8") as f:
            json.dump(rows, f, indent=1)
    return 0


if __name__ == "__main__":
    sys.exit(main())
