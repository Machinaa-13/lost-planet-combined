"""Roar6 2026-12-23 (Chris: "Modifier"): KEEP WEAPONS ([Rules] KeepWeapons, host rule, Off by default = LP1's rule;
lp1\\lp1_loadout.cpp). The energy gun from Mission 1 (s111) into Mission 2 (s102) the way a player goes on: the
mission clear, then the clear panel's "next".
  1. Off: Mission 2 starts with LP1's set (MG in your hand, no energy gun).
  2. On: Mission 2 starts with what you carried out of s111: the energy gun in your hand, the MG with its rounds,
     the grenades with their count; LPCStats.ini [KeepWeapons] holds it for Mission 2 (lp1.loadoutKept 2).
  3. On, in s102: a shotgun picked up (door give) and MG rounds spent, then death and Retry: back to what you came
     into Mission 2 with (energy gun, MG rounds as you came in, no shotgun).
  4. On: Mission 2 started again (a menu start = our Continue): the same set from LPCStats.ini.
  5. Mission 1 started anew (another mission, nothing to carry): LP1's set even with the rule on.
A real restart of the game between 2 and 4 (the energy gun's archive pinned again from nothing) is checked by hand
(notes\\engine\\weapons.md "KEEP WEAPONS")."""
NAME = "KEEP WEAPONS: off = LP1's set in Mission 2; on = the energy gun and rounds carried in, Retry / restart give them"
NEEDS = None
TAGS = ("lp1", "loadout", "energygun", "roar6", "modifiers")
XFAIL = None

import time

VT_WP03, VT_WP30 = 0x01526958, 0x01543140
GUN = (3323.2, 101.4, -18941.7)      # s111's energy gun pickup (LP1 record Wp 14)


def slots(s):
    """[(unit, vtable, type id, magazine, rounds)] for slots 0..7"""
    out = []
    for i in range(8):
        a = s.read("@player+0x%X:u32" % (0x1688 + 4 * i)) or 0
        if not a:
            out.append((0, 0, 0, -1, -1))
            continue
        rd = lambda off: s.call("read", "@0x%08X:u32" % (a + off), unsafe=True).get("value") or 0  # noqa: E731
        mc = rd(0x20FC)   # mBulletNum (s16) | mBulletMax (s16) << 16
        sx = lambda v: v - 0x10000 if v & 0x8000 else v  # noqa: E731
        out.append((a, rd(0), rd(0x1C), sx(mc & 0xFFFF), sx((mc >> 16) & 0xFFFF)))
    return out


def show(sl):
    return [(i, hex(t), m, c) for i, (_, _v, t, m, c) in enumerate(sl) if t]


def by_model(sl, model):
    for i, (_, _v, t, m, c) in enumerate(sl):
        if t and (t >> 16) & 0xFF == model:
            return i, m, c
    return None


def applied(s, timeout=10.0):
    t0 = time.time()
    while time.time() - t0 < timeout:
        if s.read("lp1.loadoutApplied") == 1:
            return True
        time.sleep(0.25)
    return False


def take_gun(s):
    guns = [w for w in s.call("units", "--class", "uWp03", "--raw").get("units", [])
            if w.get("line") == 38 and abs(w["pos"][0] - GUN[0]) < 100 and abs(w["pos"][2] - GUN[2]) < 100]
    if not guns:
        return 0
    pa = int(guns[0]["addr"], 16)
    for dx, dz in ((45, 45), (60, 0), (0, 60), (-45, 45), (-60, 0)):
        s.teleport(GUN[0] + dx, GUN[1] + 10, GUN[2] + dz, settle=1.5)
        if pa in [s.read("@player+0x1FA8:u32") for _ in range(3)]:
            break
    s.write("rc.press", 9)
    s.sleep(4.0)
    return pa if (s.read("@player+0x1688:u32") or 0) == pa else 0


def to_mission2(s):
    """s111 cleared, then as a player: the Action Report's NEXT LEVEL, LP1's closing demos, the InterMission screen's
    START MISSION; waits for s102's mission start and its loadout"""
    seq = s.event_seq()
    s.ok("mission", "clear")
    s.wait("ui.report", "==", 1, timeout=20)
    s.sleep(2.0)
    s.ok("write", "ui.reportaction", 1)   # NEXT LEVEL
    s.wait("ui.intermission", "==", 2, timeout=180)
    s.sleep(1.0)
    s.ok("write", "ui.intermissionstart", 1)
    st = s.wait_event("lp1_log", since=seq, timeout=60, text="*mission 2 (Mission02) started in s102*")
    ok = st.get("ok") and applied(s, 12)
    s.sleep(1.0)
    s.ok("cheat", "god", "on")
    s.ok("cheat", "notarget", "on")
    return ok


def run(s):
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.party(False)   # LP1 has no AI partners ([Rules] Lp1Partners Off)
    s.cleanups.append(lambda: s.party(True))
    s.ini("LP1Test.Lp1Continue", 1)
    s.ini("Rules.Loadout", "Game")

    # 1. Off
    s.ini("Rules.KeepWeapons", "Off")
    s.warp("lp1 111", fresh=True)
    s.ok("cheat", "god", "on")
    s.ok("cheat", "notarget", "on")
    s.check("Off: the rule reads off", s.read("lp1.loadoutKeep") == 0)
    s.check("Off: you hold the energy gun in s111", take_gun(s) != 0)
    s.check("Off: on to Mission 2 (s102 mission start, loadout applied)", to_mission2(s))
    sl = slots(s)
    s.check("Off: Mission 2 starts with LP1's set (MG in your hand, no energy gun)",
            sl[0][1] == VT_WP30 and all(v != VT_WP03 for _, v, *_r in sl), slots=show(sl))

    # 2. On
    s.ini("Rules.KeepWeapons", "On")
    s.warp("lp1 111", fresh=True)
    s.ok("cheat", "god", "on")
    s.ok("cheat", "notarget", "on")
    s.check("On: the rule reads on", s.read("lp1.loadoutKeep") == 1)
    s.check("On: you hold the energy gun in s111", take_gun(s) != 0)
    out = slots(s)
    mg_out, gr_out = by_model(out, 0x30), by_model(out, 0x15)
    s.check("On: on to Mission 2 (s102 mission start, loadout applied)", to_mission2(s))
    sl = slots(s)
    mg, gr = by_model(sl, 0x30), by_model(sl, 0x15)
    s.check("On: the energy gun in your hand in Mission 2", sl[0][1] == VT_WP03, out=show(out), now=show(sl))
    s.check("On: the MG and the grenades with the rounds you carried out of s111",
            mg and mg_out and mg[1:] == mg_out[1:] and gr and gr_out and gr[2] == gr_out[2], out=show(out), now=show(sl))
    s.check("On: LPCStats.ini [KeepWeapons] holds Mission 2's set", s.read("lp1.loadoutKept") == 2,
            kept=s.read("lp1.loadoutKept"))
    came_in = show(sl)

    # 3. found later + rounds spent, then death and Retry: what you came in with
    s.call("give", "uWp31", "hand")
    s.sleep(1.5)
    mid = slots(s)
    m = by_model(mid, 0x30)
    if m:
        s.call("write", "@0x%08X:u32" % (mid[m[0]][0] + 0x20FC), (m[1] & 0xFFFF) | (77 << 16), unsafe=True)
    mid = slots(s)
    s.check("s102: a shotgun found, MG down to 77", by_model(mid, 0x31) is not None and (by_model(mid, 0x30) or (0, 0, 0))[2] == 77,
            slots=show(mid))
    # death: LP1's MISSION FAILED > Retry where it shows (ui_lp1continue.cpp); else LP2's respawn reloads the stage
    # from the checkpoint, the same retry load (lp1_loadout.cpp kind 3)
    seq = s.event_seq()
    s.write("cheat.god", 0)
    s.ok("mission", "die")
    r2 = s.wait("ui.lp1continue", "==", 2, timeout=6)
    if r2.get("ok"):
        s.ok("write", "ui.lp1continue", 1)   # Retry
        s.wait("ui.lp1continue", "==", 0, timeout=45)
    rt = s.wait_event("lp1_log", since=seq, timeout=45, text="*loadout (retry s102*")
    s.check("death: LP1's MISSION FAILED screen", r2.get("ok"))
    s.write("cheat.god", 1)
    s.check("death: back at the checkpoint as a retry (%s)" % ("MISSION FAILED > Retry" if r2.get("ok") else "LP2's respawn"),
            rt.get("ok"), text=(rt.get("event") or {}).get("text"))
    s.check("Retry: loadout applied", applied(s, 12))
    s.sleep(1.0)
    sl = slots(s)
    s.check("Retry: what you came into Mission 2 with (energy gun in hand, MG rounds as then, no shotgun)",
            show(sl) == came_in, came_in=came_in, now=show(sl))

    # 4. Mission 2 from the start again (a menu start = our Continue)
    s.warp("lp1 102", fresh=True)
    s.ok("cheat", "god", "on")
    s.check("restart of Mission 2: loadout applied", applied(s, 12))
    s.sleep(1.0)
    sl = slots(s)
    s.check("restart of Mission 2: the same set from LPCStats.ini", show(sl) == came_in, came_in=came_in, now=show(sl))

    # 5. another mission from the menu: nothing carried into it
    s.warp("lp1 104", fresh=True)
    s.ok("cheat", "god", "on")
    applied(s, 12)
    s.sleep(1.0)
    sl = slots(s)
    s.check("Mission 1 from the menu with the rule on: LP1's set (MG 300 in hand, grenades 10, no energy gun)",
            sl[0][1] == VT_WP30 and (by_model(sl, 0x30) or (0, 0, 0))[2] == 300 and (by_model(sl, 0x15) or (0, 0, 0))[2] == 10
            and all(v != VT_WP03 for _, v, *_r in sl), slots=show(sl))
