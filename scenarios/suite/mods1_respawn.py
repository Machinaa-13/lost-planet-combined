r"""Mods1 2026-12-23: RESPAWN TIME (dll\src\mods.cpp): the wait after a death that LP2 brings you back from (Battle Gauge
on, as in co-op): LP2's 3 s, 1 s on Fast, 10 s on Slow, 3 s again. After it LP2 waits for a button press (nobody presses: 33 s). Then a Vital Suit's guns with FIRE RATE and AMMO."""
NAME = "Modifiers: respawn time; fire rate and bottomless ammo on a Vital Suit's guns"
NEEDS = "lp1 104"
TAGS = ("modifiers", "mods1", "respawn")
XFAIL = None

import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _mods1 as M  # noqa: E402


def bind(s):
    """LP2's live key map (sPlanetPad +0xF50, 45 entries of 16 bytes from +8: bits, key, mouse id): entry 7 SHOT and 8
    GRENADE listen to dev.keys2's 8 / 16 as keys for the test (LP2 asks mouse buttons another way)."""
    pad = M.raw(s, 0x018DE7F4, "u32")
    for i, vk in ((7, 1), (8, 2)):
        for off, v in ((8, vk), (12, 0xFFFFFFFF)):
            a = pad + 0xF50 + 8 + 16 * i + off
            old = M.raw(s, a, "u32")
            s.cleanups.append(lambda a=a, old=old: s.call("write", "@0x%X:u32" % a, old, unsafe=True))
            s.ok("write", "@0x%X:u32" % a, v, unsafe=True)


def die(s):
    """(the wait LP2 set, the wait in force, game seconds from the death until you live again)"""
    n0 = s.read("mods.respawns")
    s.ok("cheat", "god", "off")
    s.ok("mission", "die")
    s.wait("mods.respawns", ">", n0, timeout=20)
    g0, t0 = s.gnow(), time.time()
    back, press = 0, 0
    while time.time() - t0 < 60:
        try:
            if (s.read("player.mLife", 0) or 0) > 0:
                back = round(s.gnow() - g0, 1)
                break
        except Exception:
            pass
        press = 0 if press else 8   # a player keeps pressing fire: LP2 lets you back in at the first press after the wait
        s.write("dev.keys2", press, undo=False)
        time.sleep(0.1)
    s.write("dev.keys2", 0, undo=False)
    was, now = round(s.read("mods.respawnWas"), 2), round(s.read("mods.respawnNow"), 2)
    s.settle()
    time.sleep(2)
    return was, now, back


def in_play(s):
    """alive in a mission (not the lobby, the mission-failed screen or a loading)"""
    try:
        return "aArea" in str(s.call("status").get("scene")) and (s.read("player.mLife", 0) or 0) > 0
    except Exception:
        return False


def back_to_play(s):
    """the last cleanup: whatever went wrong before, the next test finds a game it can use"""
    if not in_play(s):
        time.sleep(12)          # an ordinary death: LP2 brings you back by itself
        if not in_play(s):
            s.warp("dev")


def run(s):
    M.setup(s)
    s.cleanups.append(lambda: back_to_play(s))
    s.cleanups.append(lambda: s.write("dev.keys2", 0, undo=False))
    s.cleanups.append(lambda: s.call("mission", "gauge", "off"))
    bind(s)
    s.ok("mission", "gauge", "on")
    # every death costs 500 points and an empty gauge ends the mission and leaves the game in the lobby (train 37:
    # roar7_keep_weapons_guest had left 2000, the fourth death lost the mission): LP2's 2500 again before every death
    gauge = "@0x%X:u32" % (M.raw(s, 0x01852238, "u32") + 0x1080)   # sInfoManager, mission.cpp kBattleGauge
    s.cleanups.append(lambda: s.call("write", gauge, 2500, unsafe=True))   # full for the next test; runs before "gauge off"
    s.number("battle_gauge_found", M.raw(s, int(gauge[1:-4], 16), "s32"))
    r = {}
    for i, (v, o) in enumerate((("Normal", 0), ("Fast", 1), ("Slow", 2), ("Normal", 0))):
        M.rule(s, "RespawnTime", v, o)
        s.ok("write", gauge, 2500, unsafe=True)
        r[i] = die(s)
    s.check("still in the mission after four deaths", in_play(s), gauge=M.raw(s, int(gauge[1:-4], 16), "s32"))
    s.check("the wait: LP2's 3 s, 1 s on Fast, 10 s on Slow, 3 s again", [x[1] for x in r.values()] == [r[0][0], 1.0, 10.0, r[0][0]] and
            abs(r[0][0] - 3) < 0.05, waits=r)
    s.check("you really come back sooner / later", 0 < r[1][2] < r[0][2] - 1 and r[2][2] > r[0][2] + 5 and abs(r[3][2] - r[0][2]) < 1, waits=r)
    s.ok("mission", "gauge", "off")
    # a Vital Suit's gun
    s.warp("dev")
    s.party(False)
    s.ok("cheat", "god", "on")
    s.ok("cheat", "notarget", "on")
    a, _ = M.ride(s, "uVs00")

    def guns():
        return [M.ammo(s, w)[0] for w in (M.raw(s, a + 0x1688 + 4 * i, "u32") for i in (0, 1)) if w]

    def fire(sec=1.5):
        g0, t0 = guns(), s.gnow()
        s.write("dev.keys2", 8 + 16, undo=False)
        while s.gnow() - t0 < sec:
            time.sleep(0.01)
        g1 = guns()
        s.write("dev.keys2", 0, undo=False)
        time.sleep(5)   # reloads
        return sum(max(0, m - n) for m, n in zip(g0, g1))
    f = {}
    for name, ammo, ao, rate, ro in (("normal", "Normal", 0, "Normal", 0), ("fast", "Normal", 0, "Fast", 1),
                                     ("bottomless + fast", "Bottomless", 1, "Fast", 1), ("normal again", "Normal", 0, "Normal", 0)):
        M.rule(s, "Ammo", ammo, ao)
        M.rule(s, "FireRate", rate, ro)
        t = s.read("mods.rateTicks")
        f[name] = fire(), s.read("mods.rateTicks") - t
    s.check("a suit's guns: more shots on Fast, none spent on Bottomless, the same as before at Normal",
            f["normal"][0] > 5 and f["fast"][0] > 1.2 * f["normal"][0] and f["bottomless + fast"][0] == 0 and f["bottomless + fast"][1] > 0 and
            abs(f["normal again"][0] - f["normal"][0]) <= 2, spent_and_ticks=f)
