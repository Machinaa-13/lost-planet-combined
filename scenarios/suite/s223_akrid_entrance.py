"""Squad6 2026-11-26 (parity s223-SQ14 / SQ04): s223's tutorial Akrid runs LP1's entrance act and dies at its north spot.
Real LP1 (game\\LP1x, Retour's tour, god only): the group-20 uAk09 (ObjSet variant 3) runs straight north from the ledge
(16881, 1400, -56853) to (16881, 72, -50520) in ~6 s and holds there (act 0x1001 = (1, 0x10), cThinkEmAk09::vfunc_42
0x006E5770) until the squad kills it: 9.8 s after the wake at (16912, 72, -50708) (Squad3's LP1i: 11.6 s at
(16853, 72, -50762)). Ours before: LP2's think asked (1, 0x11), it turned back south at z ~-51900 and died in / south
of the pit (y -66, z -54850..-56400) 10.8-21.7 s in, so the squad ended its fight 20-30 m nearer the split-up points.
Now lp1_ak09run.cpp asks (1, 0x10) instead ([LP1Test] Ak09EntranceAct=1)."""
NAME = "s223 tutorial Akrid: LP1's entrance run north, dies at its north spot"
NEEDS = None
TAGS = ("lp1", "s223", "squad6", "akridentrance")
XFAIL = None

import os
import sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _squad3 as Q  # noqa: E402


def run(s):
    Q.start(s)
    fl = Q.Flags(s)
    Q.walk(s, Q.TO_S1, fl)
    wake = fl.when(13, 16)
    for _ in range(60):
        fl.pull()
        if fl.killed("uAk09") is not None:
            break
        s.sleep(0.5)
    dead = fl.killed("uAk09")
    s.check("s1 woke the tutorial Akrid (13/16)", wake is not None)
    s.check("the squad killed it", dead is not None)
    if wake is None or dead is None:
        return
    pos = next((e.get("pos") for e in fl.seen if e.get("kind") == "unit_killed" and e.get("class") == "uAk09"), None)
    s.number("dead_after_wake", round(dead - wake, 1), " s")
    s.check("it died at LP1's north spot, on the floor (LP1 z -50708 / -50762, y 72; before: in the pit)",
            pos is not None and pos[2] > -51500 and pos[1] > 30, pos=pos)
    s.check("killed 6..17 s after the wake (LP1 9.8 / 11.6 s; Retour's LP1 tours 11.0-15.8)", 6.0 <= dead - wake <= 17.0,
            dead=round(dead - wake, 1))
    try:
        asked = [l for l in s.call("mission", "log").get("lines", []) if "ak09run" in str(l)]
    except Exception:  # noqa
        asked = []
    s.number("ak09run_log_lines", len(asked))
