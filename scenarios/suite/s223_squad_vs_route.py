"""Squad3 2026-11-24 (WP-E, parity s223-SQ03 / s223-SQ02's extra VS at cp3): the squad's two VS follow LP1's
cThinkNpcVs08 / cThinkNpcVs04 scripts (0x00C7517C / 0x00C74BB0; move points from their vfunc_22 0x006E2930 /
0x006E1B70): on 13/21 (cScr223 13/6 + 3 s, just before h31) they walk from the VS bay to their points above the gate
(LP1 game\\LP1u run 4: uVs08 297 1722 -53096, uVs04 688 1722 -53413 when you board), so at cp3 the bay holds only your
VS; on 13/8 (the gate rises after you board) they run out ("Moving to intercept!"; LP1: uVs08 stops at 2505 72 -49425,
uVs04 at 3132 77 -51476). Before: both stood at their bay spots for good (the extra VS at cp3)."""
NAME = "s223 squad VS: LP1's route (13/21 to the gate, 13/8 out to intercept)"
NEEDS = None
TAGS = ("lp1", "s223", "squad")
XFAIL = None

import math
import os
import sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _squad3 as Q  # noqa: E402

PT0 = {5: (254, 1721, -53100), 7: (689, 1722, -53411)}   # Squad7 2026-11-28: uVs04 stops where LP1i's does (s223_vs04_leg)
START = {5: (228, 2184, -54715), 7: (694, 2184, -54210)}


def vs(s):
    return {m["id"]: m for m in Q.squad(s).get("members", []) if m.get("vs")}


def run(s):
    Q.start(s)
    s.teleport(900, 2230, -55400, settle=2.0)   # the VS bay (cp3)
    v = vs(s)
    s.check("both squad VS are there (records 5 uVs08, 7 uVs04)", 5 in v and 7 in v, ids=list(v))
    if not (5 in v and 7 in v):
        return
    s.ok("mission", "flag", "13", "21", "1")
    best = {5: 1e9, 7: 1e9}
    for _ in range(80):   # up to 40 s
        v = vs(s)
        for i in (5, 7):
            p = v.get(i, {}).get("pos")
            if p:
                best[i] = min(best[i], math.hypot(p[0] - PT0[i][0], p[2] - PT0[i][2]))
        if best[5] < 400 and best[7] < 400:
            break
        s.sleep(0.5)
    s.number("uVs08_to_point0", best[5], " cm")
    s.number("uVs04_to_point0", best[7], " cm")
    s.check("13/21: uVs08 walks to its point above the gate (within 4 m)", best[5] < 400, cm=best[5])
    s.check("13/21: uVs04 walks to its point above the gate (within 4 m)", best[7] < 400, cm=best[7])
    p5 = vs(s).get(5, {}).get("pos", [0, 0, 0])
    s.check("the bay is clear of the squad's VS (cp3's extra VS)", math.hypot(p5[0] - START[5][0], p5[2] - START[5][2]) > 800, pos=p5)
    s.ok("mission", "flag", "13", "8", "1")
    out = {5: 0.0, 7: 0.0}
    for _ in range(60):
        v = vs(s)
        for i in (5, 7):
            p = v.get(i, {}).get("pos")
            if p:
                out[i] = max(out[i], math.hypot(p[0] - PT0[i][0], p[2] - PT0[i][2]))
        s.sleep(0.5)
    s.number("uVs08_out", out[5], " cm")
    s.number("uVs04_out", out[7], " cm")
    s.check("13/8: the squad VS move out to intercept (> 10 m from the gate points)", out[5] > 1000 or out[7] > 1000, out=out)
