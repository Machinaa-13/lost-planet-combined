r"""A train's smoke phase on spare copies, old scheduler vs new (Turbo2, 2026-12-02): the numbers behind
notes\tools\turbo2.md.

    python work\merge\trainbench.py --mode static|pulled --copies 2 [--from-train ID] [--sample N] [--wedge S]
                                    [--light-shards K] [--commit main] [--json out.json]

Runs ONE smoke round + its retries of a real train's scenario set (--from-train: the scenarios its first round ran;
--sample N: N of them, spread over the duration range, longest kept) on the commit's build (main by default: no
member data steps, the copies on game\LP2's data), with:
  static = Pipeline's fixed shards (balanced by past medians) + retry batches (train.py --static-shards)
  pulled = Turbo2's shared queue + wedge hand-back + pulled retries (+ --light-shards light copies)
--wedge S: S seconds into the round, the first copy's game process is suspended (a hung copy, as LP2k at 17:12 in
train 20261202-154834) to show what each scheduler does with it.
Isolated like a speculation: its own worktree (scratch\merge\wt-bench), scenario stage, claim name (merge-bench),
copies from the pool (never LP2p / LP2q / the running train's), no queue / gate results / refs written, no slot
reservation. Result: phases + wall times into --json (default work\scratch\turbo2\bench-<mode>-<time>.json).
"""
import argparse
import ctypes
import datetime
import json
import os
import random
import sys
import threading
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "gamecopy"))
import mergelib as ml  # noqa: E402
import train as T  # noqa: E402


def scenario_set(tid, sample, seed=7):
    import trainstats
    o = trainstats.train_phases(tid)
    if not o["rounds"]:
        raise SystemExit("train %s has no smoke round" % tid)
    durs = o["rounds"][0]["durations"]
    files = sorted(durs, key=lambda f: -durs[f])
    if sample and sample < len(files):
        rnd = random.Random(seed)
        keep = files[:max(1, sample // 6)]   # the longest ones stay (they decide the tails)
        rest = files[len(keep):]
        keep += sorted(rnd.sample(rest, sample - len(keep)), key=lambda f: -durs[f])
        files = keep
    return files, {f: durs[f] for f in files}


def suspend(pid):
    """A hung copy as LP2k was at 17:12 in train 20261202-154834: the GAME thread stops (no updates, warps never
    finish), the door's pipe threads still answer. Suspends the process's main thread (its oldest thread)."""
    import ctypes.wintypes as wt
    k32 = ctypes.windll.kernel32

    class TE(ctypes.Structure):
        _fields_ = [("dwSize", wt.DWORD), ("cntUsage", wt.DWORD), ("th32ThreadID", wt.DWORD),
                    ("th32OwnerProcessID", wt.DWORD), ("tpBasePri", ctypes.c_long), ("tpDeltaPri", ctypes.c_long),
                    ("dwFlags", wt.DWORD)]
    snap = k32.CreateToolhelp32Snapshot(0x4, 0)   # TH32CS_SNAPTHREAD
    te = TE()
    te.dwSize = ctypes.sizeof(TE)
    best = None
    ok = k32.Thread32First(snap, ctypes.byref(te))
    while ok:
        if te.th32OwnerProcessID == pid:
            h = k32.OpenThread(0x0040 | 0x0002, False, te.th32ThreadID)   # QUERY_INFORMATION | SUSPEND_RESUME
            if h:
                c, e, kk, u = wt.FILETIME(), wt.FILETIME(), wt.FILETIME(), wt.FILETIME()
                if k32.GetThreadTimes(h, ctypes.byref(c), ctypes.byref(e), ctypes.byref(kk), ctypes.byref(u)):
                    t = (c.dwHighDateTime << 32) | c.dwLowDateTime
                    if best is None or t < best[0]:
                        best = (t, te.th32ThreadID)
                k32.CloseHandle(h)
        ok = k32.Thread32Next(snap, ctypes.byref(te))
    k32.CloseHandle(snap)
    if not best:
        return False
    h = k32.OpenThread(0x0002, False, best[1])
    r = k32.SuspendThread(h) if h else -1
    if h:
        k32.CloseHandle(h)
    return r != -1 and r != 0xFFFFFFFF


def fake_low(smoke):
    n = {"stop": 0, "status": 0}
    stop, call = smoke.Smoke.run_stop, smoke.Smoke.call

    def run_stop(self, name, *a, **k):
        n["stop"] += 1
        me = n["stop"]
        self._fake = me == 2
        r = stop(self, name, *a, **k)
        self._fake = False
        if me == 1:
            r["reasons"].append("render fps 2.9 (< 10) (made up by trainbench --fake-low)")
            r["verdict"] = "FAIL"
        return r

    def call_(self, *a, **k):
        r = call(self, *a, **k)
        waiting, self._last = getattr(self, "_last", None) == ("read", "player"), a[:2]   # run_stop's wait for the player
        if getattr(self, "_fake", False) and a[:1] == ("status",) and not waiting and "render_fps" in r:
            self._fake = False
            r = dict(r, render_fps=2.9, game_updates_per_s=2.9)
        return r
    smoke.Smoke.run_stop, smoke.Smoke.call = run_stop, call_


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--mode", choices=("static", "pulled"), required=True)
    ap.add_argument("--copies", type=int, default=2)
    ap.add_argument("--light-shards", type=int, default=0)
    ap.add_argument("--from-train", default="20261202-154834")
    ap.add_argument("--sample", type=int, default=0)
    ap.add_argument("--only", help="comma list of scenario files instead of --from-train")
    ap.add_argument("--commit", default="main")
    ap.add_argument("--wedge", type=float, default=0.0)
    ap.add_argument("--no-retry", action="store_true")
    ap.add_argument("--fake-low", action="store_true", help="Turbo3: the first run of the level stop gets a made-up FAIL "
                    "(so it is retried), the next one a made-up first reading of 2.9 fps (so it is measured again); then "
                    "both named failures once more the way a bisect does (run_twins)")
    ap.add_argument("--json")
    a = ap.parse_args()
    import pool
    import smoke
    import steps
    import gate
    T.CLAIMANT = "merge-bench"
    T.SHARD_COPIES = ()
    T._queue_done = lambda branch: None
    T.record_flake = lambda *x, **k: None      # a bench's results are no evidence about a scenario
    smoke.SCEN_STAGE = smoke.SCEN_STAGE + "-bench-" + a.mode   # two benches at once never share a stage
    steps.STAGE = steps.STAGE + "-bench-" + a.mode
    pool.train_reserve = lambda *x, **k: None
    pool.train_release = lambda *x, **k: None
    commit = ml.rev(ml.WORK, a.commit)
    st = T._read_json(T.STATUS) or {}
    excl = tuple(st.get("copies") or ()) + ("LP2p", "LP2q")
    first = pool.claim("merge-bench", "Turbo2 trainbench %s" % a.mode, exclude=excl)
    if not first:
        raise SystemExit("no idle copy")
    ns = argparse.Namespace(base=commit, wt=os.path.join(ml.SCRATCH, "wt-bench"), copy=first, shards=a.copies,
                            shard_copies=None, light_shards=a.light_shards, pull_queue=(a.mode == "pulled"), static_shards=(a.mode == "static"), pick_stops=False,
                            no_retry=a.no_retry, quarantine=(a.mode == "pulled"), warm=False, stops="lp1 223",
                            serial_builds=False, scenarios="", no_auto=True, no_branch_scenarios=True,
                            unit_cache=False, speculate_next=False, queue_only=True)
    class BenchTrain(T.SpecTrain):
        def status(self, stage=None):
            self.save()
        def save_cache(self):      # a running train owns the build cache file
            pass
    t = BenchTrain(ns)
    if a.fake_low:
        fake_low(smoke)
    t.ctx_kind = "bench"   # flaketrack.py leaves bench results out (a suspended copy is made to fail)
    if a.mode == "static":
        t.run_args = ["--no-bail"]   # the old runner: a hung copy's scenarios all time out one by one
    t.claimed.append(first)
    import shutil
    shutil.rmtree(t.out, ignore_errors=True)
    t.out = os.path.join(T.TRAIN_DIR, "bench-%s-%s" % (a.mode, t.id))
    os.makedirs(t.out, exist_ok=True)
    if a.only:
        files = [x.strip() if x.strip().endswith(".py") else x.strip() + ".py" for x in a.only.split(",") if x.strip()]
        durs = {}
    else:
        files, durs = scenario_set(a.from_train, a.sample)
    out = a.json or os.path.join(ml.ROOT, "work", "scratch", "turbo2", "bench-%s-%s.json" % (a.mode, t.id))
    res = {"mode": a.mode, "commit": commit, "copies_asked": a.copies, "light_shards": a.light_shards,
           "scenarios": files, "past_s": durs, "wedge_at": a.wedge, "started": datetime.datetime.now().isoformat(
               timespec="seconds")}
    tw = time.time()
    try:
        gate.ensure_wt(ns.wt, commit)
        t.checkout(commit)
        ok, det = t.check_build(commit, ("default",))
        if not ok:
            raise SystemExit("build failed: %s" % det)
        res["build_s"] = round(time.time() - tw, 1)
        stage = smoke.stage_scenarios(ns.wt)
        # this branch's runner / helpers (the commit's own may predate --pull): the harness, not the scenarios
        here = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
        for rel in (("scenarios", "run.py"), ("scenarios", "lib.py"), ("scenarios", "pcload.py")):
            shutil.copyfile(os.path.join(here, *rel), os.path.join(stage, *rel))
        tree = T.tree_of(commit)
        copies = t.acquire_copies()
        res["copies"] = copies
        res["light"] = t.light_copies()
        if a.wedge > 0:
            def wedge():
                time.sleep(a.wedge)
                pids = smoke.copy_pids(copies[0])
                ok_ = bool(pids) and suspend(pids[0])
                res["wedged"] = {"copy": copies[0], "pid": pids[0] if pids else None, "ok": ok_,
                                 "at_s": round(time.time() - t0, 1)}
                t.say("BENCH: suspended game\\%s (pid %s) %.0f s into the round: a hung copy" % (
                    copies[0], pids, time.time() - t0))
            threading.Thread(target=wedge, daemon=True).start()
        t0 = time.time()
        t.run_sharded(commit, "default", tree, "", stage, ["lp1 223"], files, "bench")
        res["round_and_retries_s"] = round(time.time() - t0, 1)
        if a.fake_low:
            t1 = time.time()
            t.run_twins(commit, "default", tree, "again", stage, ["lp1 223"], files[:1])
            res["twins_s"] = round(time.time() - t1, 1)
        res["phases"] = t.phases
        res["stats"] = t.stats
        res["unit"] = {k[3]: v[0] for k, v in t.unit.items()}
        res["fails"] = sorted(k[3] for k, v in t.unit.items() if not v[0])
        res["flaky"] = t.flaky
        res["warnings"] = t.warns
    finally:
        try:
            t.release_copies()
        except Exception as e:  # noqa: BLE001
            print("WARN release: %s" % e)
        res["total_s"] = round(time.time() - tw, 1)
        with open(out, "w", encoding="utf-8") as f:
            json.dump(res, f, indent=1)
        print("\nBENCH %s: round + retries %s s, total %s s, fails %s -> %s" % (
            a.mode, res.get("round_and_retries_s"), res["total_s"], res.get("fails"), out))
    return 0


if __name__ == "__main__":
    sys.exit(main())
