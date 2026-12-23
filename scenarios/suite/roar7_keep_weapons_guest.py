"""Roar7 2026-12-23: KEEP WEAPONS as a co-op guest gets it, on one copy. A real two-copy System Link session can't be
driven yet (the host / join needs LP2's Flash menus pressed in both windows; copies take no input), so this copy reads
the rules as a guest ([LP1Test] GuestRules = the "host's" [Rules], lp1_teng.cpp; its own [Rules] say the opposite) and
dies the co-op way (Battle Gauge on: LP2's respawn in place, no MISSION FAILED / reload).
  1. Host rule On (own ini Off): the energy gun carried from Mission 1 into Mission 2, the set saved in this copy's own
     LPCStats.ini; a shotgun found, death, LP2's respawn: back to what you came into Mission 2 with.
  2. Host rule Off (own ini On): Mission 2 starts with LP1's set; death, LP2's respawn: LP1's set again (MG 300,
     grenades 10), not LP2's respawn guns (MG 350, grenades 325: the bug fixed here, lp1_loadout.cpp OnRespawn)."""
NAME = "KEEP WEAPONS as a co-op guest: the host's rule wins, your own set; LP2's respawn gives the Retry's set"
NEEDS = None
TAGS = ("lp1", "loadout", "energygun", "roar7", "modifiers", "coop")
XFAIL = None

import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import roar6_keep_weapons as K  # noqa: E402


def respawn(s):
    """death with the Battle Gauge on: LP2's respawn (co-op's path); waits for the loadout's respawn set"""
    n0 = s.read("lp1.loadoutRespawns") or 0
    s.ok("mission", "gauge", "on")
    s.write("cheat.god", 0)
    s.ok("mission", "die")
    t0, ok = time.time(), False
    while time.time() - t0 < 90:
        if (s.read("lp1.loadoutRespawns") or 0) > n0 and s.read("lp1.loadoutApplied") == 1:
            ok = True
            break
        time.sleep(0.5)
    s.write("cheat.god", 1)
    s.ok("mission", "gauge", "off")
    s.check("death: no MISSION FAILED screen (the co-op way)", (s.read("ui.lp1continue") or 0) == 0)
    s.sleep(1.0)
    return ok


def run(s):
    s.cleanups.append(lambda: s.call("mission", "gauge", "off"))
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    s.ini("Rules.Loadout", "Game")

    # 1. the host's rule On, this copy's own Off
    s.ini("Rules.KeepWeapons", "Off")
    s.ini("LP1Test.GuestRules", "Loadout=Game|KeepWeapons=On")
    s.sleep(1.5)
    s.check("guest: the rules come from the host", s.read("teng.fromHost") == 1)
    s.check("guest: KEEP WEAPONS reads the host's On", s.read("lp1.loadoutKeep") == 1)
    s.warp("lp1 111", fresh=True)
    s.ok("cheat", "god", "on")
    s.ok("cheat", "notarget", "on")
    s.check("On: you hold the energy gun in s111", K.take_gun(s) != 0)
    out = K.slots(s)
    s.check("On: on to Mission 2 (s102 mission start, loadout applied)", K.to_mission2(s))
    sl = K.slots(s)
    s.check("On: the energy gun in your hand in Mission 2", sl[0][1] == K.VT_WP03, out=K.show(out), now=K.show(sl))
    s.check("On: your set saved in this copy's LPCStats.ini", s.read("lp1.loadoutKept") == 2)
    came_in = K.show(sl)
    s.call("give", "uWp31", "hand")
    s.sleep(1.5)
    s.check("s102: a shotgun found", K.by_model(K.slots(s), 0x31) is not None)
    s.check("On: LP2's respawn gave the loadout's set", respawn(s))
    sl = K.slots(s)
    s.check("On: after the respawn what you came into Mission 2 with (energy gun, no shotgun)", K.show(sl) == came_in,
            came_in=came_in, now=K.show(sl))

    # 2. the host's rule Off, this copy's own On
    s.ini("Rules.KeepWeapons", "On")
    s.ini("LP1Test.GuestRules", "Loadout=Game|KeepWeapons=Off")
    s.sleep(1.5)
    s.check("guest: KEEP WEAPONS reads the host's Off", s.read("lp1.loadoutKeep") == 0)
    s.warp("lp1 111", fresh=True)
    s.ok("cheat", "god", "on")
    s.ok("cheat", "notarget", "on")
    s.check("Off: you hold the energy gun in s111", K.take_gun(s) != 0)
    s.check("Off: on to Mission 2 (s102 mission start, loadout applied)", K.to_mission2(s))

    def lp1_set(sl):
        return (sl[0][1] == K.VT_WP30 and (K.by_model(sl, 0x30) or (0, 0, 0))[2] == 300
                and (K.by_model(sl, 0x15) or (0, 0, 0))[2] == 10 and all(v != K.VT_WP03 for _, v, *_r in sl))
    sl = K.slots(s)
    s.check("Off: Mission 2 starts with LP1's set (MG 300 in hand, grenades 10, no energy gun)", lp1_set(sl), slots=K.show(sl))
    s.call("give", "uWp31", "hand")
    s.sleep(1.5)
    s.check("Off: LP2's respawn gave the loadout's set", respawn(s))
    sl = K.slots(s)
    s.check("Off: after the respawn LP1's set (not LP2's MG 350 / grenades 325)", lp1_set(sl), slots=K.show(sl))
