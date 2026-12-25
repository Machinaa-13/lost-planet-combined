r"""Nightly 2026-11-29: the short form of crash_warploop.py for the post-merge check (work\tools\regress.py, ~3 min):
the same stage-change checks (door free quarantine: 0 stale writes into freed units, the game answers, no new crash
report after every stage change), with fewer loads: s104 <-> s223 <-> s111 twice (boarding the stage's VS before
most of the warps: Crash's crash path), then a door-spawned VS boarded and the same stage reloaded (LP2p's path).
~8 stage loads, plus the stale-pointer sweep check (raw holders). The full loop (death in a VS -> Retry, Mission 0 end -> InterMission -> s104, ~30 loads) stays in
crash_warploop.py (nightly). Opt-in (tags warploop_lite, regress)."""
import importlib.util
import os

NAME = "stage changes, short: s104 / s223 / s111 warps in and out of VSs, a same-stage reload: no stale writes, no crash"
NEEDS = None
TAGS = ("warploop_lite", "regress")
OPT_IN = True
XFAIL = None

_spec = importlib.util.spec_from_file_location("_crash_warploop_full",
                                               os.path.join(os.path.dirname(os.path.abspath(__file__)),
                                                            "crash_warploop.py"))
W = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(W)


def run(s):
    q = s.call("quarantine", "on")
    hooked = bool(q.get("ok") and q.get("hooked") and q.get("on"))
    s.number("quarantine_on", 1 if hooked else 0, "")
    if not hooked:
        s.log("    quarantine not available (%s): checking crashes and the door only" % q.get("error", "not hooked"))
    s.cleanups.append(lambda: s.call("quarantine", "off"))
    s.call("cheat", "god", "on")
    s.call("cheat", "notarget", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.cleanups.append(lambda: s.call("write", "dev.keys", 0))
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    L = W.Loop(s)
    ok = True
    for r in range(2):
        if not ok:
            break
        ok = L.warp("lp1 104")
        if ok:
            L.boarded += W.board(s, "uVs05")
            s.call("write", "dev.keys", 1)
            s.sleep(1.0)
            s.call("write", "dev.keys", 0)
        ok = ok and L.warp("lp1 223")
        if ok and r == 0:
            L.boarded += W.board(s, "uVs00", lambda u: abs(u["pos"][2] - W.BAY_VS[2]) < 100)
        ok = ok and L.warp("lp1 111")
        if ok and r == 1:
            L.boarded += W.board(s, "uVs04")
    if ok:   # LP2p's path: a door-spawned VS, boarded, then the same stage reloaded
        ok = L.warp("lp1 104")
        if ok:
            p = s.pos()
            s.call("spawn", "uVs05", p[0] - 400, p[1], p[2] + 100)
            s.sleep(1.0)
            L.boarded += W.board(s, "uVs05", lambda u: abs(u["pos"][0] - (p[0] - 400)) < 300)
            ok = L.warp("lp1 104", fresh=False)
    s.number("stage_changes", L.n, "")
    s.number("vs_boarded", L.boarded, "")
    # Squad7 2026-12-24: the stale-pointer check of the full loop here too (lite is a CORE scenario, every train runs it;
    # the full loop hadn't run in a train from 12-03 to 12-24 while five new raw holders came in). The sweeps already ran
    # in every step (Loop.sweep_check); this only judges them.
    s.number("stale_sweeps", L.sweeps, "")
    s.number("stale_holders_raw", L.raw, "")
    s.number("stale_holders_liveunit", L.lu, "")
    if L.sweeps:
        s.check("0 raw pointers to a freed unit in our DLLs after every stage change (tracer sweeps, LiveUnit = safe)",
                L.raw == 0, holders=["%s -> %s" % kv for kv in sorted(L.holders.items())])
    s.check("the VSs were boarded (the crash path ran)", L.boarded >= 3, boarded=L.boarded)
    s.check("about 8 stage changes ran", L.n >= 7, steps=L.n)
    s.check("no stale write into a freed unit, no crash, the game answers after every stage change", not L.bad and ok,
            bad=L.bad[:4])
