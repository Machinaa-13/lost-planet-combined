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
        h[i] = M.ring_shots(s, a, key)
    s.check("weak spots: 60 -> 120 -> 180 -> 60 on the glowing back, 10 on the hide every time",
            [{k for k in h[i] if h[i][k] > 1} for i in range(4)] == [{10, 60}, {10, 120}, {10, 180}, {10, 60}], hits=h)
    # life steal together with weak spots Triple
    s.ok("cheat", "god", "off")
    pmax(s, 1000)
    s.ok("write", "player.mLife", 300, unsafe=True)
    M.rule(s, "WeakSpots", "Triple", 2)
    M.rule(s, "LifeSteal", "On", 1)
    st, l0 = s.read("mods.stolen"), s.read(key)
    M.ring_shots(s, a, key)
    got, lost = s.read("mods.stolen") - st, l0 - s.read(key)
    s.check("LIFE STEAL with WEAK SPOTS Triple: 5 % of the damage really done", lost > 500 and abs(got - 0.05 * lost) < 0.01 * lost,
            stolen=got, enemy_lost=lost)
    # never above the maximum: put back to 3 below it all the time while hits worth 9 land (LP2's own recovery is slower)
    top, n0 = [0], s.read("mods.stolen")
    for ang in range(0, 360, 45):
        p = M.pos(s, a)
        s.teleport(p[0] + 700 * math.sin(math.radians(ang)), p[1] + 5, p[2] + 700 * math.cos(math.radians(ang)), settle=0.4)
        M._aim.aim(s, [p[0], p[1] + 100, p[2]], tol=0.5)
        s.write("dev.fire", 1, undo=False)
        for _ in range(8):
            s.call("write", "player.mLife", 997, unsafe=True)
            for _ in range(8):
                top.append(s.read("player.mLife"))
                time.sleep(0.01)
        s.write("dev.fire", 0, undo=False)
    got = s.read("mods.stolen") - n0
    s.check("life steal stops exactly at your maximum (hits that would go over it)", max(top) == 1000 and got > 5, highest=max(top), stolen=got)
    M.rule(s, "LifeSteal", "Off", 0)
    M.rule(s, "WeakSpots", "Normal", 0)
    st = s.read("mods.stolen")
    M.ring_shots(s, a, key, 0.4)
    s.check("LIFE STEAL Off: nothing more is taken", s.read("mods.stolen") == st)
    s.call("kill", ref)
    # enemy damage / VS armor: in a Vital Suit, a Dongo on you
    r = s.ok("spawn", "uVs00")
    x, _, z = [float(v) for v in r["new"].split(" at ")[1].split()[:3]]
    p = s.pos()
    d = math.hypot(x - p[0], z - p[2]) or 1.0
    s.teleport(x - (x - p[0]) / d * 160, p[1], z - (z - p[2]) / d * 160, settle=1.0)
    s.write("dev.keys", 128, undo=False)
    time.sleep(1.2)
    s.write("dev.keys", 0, undo=False)
    time.sleep(3)
    me = [u for u in s.units("--raw") if u.get("you")][0]
    s.check("in the Vital Suit", me["class"] == "uVs00", you=me["class"])
    vkey = "unit:%s.mLife" % me["ref"]
    s.ok("write", "unit:%s.mLifeMax" % me["ref"], 30000, unsafe=True)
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
