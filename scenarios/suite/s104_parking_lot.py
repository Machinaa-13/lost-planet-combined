"""Lot (2026-11-06, notes/lp1-missions.md "s104 passages: LP1's VS-only walls"): Chris couldn't get into s104's
parking passage (19:07, at -6379 -17952 2148) or through a warehouse doorway (19:12, at -13950 -17170 -13294).
Both are LP1 walk-collision walls of attribute 0x80080000, which in LP1 block only Vital Suits (LP1 face test
0x0043AFB0 vs the unit masks: humans 0x85000, VS 0x6000). Mission mode had made them solid for everyone. Here you
walk (dev.keys W, steering with dev.turn) from Chris's spots through each wall line to a point on the far side.

The far-side points were picked on LP1's walk collision: reachable from the start point with LP1's rules, blocked
by a 0x80080000 face when those faces are solid (work\\scratch\\lot\\segcheck.py)."""
import math
from lib import wrap, yaw_deg, horiz

NAME = "s104: walk into the parking passage and through the warehouse doorway (LP1 VS-only walls)"
NEEDS = "lp1 104"
TAGS = ("lp1", "collision", "mission")

# (name, start = Chris's spot, far-side target, wall line point a, b in x/z)
PASSAGES = [
    ("parking passage", (-6379, -17952, 2148), (-7100, -17900, 1700), (-6335, 1023), (-7008, 2794)),
    ("warehouse doorway", (-13950, -17170, -13294), (-14238, -17170, -13378), (-13958, -13448), (-14104, -12945)),
]


def side(p, a, b):
    """sign of p relative to the wall line a-b (x/z)"""
    return math.copysign(1, (b[0] - a[0]) * (p[2] - a[1]) - (b[1] - a[1]) * (p[0] - a[0]))


def cam_yaw(s):
    c = s.ok("read", "camera")
    p, t = c["pos"], c["target"]
    return yaw_deg(t[0] - p[0], t[2] - p[2])


def turn_to(s, target, tol=6.0, timeout=6.0):
    """turn the game camera until it looks at target (dev.turn: + deg/s = camera yaw atan2(dx, dz) goes down)"""
    t = 0.0
    err = 0.0
    while t < timeout:
        p = s.pos()
        err = wrap(yaw_deg(target[0] - p[0], target[2] - p[2]) - cam_yaw(s))
        if abs(err) < tol:
            break
        s.write("dev.turn", max(-240, min(240, -err * 4.0)), undo=False)
        s.sleep(0.1)
        t += 0.1
    s.write("dev.turn", 0, undo=False)
    return err


def walk_to(s, target, timeout=12.0, near=110.0):
    """run with W toward target, steering every 0.1 s; returns (reached, closest horizontal distance, end pos)"""
    turn_to(s, target)
    best = 1e9
    t = 0.0
    s.write("dev.keys", 1, undo=False)
    try:
        while t < timeout:
            p = s.pos()
            d = horiz(p, target)
            best = min(best, d)
            if d < near:
                return True, best, p
            err = wrap(yaw_deg(target[0] - p[0], target[2] - p[2]) - cam_yaw(s))
            s.write("dev.turn", max(-180, min(180, -err * 3.0)), undo=False)
            s.sleep(0.1)
            t += 0.1
    finally:
        s.write("dev.keys", 0, undo=False)
        s.write("dev.turn", 0, undo=False)
    return False, best, s.pos()


def run(s):
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    s.cleanups.append(lambda: s.write("dev.keys", 0, undo=False))
    s.cleanups.append(lambda: s.write("dev.turn", 0, undo=False))
    for name, start, target, a, b in PASSAGES:
        s.teleport(*start, settle=1.0)
        p0 = s.pos()
        ok, best, p = walk_to(s, target)
        crossed = side(p0, a, b) != side(p, a, b)
        s.number(name.replace(" ", "_") + "_closest_cm", best, " cm")
        s.check("%s: reached the far side by walking" % name, ok and crossed,
                start=[round(v) for v in p0], end=[round(v) for v in p], closest=round(best), crossed=crossed)
