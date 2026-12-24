"""Roar7 2026-12-23: KEEP WEAPONS as a co-op guest gets it, on one copy: the host's rule On (this copy's own Off).
The rules are read as a guest ([LP1Test] GuestRules = the "host's" [Rules], lp1_teng.cpp) and the death is the co-op
one (Battle Gauge on: LP2's respawn in place, no MISSION FAILED / reload). The energy gun carried from Mission 1 into
Mission 2, the set saved in this copy's own LPCStats.ini; a shotgun found, death, LP2's respawn: back to what you came
into Mission 2 with. The host rule Off half is roar7_keep_weapons_guest_off.py (the two run side by side); the real
two-copy session test is the coop door's (dev/coop.cpp, xlive/tools/coop_pair.py; notes\\door.md)."""
NAME = "KEEP WEAPONS as a co-op guest, host On: the host's rule wins, your own set; LP2's respawn gives the Retry's set"
NEEDS = None
TAGS = ("lp1", "loadout", "energygun", "roar7", "modifiers", "coop")
XFAIL = None

import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import roar6_keep_weapons as K  # noqa: E402
import _roar7_guest as G  # noqa: E402


def run(s):
    G.setup(s)
    keep, secs = G.host_rule(s, own="Off", host="On")
    s.check("guest: the rules come from the host", s.read("teng.fromHost") == 1)
    s.check("guest: KEEP WEAPONS reads the host's On (within 2 s)", keep == 1 and secs <= 2.0, read=keep, seconds=secs)
    G.start_s111(s)
    s.check("On: you hold the energy gun in s111", K.take_gun(s) != 0)
    out = K.slots(s)
    s.check("On: on to Mission 2 (s102 mission start, loadout applied)", G.to_mission2(s))
    sl = K.slots(s)
    s.check("On: the energy gun in your hand in Mission 2", sl[0][1] == K.VT_WP03, out=K.show(out), now=K.show(sl))
    s.check("On: your set saved in this copy's LPCStats.ini", s.read("lp1.loadoutKept") == 2)
    came_in = K.show(sl)
    s.call("give", "uWp31", "hand")
    s.sleep(1.5)
    s.check("s102: a shotgun found", K.by_model(K.slots(s), 0x31) is not None)
    s.check("On: LP2's respawn gave the loadout's set", G.respawn(s))
    sl = K.slots(s)
    s.check("On: after the respawn what you came into Mission 2 with (energy gun, no shotgun)", K.show(sl) == came_in,
            came_in=came_in, now=K.show(sl))
