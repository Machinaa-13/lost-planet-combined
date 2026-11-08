"""Kin2 (2026-11-07, Chris: "the Akrid sizes might be too big on LP1"; Mirror's measure_akrid.py): on LP1 stages
uAk0D / uAk0E draw LP1's flat nest ak0d (lpc\\akrid\\ak0d, 7 joints: 1 at 101 cm, 2..6 on the rim) instead of LP2's
5 m egg sac ak65, and uAk0B keeps its record scale 1.0 (LP2's set-up rolls 1.0 / 1.1 / 1.2, FUN_00B15180; LP1 never
rolls uAk0B). Needs lpc\\akrid\\ from work\\lp1-port\\lp1_akrid.py and the lp1_akrid.cpp build."""
NAME = "s104: LP1 Akrid nest model, uAk0B at 1.0"
NEEDS = None
TAGS = ("lp1", "s104", "akrid")
XFAIL = None

NEST = (-11438, -18335, 62)          # group 5 nest (LP1 / Mirror's measured one)
WAKE = [(-5746.6, -17974.7, 2156.0), (-15760.9, -17238.6, -3067.3)]   # s104 zones s4 / s0: wake groups 5 / 1


def units(s, cls):
    r = s.units("--class", cls, "--kind", "all", "--limit", "0", "--raw")
    return r if isinstance(r, list) else r.get("units", [])


def run(s):
    s.call("cheat", "god", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.call("cheat", "notarget", "on")
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.warp("lp1 104")
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    for p in WAKE:
        s.teleport(*p, settle=5)
    nests = units(s, "uAk0E")
    s.number("uAk0E", len(nests))
    near = min(nests, key=lambda u: sum((a - b) ** 2 for a, b in zip(u["pos"], NEST))) if nests else None
    s.check("a group-5 nest exists", near is not None)
    if near:
        a = near["addr"]
        n = s.read("@%s+0x250:u32" % a)
        arr = s.read("@%s+0x254:u32" % a)
        s.check("7 joints", n == 7, n=n)
        # joint 2 (id 2) of LP1's ak0d binds at (-74, 74, -150) from the nest; ak65's index 2 is id 5, under joint 1
        j0 = s.read("@0x%08X:vec3" % (arr + 0x80))
        j2 = s.read("@0x%08X:vec3" % (arr + 2 * 0x90 + 0x80))
        h = j2[1] - j0[1]
        r = ((j2[0] - j0[0]) ** 2 + (j2[2] - j0[2]) ** 2) ** 0.5
        s.number("joint2_height", round(h, 1), " cm")
        s.number("joint2_radius", round(r, 1), " cm")
        # (the idle pulse moves the rim joints up and down a little: bind 74 cm up; LP2's ak65 index 2: 22 up, 100 out)
        s.check("LP1 nest skeleton (rim joint ~167 cm out, 50..120 cm up)", 50 < h < 120 and abs(r - 167) < 15, h=h, r=r)
        mask = s.read("@%s+0x158:u32" % a)
        s.check("dead-crater mesh group 1 hidden (LP2's set-up ran on LP1's groups)", (mask & 3) == 1, mask=hex(mask))
    b = units(s, "uAk0B")
    scales = [round(s.read("@%s+0x50:vec3" % u["addr"])[0], 3) for u in b]
    s.number("uAk0B", len(b))
    s.check("every uAk0B at scale 1.0 (LP1)", scales and all(abs(x - 1.0) < 1e-3 for x in scales), scales=scales)
