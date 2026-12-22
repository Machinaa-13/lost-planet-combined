r"""Hive7 2026-12-22 (s111-OB04): the hive nests (uAk0D) read as lit grey-green hair round a deep red ring, not a black mound.
- Glow: LP2 wrote its own pulsing orange (up to 2.7, 1.2, 0) into the nests near the player; lp1_akglow.cpp now gives
  them LP1's file colour (0.8, 0.24, 0) like every other Akrid ([LP1Test] NestGlowLp1).
- Colour: lp1_boss.py's nest bake no longer takes green and blue out of the hair (it was black through s111's look).
Data: python lp1-port/lp1_boss.py."""
import os
import struct
import sys

NAME = "s111 hive nests: lit hair, LP1's red glow"
NEEDS = "lp1 111"
TAGS = ("lp1", "s111", "look", "nestlook")
XFAIL = None

HERE = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))


def hair(path):
    """Mean RGB of the hair lattice (the band of ak0d's _BM outside the glow map: x 400..620, y 145..200)."""
    sys.path.insert(0, os.path.join(HERE, "lp1-port"))
    import lp1_texdec
    t = open(path, "rb").read()
    _, b, c, f = struct.unpack_from("<IIII", t, 4)
    w, h = (b >> 17) & 0x1FFF, c & 0x1FFF
    p = lp1_texdec.decode(19 if f in (19, 25) else 23, w, h, t[struct.unpack_from("<I", t, 0x14)[0]:])
    s = [0, 0, 0]
    for y in range(145, 200):
        for x in range(400, 620):
            for i in range(3):
                s[i] += p[(y * w + x) * 4 + i]
    return [v / (55 * 220.0) for v in s]


def run(s):
    s.call("cheat", "god", "on")
    s.call("cheat", "notarget", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.sleep(2.0)
    us = s.call("units", "--kind", "all", "--class", "uAk0D", "--raw", "--limit", "0").get("units") or []
    s.number("nests", len(us))
    s.check("the hive's nests are there", len(us) > 0)
    worst, seen = 0.0, 0
    for _ in range(6):      # LP2's own value pulses over a few seconds
        for u in us:
            a = int(u["addr"], 16)
            mats, n = s.read("@0x%08X:u32" % (a + 0x124)), s.read("@0x%08X:u32" % (a + 0x128))
            for i in range(min(n or 0, 8)):
                m = s.read("@0x%08X:u32" % (mats + 4 * i))
                g = [s.read("@0x%08X:f32" % (m + o)) for o in (0x60, 0x64, 0x68)]
                if all(isinstance(v, (int, float)) for v in g):
                    seen += 1
                    worst = max(worst, max(abs(v - r) for v, r in zip(g, (0.8, 0.24, 0.0))))
        s.sleep(0.5)
    s.number("nest_glow_off_by", round(worst, 3))
    s.check("every nest glows with LP1's colour (0.8, 0.24, 0), no LP2 orange pulse", seen > 0 and worst < 0.01)
    lpc = os.path.join(ROOT, "game", s.copy, "nativePC", "lpc")
    a, b = hair(os.path.join(lpc, "akrid", "ak0d_BM-00.tex")), hair(os.path.join(lpc, "boss", "ak0d_BM-00.tex"))
    k = [q / p for p, q in zip(a, b)]
    s.number("hair_gain", [round(v, 2) for v in k])
    s.check("the bake lifts the hair at least 3x and keeps its grey-green (green and blue not taken out)",
            min(k) >= 3.0 and min(k) / max(k) > 0.8)
