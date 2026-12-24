r"""Mods1 2026-12-23: FIRE RATE, AMMO, BLAST SIZE, GRAVITY (dll\src\mods.cpp), each on and off, and FIRE RATE with AMMO.
Machine gun: LP2 7.6 shots a second; Fast x1.5, Slow x0.65. Hand grenade blast radius 460 -> 690 / 1150. Jump 257 cm ->
431 (Low) / 742 (Moon). Off again = the numbers from before."""
NAME = "Modifiers: fire rate, bottomless ammo, blast size, gravity on and off"
NEEDS = "dev"
TAGS = ("modifiers", "mods1", "weapons")
XFAIL = None

import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _mods1 as M  # noqa: E402


def mg(s):
    s.call("give", "mg")
    time.sleep(2.5)


def throw(s):
    """radius of each volume of one thrown grenade's explosion ([] = nothing exploded, never an older one's number)"""
    M.refill_grenades(s)
    time.sleep(0.3)
    n0 = s.read("mods.blasts")
    s.write("dev.fire", 2, undo=False)
    time.sleep(0.3)
    s.write("dev.fire", 0, undo=False)
    t0 = time.time()
    while s.read("mods.blasts") == n0 and time.time() - t0 < 8:
        time.sleep(0.05)
    if s.read("mods.blasts") == n0:
        return []
    seen = {round(s.read("mods.blastNow"))}
    t0 = time.time()
    while time.time() - t0 < 2:
        seen.add(round(s.read("mods.blastNow")))
        time.sleep(0.02)
    return sorted(seen)


def run(s):
    M.setup(s)
    r = {}
    for i, (v, o) in enumerate((("Normal", 0), ("Fast", 1), ("Slow", 2), ("Normal", 0))):
        mg(s)
        s.check("FIRE RATE %s taken over" % v, M.rule(s, "FireRate", v, o))
        r[i] = M.shots_per_second(s)
    s.check("fire rate: Fast x1.5, Slow x0.65 (within 8 %)", r[0] > 5 and abs(r[1] / r[0] - 1.5) < 0.12 and abs(r[2] / r[0] - 0.65) < 0.06,
            shots_per_second=r)
    s.check("fire rate: Normal again = as before", abs(r[3] / r[0] - 1) < 0.04, before=r[0], after=r[3])
    # ammo, with FIRE RATE Fast at the same time
    mg(s)
    M.rule(s, "FireRate", "Fast", 1)
    M.rule(s, "Ammo", "Bottomless", 1)
    a0, t0 = M.ammo(s, M.hand(s)), s.read("mods.rateTicks")
    s.write("dev.fire", 1, undo=False)
    time.sleep(3)
    s.write("dev.fire", 0, undo=False)
    a1 = M.ammo(s, M.hand(s))
    s.check("AMMO Bottomless with FIRE RATE Fast: 3 s of fire cost nothing, the rate still runs", a0 == a1 and s.read("mods.rateTicks") > t0,
            before=a0, after=a1)
    M.rule(s, "FireRate", "Normal", 0)
    M.rule(s, "Ammo", "Normal", 0)
    n = M.shots_per_second(s)
    s.check("AMMO Normal again: rounds are spent at the usual rate", abs(n / r[0] - 1) < 0.04, rate=n)
    # blast
    s.call("give", "grenade")
    time.sleep(1.5)
    b = {}
    for i, (v, o) in enumerate((("Normal", 0), ("Big", 1), ("Huge", 2), ("Normal", 0))):
        M.rule(s, "BlastSize", v, o)
        b[i] = throw(s)
    s.check("hand grenade blast radius 460 / 690 / 1150 / 460, once per explosion (both of its volumes)",
            b == {0: [460], 1: [690], 2: [1150], 3: [460]}, radius=b)
    # gravity
    j = {}
    for i, (v, o) in enumerate((("Normal", 0), ("Low", 1), ("Moon", 2), ("Normal", 0))):
        M.rule(s, "Gravity", v, o)
        time.sleep(0.5)
        j[i] = M.jump(s)
    s.check("jump: higher and longer on Low, more on Moon", j[1][0] > 1.5 * j[0][0] and j[2][0] > 2.5 * j[0][0] and j[2][1] > j[1][1] > j[0][1],
            jump=j)
    s.check("jump: Normal again = as before", abs(j[3][0] - j[0][0]) < 6, before=j[0], after=j[3])
