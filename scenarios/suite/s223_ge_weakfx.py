r"""GreenEye 2026-11-28 (s223 Green Eye weak points as LP1: break effects, break SE, glow, switched-off shapes).
LP1 (LostPlanetDX10.exe; LP1h measured 2026-11-28, work\scratch\greeneye\r2\lp1_a.json):
- a part's break (0x00781460): AK_1000 request 53 (LP1h lp1_se_req at both break steps), the record's burst effect
  at once, `wait` frames later the second effect with a keep mask; stage 1: ak1004 groups 11..14 (masks 0x400..0x2000),
  stage 2: ak1004 group 10 (0x1000000) + ak1038; effects live while mask & unit +0x1140; LP1h +0x1140:
  00807FFE (start) -> 00FFFC02 (outer 8 broken) -> 01FFC002 (inner 4 broken).
- glow (0x007BBB20 per material id): (255, 255 f, 255 f, (2 - r) x 3) -> scale 3 at full life x the sacs' colour.
- a switched-off hit shape is out of the collision (LP1 0x009B65A0 +0x87; LP2 0x00F9E7B0 node +0x177): shots pass.
Ours: lp1_greeneye.cpp (data lp1_ak10_fx.py -> lpc\fx\ak10). Door `mission greeneye`, `mission tough gebreak`."""
# GreenEye 2026-11-28
NAME = "Green Eye weak points: LP1's break SE / effects / keep masks, sac glow, switched-off shapes let shots through"
NEEDS = None
TAGS = ("lp1", "mission", "s223", "ak10", "tough", "geweakfx")
XFAIL = None

import math


def skip_demos(s, secs=8.0):
    t = 0.0
    while t < secs:
        if s.call("mission", "demo").get("state") == "playing":
            s.call("mission", "demo", "skip")
            s.sleep(1.5)
            t += 1.5
        else:
            s.sleep(0.5)
            t += 0.5


def run(s):
    s.cleanups.append(lambda: s.call("party", "on"))
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.cleanups.append(lambda: s.call("fly", "off"))
    s.cleanups.append(lambda: s.call("mission", "tough", "pin", "off"))
    s.cleanups.append(lambda: s.call("mission", "tough", "dmglog", "off"))
    s.warp("lp1 104")
    s.warp("lp1 223", fresh=True)
    skip_demos(s)
    g0 = s.call("mission", "greeneye")
    if not g0.get("data"):
        s.check("lpc\\fx\\ak10\\ak10_fx.txt there (python lp1-port/lp1_ak10_fx.py)", False, status=g0)
        return
    s.ok("cheat", "god", "on")
    s.ok("cheat", "notarget", "on")
    s.ok("party", "off")
    s.ok("teleport", 12476.8, 102.1, -54292.2)
    s.sleep(0.5)
    s.ok("mission", "flag", "13", "10", "1")
    s.call("mission", "fire", "s5")
    skip_demos(s, 6.0)
    s.call("give", "mg")
    ge = None
    for _ in range(40):
        us = s.call("units", "--class", "uAk20", "--raw").get("units", [])
        want = [u.get("pos") for u in s.call("mission", "ak10").get("units", []) if u.get("record") == 2]
        if us and want:
            us.sort(key=lambda u: math.dist(u["pos"], want[0]))
            ge = us[0]
            break
        s.sleep(0.5)
    s.check("group 100's Green Eye is there", ge is not None)
    if not ge:
        return
    addr, tp = ge["addr"], ge["pos"]
    a = int(addr, 16)
    key = "0x%08X" % a
    s.ok("mission", "tough", "pin", addr, tp[0], tp[1], tp[2], 0)
    s.ok("teleport", tp[0], tp[1] + 30, tp[2] + 1000)
    s.sleep(1.5)

    def unit():
        return (s.call("mission", "greeneye").get("units") or {}).get(key) or {}

    def active(shape):   # LP2 hit list node +0x177 (in the collision)
        arr = s.read("@0x%08X:u32" % (a + 0x10D4))
        node = s.read("@0x%08X:u32" % (arr + 4 * shape))
        return s.read("@0x%08X:u8" % (node + 0x177))

    def centre(shape):
        arr = s.read("@0x%08X:u32" % (a + 0x10D4))
        sp = s.read("@0x%08X:u32" % (arr + 4 * shape))
        return [(s.read("@0x%08X:f32" % (sp + 0x10 + 4 * i)) + s.read("@0x%08X:f32" % (sp + 0x20 + 4 * i))) / 2 for i in range(3)]

    u0 = unit()
    s.check("start: keep bits = LP1h's 00807FFE", u0.get("keep_bits") == "0x00807FFE", unit=u0)
    gl = u0.get("glow") or {}
    s.check("start: outer sacs' glow scale = LP1's 3 x the sac colour (0, 0.7, 0.28) at full life",
            all(gl.get(str(e)) == [3, 3, 3] for e in range(2, 10)), glow=gl)
    s.check("start: outer weak shapes in the collision, inner / core out (LP1 setup)",
            all(active(x) == 1 for x in range(0x30, 0x38)) and all(active(x) == 0 for x in range(0x38, 0x3E)),
            on=[active(x) for x in range(0x30, 0x3E)])

    g1 = s.call("mission", "greeneye")
    s.ok("mission", "tough", "gebreak", addr, "1")
    s.sleep(0.2)
    g2 = s.call("mission", "greeneye")
    s.sleep(0.8)
    g3 = s.call("mission", "greeneye")
    s.check("part 1 break: LP1's SE (AK_1000 53) played", g2.get("se_played", 0) == g1.get("se_played", 0) + 1, before=g1.get("se_played"), after=g2.get("se_played"))
    live = [x["efl"].split("\\")[-1] for x in g3.get("live", []) if x.get("owner") == key]
    s.check("part 1 break: burst at once + LP1's later effect ak1020 group 5 (keep 0x00010000) after 12 frames",
            g3.get("spawned", 0) - g1.get("spawned", 0) == 2 and "ak1020_g5" in live, spawned=g3.get("spawned", 0) - g1.get("spawned", 0), live=live)
    s.check("part 1 broken: shape 0x31 out of the collision", active(0x31) == 0, on=active(0x31))

    # shots at the broken part's spot pass through: no hit on shape 0x31 any more (Tough5's build: 0-damage hits on it)
    S = centre(0x31)
    C = [tp[0], tp[1] + 600, tp[2]]
    d = [S[i] - C[i] for i in range(3)]
    ln = math.sqrt(sum(v * v for v in d)) or 1.0
    s.ok("fly", "on")
    s.ok("teleport", *[S[i] + d[i] / ln * 1000 for i in range(3)])
    s.sleep(1.0)
    sign = {}

    def cam():
        r = s.call("read", "camera")
        return r["pos"], r["target"]

    def settle(field, err, tol, gain, cap, n=60):
        for _ in range(n):
            e = err()
            if abs(e) < tol:
                return
            rate = max(-cap, min(cap, gain * e)) * sign.get(field, 1)
            s.call("write", field, "%.1f" % rate)
            s.sleep(0.15)
            s.call("write", field, "0")
            if field not in sign:
                sign[field] = -1 if abs(err()) > abs(e) else 1

    nxt = s.call("mission", "tough", "dmglog", "on").get("next", 0)
    for k in range(6):
        tgt = centre(0x31)

        def yerr():
            p, t = cam()
            return (math.degrees(math.atan2(tgt[0] - p[0], tgt[2] - p[2])) - math.degrees(math.atan2(t[0] - p[0], t[2] - p[2])) + 540) % 360 - 180

        def perr():
            p, t = cam()
            return math.degrees(math.atan2(tgt[1] - p[1], math.hypot(tgt[0] - p[0], tgt[2] - p[2]))) - \
                math.degrees(math.atan2(t[1] - p[1], math.hypot(t[0] - p[0], t[2] - p[2])))
        settle("dev.turn", yerr, 1.0, 3.0, 150.0)
        settle("dev.turnY", perr, 1.0, 3.0, 100.0, 40)
        s.call("write", "dev.fire", "1")
        s.sleep(0.3)
        s.call("write", "dev.fire", "0")
        s.sleep(0.3)
    calls = [x for x in s.call("mission", "tough", "dmg", "since", nxt).get("calls", []) if x.get("class") == "uAk20"]
    on31 = [x for x in calls if x.get("shape") == 0x31]
    s.number("hits_on_broken_shape", len(on31))
    s.number("hits_elsewhere", len(calls) - len(on31))
    s.check("shots at the broken sac hit no switched-off shape (they pass to what is behind)", len(on31) == 0 and len(calls) > 0,
            on31=len(on31), others=sorted({x.get("shape") for x in calls}))
    s.ok("fly", "off")
    s.ok("mission", "tough", "dmglog", "off")

    for p in (0, 2, 3, 4, 5, 6, 7):
        s.ok("mission", "tough", "gebreak", addr, str(p))
    s.sleep(1.5)
    u1, g4 = unit(), s.call("mission", "greeneye")
    live = [x["efl"].split("\\")[-1] for x in g4.get("live", []) if x.get("owner") == key]
    s.check("stage 1: keep bits = LP1h's 00FFFC02", u1.get("stage") == 1 and u1.get("keep_bits") == "0x00FFFC02", unit=u1)
    s.check("stage 1: LP1's inner-sac effects ak1004 groups 11..14 run (+ 8 broken-sac effects)",
            all("ak1004_g%d" % gg in live for gg in (11, 12, 13, 14)) and sum(1 for x in live if x.startswith("ak1020")) == 8, live=live)
    s.check("stage 1: inner weak shapes in the collision, core still out",
            all(active(x) == 1 for x in range(0x38, 0x3C)) and active(0x3C) == 0 and active(0x3D) == 0,
            on=[active(x) for x in range(0x38, 0x3E)])
    for p in (8, 9, 10, 11):
        s.ok("mission", "tough", "gebreak", addr, str(p))
    s.sleep(1.5)
    u2, g5 = unit(), s.call("mission", "greeneye")
    live = [x["efl"].split("\\")[-1] for x in g5.get("live", []) if x.get("owner") == key]
    s.check("stage 2: keep bits = LP1h's 01FFC002", u2.get("stage") == 2 and u2.get("keep_bits") == "0x01FFC002", unit=u2)
    s.check("stage 2: the core effect ak1004 group 10 runs; inner-sac effects ended with their parts (LP1 keep masks)",
            "ak1004_g10" in live and not any("ak1004_g1%d" % gg in live for gg in (1, 2, 3, 4)) and not any(x.startswith("ak1040") for x in live),
            live=live)
    s.check("stage 2: core shapes 0x3C / 0x3D in the collision", active(0x3C) == 1 and active(0x3D) == 1)
    gl = u2.get("glow") or {}
    s.check("stage 2: core glow entries 14 / 15 set", "14" in gl and "15" in gl, glow=gl)
    s.check("no effect failed to spawn", g5.get("spawn_failed", 0) == 0, failed=g5.get("spawn_failed"))
