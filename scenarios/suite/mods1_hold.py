r"""Mods1 2026-12-24: HOLD INSTEAD OF MASHING ([Feel] HoldToMash, dll\src\feel\holdmash.cpp): repairing a Vital Suit from
outside (X) and from inside (U), the key held with the setting off and on, and tapped ten times a second."""
NAME = "Settings: holding the key repairs a Vital Suit like tapping it, off = LP2's own"
NEEDS = "dev"
TAGS = ("mods1", "hold", "input", "accessibility")
XFAIL = None

import math
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _mods1 as M  # noqa: E402

X, U = 32, 64          # dev.keys2: repair from outside, from inside
ENERGY = 0x18E4


def press(s, bit, seconds, tap):
    g0 = s.gnow()
    if not tap:
        s.write("dev.keys2", bit, undo=False)
    while s.gnow() - g0 < seconds:
        if tap:
            s.write("dev.keys2", bit, undo=False)
            time.sleep(0.05)
            s.write("dev.keys2", 0, undo=False)
        time.sleep(0.05)
    s.write("dev.keys2", 0, undo=False)


def repair(s, ref, energy_of, bit, seconds):
    """life the suit gains: key held (setting off), held (on), tapped (off), and no key (on)"""
    life, top, got = "unit:%s.mLife" % ref, s.read("unit:%s.mLifeMax" % ref), {}
    for name, on, tap, b in (("held, off", 0, False, bit), ("held, on", 1, False, bit), ("tapped, off", 0, True, bit),
                             ("no key, on", 1, False, 0)):
        s.write("feel.holdToMash", on, undo=False)
        s.ok("write", life, 0.3 * top, unsafe=True)
        s.ok("write", "@0x%X:f32" % (energy_of + ENERGY), 1500, unsafe=True)
        time.sleep(0.5)
        l0, n0 = s.read(life), s.read("feel.mashPresses")
        press(s, b, seconds, tap)
        got[name] = (round(s.read(life) - l0), s.read("feel.mashPresses") - n0)
        time.sleep(2.0)
    s.write("feel.holdToMash", 0, undo=False)
    return got


def judge(s, name, got):
    off, on, tap, none = (got[k][0] for k in ("held, off", "held, on", "tapped, off", "no key, on"))
    s.check("%s: holding repairs like tapping; with the setting off or no key it doesn't" % name,
            tap > 0 and 0.7 * tap <= on <= 1.3 * tap and off < 0.3 * tap and none < 0.3 * tap and got["held, off"][1] == 0
            and got["no key, on"][1] == 0, life_gained_and_presses=got)


def run(s):
    M.setup(s, god=False)
    was = s.read("feel.holdToMash")
    s.cleanups.append(lambda: s.write("feel.holdToMash", was, undo=False))
    s.cleanups.append(lambda: s.write("dev.keys2", 0, undo=False))
    me = M.raw(s, 0x01852068, "u32")
    p = s.pos()
    q = s.ok("spawn", "uVs05")
    x, _, z = [float(v) for v in q["new"].split(" at ")[1].split()[:3]]
    time.sleep(1.5)
    ref = min(M.units(s, "uVs05"), key=lambda u: math.dist(M.pos(s, int(u["addr"], 16))[::2], (x, z)))["ref"]
    a = math.atan2(p[0] - x, p[2] - z)
    s.teleport(x + 160 * math.sin(a), p[1], z + 160 * math.cos(a), settle=1.0)
    judge(s, "from outside", repair(s, ref, me, X, 6))
    s.call("kill", ref)
    time.sleep(1.0)
    suit, ref = M.ride(s, "uVs05")
    judge(s, "from inside", repair(s, ref, suit, U, 5))
