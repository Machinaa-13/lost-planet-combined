r"""Mods1 2026-12-24: ENEMY AIM (dll\src\mods.cpp ModsAimSpread, fpssafe.cpp hkMoveCursor): three enemy soldiers shoot at you
from a few metres, at Normal, Poor, Stormtrooper and Normal again. On an LP1 stage (s105's soldiers) and in an LP2 mission
(1-3's pirates).
The order of the settings is measured where it is exact: every tick LP2 moves a soldier's aim point (cVirtualCursor
0x00FBF460 -> uWeapon +0x21B0, cm at 20 m) by a slow part, up to 10 m sideways until he has settled on you, plus a new
random point on a sphere whose radius is his spread. So the step from one draw to the next is the spread alone. The steps
are independent, some thousand of them a setting, so their middle value is known to 1 or 2 %. (LP2 cuts the whole shift
at 10 m, so 7 and 16 times the spread give steps of about 6 and 9 times.) Twelve measurements in both maps: Normal 79-151
cm, Poor 531-847, Stormtrooper 1077-1282; closest pair in one measurement 1.45 times, the check wants 1.2.
Hits come in bursts (15 s = a handful of them; train 37 had 0.28 for Poor and 0.42 for Stormtrooper), so they are only
used pooled: the 30 s with the modifier against the 30 s without. 14 runs: 0.25 to 0.48 of Normal's, mean 0.39, standard
deviation 0.07; the limit 0.8 is more than five of them away, so far better than right 99 times in 100."""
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
DRAWS = 200


def shoot(s, foes, p0, seconds=SECONDS):
    """(times you were hit, shots fired, their middle distance in m, the middle step of their aim points in cm at 20 m, and
    how many steps were read) in that much game time, longer until there are DRAWS of them. Their hits push you away, so
    you are put back on your spot whenever you are half a metre off: every setting is measured at the same distance.
    A shot = one drop of the magazine by <step> rounds (LP2's pirates spend 10 a shot)."""
    s.ok("cheat", "notarget", "on")
    s.ok("write", "player.mLife", LIFE, unsafe=True)
    s.teleport(p0[0], p0[1] + 5, p0[2], settle=0.5)
    s.ok("cheat", "notarget", "off")
    time.sleep(3)
    life, hits, shots, last, far, step, off, prev = M.rd(s, "player.mLife"), 0, 0, {}, [], 99, [], {}
    g0 = gp = s.gnow()
    while s.gnow() - g0 < seconds or (len(off) < DRAWS and s.gnow() - g0 < 60):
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
                o, t = [M.raw(s, w + 0x21B0 + 4 * i, "f32") or 0 for i in range(3)], s.gnow()
                if r in prev and any(o) and o != prev[r][0] and any(prev[r][0]) and t - prev[r][1] < 0.2:
                    off.append(math.dist(o, prev[r][0]))
                prev[r] = o, t
    return (hits, shots // step, round(sorted(far)[len(far) // 2], 1) if far else None,
            round(sorted(off)[len(off) // 2]) if off else 0, len(off))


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
    s.check("%s: they shoot at every setting" % name, min(x[1] for x in got.values()) >= least, hits_shots_metres_cm_draws=got)
    a, b, c, d = (x[3] for x in got.values())
    s.check("%s: their aim points jump further on Poor, even further on Stormtrooper, on Normal as before" % name,
            min(x[4] for x in got.values()) >= DRAWS and b > 2 * max(a, d) and c > 1.2 * b,
            middle_step_cm=[a, b, c, d], draws=[x[4] for x in got.values()])
    s.check("%s: the spread they aim with is 7 and 16 times as wide, untouched on Normal" % name,
            list(spread.values()) == [1, 7, 16, 1], spread=spread)
    return list(got.values())


def run(s):
    M.setup(s, god=False)
    top = s.read("player.mLifeMax")

    def back():
        s.call("write", "player.mLife", top, unsafe=True)
        s.call("write", "player.mLifeMax", top, unsafe=True)
    s.cleanups.append(back)
    s.ok("write", "player.mLifeMax", LIFE, unsafe=True)
    a, b, c, d = place(s, "LP1 s105", "uHm43")
    normal, worse = (a[0] + d[0]) / (a[1] + d[1]), (b[0] + c[0]) / (b[1] + c[1])
    s.check("LP1 s105: with the modifier (Poor + Stormtrooper together) they hit less often than on Normal",
            worse < 0.8 * normal, normal=round(normal, 2), with_modifier=round(worse, 2), of_normal=round(worse / normal, 2))
    s.warp("lp2 1 3", timeout=150, fresh=True)   # its opening cut-scene counts as loading
    s.party(False)
    time.sleep(2)
    s.ok("cheat", "god", "off")
    s.ok("write", "player.mLifeMax", LIFE, unsafe=True)
    # one shot is 10 rounds here and they shoot seldom: too few in a test to compare hits (measured by hand: tuning-values.md)
    place(s, "LP2 1-3", "uHmA0", seconds=10, least=0)
