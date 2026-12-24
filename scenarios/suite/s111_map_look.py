r"""Map111 2026-12-02 (s111 map 1:1, batch 1): two things a player saw everywhere in the hive that real LP1 doesn't have.
1. Hard black unit shadows on the hive floor (Trilids, spiders, the boss over the chamber): LP1 s111 shows no cast
   shadows (LP1r route tour); ours had LP2's light-space shadow (aArea_1_08's uInGameLightSpaceShadow) darken LP1's
   lightmapped floor to black. lp1_stageshadow.cpp clears its move + draw bits on [LP1Look] NoStageShadow stages (s111).
2. The iris uOm8300 membranes: LP1 lights them (petals near white, warm orange between); our flat-lightmapped stand-ins
   were a dull orange smudge. Hive10 2026-12-23: LP1's own base map, its lights per vertex and the shine of its specular sun
   (lp1_doors.py SUN_PROPS; before: a bake that could not be right from both sides). Shot from 6.5 m on both sides as Doors1's
   LP1 pictures: tunnel side LP1 (195, 102, 44), veined orange; hall side (237, 190, 131), 4 % burnt white. The bake
   (LPC_SUN_PROPS=0) is pale: blue / red 0.73 and 0.79 against LP1's 0.23 and 0.55.
3. The eggs uOm860f: solid orange-gold in LP1. Hive8 2026-12-22: LP2's own egg effect (an orange halo and a dark card that
   always faces you) is LP1's om861002 now (lp1_fxtwin.py), over LP1's _BM / _MM and LP1's material words (lp1_boss.py;
   before: a bake made for LP2's effect and a quarter of LP1's sun).
4. The five glowing pits in the boss hall's ceiling (look view b07; s111-VI28, Hive10 2026-12-23): the pit's 20 m haze sheet was
   drawn over their glows, mean brightness 102. LP1: 185 from the stage entrance (no haze yet), 163 .. 211 with the player in the hall.
Data: python lp1-port/lp1_doors.py s111 (after env_mod, the usual order); python lp1-port/lp1_boss.py;
python lp1-port/lp1_fxtwin.py."""
import math
import os
import struct
import sys

import numpy as np
from PIL import Image

NAME = "s111: no cast shadows on the hive floor (LP1), iris membranes and eggs lit as LP1"
NEEDS = "lp1 111"
TAGS = ("lp1", "map111", "hivelook")
XFAIL = None

HERE = os.path.dirname(os.path.abspath(__file__))
WORK = os.path.dirname(os.path.dirname(HERE))
ROOT = os.path.dirname(WORK)


def membrane(s, side):
    """-> (mean rgb, share burnt white) of the closed membrane's middle from 6.5 m; side 0 = tunnel, 180 = hall."""
    x, y, z, r = -1363.0, 2035.0, -31029.0, math.radians(side - 22)
    dx, dz, q = math.sin(r), math.cos(r), (math.cos(r), -math.sin(r))
    s.call("freecam", "off")
    s.ok("teleport", "%.0f" % (x + dx * 500 + q[0] * 250), "%.0f" % (y + 30), "%.0f" % (z + dz * 500 + q[1] * 250)); s.sleep(5)
    s.ok("freecam", "on")
    s.ok("freecam", "pose", *["%.1f" % v for v in (x + dx * 650, y + 490, z + dz * 650, x, y + 450, z)], "50"); s.sleep(2.5)
    f = s.ok("shot")["file"]; s.sleep(1.5)
    a = np.asarray(Image.open(f).convert("RGB").resize((320, 180)), float)[55:125, 130:190].reshape(-1, 3)
    return a.mean(0), float((a.min(1) > 245).mean())


def pits(s):
    """-> brightness of the five ceiling pits (56 px boxes at 1600 x 900)"""
    s.ok("freecam", "on"); s.ok("freecam", "pose", "0", "300", "-34500", "-1000", "4500", "-32000", "50"); s.sleep(3)
    f = s.ok("shot")["file"]; s.sleep(1.5)
    a = np.asarray(Image.open(f).convert("RGB").resize((1600, 900)), float) @ np.array([.299, .587, .114])
    return [float(a[y - 28:y + 28, x - 28:x + 28].mean()) for x, y in ((536, 584), (792, 632), (328, 688), (632, 776), (944, 776))]


def run(s):
    s.ok("cheat", "god", "on"); s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.sleep(2.0)
    flags = None
    for _ in range(30):
        u = s.ok("units", "--kind", "all", "--class", "uInGameLightSpaceShadow", "--fields", "mFlags").get("units", [])
        flags = [x.get("fields", {}).get("mFlags") for x in u]
        if flags and all(f is not None and not (int(f) & 0xC00) for f in flags):
            break
        s.sleep(0.5)
    s.check("the stage's light-space shadow is off on s111 (LP1: no cast shadows in the hive)",
            bool(flags) and all(f is not None and not (int(f) & 0xC00) for f in flags), flags=flags)
    ini = s.read("ini:LP1Look.NoStageShadow")
    s.number("NoStageShadow", ini if ini is not None else "(default s111)")
    lpc = os.path.join(ROOT, "game", s.copy, "nativePC", "lpc")
    doors = open(os.path.join(lpc, "s111", "doors.txt"), encoding="utf-8", errors="replace").read()
    s.check("both s111 irises are doors (Om[0] closed membrane, Om[1] the entrance flipbook)",
            doors.count("cls=uOm8300") == 2 and "anim=" in doors)
    red = open(os.path.join(lpc, "boss", "redirect_s111.txt"), encoding="utf-8", errors="replace").read()
    s.check("s111's stage table sends the eggs' _BM / _MM and model to LP1's",
            "om860f_BM-00\tlpc\\boss\\om860f_BM-00" in red and "om860f_MM-00" in red and
            "rModel\tmodel\\om\\om860f\\om860f\tlpc\\boss\\om860f" in red)
    log = open(os.path.join(ROOT, "game", s.copy, "LPC.log"), encoding="utf-8", errors="replace").read()
    s.check("the stage table's lines go first (they override the akrid table's self-line)", "lines first)" in log)
    eggs = s.call("units", "--kind", "all", "--class", "uOm860f", "--raw", "--limit", "0").get("units") or []
    bad = 0
    for u in eggs:
        a = int(u["addr"], 16)
        m = s.read("@0x%08X:u32" % s.read("@0x%08X:u32" % (a + 0x124)))
        got = [s.read("@0x%08X:f32" % (m + o)) for o in (0x34, 0x38, 0x60, 0x64, 0x68)]
        bad += any(not isinstance(v, (int, float)) or abs(v - w) > 0.01 for v, w in zip(got, (0.02, 0.2, 0.6, 0.42, 0.0)))
    s.number("eggs", len(eggs))
    s.check("every egg has LP1's fresnel, bias and glow colour", bool(eggs) and not bad, bad=bad)
    twin = open(os.path.join(lpc, "fx", "twin", "twin.txt"), encoding="utf-8", errors="replace").read()
    s.check("LP2's egg light is LP1's om861002", "act_om8612_and_egglight uOm860f on om861002" in twin and
            os.path.exists(os.path.join(lpc, "fx", "twin", "om861002.efl")))
    sys.path.insert(0, os.path.join(WORK, "lp1-port"))
    import lp1_mod
    m = lp1_mod.Lp2Model(open(os.path.join(lpc, "scr", "stage1", "s111", "s111.mod"), "rb").read())
    f = lambda k: [round(struct.unpack("<f", struct.pack("<I", w[k]))[0], 2) for w in m.materials]
    s.check("the wet rock: LP1's shine on the nest trunk (materials 8..10) over light at LP1's level (s111-VI26)",
            min(f(19)[8:11]) > 2.0 and 0.99 < min(f(21)) and max(f(21)) < 1.1, shine=f(19)[8:11], light=[min(f(21)), max(f(21))],
            want="> 2 (template 0.8), 1.0 (template 1.2)")
    for a in (("cheat", "notarget", "on"), ("write", "shot.hideHud", "1"), ("write", "shot.hideParty", "1")):
        s.ok(*a)
    s.cleanups.append(lambda: s.call("freecam", "off"))
    p = pits(s)
    s.check("the ceiling pits glow as bright as LP1's (mean of five within 20 %)", abs(sum(p) / 5 - 185) < 37,
            pits=[round(x) for x in p], lp1=(208, 179, 130, 236, 174))
    for side, name, lp1, white in ((0, "tunnel side", (195, 102, 44), 0.03), (180, "hall side", (237, 190, 131), 0.15)):
        m, w = membrane(s, side)
        d = float(np.abs(m - lp1).mean())
        s.check("the closed membrane has LP1's colour from the %s and doesn't burn out" % name, d < 30 and w < white,
                rgb=[round(x) for x in m], lp1=lp1, mean_off=round(d, 1), white=round(w, 2), want="< 30, white < %.2f" % white)
