r"""Pirate2 2026-12-24: the pirates LP1 lets down on a wire (kind 0x20) keep the grapple gun uWp00 for it, as LP1's
uHm40::vfunc_52 gives it to them and to no other soldier. Without it the game crashed in s121's hall a second after you
walked in (0x00C264E2, act (0, 0x45)); with the gun alone they froze at the edge (LP2's motion 0x350 lacks LP1's signal at
frame 50), and once down s121's stood still for good (the script's mIsActRequested stayed set: EnemyStartEnd). Every
stage whose zones wake such a group: s121 (55, 54), s221 (21), s413 (4). LP1 has no zone for them in s123, s222, s224,
s411 and s412; the one at s124's place (OBJ SET CTRL 1) takes them away.
Each one fires, hangs, lands lower down, shoots when he may see you, and never takes the grapple again (his gun is gone).
KNOWN GAP (2026-12-24, open): one of s121 group 54's two often only idles after the landing (real LP1: both go into attack
acts (2, 0xA5) -> (2, 0x92) -> (2, 0x97)). One of the two has to shoot here, and the number says how many did.
[LP1Test] EnemyWireGun=0 fails it (they fall), main before the fix ends the game."""
# Pirate2 2026-12-24
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _wire  # noqa: E402

NAME = "LP1's wire pirates come down, land and fight: s121, s221, s413"
NEEDS = None
TAGS = ("lp1", "mission", "s121", "s221", "s413", "wire", "pirate2")
XFAIL = None

CASES = [("s121", (-28101.0, -11114.0, 75723.0), 55, 1), ("s121", (-26731.0, -11394.0, 74865.0), 54, 2),
         ("s221", (9862.0, 128.0, -10486.0), 21, 3), ("s413", (-5895.0, -11615.0, -68231.0), 4, 2)]


def run(s):
    for stage, stand, group, count in CASES:
        qs, jumpers, _, info, o = _wire.descend(s, stage, stand, group, count)
        n = "%s g%d: " % (stage, group)
        s.check(n + "all fire the wire and hang on it", qs and all((0, 0x45) in q["acts"] and any(a in _wire.HANG for a in q["acts"]) for q in qs), pirates=info)
        s.check(n + "all land, 3 m or more lower", qs and all(q["land"] and q["land"]["drop"] > 300 for q in qs), land=[q["land"] for q in qs])
        fought = [q["fought"] for q in qs]
        if (stage, group) == ("s121", 54):   # the known gap above
            s.check(n + "at least one of the two shoots after it (LP1: both fight)", any(fought), fought=fought)
            s.number("s121_g54_shooting_of_2", sum(fought))
        else:
            s.check(n + "all shoot after it", qs and all(fought), fought=fought)
        s.check(n + "nobody takes the grapple again, the gun is gone", qs and all(q["again"] == 0 and q["gun"] is None for q in qs),
                again=[q["again"] for q in qs], done=o.get("wire_done"))
        if (stage, group) == ("s121", 55):
            s.check(n + "the one who jumps down (kind 0x10) shoots too", jumpers and all(q["fought"] for q in jumpers), fought=[q["fought"] for q in jumpers])
