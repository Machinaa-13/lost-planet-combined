"""Kin2 (2026-11-07, Chris in s102: "large Akrid drawn as white silhouettes ... supposed to be sort of clear"): frozen
Akrid (LP1's placed frozen uAk89 corpses, variant 16 = act (4, 0x83), and every Akrid killed in the snow) use LP2's
freeze shader, lit by the hemisphere light of their light group; the LP1 stages' hemisphere (env_mod, 1.15) saturates it
to flat white. lp1_akrid.cpp moves frozen units to LP2's character light rig (group 0x10000) on LP1 stages; round 2 (Chris: "sort of clear and also show the
T-energy inside"): the ice is see-through (mUCharFlag2 +0xD84 bit 0x20000000, mMaterialTransparency 128) and LP2's
T-ENG pickup glow (act_om7000_ikd_Ewaiting x3) sits in the body like LP1's core.
Hive10 2026-12-23: LP2's rig made the ice blue (LP1's is grey-white: its ice takes no stage light). Frozen units keep
LP1's light group now, and mCorrectColor (freeze work +0x70) cancels the light's strength: colour = ice x (1 / light - 1)
/ 1.85, so (ice + colour x 1.85) x light = ice. Checked in s102 (placed corpses) and s111 (a Sepia killed here)."""
import time

NAME = "s102 / s111: frozen Akrid in LP1's unlit ice (not blue, not white)"
NEEDS = None
TAGS = ("lp1", "s102", "akrid", "deadlook")
XFAIL = None


def unlit(s, addrs):
    """(ok, {colours}): LP2's constant is gone and the three colours stand to each other as the ice picture's do"""
    got = []
    for a in addrs:
        fw = s.read("@%s+0x1D88:u32" % a) or 0
        got.append([round(s.read("@0x%08X:f32" % (fw + 0x70 + 4 * i)) or 0, 3) for i in range(3)] if fw else None)
    ok = bool(got) and all(c and abs(c[0] - 0.41) + abs(c[2] - 0.46) > 0.02 and abs(c[2] * 0.66 - c[0] * 0.71) < 0.01 and -0.36 < c[0] < 3.3
                           for c in got)
    s.number("ice_colour", got)
    return ok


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
    bad = [hex(g) for a, g in frozen if (g & 0x10000) or not (g & 0x2000)]
    s.check("every frozen Akrid in LP1's light group 0x2000, none in LP2's human rig 0x10000 (blue)", not bad,
            groups=[hex(g) for a, g in frozen])
    s.check("s102: ice colour set from the light, not LP2's 0.41 / 0.41 / 0.46", unlit(s, [a for a, g in frozen]))
    clear = [(a, s.read("@%s+0xD84:u32" % a), s.read("@%s+0xD0C:u8" % a)) for a, g in frozen]
    s.check("frozen Akrid see-through (flag2 0x20000000, material alpha 128)",
            all((f2 & 0x20000000) and al == 128 for a, f2, al in clear), got=[(hex(f2), al) for a, f2, al in clear])
    import math
    every = s.units("--kind", "all", "--limit", "0", "--raw")
    every = every if isinstance(every, list) else every.get("units", [])
    at = s.read("ini:LP1Test.Lp1IceCoreAt")
    at = int(at) if isinstance(at, (int, float)) or (isinstance(at, str) and at.strip().isdigit()) else 2
    glows = []
    for a, g in frozen:
        arr = s.read("@%s+0x254:u32" % a)
        p = s.read("@0x%08X:vec3" % (arr + 0x80))
        if at == 2:   # Dead2 2026-12-10: the glow sits on the hub joint (most children; joint +5 = parent)
            n = s.read("@%s+0x250:u8" % a) or 0
            kids = [0] * 256
            for i in range(n):
                par = s.read("@0x%08X:u8" % (arr + i * 0x90 + 5))
                if par is not None and par < n: kids[par] += 1
            hub = max(range(1, n), key=lambda i: (kids[i], -i)) if n > 1 else 0
            hub = hub if kids[hub] > kids[0] else 0
            p = s.read("@0x%08X:vec3" % (arr + hub * 0x90 + 0x80))
        glows.append(sum(1 for x in every if x.get("line") == 48 and math.dist(x["pos"], p[:3]) < 120))
    s.number("glows_per_frozen", glows)
    # Foes 2026-12-02: the glow count is [LP1Test] Lp1IceCore (default 1 since Chris 11-08 "glow less"; was 3)
    want = s.read("ini:LP1Test.Lp1IceCore")
    want = int(want) if isinstance(want, (int, float)) or (isinstance(want, str) and want.strip().isdigit()) else 1
    s.check("Lp1IceCore T-ENG glows inside each frozen Akrid (at its %s)" % ("hub joint" if at == 2 else "root/mean"), glows and all(n >= min(want, 4) for n in glows), glows=glows, want=want)
    # Dead1 2026-12-09 (P3): LP1's own T-ENG pickup glow (twin set om700005_g0) instead of LP2's big one, and the freeze
    # work's mTransparency held at 0.5 after the freeze (LP2 0.7 = less see-through than LP1). lp1_akrid.cpp IceFrame.
    tr = []
    for a, g in frozen:
        fw = s.read("@%s+0x1D88:u32" % a) or 0
        tr.append(round(s.read("@0x%08X:f32" % (fw + 0x6C)) or 0, 3) if fw else None)
    wt = s.read("ini:LP1Test.Lp1IceTransp")
    try:
        wt = float(wt) if wt not in (None, "") else 0.5
    except (TypeError, ValueError):
        wt = 0.5
    s.number("ice_transparency", tr)
    s.check("frozen Akrid ice transparency %.2f (LP2's 0.7 too opaque)" % wt,
            wt < 0 or all(v is not None and abs(v - wt) < 0.01 for v in tr), got=tr)
    # s111 is the bright stage (light 0.8-1.3): LP2's constant made the ice flat white there
    s.warp("lp1 111")
    s.wait_frames(30)
    s.call("cheat", "notarget", "on")
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.teleport(132, 1400, -27043, settle=1.0)
    t0, live = time.time(), []
    while time.time() - t0 < 25 and not live:
        r = s.units("--class", "uAk0B", "--kind", "all", "--limit", "0", "--raw")
        r = r if isinstance(r, list) else r.get("units", [])
        live = [u for u in r if (u.get("life") or 0) > 0]
        time.sleep(0.5)
    s.check("s111: a live Sepia to kill", bool(live))
    if not live:
        return
    u = live[0]
    s.ok("write", "unit:%s.mLife" % u["ref"], "0", unsafe=True)
    done, t0 = False, time.time()
    while time.time() - t0 < 8 and not done:
        fw = s.read("@%s+0x1D88:u32" % u["addr"]) or 0
        done = bool(s.read("@%s+0x1D94:u32" % u["addr"]) and fw and (s.read("@0x%08X:f32" % (fw + 0x64)) or 9) <= 0)
        time.sleep(0.05)
    s.check("s111: the killed Sepia froze", done)
    if done:
        grp = s.read("@%s+0x14C:u32" % u["addr"])
        s.check("s111: in LP1's light group", bool(grp & 0x2000) and not grp & 0x10000, group=hex(grp))
        s.check("s111: ice colour set from the light, not LP2's 0.41 (flat white)", unlit(s, [u["addr"]]))
