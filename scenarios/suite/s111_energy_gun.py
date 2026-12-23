"""Wp03 2026-12-02 (parity s111-OB03; lp1\\lp1_wp03.cpp, lp1-port\\lp1_wp03.py): LP1's Energy Gun in s111 is LP2's own
uWp03 (Capcom's port of LP1's gun) with LP1's data and rules. Picked up, charged, locked on and fired at a nest:
1. the s111 pickup (LP1 record Wp 14, (3323, 101, -18942)) is a uWp03, alive, and you take it (rc.press 9);
2. charge: level 1 at once, level 2 after 2 s of holding (LP1: 60 frames at 30 Hz; LP1b measured 2.0-2.1 s);
3. lock-on: LP1's energy-gun search (range 80 m, cone 12 deg) picks the nest you aim at (player +0x16C0);
4. the shot: a level-2 shell homes onto the nest and takes 75 (LP1 750 / 10), a level-1 shell 20 (LP1 200 / 10),
   each shot costs T-ENG 3 / 0.5 (LP1 12 / 2 at its 120 Hz step); LP1's effects and SEs are made instead of LP2's;
   with no T-ENG the release shoots nothing (LP1);
5. kill: level-2 shots until the nest (LP1 1500 -> ours 150 solo) is dead: 2 shots, as in LP1;
6. carried on: [Rules] Loadout = Custom (LP2 carries what you hold) to s104: still in your hand, its archive pinned, and
   it charges / fires there; [Rules] Loadout = Game (default, Loadout1 2026-12-08, LP1's rule) a new mission start
   (s104 again) gives LP1's start set instead (MG in your hand, no energy gun). Roar5 2026-12-22: step 6 warped to
   s104 with the default rule since Loadout1 and failed there (a warp to a mission's first stage is a mission start:
   LP1 resets PlInfo). Stage changes inside a mission carry, also by the real exit: roar5_lp1_gun_carry.
Needs the converted data: python lp1-port/lp1_osf.py s111 (the uWp03 pickup + its archive) and
python lp1-port/lp1_wp03.py (textures, effects, SEs)."""
NAME = "s111 energy gun: LP2's uWp03 with LP1's charge, lock-on, homing shell, damage, T-ENG cost, effects"
NEEDS = None
TAGS = ("s111", "energygun")
XFAIL = None

import os
import sys
import time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _aim  # noqa: E402

NEST = (2308.1, 290.5, -19877.8)     # s111's first uAk0D (group 5), 14 m from the gun
PICK = (3323.2, 101.4, -18941.7)
VT_WP03 = 0x01526958
VT_WP30 = 0x01543140   # LP1's MG twin (LP1's start set)


def nest(s):
    for u in s.call("units", "--class", "uAk0D", "--raw").get("units", []):
        if abs(u["pos"][0] - NEST[0]) < 50 and abs(u["pos"][2] - NEST[2]) < 50:
            return u
    return None


def clear_flyers(s):
    """the nests keep sending Trilids (uAk01) across the line of fire: they steal the lock (LP1 picks them too)"""
    for u in s.call("units", "--class", "uAk01", "--near", "60", "--raw").get("units", []):
        if (u.get("life") or 0) > 0:
            s.call("write", "unit:%s.mLife" % u["ref"], 0, unsafe=True)


def charge_fire(s, hold, ref):
    """hold the trigger for <hold> s aimed at the nest; returns (level at release, lock target, T-ENG spent, damage,
    seconds to the hit)"""
    w = s.read("@player+0x1688:u32")
    clear_flyers(s)
    _aim.aim(s, nest(s)["pos"], tol=0.6)
    clear_flyers(s)
    e0 = s.read("@player+0x18E4:f32")
    l0 = s.read("unit:%s.mLife" % ref)
    s.write("dev.fire", 1, undo=False)
    time.sleep(hold)
    lvl = s.call("read", "@0x%08X:u8" % (w + 0x2116), unsafe=True).get("value")
    clear_flyers(s)
    lock = s.read("@player+0x16C0:u32") or 0
    l0 = s.read("unit:%s.mLife" % ref)
    s.write("dev.fire", 0, undo=False)
    t0 = time.time()
    l1, took = l0, None
    while time.time() - t0 < 3.0:
        l1 = s.read("unit:%s.mLife" % ref)
        if l1 is None or l1 != l0:
            took = time.time() - t0
            break
        time.sleep(0.02)
    time.sleep(0.3)
    e1 = s.read("@player+0x18E4:f32")
    return lvl, lock, (e0 or 0) - (e1 or 0), (l0 or 0) - (l1 or 0), took


def run(s):
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.cleanups.append(lambda: s.call("write", "dev.fire", 0))
    s.cleanups.append(lambda: s.call("mission", "tough", "auto"))
    s.party(False)   # LP1 has no AI partners in s111 ([Rules] Lp1Partners Off)
    s.cleanups.append(lambda: s.party(True))
    s.warp("lp1 111", fresh=True)
    s.ok("cheat", "god", "on")
    s.ok("cheat", "notarget", "on")
    s.ok("mission", "tough", "humans", "1", "bots", "0")   # LP1 / 10 is the solo life (Fix2: copies run with AI partners)
    s.check("[LP1Test] EnergyGun on, spawnWp patched, LP1 tables written",
            s.read("lp1.wp03") == 1 and s.read("lp1.wp03Patched") == 1 and s.read("lp1.wp03Tables") == 1,
            on=s.read("lp1.wp03"), patched=s.read("lp1.wp03Patched"), tables=s.read("lp1.wp03Tables"))

    # LP2 keeps a picked-up gun in your loadout record across a mission start (an earlier run's energy gun comes
    # back in your hand); a carried uWp03 means no offer (infinite rounds: never short). Put an MG in your hand.
    for slot in (0, 7):
        a = s.read("@player+0x%X:u32" % (0x1688 + 4 * slot)) or 0
        if a and s.call("read", "@0x%08X:u32" % a, unsafe=True).get("value") == VT_WP03:
            s.call("give", "uWp30", "hand")
            s.sleep(1.5)
    # 1. the pickup
    guns = [w for w in s.call("units", "--class", "uWp*", "--raw").get("units", [])
            if w.get("line") == 38 and abs(w["pos"][0] - PICK[0]) < 100 and abs(w["pos"][2] - PICK[2]) < 100]
    s.check("s111's energy gun pickup is LP2's uWp03 (not the uWp34 stand-in)", [w["class"] for w in guns] == ["uWp03"],
            found=[(w["class"], w["pos"]) for w in guns])
    if not guns or guns[0]["class"] != "uWp03":
        return
    pa = int(guns[0]["addr"], 16)
    s.check("it rests where LP1's does (y 101.4)", abs(guns[0]["pos"][1] - PICK[1]) < 10, pos=guns[0]["pos"])
    offered = []
    for dx, dz in ((45, 45), (60, 0), (0, 60), (-45, 45), (-60, 0)):
        s.teleport(PICK[0] + dx, PICK[1] + 10, PICK[2] + dz, settle=1.5)
        offered = [s.read("@player+0x1FA8:u32") for _ in range(3)]
        if pa in offered:
            break
    s.check("the pickup is offered", pa in offered, offered=[hex(o or 0) for o in offered], gun=hex(pa))
    s.write("rc.press", 9)
    s.sleep(4.0)
    hand = s.read("@player+0x1688:u32") or 0
    s.check("you hold it", hand == pa, hand=hex(hand), gun=hex(pa))
    if hand != pa:
        return

    n = nest(s)
    s.check("the nest is there (solo life 150 = LP1 1500 / 10)", n is not None and abs((n.get("life") or 0) - 150) < 1,
            nest=n and (n["ref"], n.get("life")))
    if not n:
        return
    ref = n["ref"]

    # 2.-4. a level-1 shot (0.4 s) and a level-2 shot (2.4 s)
    misses1 = 0
    for _ in range(3):   # a Trilid crossing the shell's way takes the hit (LP1 the same; 15:08 a level-1 shell hit 3.5 m short)
        lv1 = charge_fire(s, 0.4, ref)
        if lv1[3] > 0:
            break
        misses1 += 1
    s.number("lv1_misses", misses1)
    s.number("lv1_damage", lv1[3])
    s.number("lv1_teng", round(lv1[2], 2))
    s.check("level-1 shot: level 1, locked on the nest, 20 damage (LP1 200)", lv1[0] == 1 and lv1[1] == int(n["addr"], 16) and abs(lv1[3] - 20) < 0.5,
            level=lv1[0], lock=hex(lv1[1]), nest=n["addr"], damage=lv1[3], hit_after=lv1[4])
    s.check("level-1 shot cost 0.5 T-ENG (LP1 2 x its 120 Hz step)", 0.4 < lv1[2] < 0.7, spent=lv1[2])
    fx0, se0, lp2 = s.read("lp1.wp03Fx"), s.read("lp1.wp03Se"), s.read("lp1.wp03Lp2Fx")
    misses = 0
    for _ in range(3):   # a Trilid crossing the shell's way takes the hit (LP1 the same); the ledge edge too
        lv2 = charge_fire(s, 2.4, ref)
        if lv2[3] > 0:
            break
        misses += 1
    s.number("lv2_misses", misses)
    s.number("lv2_damage", lv2[3])
    s.number("lv2_hit_s", round(lv2[4] or -1, 3))
    s.check("level-2 shot: level 2 after 2 s, locked, 75 damage (LP1 750)", lv2[0] == 2 and lv2[1] == int(n["addr"], 16) and abs(lv2[3] - 75) < 0.5,
            level=lv2[0], lock=hex(lv2[1]), damage=lv2[3], hit_after=lv2[4])
    s.check("level-2 shot cost 3 T-ENG (LP1 12 x 0.25)", 2.8 < lv2[2] < 3.3, spent=lv2[2])
    s.check("the level-2 shell flies at LP1's 18 m/s (14 m: hit within 0.5..1.1 s)", lv2[4] is not None and 0.5 < lv2[4] < 1.1, hit_after=lv2[4])
    fx1, se1, lp21 = s.read("lp1.wp03Fx"), s.read("lp1.wp03Se"), s.read("lp1.wp03Lp2Fx")
    s.check("LP1's effects (charge, charged, shot, shell, hit = 5) and SEs (10, 11, 12, shot, hit = 5) instead of LP2's",
            fx1 - fx0 >= 5 and se1 - se0 >= 5 and lp21 - lp2 >= 5, fx=fx1 - fx0, se=se1 - se0, lp2_replaced=lp21 - lp2)

    # 4b. LP1 shoots nothing with an empty T-ENG gauge (vfunc_347: holder +0x1224 == 0)
    e_keep = s.read("@player+0x18E4:f32")
    d0, f0, x0 = s.read("lp1.wp03Dry"), s.read("lp1.wp03Fires"), s.read("lp1.wp03Fx")
    s.call("write", "@player+0x18E4:f32", 0, unsafe=True)
    dry = charge_fire(s, 0.4, ref)
    s.call("write", "@player+0x18E4:f32", e_keep, unsafe=True)
    # (LP2 doesn't even start the shot at 0 T-ENG; lp1_wp03.cpp's own guard counts lp1.wp03Dry when it gets that far)
    s.check("no T-ENG: the release makes no shell, no damage (LP1)", s.read("lp1.wp03Fires") == f0 and dry[3] == 0,
            shots=s.read("lp1.wp03Fires") - f0, dry=s.read("lp1.wp03Dry") - d0, fx=s.read("lp1.wp03Fx") - x0, damage=dry[3])

    # 5. the kill: level-2 shots until the nest is dead (LP1: 2 for a fresh nest; here 150 - 20 - 75 = 55 left: 1 more)
    shots = 0
    while shots < 4:
        if (s.read("unit:%s.mLife" % ref) or 0) <= 0:
            break
        charge_fire(s, 2.4, ref)
        shots += 1
    left = s.read("unit:%s.mLife" % ref)
    s.number("kill_shots", shots)
    s.check("one more level-2 shot kills the nest (150 = 20 + 75 + 75: LP1's hits to kill)", shots == 1 and (left or 0) <= 0,
            shots=shots, life=left)

    # 6. carried on (Chris 2026-12-02: picked-up guns carry over, as LP2 keeps them). Since Loadout1 (Chris 12-08: LP1
    # missions start with what LP1 gives) only inside a mission with [Rules] Loadout = Game; s111 is Mission 1's last
    # stage, and s104 is a mission start. With Loadout = Custom LP2 carries it everywhere: to s104 and it works there.
    s.ini("Rules.Loadout", "Custom")
    s.warp("lp1 104")
    s.ok("cheat", "god", "on")
    s.ok("cheat", "notarget", "on")
    h = s.read("@player+0x1688:u32") or 0
    vt = s.call("read", "@0x%08X:u32" % h, unsafe=True).get("value") if h else 0
    s.check("s104: the energy gun is still in your hand (its archive kept resident)", vt == VT_WP03 and s.read("lp1.wp03Pinned") == 1,
            hand=hex(h), vtable=hex(vt or 0), pinned=s.read("lp1.wp03Pinned"))
    if vt == VT_WP03:
        f0, x0, e0 = s.read("lp1.wp03Fires"), s.read("lp1.wp03Fx"), s.read("@player+0x18E4:f32")
        s.write("dev.fire", 1, undo=False)
        time.sleep(2.4)
        lvl = s.call("read", "@0x%08X:u8" % (h + 0x2116), unsafe=True).get("value")
        s.write("dev.fire", 0, undo=False)
        time.sleep(1.0)
        s.check("s104: it charges to level 2, fires, costs 3 T-ENG, LP1's effects",
                lvl == 2 and s.read("lp1.wp03Fires") == f0 + 1 and s.read("lp1.wp03Fx") - x0 >= 3 and
                2.8 < (e0 or 0) - (s.read("@player+0x18E4:f32") or 0) < 3.3,
                level=lvl, shots=s.read("lp1.wp03Fires") - f0, fx=s.read("lp1.wp03Fx") - x0)

    # 6b. Loadout = Game: a mission start gives LP1's start set (cMissionBase::start resets PlInfo): the MG in your hand,
    # no energy gun in any slot
    s.ini("Rules.Loadout", "Game")
    s.warp("lp1 104", fresh=True)
    s.ok("cheat", "god", "on")
    s.ok("cheat", "notarget", "on")
    h = 0
    t0 = time.time()
    while time.time() - t0 < 8:   # lp1_loadout.cpp applies the set a second or two after your body stands
        if s.read("lp1.loadoutApplied") == 1:
            break
        time.sleep(0.25)
    h = s.read("@player+0x1688:u32") or 0
    vts = []
    for slot in range(8):
        a = s.read("@player+0x%X:u32" % (0x1688 + 4 * slot)) or 0
        vts.append(s.call("read", "@0x%08X:u32" % a, unsafe=True).get("value") if a else 0)
    s.check("Loadout = Game, s104 mission start: LP1's start set (MG in your hand, no energy gun)",
            s.read("lp1.loadoutApplied") == 1 and vts[0] == VT_WP30 and VT_WP03 not in vts,
            hand=hex(h), vtables=[hex(v or 0) for v in vts])
