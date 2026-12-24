r"""Tough4 2026-11-26 (s223-EN11 / Green Eye weak-point hits-to-kill as LP1). Real LP1 (LP1h rig, s223 group 10 / 100,
work\scratch\tough4\lp1_ge*.json): uAk10::damageFilter (0x00774390) sends a hit on shape 0x30..0x37 to part 0..7 and
0x38..0x3B to parts 11..8, capped by the part's life (+0x1124 -> +0x38: 2200 2000 1800 1600 2200 2000 1800 1600
1400 1400 1400 1400); every other shape takes nothing. Guns1 2026-12-23: LP1's MG does 130 per weak-point hit near by
(x1.3 = its record's CoreDamageRatio, 0x007022C0, on every shape 0x30..0x3D per 0x00774370), then the distance falloff:
the same LP1h recording has 14 hits of 94-103 at 14-18 m, and a 100-damage shot can't do 102 or 103. Before, this file read
them as "100, x1". So part 1 breaks after 16-19 MG hits from ~10-13 m, then takes nothing; the 12 parts hold 20800 of its 29800 life (MG alone can't kill it).
Ours (lp1_tough.cpp [Parts] / [PartShapes], lpc\lp1_toughness.ini; life 29800 / 10 = 2980 via [Life] uAk20): the
same per hit at LP1 / 10. Check: fresh s223, group 100 woken (13/10 + s5) and pinned, you hovering 10 m out from its
weak shape 49 (part 1, read from its hit list's world box), MG bursts at it: life max 2980; every part-1 hit takes
13 x the distance falloff until the part has lost 200, then 0; body hits take 0; the life lost = the part damage."""
# Tough4 2026-11-26
NAME = "Green Eye weak point = LP1: part 1 breaks at 200 (x1.3 a hit, less with distance), armour takes nothing"
NEEDS = None
TAGS = ("lp1", "mission", "s223", "ak10", "tough", "weakspot")
XFAIL = None

import math

SHAPE = 49   # 0x31 -> part 1 (LP1 life 2000 -> 200)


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
    s.cleanups.append(lambda: s.call("write", "dev.fire", "0"))
    s.cleanups.append(lambda: s.call("mission", "tough", "pin", "off"))
    s.cleanups.append(lambda: s.call("mission", "tough", "dmglog", "off"))
    # GreenEye2 2026-11-29: the LP1 numbers below are solo numbers. With LP1 AI partners on, the co-op enemy health
    # (CoopHealthPerPlayer / CoopBotWeight host rules, lp1_tough.cpp) scales the Green Eye's life and part lives by the
    # co-op factor (Chris's copy: 1 + 3 bots x 0.5 x 0.5 = 1.75: life 5215, part 1 = 35 hits), which is design. The test
    # forces the solo factor (door `mission tough humans 1 bots 0`) and gives the copy's own rule back afterwards.
    s.cleanups.append(lambda: s.call("mission", "tough", "auto"))
    s.ok("mission", "tough", "humans", "1", "bots", "0")
    s.warp("lp1 223", fresh=True)   # a mission start (Flow4): not a later checkpoint
    skip_demos(s)
    st = s.call("mission", "tough")
    if not st.get("part_rules"):
        s.check("[Parts] installed (python lp1-port/lp1_toughness.py)", False)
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
        want = [u.get("pos") for u in s.call("mission", "ak10").get("units", []) if u.get("record") == 2]   # group 100
        if us and want:
            us.sort(key=lambda u: math.dist(u["pos"], want[0]))
            ge = us[0]
            break
        s.sleep(0.5)
    s.check("group 100's Green Eye is there", ge is not None)
    if not ge:
        return
    addr, tp = ge["addr"], ge["pos"]
    coop = s.call("mission", "tough").get("coop")
    s.number("coop_factor", coop)
    s.check("co-op enemy health factor forced to solo (1.0)", coop is not None and abs(coop - 1.0) < 1e-3, coop=coop)
    s.number("life_max", ge.get("lifeMax"))
    s.check("its life is LP1's / 10 (29800 -> 2980)", abs((ge.get("lifeMax") or 0) - 2980) < 1, life=ge.get("life"), max=ge.get("lifeMax"))
    q = [s.read("@%s+0x%X:f32" % (addr, 0x40 + 4 * i)) for i in range(4)]
    yaw = math.atan2(2 * (q[3] * q[1] + q[0] * q[2]), 1 - 2 * (q[1] * q[1] + q[2] * q[2]))
    s.ok("mission", "tough", "pin", addr, tp[0], tp[1], tp[2], math.degrees(yaw))
    s.ok("teleport", tp[0] + math.sin(yaw) * 1000, tp[1] + 30, tp[2] + math.cos(yaw) * 1000)
    s.sleep(1.5)

    def centre():
        arr = s.read("@0x%08X:u32" % (int(addr, 16) + 0x10D0 + 4))
        sp = s.read("@0x%08X:u32" % (arr + 4 * SHAPE))
        return [(s.read("@0x%08X:f32" % (sp + 0x10 + 4 * i)) + s.read("@0x%08X:f32" % (sp + 0x20 + 4 * i))) / 2 for i in range(3)]
    S = centre()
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
    life0 = ge.get("life")
    for k in range(16):
        tgt = centre()

        def yerr():
            p, t = cam()
            return (math.degrees(math.atan2(tgt[0] - p[0], tgt[2] - p[2])) - math.degrees(math.atan2(t[0] - p[0], t[2] - p[2])) + 540) % 360 - 180

        def perr():
            p, t = cam()
            return math.degrees(math.atan2(tgt[1] - p[1], math.hypot(tgt[0] - p[0], tgt[2] - p[2]))) - \
                math.degrees(math.atan2(t[1] - p[1], math.hypot(t[0] - p[0], t[2] - p[2])))
        settle("dev.turn", yerr, 1.0, 3.0, 150.0)
        settle("dev.turnY", perr, 1.0, 3.0, 100.0, 40)
        settle("dev.turn", yerr, 1.0, 3.0, 150.0, 10)
        s.call("write", "dev.fire", "1")
        s.sleep(0.3)
        s.call("write", "dev.fire", "0")
        s.sleep(0.4)
        if k % 6 == 5:
            s.call("give", "mg")
        left = (s.call("mission", "tough").get("parts_left") or {}).get(addr.upper().replace("0X", "0x")) or []
        if left and left[1] <= 0:
            break
    calls = [x for x in s.call("mission", "tough", "dmg", "since", nxt).get("calls", []) if x.get("class") == "uAk20"]
    part = [x for x in calls if x.get("rule") == "part 1"]
    armour = [x for x in calls if x.get("rule") == "armour"]
    dmg = [x for x in part if (x.get("out") or 0) > 0]
    after = [x for x in part if (x.get("out") or 0) <= 0]
    s.number("part1_damaging_hits", len(dmg))
    s.number("part1_hits_after_break", len(after))
    s.number("armour_hits", len(armour))
    life1 = [u for u in s.call("units", "--class", "uAk20", "--raw").get("units", []) if u["addr"] == addr]
    life1 = life1[0].get("life") if life1 else None
    lost = sum(max(0.0, x.get("drop") or 0) for x in part)
    s.check("weak shape 49 hit (part 1)", len(part) > 0, n=len(part))
    s.check("each part-1 hit = LP1's 130 / 10 before the distance falloff", bool(dmg) and all(abs(x["out"] - 13.0) < 0.05 for x in dmg),
            outs=[x["out"] for x in dmg][:24])
    drops = [x.get("drop") or 0 for x in dmg]
    # you hover 10 m out: a hit from up to 10 m takes 13, from 10-12.5 m LP1's 13 x (1 - 0.15 x 1.0..1.25) = 11.05..10.56
    # (the log's shot_dist is to the unit's root, ~30 m here: no use for this)
    s.check("life lost per hit = 13 up to 10 m, 11.05 falling to 10.4 just beyond (LP1's distance falloff)",
            bool(dmg) and all(abs(v - 13.0) < 0.05 or 10.4 <= v <= 11.1 for v in drops[:-1]), drops=[round(v, 2) for v in drops][:24])
    s.check("part 1 breaks once it has lost LP1's 2000 / 10, then takes 0",
            16 <= len(dmg) <= 20 and abs(sum(drops) - 200.0) < 0.5 and all((x.get("out") or 0) == 0 for x in after),
            damaging=len(dmg), total=round(sum(drops), 2), after=len(after))
    s.check("body (armour) hits take nothing", all((x.get("out") or 0) == 0 and (x.get("drop") or 0) <= 0.01 for x in armour), n=len(armour))
    s.check("life lost = the part damage only", life0 is not None and life1 is not None and abs((life0 - life1) - lost) < 1.0,
            life0=life0, life1=life1, part_lost=round(lost, 2))
