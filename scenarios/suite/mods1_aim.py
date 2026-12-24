r"""Mods1 2026-12-24: ENEMY AIM (dll\src\mods.cpp ModsAimSpread, fpssafe.cpp hkMoveCursor): three enemy soldiers shoot at you
from a few metres; how many of their rounds hit, at Normal, Poor, Stormtrooper and Normal again. On an LP1 stage (s105's
soldiers) and in an LP2 mission (1-3's pirates)."""
NAME = "Modifiers: enemy aim, in an LP1 stage and an LP2 mission"
NEEDS = "lp1 105"
TAGS = ("modifiers", "mods1", "aim")
XFAIL = None

import math
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _mods1 as M  # noqa: E402

LIFE = 50000
SECONDS = 15


def shoot(s, foes, p0, seconds=SECONDS):
    """(times you were hit, shots fired, their middle distance in m) in that much game time. Their hits push you away, so
    you are put back on your spot whenever you are half a metre off: every setting is measured at the same distance.
    A shot = one drop of the magazine by <step> rounds (LP2's pirates spend 10 a shot)."""
    s.ok("cheat", "notarget", "on")
    s.ok("write", "player.mLife", LIFE, unsafe=True)
    s.teleport(p0[0], p0[1] + 5, p0[2], settle=0.5)
    s.ok("cheat", "notarget", "off")
    time.sleep(3)
    life, hits, shots, last, far, step = M.rd(s, "player.mLife"), 0, 0, {}, [], 99
    g0 = gp = s.gnow()
    while s.gnow() - g0 < seconds:
        if s.gnow() - gp > 0.5:
            gp = s.gnow()
            if math.dist(s.pos()[::2], p0[::2]) > 50:
                s.teleport(p0[0], p0[1] + 5, p0[2])
        x = M.rd(s, "player.mLife")
        hits += x < life - 0.5
        life = x
        for r, a in foes:
            w = M.raw(s, a + 0x1688, "u32")
            if w:
                n = M.s16(s, w + 0x20FC)
                if r in last and n < last[r]:
                    shots += last[r] - n
                    step = min(step, last[r] - n)
                    far.append(math.dist(M.pos(s, a), s.pos()) / 100)
                last[r] = n
    return hits, shots // step, round(sorted(far)[len(far) // 2], 1) if far else None


def place(s, name, cls, count=3, seconds=SECONDS, least=40):
    p0 = s.pos()
    foes = [M.spawn(s, cls, LIFE) for _ in range(count)]
    got, share, spread = {}, {}, {}
    for i, (v, o) in enumerate((("Normal", 0), ("Poor", 1), ("Stormtrooper", 2), ("Normal", 0))):
        M.rule(s, "EnemyAim", v, o)
        n0 = s.read("mods.aims")
        k = "%d %s" % (i, v)
        got[k] = shoot(s, foes, p0, seconds)
        share[k] = round(got[k][0] / max(1, got[k][1]), 2)
        # both numbers belong to the soldier who aimed last, and he can change between the two reads: the usual one of 15
        seen = [round(s.read("mods.aimNow") / max(50.0, s.read("mods.aimWas")), 1) for _ in range(15)]
        spread[k] = max(set(seen), key=seen.count) if s.read("mods.aims") > n0 else 1
    s.ok("cheat", "notarget", "on")
    for r, _ in foes:
        s.call("kill", r)
    a, b, c, d = share.values()
    s.check("%s: they shoot at every setting" % name, min(x[1] for x in got.values()) >= least, hits_shots_metres=got)
    s.check("%s: the spread they aim with is 7 and 16 times as wide, untouched on Normal" % name,
            list(spread.values()) == [1, 7, 16, 1], spread=spread)
    return a, b, c, d


def run(s):
    M.setup(s, god=False)
    top = s.read("player.mLifeMax")

    def back():
        s.call("write", "player.mLife", top, unsafe=True)
        s.call("write", "player.mLifeMax", top, unsafe=True)
    s.cleanups.append(back)
    s.ok("write", "player.mLifeMax", LIFE, unsafe=True)
    a, b, c, d = place(s, "LP1 s105", "uHm43")
    s.check("LP1 s105: Poor hits less often than Normal, Stormtrooper even less, Normal again as before",
            b < 0.85 * min(a, d) and c < 0.7 * min(a, d) and c < b and abs(a - d) < 0.2, share=[a, b, c, d])
    s.warp("lp2 1 3", fresh=True)
    s.party(False)
    time.sleep(2)
    s.ok("cheat", "god", "off")
    s.ok("write", "player.mLifeMax", LIFE, unsafe=True)
    # one shot is 10 rounds here and they shoot seldom: too few in a test to compare hits (measured by hand: tuning-values.md)
    place(s, "LP2 1-3", "uHmA0", seconds=10, least=2)
