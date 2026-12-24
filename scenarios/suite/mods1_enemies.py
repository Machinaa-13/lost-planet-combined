r"""Mods1 2026-12-23: ENEMY SENSES, ENEMY SPEED, AKRID SIZE (dll\src\mods.cpp), each on and off, and size with speed. A
falling enemy keeps LP2's own speed (the air, scripts, ice and cut-scenes are left alone)."""
NAME = "Modifiers: enemy senses, enemy speed, Akrid size on and off"
NEEDS = "dev"
TAGS = ("modifiers", "mods1", "enemies")
XFAIL = None
GAME_CLOCK = True

import math
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _mods1 as M  # noqa: E402


def motion_rate(s, a, sec=2.0):
    """frames of its motion per game second (layer 0, uModel +0x2B8). Turbo3 2026-12-23: with the game paused, 2 exact 60 fps
    frames at a time, and the middle one of the steps: a sum over a running game said 28.4 against 29.7 on a busy PC, and a
    motion that starts over or changes in a step cost a sum up to 1 more"""
    d = []
    s.pause()
    p = M.raw(s, a + 0x2B8, "f32")
    for _ in range(int(sec * 30)):
        s.step(2)
        q = M.raw(s, a + 0x2B8, "f32")
        if q > p:
            d.append(q - p)
        p = q
    s.ok("time", "resume")
    return round(sorted(d)[len(d) // 2] * 30, 1) if d else 0.0


def fall(s, a):
    """lifts it 15 m: seconds until it has fallen 12 m (counted in frames, the game paused), enemy updates left alone
    meanwhile. Turbo3 2026-12-23: a height in the air, not the landing: it walks while it falls and may land on something
    higher or sink into its landing pose (3.25 s against 1.27 in train 26: it never came within 5 cm of its old height)"""
    s.pause()
    y, n0, n = M.raw(s, a + 0x34, "f32"), s.read("mods.speedOwn"), 0
    s.call("write", "@0x%X:f32" % (a + 0x34), y + 1500, unsafe=True)
    while n < 300 and M.raw(s, a + 0x34, "f32") > y + 300:
        s.step(1)
        n += 1
    s.ok("time", "resume")
    s.sleep(1.0)   # down and standing before the next one
    return round(n / 60, 2), s.read("mods.speedOwn") - n0


def seen(s, a, d, ang, secs=2.0):
    """does an enemy that has no target take you as its target (mpTarget +0x1194) with you <d> cm away?"""
    s.ok("cheat", "notarget", "on")
    me, p = M.raw(s, 0x01852068, "u32"), M.pos(s, a)
    s.teleport(p[0] + math.sin(ang) * d, p[1] + 5, p[2] + math.cos(ang) * d, settle=0.4)
    t0 = time.time()
    while M.raw(s, a + 0x1194, "u32") == me and time.time() - t0 < 3:
        time.sleep(0.05)
    s.ok("cheat", "notarget", "off")
    t0, r = time.time(), False
    while time.time() - t0 < secs and not r:
        r = M.raw(s, a + 0x1194, "u32") == me
        time.sleep(0.03)
    s.ok("cheat", "notarget", "on")
    return r


def run(s):
    M.setup(s)
    ref, a = M.spawn(s, "uAk09")
    r, f = {}, {}
    for i, (v, o) in enumerate((("Normal", 0), ("Slow", 1), ("Fast", 2), ("Normal", 0))):
        M.rule(s, "EnemySpeed", v, o)
        r[i], f[i] = motion_rate(s, a), fall(s, a)
        time.sleep(1.5)
    s.check("enemy speed: motions x0.75 on Slow, x1.3 on Fast (within 5 %)", abs(r[1] / r[0] - 0.75) < 0.05 and abs(r[2] / r[0] - 1.3) < 0.065,
            frames_per_second=r)
    s.check("enemy speed: Normal again = as before", abs(r[3] / r[0] - 1) < 0.03, before=r[0], after=r[3])
    s.check("enemy speed: a fall takes the same time on every setting", max(x[0] for x in f.values()) - min(x[0] for x in f.values()) < 0.1 and
            f[1][1] > 0 and f[2][1] > 0, falls=f)

    def scales():
        return {u["class"]: [round(M.raw(s, int(u["addr"], 16) + 0x50 + 4 * i, "f32"), 2) for i in range(3)] for u in M.units(s, "uAk")
                if int(u["addr"], 16) != a}
    base = scales()
    small_nests = [c for c in base if c in ("uAk0D", "uAk0E")]
    s.check("the dev room's Akrid are there", len(base) >= 3 and len(small_nests) >= 1, classes=sorted(base))
    for v, o, k in (("Big", 1 + 1, 1.5), ("Small", 1, 0.7), ("Normal", 0, 1.0)):
        M.rule(s, "AkridSize", v, o)
        time.sleep(0.5)
        now = scales()
        want = {c: [round(x * (1.0 if c in small_nests else k), 2) for x in b] for c, b in base.items()}
        s.check("Akrid size %s: x%g for every living Akrid at once, nests keep theirs" % (v, k),
                all(all(abs(x - y) < 0.02 for x, y in zip(now[c], want[c])) for c in base if c in now), now=now, want=want)
    # both at once, on one spawned after the switch
    M.rule(s, "AkridSize", "Big", 2)
    M.rule(s, "EnemySpeed", "Fast", 2)
    ref2, b = M.spawn(s, "uAk09")
    sc, m = M.raw(s, b + 0x50, "f32"), motion_rate(s, b)
    M.rule(s, "AkridSize", "Normal", 0)
    M.rule(s, "EnemySpeed", "Normal", 0)
    time.sleep(0.5)
    own = M.raw(s, b + 0x50, "f32")   # the size this one was made with (the spawner's Dongos are 0.6)
    s.check("Big + Fast on a Dongo made afterwards: x1.5 its own size and x1.3 speed", abs(sc / own - 1.5) < 0.02 and
            abs(m / r[0] - 1.3) < 0.08, scale=sc, own=own, frames_per_second=m)
    s.call("kill", ref2)
    # senses: a Dongo sees 50 m in a narrow cone and feels 30 m around it
    n = {}
    for v, o in (("Dull", 1), ("Sharp", 2)):
        M.rule(s, "EnemySenses", v, o)
        n[v] = sum(seen(s, a, 4500, g) for g in (0, 1.57, 3.14, 4.71))
    s.check("senses: at 45 m a Dongo never notices you on Dull, always on Sharp (4 sides)", n["Dull"] == 0 and n["Sharp"] == 4, noticed=n)
