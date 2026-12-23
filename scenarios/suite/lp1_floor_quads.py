r"""Hive10 2026-12-22: LP1's flat stage quads lie where LP1 lays them. Its s104 set s10405 draws the webs and dark stains
on the floor under the Akrid nests (12 quads, 2.4 to 4 m). Ours were camera-facing sprites: webs standing up around the nests, cut in hard lines by the floor,
and a brown haze over s111's middle pit from s11104's 20 m sheet. Real LP1 never shows that sheet (s111-VI28, 2026-12-23:
lp1_effects.py UNDRAWN_QUADS), so s11104 has one flat quad, not two. Now LP2 effect kind 2 (a plane with LP1's own angles; lp1_effects.py STAGE_QUADS, quad_exact).
File check only; pictures in notes\lp1-m01-parity.md.
Data: python lp1-port/lp1_effects.py --stage s104, then --stage s111."""
import os
import sys

NAME = "s104 / s111: webs under the nests lie flat, no sheet over the pit (LP1's planes)"
NEEDS = "lp1 111"
TAGS = ("lp1", "s104", "s111", "hivelook", "floorquads")
XFAIL = None
WORK = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
WANT = {("s104", "s10405"): 12, ("s111", "s11104"): 1, ("s111", "s11106"): 2, ("s111", "s11107"): 2}


def run(s):
    sys.path.insert(0, os.path.join(WORK, "lp1-port"))
    import lp2_efl
    fx = os.path.join(os.path.dirname(WORK), "game", s.copy, "nativePC", "lpc", "fx")
    for (stage, name), want in WANT.items():
        els = lp2_efl.parse(os.path.join(fx, stage, name + ".efl"))[1]
        n = sum(1 for e in els if e.kinds[1] == 2)
        s.check("%s %s: %d flat quads" % (stage, name, want), n == want, got=n)
