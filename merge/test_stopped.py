r"""Turbo3 2026-12-25: what work\STOP cut off is never a pass, and a failure's details are there at once
(python work\merge\test_stopped.py; no game, ~20 s).

1. the real scenarios\run.py through the real smoke.py, with a made-up game: STOP before the first scenario, after the
   first, after the last; a STOP next to work\ for a runner of another tree; an empty queue; a failure's own file is there
   while the run still goes on.
2. made-up trains (trainreplay.py): a smoke ended by a STOP file that is gone again: exit 3, nothing dropped, nothing cached.
"""
import json
import os
import shutil
import sys
import tempfile
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.append(os.path.join(HERE, "..", "lp1-port"))
import safeargs  # noqa: E402
import trainreplay as L  # noqa: E402
import test_train_rules as TR  # noqa: E402

# the runner under test: the real run.py, its game calls replaced. Scenario x<n>.py; "bad" in the name = FAIL
STUB = r'''
import os, sys, time
sys.path.insert(0, %(scen)r)
import run as R
root = %(root)r
R.ROOT = R.lib.ROOT = root
R.WORK = os.path.join(root, %(tree)r)
R.HISTORY = os.path.join(root, "history.jsonl")
R.door_up = lambda c: True
R.scene_of = lambda c, a: "game"
R.off_the_game = lambda s: False
R.screen_left = lambda c, a: ""
R.hang_files = lambda c: set()
R.copy_health = lambda *a: None
def one(p, copy, agent, speed=1.0):
    f = os.path.basename(p)
    with open(os.path.join(root, "ran.txt"), "a") as h: h.write(f + "\n")
    with open(os.path.join(root, "game", copy, "LPC.log"), "a") as h: h.write("line of " + f + "\n")
    if "stop" in f: open(os.path.join(root, "work", "STOP"), "w").close()
    if "slow" in f:
        t = time.time()
        while not os.path.exists(os.path.join(root, "go")) and time.time() - t < 20: time.sleep(0.05)
    bad = "bad" in f
    return {"scenario": f, "name": f, "verdict": "FAIL" if bad else "PASS", "error": "", "seconds": 1.0,
            "checks": [{"name": "c", "ok": not bad, "got": 7}], "numbers": {"n": 3}}
R.run_one = one
sys.exit(R.main())
'''


class Rig:
    def __init__(self, names, tree="stage"):
        self.root = tempfile.mkdtemp(prefix="stoplab-")
        self.base = os.path.join(self.root, tree)
        suite = os.path.join(self.base, "scenarios", "suite")
        for d in (suite, os.path.join(self.root, "work"), os.path.join(self.root, "game", "LP2x")):
            os.makedirs(d, exist_ok=True)
        for n in names:
            open(os.path.join(suite, n), "w").write('NAME = "x"\nTAGS = ()\ndef run(s):\n    pass\n')
        with open(os.path.join(self.root, "game", "LP2x", "LPC.log"), "w") as f:
            f.write("before\n")
        open(os.path.join(self.base, "scenarios", "run.py"), "w").write(STUB % {
            "scen": os.path.join(os.path.dirname(HERE), "scenarios"), "root": self.root, "tree": tree})
        self.names, self.said = names, []

    def stop(self):
        open(os.path.join(self.root, "work", "STOP"), "w").close()

    def ran(self):
        p = os.path.join(self.root, "ran.txt")
        return open(p).read().split() if os.path.exists(p) else []

    def go(self, pull=False):
        """smoke.py's scenario stop + verdict: (its result, exit code, verdict)"""
        import smoke
        smoke.ml.SCRATCH = self.root
        sm = smoke.Smoke("LP2x", None, False, "")
        sm.say = self.said.append
        sm.scenario_stage, sm.scenario_tree, sm.scenarios = self.base, self.base, "x"
        sm.failed_dir = os.path.join(self.root, "failed")
        if pull:
            q = os.path.join(self.root, "q")
            os.makedirs(q, exist_ok=True)
            for i, n in enumerate(self.names if pull is True else ()):
                open(os.path.join(q, "%04d_v_%s.todo" % (i, n)), "w").close()
            sm.pull = q
        else:
            sm.scenario_files = self.names
        r = sm.run_scenarios("x")
        sm.res["stops"] = [r]
        rc = sm.judge(r["verdict"] == "PASS")
        return r, rc, sm.res["verdict"]

    def close(self):
        shutil.rmtree(self.root, ignore_errors=True)


def runner_cases():
    out = []

    def case(name, names, want, pre=None, pull=False, ran=None, more=None):
        g = Rig(names)
        try:
            if pre:
                pre(g)
            r, rc, v = g.go(pull)
            bad = []
            if (rc, v) != want:
                bad.append("exit %s %s, wanted %s; %s" % (rc, v, want, r))
            if ran is not None and g.ran() != ran:
                bad.append("ran %s, not %s" % (g.ran(), ran))
            bad += [b for b in (more(g, r) if more else []) if b]
            out.append((name, bad))
        finally:
            g.close()
    case("all pass", ["x1.py", "x2.py"], (0, "PASS"), ran=["x1.py", "x2.py"])
    case("STOP before the first", ["x1.py", "x2.py"], (3, "STOPPED"), Rig.stop, ran=[], more=lambda g, r: [
        r["stopped"] != ["x1.py", "x2.py"] and "not_run %s" % r["stopped"], r["verdict"] != "STOPPED" and r["verdict"]])
    case("STOP before the first, queue", ["x1.py", "x2.py"], (3, "STOPPED"), Rig.stop, pull=True, ran=[], more=lambda g, r: [
        r.get("no_scenarios") and "called 'no scenarios'",
        len([f for f in os.listdir(os.path.join(g.root, "q")) if f.endswith(".todo")]) != 2 and "the queue lost items"])
    case("STOP after the first", ["x1stop.py", "x2.py"], (3, "STOPPED"), ran=["x1stop.py"], more=lambda g, r: [
        r["stopped"] != ["x2.py"] and "not_run %s" % r["stopped"], r["ran"] != ["x1stop.py"] and "ran %s" % r["ran"]])
    case("STOP after the last", ["x1.py", "x2stop.py"], (0, "PASS"), ran=["x1.py", "x2stop.py"])
    case("STOP after a failure", ["x1bad.py", "x2stop.py", "x3.py"], (3, "STOPPED"), more=lambda g, r: [
        [x["scenario"] for x in r["failed"]] != ["x1bad.py"] and "the failure is gone", r["verdict"] != "FAIL" and r["verdict"]])
    case("the queue is empty", ["x1.py"], (0, "PASS"), pull="empty", ran=[], more=lambda g, r: [
        not r.get("no_scenarios") and "not marked 'no scenarios'"])

    seen = {}

    def watch(g):
        def look():
            d, t = os.path.join(g.root, "failed"), time.time()
            while time.time() - t < 15:
                j = [f for f in (os.listdir(d) if os.path.isdir(d) else []) if f.endswith(".json")]
                if j and [s for s in g.said if "x1bad.py" in s]:
                    seen["json"] = json.load(open(os.path.join(d, j[0]), encoding="utf-8"))
                    seen["log"] = open(os.path.join(d, j[0][:-5] + ".log")).read()
                    seen["ran"] = g.ran()
                    seen["whole"] = [f for f in os.listdir(g.root) if f.startswith("scenarios-")]
                    break
                time.sleep(0.05)
            open(os.path.join(g.root, "go"), "w").close()
        threading.Thread(target=look, daemon=True).start()
    case("details at once", ["x1bad.py", "x2slow.py"], (1, "FAIL"), watch, more=lambda g, r: [
        not seen and "no file while the run went on", seen and seen["whole"] and "the whole run had already ended",
        seen and seen["json"]["checks"][0]["got"] != 7 and "the checks aren't in it",
        seen and seen["json"]["copy"] != "LP2x" and "no copy in it",
        seen and seen["log"].split() != "line of x1bad.py".split() and "log: %r" % seen["log"],
        len([f for f in os.listdir(os.path.join(g.root, "failed")) if f.endswith(".json")]) != 1 and "not one file"])
    return out


def train_cases():
    left = lambda r: [  # noqa: E731
        r["rc"] != 3 and "exit %s, not 3" % r["rc"], TR.dropped(r) and "dropped %s" % TR.dropped(r),
        r["smoke_cache"] and "cached as passed: %s" % r["smoke_cache"], "PASS" in str(r["verdict"]) and r["verdict"],
        r["merge_ps1"] and "wrote a merge.ps1"]
    flake = [{"unit": "scen:b.py", "runs": ["FAIL"]}]
    cases = {
        "STOP in the round": (TR.spec(TR.THREE(), stop_from=0), left),
        "STOP in one copy of the round": (TR.spec(TR.THREE(), stop_from=2), left),
        "STOP at a level stop": (TR.spec(TR.THREE(), stop_from=0, stop_in_level=True), left),
        "STOP in the retry": (TR.spec(TR.THREE(), flake, stop_from=3), left),
        "STOP in the round, fixed shards": (TR.spec(TR.THREE(), stop_from=0, args=["--static-shards"]), left),
        "no STOP": (TR.spec(TR.THREE(), flake), lambda r: [r["rc"] and "exit %s" % r["rc"], not r["smoke_cache"] and
                                                         "the pass isn't cached"]),
    }
    out = []
    for (n, (_, check)), r in zip(cases.items(), L.run_all([(s, None) for s, _ in cases.values()], width=6)):
        out.append((n, [r["error"][-1200:]] if "error" in r else [b for b in check(r) if b]))
    return out


def main():
    safeargs.check(__doc__)
    t0, failed = time.time(), 0
    rows = runner_cases() + train_cases()
    for n, bad in rows:
        failed += bool(bad)
        print("%-6s %-34s %s" % ("FAIL" if bad else "ok", n, "; ".join(map(str, bad))))
    print("%d case(s), %d failed, %.0f s" % (len(rows), failed, time.time() - t0))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
