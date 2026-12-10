r"""Crumble 2026-11-24 / Break1 2026-12-09 (s104-OB01 / WC07): the warehouse door panel uOm8653 falls as in LP1. LP1
vfunc_63 0x008E2B20: effect 0x124 (om865300), SE 12, ONE Havok body from the panel's link layout (om8653) pushed along
the hit's direction x 5 (blasts x 8) at the hit point, force 30; 200 frames lying, then alpha - 0.02 per frame,
removed. Ours (Break1): the same body in LP2's Havok (lp1_crumble_live.cpp kind 3), the panel model follows it, hidden at
the fade's middle (225 frames = 7.5 s); doorway free at once; om865300. (Before Break1: a computed fall, flipbook.)"""
import math
import os
import sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _crumble as C  # noqa: E402
NAME = "LP1 break: s104 warehouse panel falls on its LP1 Havok body, lies, goes"
NEEDS = "lp1 104"
TAGS = ("lp1", "mission", "objects", "crumble", "break1")
XFAIL = None


def run(s):
    s.ok("cheat", "god", "on"); s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.check("the panel's live pieces are loaded (lp1_crumble.py live)", C.live_ready(s, "uOm8653"))
    panels = [o for o in C.objects(s) if o.get("cls") == "uOm8653"]
    s.check("two panels", len(panels) == 2, panels=[o.get("n") for o in panels])
    if not panels:
        return
    n = panels[0]["n"]
    d = C.door(s, n)
    m, pos = d["matrix"], d["pos"]
    # the panel's middle (model x -200, y 350) and a spot 4 m in front of it (+z)
    mid = [pos[0] - 200 * m[0], pos[1] + 350, pos[2] - 200 * m[2]]
    stand = [mid[0] + 400 * m[8], pos[1] + 20, mid[2] + 400 * m[10]]
    s.teleport(*stand, settle=1.0)
    s.call("mission", "break", n, "reset")
    s.wait_frames(5)
    s.ok("mission", "break", n, "hit", 600, *[round(v) for v in mid])
    s.sleep(0.5)
    h = C.live_host(s, n, finished=True)
    s.check("one LP1 body, pushed along the hit", bool(h) and h.get("bodies") == 1 and h.get("pushes") == 1, host=h)
    dd = C.door(s, n)
    s.check("the doorway is free at once", not dd.get("blocking") and not dd.get("drawn"), door=dd)
    s.sleep(3.5)
    h = C.live_host(s, n, finished=True)
    s.check("it fell over (its origin moved > 1 m)", bool(h) and (h.get("spread_cm") or 0) > 100, spread=h and h.get("spread_cm"))
    evs = " | ".join(C.crumble(s).get("events", [])[-8:])
    s.check("LP1's om865300 spawned", "om865300" in evs and "spawned" in evs, events=evs[-300:])
    for _ in range(40):   # game time can lag the wall clock in a hidden copy
        h = C.live_host(s, n, finished=True)
        if h and h.get("finished"):
            break
        s.sleep(0.25)
    s.check("gone after LP1's 200 frames + half the fade (~7.5 s)", bool(h) and h.get("finished"),
            t=h and h.get("t"), finished=h and h.get("finished"))
    s.call("mission", "break", n, "reset")
