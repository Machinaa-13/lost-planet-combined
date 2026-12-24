r"""Mods1 2026-12-23: WEAK SPOTS, LIFE STEAL, ENEMY DAMAGE, VS ARMOR (dll\src\mods.cpp) on a Dongo (uAk09), each on and off,
and pairs. Machine gun on a Dongo: 10 on its hide, 60 on its glowing back. Life steal never goes above your maximum (more
than the maximum raises LP2's cheat counter in network games, 0x009B6FF0)."""
NAME = "Modifiers: weak spots, life steal, enemy damage, Vital Suit armor on and off"
NEEDS = "dev"
TAGS = ("modifiers", "mods1", "damage")
XFAIL = None

import math
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _mods1 as M  # noqa: E402


def pmax(s, v):
    s.ok("write", "player.mLifeMax", v, unsafe=True)
    s.ok("write", "player.mLife", v, unsafe=True)


def run(s):
    M.setup(s)
    s.cleanups.append(lambda: (s.call("write", "player.mLifeMax", 100, unsafe=True), s.call("write", "player.mLife", 100, unsafe=True)))
    s.call("give", "mg")
    time.sleep(2)
    M.rule(s, "Ammo", "Bottomless", 1)
    ref, a = M.spawn(s, "uAk09", 90000)
    key = "unit:%s.mLife" % ref
    h = {}
    for i, (v, o) in enumerate((("Normal", 0), ("Double", 1), ("Triple", 2), ("Normal", 0))):
        M.rule(s, "WeakSpots", v, o)
        h[i] = M.ring_shots(s, a, key, enough=5)
    # five of each at least; a round that lost some damage on the way (8.7) or two rounds read as one (20) are rare and no level of their own
    s.check("weak spots: 60 -> 120 -> 180 -> 60 on the glowing back, 10 on the hide every time",
            all(h[i].get(10, 0) >= 5 and h[i].get(w, 0) >= 5 and all(n <= max(1, 0.05 * sum(h[i].values())) for k, n in h[i].items() if k not in (10, w))
                for i, w in enumerate((60, 120, 180, 60))), hits=h)
    # life steal together with weak spots Triple
    s.ok("cheat", "god", "off")
    pmax(s, 1000)
    s.ok("write", "player.mLife", 300, unsafe=True)
    M.rule(s, "WeakSpots", "Triple", 2)
    M.rule(s, "LifeSteal", "On", 1)
    st, l0 = s.read("mods.stolen"), M.rd(s, key)
    M.ring_shots(s, a, key, enough=5)
    got, lost = s.read("mods.stolen") - st, l0 - M.rd(s, key)
    s.check("LIFE STEAL with WEAK SPOTS Triple: 5 % of the damage really done", lost > 500 and abs(got - 0.05 * lost) < 0.01 * lost,
            stolen=got, enemy_lost=lost)
    # never above the maximum: put back to 3 below it all the time while hits on the glowing back land (180, worth 9 life;
    # a hide hit is worth 0.5 and can never reach the maximum from there; LP2's own recovery is slower). Goes round the
    # Dongo until the maximum was reached five times (at most 120 s).
    top, n0, t1, full, ang = [0], s.read("mods.stolen"), time.time(), 0, 0
    while ang < 360 or (full < 5 and time.time() - t1 < 120):
        p = M.pos(s, a)
        s.teleport(p[0] + 700 * math.sin(math.radians(ang)), p[1] + 5, p[2] + 700 * math.cos(math.radians(ang)), settle=0.4)
        M._aim.aim(s, [p[0], p[1] + 100, p[2]], tol=0.5)
        s.write("dev.fire", 1, undo=False)
        for _ in range(8):
            s.call("write", "player.mLife", 997, unsafe=True)
            v = []
            for _ in range(8):
                v.append(M.rd(s, "player.mLife"))
                time.sleep(0.01)
            top += v
            full += max(v) >= 1000
        s.write("dev.fire", 0, undo=False)
        ang += 45
    got = s.read("mods.stolen") - n0
    s.check("life steal stops exactly at your maximum (hits that would go over it)", max(top) == 1000 and full >= 5 and got > 5,
            highest=max(top), times_full=full, stolen=got)
    M.rule(s, "LifeSteal", "Off", 0)
    M.rule(s, "WeakSpots", "Normal", 0)
    st = s.read("mods.stolen")
    M.ring_shots(s, a, key, 0.4)
    s.check("LIFE STEAL Off: nothing more is taken", s.read("mods.stolen") == st)
    s.call("kill", ref)
    # enemy damage / VS armor: in a Vital Suit, a Dongo on you
    _, ref = M.ride(s, "uVs00")
    vkey = "unit:%s.mLife" % ref
    s.ok("write", "unit:%s.mLifeMax" % ref, 30000, unsafe=True)
    s.ok("write", vkey, 30000, unsafe=True)
    M.spawn(s, "uAk09", 90000)
    s.ok("cheat", "notarget", "off")
    f = {}
    for name, armor, ao, dmg, do, want in (("normal", "Normal", 0, "Normal", 0, 1), ("sturdy", "Sturdy", 1, "Normal", 0, 0.5),
                                           ("fragile", "Fragile", 2, "Normal", 0, 2), ("enemy damage double", "Normal", 0, "Double", 2, 2),
                                           ("sturdy + enemy damage double", "Sturdy", 1, "Double", 2, 1), ("normal again", "Normal", 0, "Normal", 0, 1)):
        M.rule(s, "VsArmor", armor, ao)
        M.rule(s, "EnemyDamage", dmg, do)
        n0 = s.read("mods.hitsArmor") + s.read("mods.hitsEnemy")
        f[name] = M.drops(s, vkey, 2, 45)
        n = s.read("mods.hitsArmor") + s.read("mods.hitsEnemy") - n0
        # a Dongo's acts do 60 or 75 to this suit
        s.check("%s: a Dongo's hit = LP2's 60 or 75 x %g" % (name, want),
                f[name] and all(min(abs(x - b * want) for b in (60, 75)) <= 1 for x in f[name]), drops=f[name], changed=n)
