"""Roar5 2026-12-22: picked-up guns on LP1 stages the way a player meets them ([Rules] Loadout = Game, the default;
lp1\\lp1_loadout.cpp, Loadout1 2026-12-08; LP1: every stage end stores you into cPlayer::PlInfo, cMissionBase::start
resets it).
  1. fresh s104 (Mission 1): pick up the rocket launcher (uWp33) by the exit, walk into the exit zone h0: the real
     stage jump to s111 (not a warp) is an arrival, and the launcher is still in your hand there with the MG behind it;
  2. s111: pick up the energy gun (uWp03), clear the mission and go on with the clear panel's "next" (as a player):
     Mission 2 starts in s102 with LP1's start set (MG in your hand, grenades, anchor); the energy gun is not carried
     (LP1 starts every mission new). Chris 12-02 said picked-up guns carry over; his 12-08 Loadout1 rule (LP1 missions
     start with what LP1 gives) limits that to the stages of one mission. [Rules] Loadout = Custom carries everything
     (s111_energy_gun step 6)."""
NAME = "LP1 picked-up guns: carried by the real s104 exit into s111; a new mission (s102) starts with LP1's set"
NEEDS = None
TAGS = ("lp1", "loadout", "energygun", "roar5")
XFAIL = None

import time

VT_WP03, VT_WP30 = 0x01526958, 0x01543140
ID_WP33 = 0x04330000
LAUNCHER = (-2907, -10594, -28889)   # s104's uWp33 pickup next to the exit
EXIT = (-278, -10560, -28458)        # s104 zone h0 (stage jump to s111)
GUN = (3323.2, 101.4, -18941.7)      # s111's energy gun pickup (LP1 record Wp 14)


def slots(s):
    """[(unit, vtable, type id)] for slots 0..7"""
    out = []
    for i in range(8):
        a = s.read("@player+0x%X:u32" % (0x1688 + 4 * i)) or 0
        vt = s.call("read", "@0x%08X:u32" % a, unsafe=True).get("value") if a else 0
        tid = s.call("read", "@0x%08X:u32" % (a + 0x1C), unsafe=True).get("value") if a else 0
        out.append((a, vt or 0, tid or 0))
    return out


def pick(s, where, cls):
    """stand next to the pickup of class cls near where and take it (rc.press 9); returns its unit"""
    guns = [w for w in s.call("units", "--class", cls, "--raw").get("units", [])
            if w.get("line") == 38 and abs(w["pos"][0] - where[0]) < 150 and abs(w["pos"][2] - where[2]) < 150]
    if not guns:
        return 0
    pa = int(guns[0]["addr"], 16)
    for dx, dz in ((45, 45), (60, 0), (0, 60), (-45, 45), (-60, 0)):
        s.teleport(guns[0]["pos"][0] + dx, guns[0]["pos"][1] + 10, guns[0]["pos"][2] + dz, settle=1.5)
        if pa in [s.read("@player+0x1FA8:u32") for _ in range(3)]:
            break
    s.write("rc.press", 9)
    s.sleep(4.0)
    return pa


def applied(s, timeout=8.0):
    t0 = time.time()
    while time.time() - t0 < timeout:
        if s.read("lp1.loadoutApplied") == 1:
            return True
        time.sleep(0.25)
    return False


def run(s):
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.ini("Rules.Loadout", "Game")
    s.warp("lp1 104", fresh=True)
    s.ok("cheat", "god", "on")
    s.ok("cheat", "notarget", "on")
    applied(s)

    # 1. the launcher, then the real exit
    pa = pick(s, LAUNCHER, "uWp33")
    hand = s.read("@player+0x1688:u32") or 0
    s.check("s104: you hold the rocket launcher you picked up", pa and hand == pa, hand=hex(hand), pickup=hex(pa or 0))
    seq = s.event_seq()
    s.teleport(*EXIT)
    jump = s.wait_event("lp1_log", since=seq, timeout=15, text="*h0: stage jump to s111*")
    s.check("s104's exit zone h0 jumps to s111 (the stage end, not a warp)", jump.get("ok"))
    arr = s.wait_event("lp1_log", since=seq, timeout=40, text="*loadout (arrival in s111*")
    s.check("s111 loads as an arrival (what you carried)", arr.get("ok"), text=(arr.get("event") or {}).get("text"))
    s.sleep(2.0)
    sl = slots(s)
    s.check("s111: the launcher still in your hand, the MG carried too",
            sl[0][2] == ID_WP33 and any(v == VT_WP30 for _, v, _t in sl),
            slots=[(i, hex(t)) for i, (_, _v, t) in enumerate(sl) if t])

    # 2. the energy gun into the next mission, as a player: clear, then the clear panel's "next"
    s.ok("cheat", "god", "on")
    s.ok("cheat", "notarget", "on")
    ga = pick(s, GUN, "uWp03")
    hand = s.read("@player+0x1688:u32") or 0
    s.check("s111: you hold the energy gun", ga and hand == ga, hand=hex(hand), pickup=hex(ga or 0))
    seq = s.event_seq()
    s.ok("mission", "clear")
    s.sleep(2.0)
    s.ok("mission", "next")
    st = s.wait_event("lp1_log", since=seq, timeout=40, text="*mission 2 (Mission02) started in s102*")
    s.check("on to Mission 2: s102 is a mission start", st.get("ok"))
    s.check("LP1's start set applied at the mission start", applied(s, 12))
    s.sleep(1.0)
    sl = slots(s)
    s.check("s102: MG in your hand, no energy gun (LP1 starts each mission new)",
            sl[0][1] == VT_WP30 and all(v != VT_WP03 for _, v, _t in sl),
            slots=[(i, hex(t)) for i, (_, _v, t) in enumerate(sl) if t])
