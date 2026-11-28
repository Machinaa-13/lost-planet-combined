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
import time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _squad3 as Q  # noqa: E402


def run(s):
    Q.start(s)
    fl = Q.Flags(s)
    Q.walk(s, Q.TO_S1, fl)
    wake = fl.when(13, 16)
    north = None   # when it first stood at LP1's north spot (z > -51000 on the 72 floor)
    for _ in range(60):
        fl.pull()
        if fl.killed("uAk09") is not None:
            break
        if north is None:
            try:
                for u in s.units("--class", "uAk09", "--raw"):
                    p = u.get("pos") or [0, 0, -99999]
                    if p[2] > -51000 and p[1] > 30 and wake is not None:
                        north = round(time.time() - fl.t0 - wake, 1)
            except Exception:  # noqa
                pass
        s.sleep(0.5)
    dead = fl.killed("uAk09")
    s.check("s1 woke the tutorial Akrid (13/16)", wake is not None)
    s.check("the squad killed it", dead is not None)
    if wake is None or dead is None:
        return
    pos = next((e.get("pos") for e in fl.seen if e.get("kind") == "unit_killed" and e.get("class") == "uAk09"), None)
    s.number("dead_after_wake", round(dead - wake, 1), " s")
    s.check("it ran north to LP1's spot (z > -51000, y 72) within 9 s of the wake (LP1 ~6 s; before: turned back at -51900)",
            north is not None and north <= 9.0, reached_after_wake=north)
    # LP1: at the spot when the squad is quick (LP1x 9.8 s, LP1i 11.6 s); after ~10 s it leaves it (LP1i act 0x601) and
    # Retour's LP1 tours saw it die at (16514, 68, -53038) / (16545, 64, -52969) / (17143, 56, -52267) / (16876, 72, -50767)
    s.number("death_z", pos[2] if pos else 0, " cm")   # LP1 -53038..-50708; ours leaves the spot for you, LP1 for a squad member (open)
    s.check("killed 6..17 s after the wake (LP1 9.8 / 11.6 s; Retour's LP1 tours 11.0-15.8)", 6.0 <= dead - wake <= 17.0,
            dead=round(dead - wake, 1))
