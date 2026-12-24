"""Roar7 2026-12-23: KEEP WEAPONS as a co-op guest, the host's rule Off (this copy's own On); the other half of
roar7_keep_weapons_guest.py (they run side by side). The host switches On -> Off while the guest plays: the guest reads
the change within 2 s (it took up to ~2.5 s before the fix: lp1_loadout.cpp ReadRule's own timer on top of the host-rules
channel's poll, lp1_teng.cpp). Mission 2 starts with LP1's set; death, LP2's respawn: LP1's set again (MG 300,
grenades 10), not LP2's respawn guns (MG 350, grenades 325: the bug fixed in Roar7, lp1_loadout.cpp OnRespawn)."""
NAME = "KEEP WEAPONS as a co-op guest, host Off: the host's change read at once; LP1's set in Mission 2 and after LP2's respawn"
NEEDS = None
TAGS = ("lp1", "loadout", "energygun", "roar7", "modifiers", "coop")
XFAIL = None

import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import roar6_keep_weapons as K  # noqa: E402
import _roar7_guest as G  # noqa: E402


def lp1_set(sl):
    return (sl[0][1] == K.VT_WP30 and (K.by_model(sl, 0x30) or (0, 0, 0))[2] == 300
            and (K.by_model(sl, 0x15) or (0, 0, 0))[2] == 10 and all(v != K.VT_WP03 for _, v, *_r in sl))


def run(s):
    G.setup(s)
    keep, secs, guest = G.host_rule(s, own="On", host="On")
    s.check("guest: the rules come from the host", guest == 1, seconds=secs)
    G.start_s111(s)
    keep, secs, _ = G.host_rule(s, own="On", host="Off")   # the host changes it while the guest plays
    s.check("guest: KEEP WEAPONS follows the host's change to Off (within 2 s)", keep == 0 and secs <= 2.0, read=keep, seconds=secs)
    s.check("Off: you hold the energy gun in s111", K.take_gun(s) != 0)
    s.check("Off: on to Mission 2 (s102 mission start, loadout applied)", G.to_mission2(s))
    sl = K.slots(s)
    s.check("Off: Mission 2 starts with LP1's set (MG 300 in hand, grenades 10, no energy gun)", lp1_set(sl), slots=K.show(sl))
    s.call("give", "uWp31", "hand")
    s.sleep(1.5)
    s.check("Off: LP2's respawn gave the loadout's set", G.respawn(s))
    sl = K.slots(s)
    s.check("Off: after the respawn LP1's set (not LP2's MG 350 / grenades 325)", lp1_set(sl), slots=K.show(sl))
