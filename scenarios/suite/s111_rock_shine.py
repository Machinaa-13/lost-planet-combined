r"""Hive10 2026-12-22 (s111-VI26): the hive rock's wet shine. LP1 multiplies a floor's reflection by its _SM map x occlusion
x env power; LP2's shader multiplies by the lightmap's own level, so ours was matte (tunnel floors 1.5 x too little, the
nest trunk 2.4 x). lp1_scnshine.py sets each material's env power to LP1's reflection and its light scale to LP1's level (was
a601's 1.2 on top: with the shine added the hive came out 9 % too bright; 2026-12-23: 5.6 % off LP1 over the 20 look views,
matte 8.4 %).
Picture: LP1's view a_nests (the big trunk). Brightest 5 % of the trunk: LP1 227, before 131, after 200; contrast (std)
LP1 81, before 42, after 70. The bars lie halfway between before and LP1.
Data: python lp1-port/lp1_scnshine.py --stage s111 (or a full stage_mod.py --stage s111)."""
import os
import struct
import sys

import numpy as np
from PIL import Image

NAME = "s111: the hive rock shines like LP1's (_SM reflection mask)"
NEEDS = "lp1 111"
TAGS = ("lp1", "s111", "look", "hivelook", "rockshine")
XFAIL = ("the trunk's brightest highlights stay at 173-176 (LP1 227, matte 131; the bar is 179) since the light under the shine "
         "is at LP1's level: the hall's tone curve was fitted to matte rock and squeezes the top (Hive10 2026-12-23, GAP). "
         "s111_map_look checks the shine's data")
WORK = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
VIEW = "1700 900 -19000 1600 300 -20000 50"   # a_nests
BOX = (650, 130, 1230, 560)


def run(s):
    sys.path.insert(0, os.path.join(WORK, "lp1-port"))
    import lp1_mod
    import lp1_scnshine
    if "s111" not in lp1_scnshine.SHINE_STAGES:   # Doors1 2026-12-23: the lead took the rock out until the look is refitted
        s.check("the wet rock is switched off for s111 (lp1_scnshine.SHINE_STAGES): nothing to check", True)
        return
    lpc = os.path.join(os.path.dirname(WORK), "game", s.copy, "nativePC", "lpc")
    m = lp1_mod.Lp2Model(open(os.path.join(lpc, "scr", "stage1", "s111", "s111.mod"), "rb").read())
    p = [struct.unpack("<f", struct.pack("<I", w[19]))[0] for w in m.materials]
    s.check("the trunk's materials (8..10) carry LP1's reflection strength", min(p[8:11]) > 2.0,
            env_power=[round(x, 2) for x in p[8:11]], want="> 2 (template 0.8)")
    k = [struct.unpack("<f", struct.pack("<I", w[21]))[0] for w in m.materials]
    s.check("the rock's light is at LP1's level, not a601's 1.2", 0.99 < min(k) and max(k) < 1.1, light=[round(x, 2) for x in k])
    for a in (("cheat", "god", "on"), ("cheat", "notarget", "on"), ("write", "shot.hideHud", "1"), ("write", "shot.hideParty", "1")):
        s.ok(*a)
    s.cleanups.append(lambda: s.call("freecam", "off"))
    v = VIEW.split()
    s.ok("teleport", v[0], str(float(v[1]) - 150), v[2]); s.sleep(6)
    s.ok("freecam", "on"); s.ok("freecam", "pose", *v); s.sleep(3)
    r = s.ok("shot"); s.sleep(1.5)
    q = np.asarray(Image.open(r["file"]).convert("RGB").resize((1600, 900)).crop(BOX), float) @ np.array([.299, .587, .114])
    p95, std = float(np.percentile(q, 95)), float(q.std())
    s.number("trunk brightest 5 %", round(p95), "(LP1 227, before 131)"); s.number("trunk contrast", round(std, 1), "(LP1 81, before 42)")
    s.check("the trunk has LP1's bright wet highlights", p95 > 179 and std > 61, p95=round(p95), std=round(std, 1), want="> 179, > 61")
