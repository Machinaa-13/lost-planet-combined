"""Roar7 2026-12-23: shared steps of roar7_keep_weapons_guest.py (host rule On) and roar7_keep_weapons_guest_off.py
(host rule Off): this copy reads the rules as a co-op guest ([LP1Test] GuestRules = the "host's" [Rules],
lp1_teng.cpp), Mission 1 -> 2 with LP1's closing demo skipped, and the co-op death (Battle Gauge on: LP2's respawn)."""
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import roar6_keep_weapons as K  # noqa: E402


def setup(s):
    s.cleanups.append(lambda: s.call("mission", "gauge", "off"))
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    s.ini("Rules.Loadout", "Game")


def host_rule(s, own, host):
    """own [Rules] KeepWeapons = <own>, the host's = <host>; returns (the read-out lp1.loadoutKeep, seconds it took,
    teng.fromHost). Waits up to 3 s for BOTH: the guest state (fromHost 1) and the value. CoopSync 2026-12-23: with
    own == host the value matched at once and fromHost was read before the guest rules arrived (they come with the
    once-a-second rules poll, 0.7-2.4 s): the train's 4 of 4 failures of the Off half."""
    want = 1 if host == "On" else 0
    s.ini("Rules.KeepWeapons", own)
    s.ini("LP1Test.GuestRules", "Loadout=Game|KeepWeapons=" + host)
    t0 = time.time()
    v = guest = None
    while time.time() - t0 < 3.0:
        guest = s.read("teng.fromHost")
        v = s.read("lp1.loadoutKeep")
        if v == want and guest == 1:
            break
        time.sleep(0.1)
    return v, round(time.time() - t0, 2), guest


def start_s111(s):
    s.warp("lp1 111", fresh=True)
    s.ok("cheat", "god", "on")
    s.ok("cheat", "notarget", "on")


def to_mission2(s):
    """s111 cleared, the Action Report's NEXT LEVEL, LP1's closing demo (d11x00, 87 s) skipped as a player may, the
    InterMission screen's START MISSION; waits for s102's mission start and its loadout"""
    seq = s.event_seq()
    s.ok("mission", "clear")
    s.wait("ui.report", "==", 1, timeout=20)
    s.sleep(2.0)
    s.ok("write", "ui.reportaction", 1)   # NEXT LEVEL
    t0 = time.time()
    while time.time() - t0 < 120 and (s.read("ui.intermission") or 0) != 2:
        d = s.call("mission", "demo", "status")
        if d.get("state") == "playing" and d.get("demo"):
            s.sleep(1.0)
            s.call("mission", "demo", "skip")
        s.sleep(0.25)
    s.wait("ui.intermission", "==", 2, timeout=30)
    s.sleep(1.0)
    s.ok("write", "ui.intermissionstart", 1)
    st = s.wait_event("lp1_log", since=seq, timeout=60, text="*mission 2 (Mission02) started in s102*")
    ok = st.get("ok") and K.applied(s, 12)
    s.sleep(1.0)
    s.ok("cheat", "god", "on")
    s.ok("cheat", "notarget", "on")
    return ok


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
