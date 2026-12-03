"""Kin2 (2026-11-07, Chris in s102: "large Akrid drawn as white silhouettes ... supposed to be sort of clear"): frozen
Akrid (LP1's placed frozen uAk89 corpses, variant 16 = act (4, 0x83), and every Akrid killed in the snow) use LP2's
freeze shader, lit by the hemisphere light of their light group; the LP1 stages' hemisphere (env_mod, 1.15) saturates it
to flat white. lp1_akrid.cpp moves frozen units to LP2's character light rig (group 0x10000) on LP1 stages; round 2 (Chris: "sort of clear and also show the
T-energy inside"): the ice is see-through (mUCharFlag2 +0xD84 bit 0x20000000, mMaterialTransparency 128) and LP2's
T-ENG pickup glow (act_om7000_ikd_Ewaiting x3) sits in the body like LP1's core."""
NAME = "s102: frozen Akrid lit by LP2's character rig (not white)"
NEEDS = None
TAGS = ("lp1", "s102", "akrid")
XFAIL = None


def run(s):
    s.call("cheat", "god", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.warp("lp1 102")
    s.wait_frames(30)
    r = s.units("--class", "uAk89", "--kind", "all", "--limit", "0", "--raw")
    units = r if isinstance(r, list) else r.get("units", [])
    frozen = []
    s.sleep(3)   # the glows come one every 0.4 s
    for u in units:
        a = u["addr"]
        if s.read("@%s+0x1D94:u32" % a) and ((s.read("@%s+0xB20:u32" % a) >> 16) & 0xFF) == 1:
            frozen.append((a, s.read("@%s+0x14C:u32" % a)))
    s.number("frozen_uAk89", len(frozen))
    s.check("LP1's frozen uAk89 corpses present (s102: 3, variant 16)", len(frozen) >= 2, n=len(frozen))
    bad = [hex(g) for a, g in frozen if (g & 0x2000) or not (g & 0x10000)]
    s.check("every frozen Akrid on light group 0x10000, none on 0x2000", not bad, groups=[hex(g) for a, g in frozen])
    clear = [(a, s.read("@%s+0xD84:u32" % a), s.read("@%s+0xD0C:u8" % a)) for a, g in frozen]
    s.check("frozen Akrid see-through (flag2 0x20000000, material alpha 128)",
            all((f2 & 0x20000000) and al == 128 for a, f2, al in clear), got=[(hex(f2), al) for a, f2, al in clear])
    import math
    every = s.units("--kind", "all", "--limit", "0", "--raw")
    every = every if isinstance(every, list) else every.get("units", [])
    glows = []
    for a, g in frozen:
        arr = s.read("@%s+0x254:u32" % a)
        p = s.read("@0x%08X:vec3" % (arr + 0x80))
        glows.append(sum(1 for x in every if x.get("line") == 48 and math.dist(x["pos"], p[:3]) < 120))
    s.number("glows_per_frozen", glows)
    # Foes 2026-12-02: the glow count is [LP1Test] Lp1IceCore (default 1 since Chris 11-08 "glow less"; was 3)
    want = s.read("ini:LP1Test.Lp1IceCore")
    want = int(want) if isinstance(want, (int, float)) or (isinstance(want, str) and want.strip().isdigit()) else 1
    s.check("Lp1IceCore T-ENG glows inside each frozen Akrid", glows and all(n >= min(want, 4) for n in glows), glows=glows, want=want)
