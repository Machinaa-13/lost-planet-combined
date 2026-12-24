r"""Mods1 2026-12-23: ENEMY AGGRESSION (dll\src\mods.cpp ModsAttackAsk, asked by lp1_attackwin.cpp's hook on the think
condition 0x40000008): eight Dongos on you, in the dev room (LP2's rule) and on s104 (LP1's rule). Calm: one attack start
in 2.5 s for all of them, Very calm: one in 6 s; Normal: the game answers (it grants most asks)."""
NAME = "Modifiers: enemy aggression, calm and very calm, on an LP2 area and an LP1 stage"
NEEDS = "dev"
TAGS = ("modifiers", "mods1", "enemies", "aggression")
XFAIL = None

import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _mods1 as M  # noqa: E402


def fight(s, sec=20):
    """(asks, granted) in <sec> game seconds"""
    a0, y0, g0 = s.read("mods.asks"), s.read("mods.asksYes"), s.gnow()
    while s.gnow() - g0 < sec:
        time.sleep(0.05)
    return s.read("mods.asks") - a0, s.read("mods.asksYes") - y0


def place(s, name):
    s.ok("cheat", "god", "on")
    s.ok("cheat", "notarget", "on")
    for _ in range(8):
        M.spawn(s, "uAk09", 90000)
    s.ok("cheat", "notarget", "off")
    r = {}
    for v, o in (("Normal", 0), ("Calm", 1), ("Very calm", 2), ("Normal", 0)):
        M.rule(s, "EnemyAggression", v, o)
        time.sleep(3)
        k = v if v not in r else "Normal again"
        r[k] = fight(s)
    M.rule(s, "EnemyAggression", "Normal", 0)
    n = r["Normal"][1] + r["Normal again"][1]
    s.check("%s: at most one attack start in 2.5 s on Calm, in 6 s on Very calm" % name,
            r["Calm"][0] > 0 and 1 <= r["Calm"][1] <= 9 and 1 <= r["Very calm"][1] <= 4, asks_granted=r)
    s.check("%s: clearly fewer attacks than the game lets through, on Very calm fewer still; the game's own again after" % name,
            r["Calm"][1] < 0.6 * n / 2 and r["Very calm"][1] < 0.6 * r["Calm"][1] and r["Normal again"][1] > 1.5 * r["Calm"][1])


def run(s):
    M.setup(s)
    place(s, "dev room")
    s.warp("lp1 104", fresh=True)
    s.party(False)
    place(s, "s104")
