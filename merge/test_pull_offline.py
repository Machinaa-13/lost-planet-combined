"""Turbo2: offline test of train.run_pulled / retry_pulled with fake copies, no game (python work/merge/test_pull_offline.py).
Durations scaled 1/200; one copy wedges after its 3rd scenario, one scenario fails once (flake), one fails twice, one quarantined fails."""
import argparse
import os
import sys
import tempfile
import threading
import time

W = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(W, "merge"))
sys.path.insert(0, os.path.join(W, "scenarios"))
import trainreplay as L  # noqa: E402
LAB = tempfile.mkdtemp(prefix="turbo2-lab-")      # Turbo3: its own repo, never the real scratch\\merge or flakes.json
os.environ["LPC_MERGE_WORK"] = L.make_repo(LAB, {"main_scenarios": [], "members": []})
import train as T  # noqa: E402
import run as R  # noqa: E402

SCALE = 1 / 200.0
DUR = {"a.py": 500, "b.py": 400, "c.py": 300, "d.py": 200, "e.py": 150, "f.py": 120, "g.py": 100, "h.py": 90,
       "i.py": 80, "j.py": 60, "k.py": 50, "l.py": 40, "m.py": 30, "n.py": 20}
FLAKE = {"e.py"}       # fails the first time
HARD = {"h.py"}        # always fails
QUAR = {"m.py"}        # quarantined, fails
MAINF = {"k.py"}       # fails on main too (flaketrack.known_failing)
lock = threading.Lock()
seen = {}
starts = {}


class FakeSmoke:
    def __init__(self, copy, files, train, fresh):
        self.copy, self.files, self.t = copy, files, train
        self.pull = None
        self.light = False
        self.run_context = None
        self.stops = []
        self.scenarios = None
        self.warm = False
        self.events = []
        self.res = {"copy": copy, "stops": [], "verdict": "PASS"}

    def run(self):
        with lock:
            starts[self.copy] = starts.get(self.copy, 0) + 1
            n_start = starts[self.copy]
        time.sleep(20 * SCALE)   # boot
        for st in self.stops:
            self.res["stops"].append({"stop": st, "verdict": "PASS", "reasons": []})
        results = []
        wedged = None
        if self.pull:
            q = R.PullQueue(self.pull, self.copy, self.light)
            done = 0
            while True:
                t = q.take()
                if not t:
                    break
                item, f = t
                time.sleep(DUR.get(f, 60) * SCALE)
                with lock:
                    seen[f] = seen.get(f, 0) + 1
                    k = seen[f]
                v = "FAIL" if (f in HARD or f in QUAR or f in MAINF or (f in FLAKE and k == 1)) else "PASS"
                if self.copy == "C1" and n_start == 1 and done == 2:
                    v, wedged = "ERROR", {"after": f, "why": "no game updates (fake)"}
                results.append({"scenario": f, "verdict": v, "seconds": DUR.get(f, 60)})
                q.done(item, v)
                done += 1
                if wedged:
                    break
        elif self.files:
            for f in self.files:
                time.sleep(DUR.get(f, 60) * SCALE)
                with lock:
                    seen[f] = seen.get(f, 0) + 1
                v = "FAIL" if f in HARD else "PASS"
                results.append({"scenario": f, "verdict": v, "seconds": DUR.get(f, 60)})
        if self.pull or self.files:
            st = {"stop": "scenarios", "verdict": "PASS" if all(r["verdict"] == "PASS" for r in results) else "FAIL",
                  "reasons": [], "results": results}
            if wedged:
                st["wedged"] = wedged
            self.res["stops"].append(st)
        return 0 if all(s["verdict"] == "PASS" for s in self.res["stops"]) else 1

    def summary(self):
        return "  fake smoke %s: %s" % (self.copy, [(r["scenario"], r["verdict"]) for s in self.res["stops"]
                                                   for r in s.get("results") or []])

    def quit(self):
        pass


def main():
    out = tempfile.mkdtemp(prefix="turbo2-pull-")
    T.record_flake = lambda *a, **k: None
    a = argparse.Namespace(base="main", copy="C0", shards=3, light_shards=0, static_shards=False, no_retry=False,
                           no_quarantine=True, warm=False, stops="lp1 223", no_unit_cache=True)
    t = T.Train.__new__(T.Train)
    T.Train.__init__(t, a)
    import shutil
    shutil.rmtree(t.out, ignore_errors=True)
    t.out = out
    t.quarantine = set(QUAR)
    t.known_main = {f: {"since": "test", "ctx": "test"} for f in MAINF}
    t.copies = ["C0", "C1", "C2"]
    t.acquire_copies = lambda: [c for c in t.copies if c not in t.bad_copies]
    t.durations = {f: float(d) for f, d in DUR.items()}
    t._shard_smoke = lambda copy, build, stops, files, stage, label, commit=None, data=None, fresh=False: \
        _mk(copy, stops, files, t, fresh)
    t.build_dirs = lambda tree: {"default": out}
    t0 = time.time()
    t.run_pulled("deadbeef" * 5, "default", "tree" * 10, "", out, ["lp1 223"], sorted(DUR), "test")
    wall = time.time() - t0
    fails = sorted(k[3] for k, v in t.unit.items() if not v[0])
    print("wall %.1f s (scaled 1/200 -> %.0f s); total work %d s / 3 copies = %.0f s" % (
        wall, wall / SCALE, sum(DUR.values()), sum(DUR.values()) / 3.0))
    print("starts per copy:", starts)
    print("fails:", fails)
    print("flaky:", t.flaky)
    print("quarantine hits:", t.quarantine_hits)
    print("runs per scenario:", seen)
    print("phases:", [(p["name"], p.get("s")) for p in t.phases])
    left = [f for f in os.listdir([d for d in [os.path.join(out, x) for x in os.listdir(out)] if os.path.isdir(d)][0])
            if not f.endswith(".done")]
    print("left in queue:", left)
    assert set(fails) - t.main_fails == {"scen:h.py"}, fails   # k.py counts as main's (check_smoke subtracts it)
    assert "scen:e.py" not in fails   # the flake passed on its retry (fake timing decides which copy it ran on)
    assert t.quarantine_hits == ["m.py"]
    assert "scen:k.py" in t.main_fails and seen["k.py"] == 1, (t.main_fails, seen)
    assert starts["C1"] >= 2, starts   # its wedge restart (+ any retries it pulled)
    assert not left
    L.wipe(LAB)
    L.wipe(out)
    print("OK")


def _mk(copy, stops, files, t, fresh):
    s = FakeSmoke(copy, files, t, fresh)
    s.stops = list(stops)
    return s


if __name__ == "__main__":
    sys.path.append(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "lp1-port"))
    import safeargs
    safeargs.check(__doc__)
    main()
