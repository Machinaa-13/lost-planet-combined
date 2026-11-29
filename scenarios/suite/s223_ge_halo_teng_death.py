r"""GreenEye2 2026-11-29 (s223 Green Eye 1:1, parity s223-EN11): what GreenEye left open.
LP1 (LostPlanetDX10.exe):
- Halos: nearly every Green Eye effect emits from a line of the rEffectStrip effect\em_AK\em_ak1000 on the owner's skin
  (0x004EE1E0 / 0x00498910; flag 0x40). ak1020's orange halo fans (type 10, lines 35..42 = the sacs beside the head)
  and the burst rays sat at the Green Eye's joint 0 inside the body in ours. lp1_ak10_fx.py now puts every strip element
  on its line (main joint, bind-pose centre, box), holds LP1's 'hold while emitting' particles with an envelope hold.
- T-ENG: every part break drops 650 T-ENG in 4 pickups (0x00781460 -> FUN_00779550 -> FUN_00863900; LP2 0x00CE3FE0).
- Death: the core shapes 0x3C / 0x3D take hits whole at stage 2 (uAk10::damageFilter 0x00774390); life 0 ->
  uAk10::actMode4 0x00781AC0: motion 0x6F, then the ice carcass (LP2 slot 321 / 322, acts 0x16 / 0x17 as uAk08).
  Before stage 2 the core is off and the parts hold only 20800 of 29800: no death.
  Design (Chris 2026-11-29): NOT killable in Mission 0. On s223 the core can be shot but life keeps the floor of 1
  ([LP1Test] GreenEyeDeath=1: LP1's death only on other LP1 stages). The death code is tested here with the door's
  test switch `mission ak10 death 2` (also on s223), put back to 1 afterwards.
Ours: lp1_ak10_fx.py (data), lp1_greeneye.cpp (T-ENG, death ends the effects), lp1_ak10.cpp (death). Door:
`mission greeneye`, `mission tough gebreak`, `mission ak10 core <unit>` (test: the core's last hit)."""
# GreenEye2 2026-11-29
NAME = "Green Eye: halos on LP1's strip emitters (held), T-ENG per part break, never dies in s223 (death code by test switch)"
NEEDS = None
TAGS = ("lp1", "mission", "s223", "ak10", "tough", "gedeath", "geweakfx")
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
    s.cleanups.append(lambda: s.call("mission", "tough", "pin", "off"))
    s.cleanups.append(lambda: s.call("mission", "ak10", "death", "1"))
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
    s.ok("teleport", tp[0] + 6000, tp[1] + 100, tp[2] + 6000)
    s.sleep(1.5)

    def u32(x):
        return s.read("@0x%08X:u32" % x)

    def f32(x):
        return s.read("@0x%08X:f32" % x)

    def pickups():
        return len(s.call("units", "--class", "uOm7000", "--raw", "--limit", "0").get("units", []))

    def ak():
        return next((x for x in s.call("mission", "ak10").get("units", []) if x.get("record") == 2), {})

    # T-ENG: part 0's break drops 4 pickups
    n0, t0 = pickups(), s.call("mission", "greeneye").get("teng_drops", 0)
    s.ok("mission", "tough", "gebreak", addr, "0")
    s.sleep(1.0)
    n1, g1 = pickups(), s.call("mission", "greeneye")
    s.number("teng_pickups_per_break", n1 - n0)
    s.check("part 0 break: LP1's T-ENG drop (4 uOm7000 pickups, 650 T-ENG)", g1.get("teng_drops", 0) == t0 + 1 and n1 - n0 == 4,
            drops=g1.get("teng_drops"), failed=g1.get("teng_failed"), pickups_before=n0, after=n1)

    # Halos: ak1020 group 4 (part 0, the right front sac): emitters on the sac (line 35, joint 0 + (870, 533, -630)),
    # not at the Green Eye's joint 0; its fans' particles held (LP1: as long as the keep mask holds)
    s.sleep(4.0)
    fx = next((x["fx"] for x in s.call("mission", "greeneye").get("live", []) if x.get("owner") == key and x["efl"].endswith("ak1020_g4")), None)
    s.check("part 0 broken: ak1020 group 4 (halo, drips) alive 5 s later", fx is not None)
    if fx:
        u = int(fx, 16)
        n = u32(u + 0x1C0) & 0xFFFF
        arr = u32(u + 0x1CC)
        root = [f32(u + 0x30 + 4 * k) for k in range(3)]
        far, held = 0, 0
        for i in range(n):
            ia = arr + i * 0x230
            e = [f32(ia + 0xB0 + 4 * k) for k in range(3)]
            if math.dist(e, root) > 600.0:
                far += 1
            if u32(ia):
                held += 1
        s.number("halo_instances_on_strip", far)
        s.number("halo_instances_with_particles", held)
        s.check("ak1020 g4: its strip elements emit at the sac, not at joint 0 (LP1 em_ak1000 line 35)", far >= 6, far=far, of=n)
        s.check("ak1020 g4: particles alive 5 s after the break (LP1's hold while emitting)", held >= 4, held=held, of=n)

    # No death before stage 2
    s.ok("mission", "ak10", "core", addr)
    s.sleep(1.0)
    k1 = ak()
    s.check("stage 0: a would-be killing hit leaves life 1 (core off, parts hold 20800 / 29800: no death)",
            not k1.get("dying") and (k1.get("life") or 0) >= 1.0, unit=k1)

    # Stage 2, then the core's last hit: LP1's death
    for p in range(1, 12):
        s.ok("mission", "tough", "gebreak", addr, str(p))
        s.sleep(0.1)
    s.sleep(1.5)
    g2 = s.call("mission", "greeneye")
    s.check("all 12 parts: 12 T-ENG drops (48 pickups)", g2.get("teng_drops", 0) == t0 + 12, drops=g2.get("teng_drops"))
    st = ((g2.get("units") or {}).get(key) or {}).get("stage")
    s.check("stage 2 reached", st == 2, stage=st)
    s.ok("mission", "ak10", "death", "1")
    s.ok("mission", "ak10", "core", addr)
    s.sleep(1.0)
    k2 = ak()
    s.check("s223 by design (Chris 2026-11-29): the core's last hit at stage 2 leaves life 1, no death",
            not k2.get("dying") and (k2.get("life") or 0) >= 1.0, unit=k2)
    s.check("s223: still not dying 3 s later", (s.sleep(3.0) or True) and not ak().get("dying"), unit=ak())
    # the death code itself (later LP1 stages): test switch on s223
    s.ok("mission", "ak10", "death", "2")
    s.ok("mission", "ak10", "core", addr)
    s.sleep(1.0)
    k2 = ak()
    s.check("death switch on (test): core hit at stage 2: dying, act (4, 0) = LP1's motion 0x6F", k2.get("dying") is True and str(k2.get("act", "")).startswith("(4, 0x00)"), unit=k2)
    g3 = s.call("mission", "greeneye")
    live = [x["efl"] for x in g3.get("live", []) if x.get("owner") == key]
    s.check("dead: its effects end (keep bits 0; mask-0 effects end at the death, LP1 0x00900E30)", not live, live=live)
    carcass = None
    for _ in range(30):
        s.sleep(0.5)
        k3 = ak()
        if str(k3.get("act", "")).startswith("(4, 0x16)") or str(k3.get("act", "")).startswith("(4, 0x17)"):
            carcass = k3
            break
    s.check("motion 0x6F ends -> the ice carcass (LP2 slot 321, act 0x16)", carcass is not None, unit=ak())
