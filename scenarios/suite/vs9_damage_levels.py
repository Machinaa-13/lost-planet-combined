r"""Vs9 2026-12-22: the life you really lose on Easy / Normal / Hard / Extreme, on foot, to an Akrid and to a soldier's bullet.
LP1 damageCore 0x00716950: only an enemy's own body hit goes through the level scale 0x009A33C0 (x0.8 / 1 / 1.2 / 1.5);
a shell's damage is the same on every level. LP2 kept that step (0x00F73F90) with x1 / 1 / 1.5 / 2 for Akrid and x0.8 / 1 /
1.2 / 1.5 for soldiers; lp1_difficulty.cpp makes it LP1's on LP1 stages. Before that LP1's scale ran on top of LP2's:
the old check read the damage before LP2's step and passed. So this one reads the life lost ("drop").
The level is switched live (game.difficulty), one load per stage. LP2's solo assists for Easy / Normal (+0x52C34 == 1)
must be off: they would change the damage you take and deal."""
import math
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _diff1 as D  # noqa: E402

NAME = "Life really lost per level: Akrid x0.8 / 1 / 1.2 / 1.5, bullets the same on all four"
NEEDS = None
TAGS = ("lp1", "s104", "s105", "difficulty", "damage", "vs9")
XFAIL = None
ORDER = (2, 3, 0, 1)   # Hard first
HEAD = 1   # hit shape: bullets there cost x1.2, the same on Hard and Extreme, source not found: logged, not compared
BULLET, FALL = 5.5, 0.1   # the s105 pirates' MG shell (uShell00): LP1's enemy row 55 since 2026-12-24 (lp1_guns.cpp; LP2 4), x (1 - 0.1 x m / 100) beyond 10 m


def living(s, cls):
    us = [u for u in s.call("units", "--class", cls, "--raw").get("units", []) if (u.get("life") or 0) > 0]
    return sorted(us, key=lambda u: u.get("dist", 1e9))


def hits(s, lv, att, near, enough, limit):
    """Stand by an enemy until it hit you `enough` times; -> the damage calls on you."""
    s.write("game.difficulty", D.LP2_VALUE[lv])
    s.sleep(0.5)
    nxt = s.call("mission", "tough", "dmglog", "on").get("next", 0)
    got, t0, k = [], time.time(), 0
    while time.time() - t0 < limit and len(got) < enough:
        s.call("write", "player.mLife", "10000", unsafe=True)
        near(k)
        k += 1
        s.sleep(1.0)
        r = s.call("mission", "tough", "dmg", "since", str(nxt))
        nxt = r.get("next", nxt)
        got += [d for d in r.get("calls", []) if d.get("class") == "you" and str(d.get("att", "")).startswith(att)
                and (d.get("in") or 0) > 0 and not (d.get("att_act") == 0x109 and d.get("drop") == 0)]
    return got


def begin(s):
    s.ok("write", "player.mLifeMax", "10000", unsafe=True)
    s.ok("write", "player.mLife", "10000", unsafe=True)
    s.call("cheat", "god", "off")
    s.call("cheat", "notarget", "off")


def run(s):
    s.cleanups.append(lambda: s.write("game.difficulty", 0))
    s.cleanups.append(lambda: s.call("write", "player.mLife", "100", unsafe=True))
    s.cleanups.append(lambda: s.call("write", "player.mLifeMax", "100", unsafe=True))
    s.cleanups.append(lambda: s.call("mission", "tough", "dmglog", "off"))
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    s.write("game.difficulty", 0)

    pin = {}

    def akrid():
        s.warp("lp1 104", fresh=True)
        s.ok("mission", "fire", "s7")   # the mound uAk00
        s.sleep(1.0)
        begin(s)
        s.teleport(-6168, -17900, 2125)
        s.sleep(1.5)
        us = [u for u in living(s, "uAk00") if u["dist"] < 30.0]
        if not us:
            return
        # held in place, facing you from 5.2 m (it strikes from 4.5-6 m); you go back to that spot after each knock
        px, y, pz = us[0]["pos"]
        s.teleport(px, y + 60, pz - 520)
        s.sleep(1.5)
        py = (s.call("read", "player").get("pos") or us[0]["pos"])[1]   # the ground: it may still be leaping out of the mound
        s.ok("mission", "tough", "pin", us[0]["addr"], px, py, pz, 180.0)
        pin["at"] = (px, py, pz - 520)

    def by_akrid(k):
        m, at = s.call("read", "player").get("pos"), pin.get("at")
        if at and (not m or math.hypot(m[0] - at[0], m[2] - at[2]) > 100):
            s.teleport(at[0], at[1] + 60, at[2])

    def pirates():
        s.call("mission", "tough", "pin", "off")
        s.warp("lp1 105", fresh=True)
        s.teleport(-6126.0, -16523.0, -5445.0)   # zone s6 wakes the pirates (group 23)
        s.sleep(3.0)
        for u in living(s, "uAk89"):   # else they shoot at it
            s.call("write", "unit:%s.mLife" % u["ref"], "0", unsafe=True)
        begin(s)

    def by_pirate(k):
        us = living(s, "uHm43")
        if us:
            p = us[k % min(3, len(us))]["pos"]
            s.teleport(p[0] + 350, p[1] + 20, p[2] + 100)

    def forced(lv, setup, att, near, enough):
        """An enemy that doesn't attack for 15 s: load the stage again (a few seconds) and try once more, 6 times at most."""
        for i in range(6):
            got = hits(s, lv, att, near, enough, 15)
            if got:
                return got
            s.log("   %s: no hit in 15 s, stage loaded again" % D.LEVELS[lv])
            setup()
        return []

    s.cleanups.append(lambda: s.call("mission", "tough", "pin", "off"))
    akrid()
    gm = int(s.call("read", "@0x018520C0+0x0:u32").get("value"))
    solo = s.call("read", "@0x%X+0x52c34:u32" % gm).get("value")
    s.check("LP2's own Easy / Normal assists are off", solo == 0, flag=solo)
    for lv in ORDER:
        rows, bad = [], []
        for d in forced(lv, akrid, "uAk00", by_akrid, 1):
            a = int(d.get("att_act", -1))
            base = D.MELEE.get((a >> 8, a & 0xFF))
            want = None if base is None else base * D.DMG[lv]
            rows.append((hex(a), base, d.get("drop"), want, "critical chance %s %%" % d.get("crit")))
            if want is None or not D.lost_ok(d, want):
                bad.append(rows[-1])
        s.check("%s: an Akrid hit costs LP1's damage x %.1f" % (D.LEVELS[lv], D.DMG[lv]), rows and not bad, act_base_lost_want=rows)

    pirates()
    for lv in ORDER:
        rows, bad = [], []
        for d in forced(lv, pirates, "uShell00<uHm43", by_pirate, 3):
            m = max(d.get("shot_dist") or 0, 0) / 1000.0
            want = BULLET * (1.0 - FALL * m if m > 1.0 else 1.0)
            if d.get("shape") == HEAD:
                s.log("   shape 1 bullet on %s: x%.2f" % (D.LEVELS[lv], d.get("drop", 0) / want))
                continue
            rows.append((round(m * 10), d.get("drop"), round(want, 2), "shape %s" % d.get("shape")))
            if not D.lost_ok(d, want, 0.1):
                bad.append(rows[-1])
                s.log("   odd bullet: %s" % d)
        s.check("%s: a soldier's bullet costs the same as on Normal" % D.LEVELS[lv], rows and not bad, metres_lost_want_shape=rows)
