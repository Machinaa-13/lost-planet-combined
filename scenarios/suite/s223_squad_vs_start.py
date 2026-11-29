r"""Squad7 2026-11-28 (parity s223-SQ02): the squad's uVs08 waits, not set up and not drawn, until you come within 200 m,
as LP1's range rule (uCharacter::vfunc_37 0x007144C0, 20000 cm from the unit you control) holds it. Real LP1 (Squad6's
LP1x tour, work\scratch\squad6\lp1_tour1.json): uVs08 sits at its record (228, 2184, -54715), act 0xFFFF, undrawn,
201 m from the stage start, and sets up when you stand at h1 (196 m, 13.6 s into the tour); uVs04 (195 m) is set up from
the first frame. Ours before: both drawn and set up from the start (lp1_viscull's draw-bit rule didn't hold on a VS).
Now lp1_squad.cpp holds the squad VS (move + draw bits off) until you are within [LP1Test] SquadVsRange."""
NAME = "s223 squad VS: uVs08 held (not set up, not drawn) until you are within 200 m (LP1's range rule)"
NEEDS = None
TAGS = ("lp1", "s223", "squad7", "squadvs")
XFAIL = None

import math
import os
import sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _squad3 as Q  # noqa: E402


def vs(s):
    sq = Q.squad(s)
    return sq, {m["id"]: m for m in sq.get("members", []) if m.get("vs")}


def bits(s, m):
    try:
        a = str(m.get("unit") or "0")
        a = a if a.lower().startswith("0x") else "0x" + a
        return int(s.read("@%s+0x4:u32" % a) or 0) & 0xC00
    except Exception:  # noqa
        return -1


def run(s):
    Q.start(s)
    sq, v = vs(s)
    s.check("both squad VS are there (records 5 uVs08, 7 uVs04)", 5 in v and 7 in v, ids=list(v))
    if not (5 in v and 7 in v):
        return
    me = s.pos()
    d5 = math.dist(me, v[5]["pos"]) / 100.0
    s.number("uVs08_from_you_at_start", round(d5, 1), " m")
    s.check("uVs08 held at the start (LP1: undrawn, act 0xFFFF until h1)", v[5].get("vsHeld") is True and bits(s, v[5]) == 0,
            held=v[5].get("vsHeld"), bits=bits(s, v[5]), act=v[5].get("actNo"), dist_m=round(d5, 1))
    s.check("uVs08 has not run an act (act 0xFFFF as LP1's)", v[5].get("actNo") == "0xFFFF", act=v[5].get("actNo"))
    s.check("uVs04 (195 m) set up and drawn from the start, as LP1's", not v[7].get("vsHeld") and bits(s, v[7]) == 0xC00,
            held=v[7].get("vsHeld"), bits=bits(s, v[7]))
    s.sleep(3.0)
    sq, v = vs(s)
    s.check("uVs08 stays held while you stay at the start (LP2 doesn't draw it again)", bits(s, v[5]) == 0, bits=bits(s, v[5]))
    s.teleport(18900, 60, -49000, settle=1.5)   # h1: LP1's uVs08 sets up here (196 m)
    sq, v = vs(s)
    s.check("at h1 (196 m) uVs08 is released: move + draw back", v[5].get("vsReleased") is True and bits(s, v[5]) == 0xC00,
            released=v[5].get("vsReleased"), bits=bits(s, v[5]))
    s.sleep(1.0)
    sq, v = vs(s)
    s.check("released uVs08 stands at its bay spot (236, 2198, -54715)", math.dist(v[5]["pos"], (236, 2198, -54715)) < 60, pos=v[5]["pos"])
