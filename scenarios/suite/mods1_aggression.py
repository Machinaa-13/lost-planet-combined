r"""Mods1 2026-12-23: ENEMY AGGRESSION (dll\src\mods.cpp ModsAttackAsk, asked by lp1_attackwin.cpp's hook on the think
condition 0x40000008): four Dongos on you, in the dev room (LP2's rule) and on s104 (LP1's rule). Calm: one attack start
in 2.5 s for all of them; Relentless: every ask granted; Normal: the game answers (our counters stand still)."""
NAME = "Modifiers: enemy aggression, calm and relentless, on an LP2 area and an LP1 stage"
NEEDS = "dev"
TAGS = ("modifiers", "mods1", "enemies", "aggression")
XFAIL = None

import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _mods1 as M  # noqa: E402


def fight(s, sec=20):
    """(asks, granted, times you were hurt) in <sec> game seconds"""
    a0, y0, g0 = s.read("mods.asks"), s.read("mods.asksYes"), s.gnow()
    hurt, l = 0, s.read("player.mLife")
    while s.gnow() - g0 < sec:
        q = s.read("player.mLife")
        if q < l - 0.5:
            hurt += 1
        l = q
        if q < 50000:
            s.ok("write", "player.mLife", 90000, unsafe=True)
            l = 90000
        time.sleep(0.01)
    return s.read("mods.asks") - a0, s.read("mods.asksYes") - y0, hurt


def place(s, name):
    s.ok("cheat", "god", "off")
    s.ok("cheat", "notarget", "on")
    s.ok("write", "player.mLifeMax", 90000, unsafe=True)
    s.ok("write", "player.mLife", 90000, unsafe=True)
    for _ in range(4):
        M.spawn(s, "uAk09", 90000)
    s.ok("cheat", "notarget", "off")
    r = {}
    for v, o in (("Normal", 0), ("Calm", 1), ("Relentless", 2)):
        M.rule(s, "EnemyAggression", v, o)
        time.sleep(3)
        r[v] = fight(s)
    M.rule(s, "EnemyAggression", "Normal", 0)
    time.sleep(1)
    back = fight(s, 5)
    s.check("%s: Normal = the game answers alone" % name, r["Normal"][:2] == (0, 0) and back[:2] == (0, 0), normal=r["Normal"], again=back)
    s.check("%s: Calm lets at most one attack start in 2.5 s" % name, r["Calm"][0] > 0 and 1 <= r["Calm"][1] <= 9, asks_granted_hurt=r["Calm"])
    s.check("%s: Relentless grants every ask" % name, r["Relentless"][0] == r["Relentless"][1] > 0, asks_granted_hurt=r["Relentless"])
    s.check("%s: more attack starts on Relentless than on Calm" % name, r["Relentless"][1] > r["Calm"][1], all=r)
    s.number(name.replace(" ", "_") + "_hurt", [r[k][2] for k in r])


def run(s):
    M.setup(s)
    s.cleanups.append(lambda: (s.call("write", "player.mLifeMax", 100, unsafe=True), s.call("write", "player.mLife", 100, unsafe=True)))
    place(s, "dev room")
    s.warp("lp1 104", fresh=True)
    s.party(False)
    place(s, "s104")
