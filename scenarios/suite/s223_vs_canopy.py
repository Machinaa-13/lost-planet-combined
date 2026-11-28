"""VsLook 2026-11-26 (parity m01-PF20, s223-VI10): the bay VS's canopy closes like LP1's when you board it.
LP1's hood is joint 28 of the VS skeleton (hinge at the front, 59 cm up): parked it is rotated 100 deg about x (quaternion
x 0.766, w 0.643: open), in every piloted motion it is identity (closed). Real LP1 (game\\LP1i, s223 bay uVs00, sampled
every ~10 ms from the action key): act 0x0002 at 0.02 s, 0x0E02 from 0.03 s; the hood starts closing at 1.05 s and is
shut at 1.58 s (motion 116, eased); joint 29 snaps to identity at 1.84 s (motion 117); you are in the VS at 1.84 s.
Ours (LP2's uVs00 ride-in motion drives the same joint IDs of LP1's model): 1.10 -> 1.62 s, joint 29 at 1.90 s
(work\\scratch\\vslook\\lp1_hood_a.json / ours_hood_b.json). This checks the parked hood is open, then closes within
0.8 .. 1.4 s -> 1.35 .. 1.9 s after the key, over 0.3 .. 0.8 s, and stays closed while you pilot."""
NAME = "s223 bay VS canopy: open while parked, closes 1.1 -> 1.6 s after the key (LP1 1.05 -> 1.58 s)"
NEEDS = None
TAGS = ("lp1", "s223", "vs", "vslook")
XFAIL = None

import math
import time

BAY = (715, 2198, -55034)


def skip_demos(s):
    for _ in range(60):
        d = s.call("mission", "demo")
        if d.get("state") == "playing":
            s.call("mission", "demo", "skip")
        elif d.get("state") in (None, "idle"):
            return
        s.sleep(0.5)


def rv(s, addr, t="u32"):
    return s.call("read", "@0x%X:%s" % (addr, t)).get("value")


def hood_joint(s, unit):
    """the address of joint ID 28's local quaternion (uModel joints +0x254, count +0x250, 0x90 each, ID in byte 3 of
    +4, quaternion +0x20)"""
    n, J = rv(s, unit + 0x250), rv(s, unit + 0x254)
    for i in range(min(n or 0, 128)):
        if (rv(s, J + 0x90 * i + 4) >> 24) & 0xFF == 28:
            return J + 0x90 * i + 0x20
    return None


def deg(x):
    return math.degrees(2 * math.asin(min(1.0, abs(x or 0.0))))


def run(s):
    s.call("cheat", "god", "on")
    s.call("cheat", "notarget", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.cleanups.append(lambda: s.call("write", "lp1.hintClose", 1))
    s.cleanups.append(lambda: s.call("write", "dev.keys", 0))
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    s.warp("lp1 104")
    s.warp("lp1 223")
    skip_demos(s)
    s.sleep(2.0)
    bay = [u for u in s.units("--class", "uVs00", "--raw") if math.dist(u["pos"], BAY) < 150]
    s.check("the bay uVs00 is there", bool(bay), n=len(bay))
    if not bay:
        return
    j = hood_joint(s, int(bay[0]["addr"], 16))
    s.check("its model has joint 28 (LP1's hood)", j is not None)
    if j is None:
        return
    a0 = deg(rv(s, j, "f32"))
    s.number("parked_hood_deg", round(a0, 1))
    s.check("parked: hood open (LP1 100 deg)", 95 <= a0 <= 105, deg=round(a0, 1))
    s.call("write", "lp1.hintClose", 1)
    s.teleport(BAY[0], BAY[1] + 40, BAY[2] - 170, settle=1.5)
    rows, t0, held = [], time.time(), True
    s.call("write", "dev.keys", 128)
    while time.time() - t0 < 4.0:
        t = time.time() - t0
        if held and t > 1.0:
            s.call("write", "dev.keys", 0)
            held = False
        rows.append((t, deg(rv(s, j, "f32"))))
        time.sleep(0.01)
    s.call("write", "dev.keys", 0)
    start = next((t for t, a in rows if a < 97), None)
    shut = next((t for t, a in rows if a < 1), None)
    s.number("hood_close_start_s", round(start, 2) if start else -1, " s (LP1 1.05)")
    s.number("hood_shut_s", round(shut, 2) if shut else -1, " s (LP1 1.58)")
    s.check("the hood starts closing 0.8 .. 1.4 s after the key (LP1 1.05 s)", start is not None and 0.8 <= start <= 1.4,
            start=start)
    s.check("the hood is shut 1.35 .. 1.9 s after the key (LP1 1.58 s)", shut is not None and 1.35 <= shut <= 1.9, shut=shut)
    if start and shut:
        s.check("closing takes 0.3 .. 0.8 s (LP1 0.53 s)", 0.3 <= shut - start <= 0.8, took=round(shut - start, 2))
    s.sleep(1.5)
    s.call("write", "lp1.hintClose", 1)
    a1 = deg(rv(s, j, "f32"))
    s.check("piloted: hood stays closed", a1 < 1, deg=round(a1, 1))
