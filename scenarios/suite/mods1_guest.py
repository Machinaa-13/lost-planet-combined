r"""Mods1 2026-12-23: the gameplay modifiers as a co-op guest gets them, on one copy ([LP1Test] GuestRules = the "host's"
[Rules], lp1_teng.cpp): the host's choice wins over your own, changes in the middle of a mission within 2 s, holds through a
stage change and a death (Retry), and everything is Normal again when the host switches it off. Two real copies: not here."""
NAME = "Modifiers as a co-op guest: the host's choices win, change mid-mission, hold over a stage change and a death"
NEEDS = "lp1 104"
TAGS = ("modifiers", "mods1", "coop", "lp1")
XFAIL = None

import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _mods1 as M  # noqa: E402

HOST = {"EnemySenses": ("Sharp", 2), "EnemySpeed": ("Slow", 1), "EnemyDamage": ("Half", 1), "AkridSize": ("Big", 2), "WeakSpots": ("Triple", 2),
        "Ammo": ("Bottomless", 1), "FireRate": ("Fast", 1), "BlastSize": ("Huge", 2), "VsArmor": ("Sturdy", 1), "Gravity": ("Low", 1),
        "LifeSteal": ("On", 1), "RespawnTime": ("Fast", 1),
        "EnemyAggression": ("Calm", 1), "VsEnergy": ("Free", 2), "HoverTime": ("Very long", 2),
        "EnemyAim": ("Stormtrooper", 2), "EnemyDodge": ("Off", 1), "FreeHealing": ("On", 1)}


def now(s):
    return {k: int(s.read("mods." + n)) for k, n in M.SHORT.items()}


def until(s, want):
    t0 = time.time()
    while time.time() - t0 < 4:
        if now(s) == want:
            return round(time.time() - t0, 2)
        time.sleep(0.05)
    return 99


def run(s):
    M.setup(s)
    off = {k: 0 for k in HOST}
    on = {k: v[1] for k, v in HOST.items()}
    s.check("everything Normal at the start", now(s) == off, now=now(s))
    guns = M.ammo(s, M.hand(s))
    s.ini("LP1Test.GuestRules", "|".join("%s=%s" % (k, v[0]) for k, v in HOST.items()))
    t = until(s, on)
    s.check("the host's 18 choices arrive (own: all Normal) within 2 s", t <= 2.0, seconds=t, now=now(s))
    s.check("read as a guest", s.read("teng.fromHost") == 1)
    t0 = s.read("mods.rateTicks")
    s.write("dev.fire", 1, undo=False)
    time.sleep(2)
    s.write("dev.fire", 0, undo=False)
    s.check("host's Bottomless + Fast work on your gun", M.ammo(s, M.hand(s)) == guns and s.read("mods.rateTicks") > t0,
            before=guns, after=M.ammo(s, M.hand(s)))
    j = M.jump(s)
    s.check("host's Low gravity works on you", j[0] > 380, jump=j)
    s.warp("lp1 111", fresh=True)
    s.check("after a stage change: still the host's", until(s, on) <= 2.0, now=now(s))
    s.ok("cheat", "god", "off")
    s.ok("mission", "die")
    s.wait("ui.lp1continue", "==", 2, timeout=20)
    s.call("write", "ui.lp1continue", 1)   # Retry
    s.wait("ui.lp1continue", "==", 0, timeout=45)
    s.settle()
    s.check("after a death and Retry: still the host's", until(s, on) <= 2.0, now=now(s))
    s.ini("LP1Test.GuestRules", "|".join("%s=%s" % (k, v) for k, v in M.RULES.items()))
    t = until(s, off)
    s.check("the host switches all off: Normal within 2 s", t <= 2.0, seconds=t, now=now(s))
    time.sleep(1)
    s.check("no Akrid is left at a changed size", s.read("mods.sized") == 0)
    j = M.jump(s)
    s.check("LP2's own jump again", abs(j[0] - 257) < 12, jump=j)
