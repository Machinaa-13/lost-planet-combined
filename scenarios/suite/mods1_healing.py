r"""Mods1 2026-12-23: FREE HEALING (dll\src\mods.cpp ModsFreeHealing, lp1\lp1_teng.cpp): you are hurt and heal yourself; the
thermal energy it takes, with LP2's own healing (dev room) and with LP1's (s104, THERMAL ENERGY = LP1 drain)."""
NAME = "Modifiers: free healing with LP2's and LP1's own healing"
NEEDS = "dev"
TAGS = ("modifiers", "mods1", "healing")
XFAIL = None

import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _mods1 as M  # noqa: E402

ENERGY = 0x18E4


def heal(s, still):
    """(life gained, energy used beyond <still> a second) in 8 game seconds after being hurt to 30 %"""
    me = M.raw(s, 0x01852068, "u32")
    top = M.rd(s, "player.mLifeMax")
    s.ok("write", "@0x%X:f32" % (me + ENERGY), 1000, unsafe=True)
    s.ok("write", "player.mLife", 0.3 * top, unsafe=True)
    g0, life, e0 = s.gnow(), M.rd(s, "player.mLife"), M.raw(s, me + ENERGY, "f32")
    best = life
    while s.gnow() - g0 < 8:
        best = max(best, M.rd(s, "player.mLife"))
        time.sleep(0.05)
    sec = s.gnow() - g0
    return round(100 * (best - life) / top, 1), round(e0 - M.raw(s, me + ENERGY, "f32") - still * sec, 1), round(100 * best / top, 1)


def place(s, name, still):
    s.ok("cheat", "god", "off")
    s.ok("cheat", "notarget", "on")
    r = {}
    for i, (v, o) in enumerate((("Off", 0), ("On", 1), ("Off", 0))):
        M.rule(s, "FreeHealing", v, o)
        r["%d %s" % (i, v)] = heal(s, still)
    a, b, c = r.values()
    s.check("%s: healing costs energy, none with FREE HEALING, and costs it again after" % name,
            a[1] > 20 and c[1] > 20 and abs(b[1]) < 5, life_energy_top=r)
    s.check("%s: you heal about as much, never above your maximum" % name,
            b[0] > 5 and b[0] > 0.6 * max(a[0], c[0]) and max(x[2] for x in r.values()) <= 100.0)


def run(s):
    M.setup(s)
    place(s, "LP2's healing", 0)
    s.ini("Rules.ThermalEnergy", "LP1 drain")
    s.warp("lp1 104", fresh=True)
    s.party(False)
    time.sleep(2)
    me = M.raw(s, 0x01852068, "u32")
    s.ok("write", "@0x%X:f32" % (me + ENERGY), 1000, unsafe=True)   # what LP1's cold takes while you stand still
    g0, e0 = s.gnow(), M.raw(s, me + ENERGY, "f32")
    while s.gnow() - g0 < 5:
        time.sleep(0.05)
    still = (e0 - M.raw(s, me + ENERGY, "f32")) / (s.gnow() - g0)
    s.check("LP1's drain is on", s.read("teng.mode") == 1 and still > 1, per_second=round(still, 2))
    place(s, "LP1's healing", still)
