r"""Mods1 2026-12-23: shared steps of the mods1_*.py scenarios (dll\src\mods.cpp, the gameplay modifiers)."""
import collections
import math
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _aim  # noqa: E402

RULES = {"EnemySenses": "Normal", "EnemySpeed": "Normal", "EnemyDamage": "Normal", "AkridSize": "Normal", "WeakSpots": "Normal",
         "Ammo": "Normal", "FireRate": "Normal", "BlastSize": "Normal", "VsArmor": "Normal", "Gravity": "Normal", "LifeSteal": "Off",
         "RespawnTime": "Normal", "EnemyAggression": "Normal", "VsEnergy": "Normal", "HoverTime": "Normal", "EnemyAim": "Normal",
         "FreeHealing": "Off"}
SHORT = {"EnemySenses": "senses", "EnemySpeed": "speed", "EnemyDamage": "damage", "AkridSize": "size", "WeakSpots": "weak",
         "Ammo": "ammo", "FireRate": "rate", "BlastSize": "blast", "VsArmor": "armor", "Gravity": "gravity", "LifeSteal": "steal",
         "RespawnTime": "respawn", "EnemyAggression": "aggro", "VsEnergy": "vsEnergy", "HoverTime": "hover", "EnemyAim": "aim",
         "FreeHealing": "heal"}


def setup(s, god=True):
    for k, v in RULES.items():
        s.ini("Rules." + k, v)
    # LP1's drain heals you to the maximum in seconds; a copy can still have it from a test that was cut off
    s.ini("Rules.ThermalEnergy", "Normal")
    s.cleanups.append(lambda: s.write("dev.fire", 0, undo=False))
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    s.ok("cheat", "god", "on" if god else "off")
    s.ok("cheat", "notarget", "on")
    time.sleep(1.5)


def rule(s, key, value, opt=None):
    """sets a host rule and waits for the DLL to use it (it looks once a second); opt = the choice's number"""
    s.ini("Rules." + key, value)
    if opt is None:
        time.sleep(1.5)
        return True
    t0 = time.time()
    while time.time() - t0 < 3:
        if s.read("mods." + SHORT[key]) == opt:
            return True
        time.sleep(0.05)
    return False


def raw(s, a, t):
    v = s.call("read", "@0x%08X:%s" % (a, "u32" if t == "s32" else t), unsafe=True).get("value")
    return v - (1 << 32) if t == "s32" and v and v >> 31 else v


def rd(s, key, limit=15.0):
    """s.read that tries again: while the game stands still for some seconds (a busy PC, 5.7 s seen) the door calls the player "not
    available now". Still not there after <limit> s = the error, as before."""
    t0 = time.time()
    while True:
        try:
            return s.read(key)
        except Exception:
            if time.time() - t0 > limit:
                raise
            time.sleep(0.1)


def s16(s, a):
    v = raw(s, a & ~3, "u32")
    h = ((v or 0) >> (16 if a & 2 else 0)) & 0xFFFF
    return h - 0x10000 if h & 0x8000 else h


def hand(s, slot=0):
    return s.read("@player+0x%X:u32" % (0x1688 + 4 * slot)) or 0


def ammo(s, w):
    return s16(s, w + 0x20FC), s16(s, w + 0x20FE)   # magazine, carried


def shots_per_second(s, rounds=20):
    """steady rate: the game time between two rounds <rounds> apart (after the first five)"""
    w = hand(s)
    s.write("dev.fire", 1, undo=False)
    first, n0, t0 = ammo(s, w)[0], None, time.time()
    out = 0.0
    while time.time() - t0 < 15:
        n, g = ammo(s, w)[0], s.gnow()
        if n0 is None and n <= first - 5:
            n0, g0 = n, g
        elif n0 is not None and n <= n0 - rounds:
            out = round((n0 - n) / max(1e-3, g - g0), 2)
            break
        time.sleep(0.004)
    s.write("dev.fire", 0, undo=False)
    return out


def jump(s):
    """(height cm, seconds in the air) of one jump on the spot"""
    y0 = s.pos()[1]
    s.write("rc.press", 5, undo=False)
    t0, ys = s.gnow(), []
    while s.gnow() - t0 < 4.0:
        ys.append((s.gnow() - t0, s.pos()[1] - y0))
        time.sleep(0.01)
    up = [t for t, y in ys if y > 2]
    return round(max(y for _, y in ys), 1), round(up[-1] - up[0], 2) if up else 0


def units(s, prefix):
    out = []
    for c in sorted({x["class"] for x in s.units() if x["class"].startswith(prefix)}):
        out += [u for u in s.call("units", "--class", c, "--raw")["units"] if u["class"] == c]
    return out


def spawn(s, cls, life=None):
    """a new enemy near you: (ref, address)"""
    old = {u["ref"] for u in units(s, cls)}
    t0 = time.time()
    while not s.call("spawn", cls).get("ok"):      # "not in gameplay" for some frames while you get into a Vital Suit
        if time.time() - t0 > 20:
            s.ok("spawn", cls)
        time.sleep(0.5)
    t0 = time.time()
    while time.time() - t0 < 10:
        new = [u for u in units(s, cls) if u["ref"] not in old]
        if new:
            u = new[0]
            if life:
                s.ok("write", "unit:%s.mLifeMax" % u["ref"], life, unsafe=True)
                s.ok("write", "unit:%s.mLife" % u["ref"], life, unsafe=True)
            time.sleep(1.0)
            return u["ref"], int(u["addr"], 16)
        time.sleep(0.2)
    raise RuntimeError("no " + cls)


def pos(s, a):
    return [raw(s, a + 0x30 + 4 * i, "f32") for i in range(3)]


def drops(s, key, want, sec, refill=None):
    """the first <want> life drops of <key> (at most <sec> s)"""
    out, t0, l = [], time.time(), rd(s, key)
    while time.time() - t0 < sec and len(out) < want:
        q = rd(s, key)
        if q < l - 0.5:
            out.append(round(l - q, 1))
        l = q
        if refill and q < refill / 2:
            s.ok("write", key, refill, unsafe=True)
            l = rd(s, key)
        time.sleep(0.008)
    return out


def ring_shots(s, a, key, sec=0.8, enough=0, limit=90):
    """Fires at the enemy from 8 sides: Counter of its life drops (one bullet each). With <enough>: goes on, from the sides
    that hit something other than its hide, until two different drops were each seen that often (at most <limit> s). An
    enemy that turned can leave one round with a single hit on the glowing back (trains 183533 / 184413, 2026-12-23)."""
    tot, best, t1 = collections.Counter(), collections.Counter(), time.time()

    def side(ang):
        p = pos(s, a)
        s.teleport(p[0] + 700 * math.sin(math.radians(ang)), p[1] + 5, p[2] + 700 * math.cos(math.radians(ang)), settle=0.4)
        _aim.aim(s, [p[0], p[1] + 100, p[2]], tol=0.5)
        l = rd(s, key)
        s.write("dev.fire", 1, undo=False)
        t0 = time.time()
        while time.time() - t0 < sec:
            q = rd(s, key)
            # the gun loses damage from about 10 m on (8.5 of 10 at 15 m, 6.1 at 35 m): an enemy that ran off is not counted
            if q < l - 0.01 and math.dist(pos(s, a), s.pos()) < 900:
                d = round(l - q, 1)
                tot[d] += 1
                if d > 10.5:
                    best[ang] += 1
            l = q
            time.sleep(0.004)
        s.write("dev.fire", 0, undo=False)

    def done():
        return sum(1 for n in tot.values() if n >= enough) >= 2
    for ang in range(0, 360, 45):
        side(ang)
    while enough and not done() and time.time() - t1 < limit:
        for ang in [x for x, _ in best.most_common(2)] or range(0, 360, 45):
            side(ang)
        if not done():      # it may have turned: look at every side again
            best.clear()
            for ang in range(0, 360, 45):
                side(ang)
    return dict(tot)


def refill_grenades(s, n=375):
    """LP2 counts one hand grenade as 100; an LP1 stage before this one leaves 10, which is a single throw"""
    for i in range(7):
        w = hand(s, i)
        if w and (raw(s, w + 0x1C, "u32") >> 16) & 0xFF in range(0x15, 0x1A):
            s.ok("write", "@0x%08X:u32" % (w + 0x20FC), n | (n << 16), unsafe=True)


def ride(s, cls):
    """spawns a Vital Suit, walks up and gets in (Q): its address"""
    # LP2 lets nobody in with an empty thermal energy gauge (unit +0x18E4), and its self-heal can have used it all up
    s.ok("write", "@0x%X:f32" % (raw(s, 0x01852068, "u32") + 0x18E4), 1500, unsafe=True)
    q = s.ok("spawn", cls)
    x, _, z = [float(v) for v in q["new"].split(" at ")[1].split()[:3]]
    p = s.pos()
    side = math.atan2(p[0] - x, p[2] - z)
    for k in range(6):       # a leg of the suit can push you out of reach: the next try is from another side
        s.teleport(x + 160 * math.sin(side + k * math.pi / 3), p[1], z + 160 * math.cos(side + k * math.pi / 3), settle=1.0)
        def wait(sec):      # game time: on a PC at full load the game runs slowly and real seconds are not enough
            g0 = s.gnow()
            while s.gnow() - g0 < sec:
                time.sleep(0.05)
        s.write("dev.keys", 128, undo=False)
        wait(1.2)
        s.write("dev.keys", 0, undo=False)
        g0 = s.gnow()
        while s.gnow() - g0 < 6:
            me = [u for u in s.units("--raw") if u.get("you")]
            if me and me[0]["class"] == cls:
                wait(4)
                s.check("in the Vital Suit", True, you=cls)
                return int(me[0]["addr"], 16), me[0]["ref"]
            time.sleep(0.3)
    s.check("in the Vital Suit", False)
    raise RuntimeError("could not get into " + cls)
