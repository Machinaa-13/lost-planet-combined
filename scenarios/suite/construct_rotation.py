"""Forge5 (2026-12-10): Construct full rotation and exact coordinates (notes/construct.md "Round 5"). In the dev room: a
4 x 4 m floor slab tilted 15 degrees (pitch) is a ramp up to a 1 m platform: LP2's object collision follows the tilt
(you stand at the slope's height, not the level slab's) and you walk up it onto the platform; the play-test bake puts
the tilted top into the nav mesh (joined to the map's floor) and into the Havok body (the ray hits the slope). The
settings panel's coordinate rows take typed numbers (x in metres, pitch in degrees), reset rotation and snap to grid
now work; arrows nudge along the world axes or the way you face. Pitch / roll survive save / load."""
import glob
import json
import math
import os
import sys

NAME = "construct: tilted blocks (pitch / roll), coordinates panel, nudge axes (dev room)"
NEEDS = "dev"
TAGS = ("construct",)

WORK = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
ROOT = os.path.dirname(WORK)
sys.path.insert(0, os.path.join(WORK, "lp1ref"))
FILE = "scenario_rotation"
PITCH = 15.0
S, C = math.sin(math.radians(PITCH)), math.cos(math.radians(PITCH))
SLAB_Y = 200 * S - 20 * C     # the slab's back top edge at the floor (0); its front top edge ~1 m up
SLAB = (0, SLAB_Y, 600)
FRONT_Z = 600 + 200 * C - 20 * S
PLATFORM = (0, 0, FRONT_Z + 200)


def new_id(r):
    return int(r["new"].split()[0][1:])


def slope_y(z):
    """the slab's top surface height at world z (on its centre line)"""
    # top face points: local (0, 20, l) -> y = 20 C + l S, z = 600 - 20 S + l C
    l = (z - 600 + 20 * S) / C
    return SLAB_Y + 20 * C + l * S


def walk(s, side, target, seconds, start=None):
    import walk as W
    if start:
        s.teleport(*start, settle=1.2)
    t_end = s.gnow() + seconds
    while s.gnow() < t_end:
        st = side.state()
        if not st:
            s.sleep(0.2)
            continue
        p = st["pos"]
        err = W.wrap(W.yaw_to(p, (target[0], p[1], target[1])) - st["yaw"])
        side.steer(err)
        side.forward(abs(err) < 40)
        s.sleep(0.15)
    side.forward(False)
    side.steer(0)
    return s.pos()


def ray(s, *a):
    t = s.ok("construct", "ray", *a).get("new", "")
    return [float(v) for v in t.split()[1:4]] if t.startswith("hit") else None


def item(s, i):
    return {x["id"]: x for x in s.ok("construct", "list")["items"]}.get(i, {})


def run(s):
    import walk as W
    s.ok("construct", "enable")
    st = s.ok("construct", "status")
    if str(st.get("kit", "")).startswith("0 pieces"):
        s.check("kit installed", False, fix="python work\\lp1-port\\construct_kit.py --out game\\<copy>\\nativePC\\lpc, then restart the copy")
        return
    side = W.Ours(s.copy, s.agent)
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    s.cleanups.append(side.release)
    s.cleanups.append(lambda: s.call("construct", "off"))
    s.cleanups.append(lambda: s.call("construct", "new"))
    s.cleanups.append(lambda: s.call("construct", "hkx", "off"))
    s.cleanups.append(lambda: s.call("construct", "nudgeaxes", "view"))
    s.cleanups.append(lambda: s.warp("dev"))
    path = os.path.join(ROOT, "game", s.copy, "nativePC", "lpc", "construct", FILE + ".json")
    s.cleanups.append(lambda: os.path.exists(path) and os.remove(path))

    s.ok("construct", "new")
    slab = new_id(s.ok("construct", "place", "floor", *SLAB, 0))
    s.ok("construct", "pitch", slab, PITCH)
    s.ok("construct", "place", "platform", *PLATFORM, 0)
    s.sleep(1.0)
    it = item(s, slab)
    s.check("the slab is tilted 15 degrees and live", abs(it.get("pitch", 0) - PITCH) < 0.01 and it.get("live"), item=it)

    # LP2's object collision follows the tilt: high up the slope you stand at the slope's height
    for z in (480, 740):
        s.teleport(0, slope_y(z) + 120, z, settle=1.5)
        p = s.pos()
        s.check("standing on the slope at z %d: y %.0f (level slab: %.0f)" % (z, slope_y(z), SLAB_Y + 20),
                abs(p[1] - slope_y(p[2])) < 15, pos=p, want=round(slope_y(p[2])))
    p = walk(s, side, (0, PLATFORM[2] + 100), 7.0, start=(0, 30, 150))
    s.check("walked up the tilted slab onto the 1 m platform", abs(p[1] - 100) < 15 and p[2] > FRONT_Z, pos=p)

    # the play-test bake: the tilted top joins the nav mesh, the Havok body follows the slope
    s.ok("construct", "bakescript", os.path.join(WORK, "lp1-port", "construct_bake.py"))
    s.cleanups.append(lambda: s.call("construct", "bakescript", "default"))
    t0 = s.gnow()
    s.ok("construct", "play")
    done = None
    while s.gnow() - t0 < 150:
        s.sleep(0.5)
        st = s.call("construct", "status")
        if st.get("ok") and st.get("bake", {}).get("state") == "idle" and st.get("mode") == "play":
            done = st
            break
    bk = (done or {}).get("bake", {})
    s.number("bake_s", round(s.gnow() - t0, 1), "s")
    s.check("the bake ran with the tilted slab", done is not None and bool(bk.get("baked")) and not bk.get("error"), bake=bk)
    if done is None:
        return
    native = os.path.join(ROOT, "game", s.copy, "nativePC")
    res = sorted(glob.glob(os.path.join(native, "lpc", "construct", "**", "*.result.json"), recursive=True), key=os.path.getmtime)
    joined = json.load(open(res[-1], encoding="utf-8")).get("joined", {}) if res else {}
    s.check("nav: the slope's top joined the map's floor (component 0)", joined.get(str(slab)) == 0, joined=joined,
            result=res[-1] if res else None)
    h = ray(s, 0, 400, 700, 0, -100, 700)
    s.check("Havok: the ray hits the slope at its height", h is not None and abs(h[1] - slope_y(700)) < 12, hit=h, want=round(slope_y(700)))
    s.ok("construct", "edit")

    # the coordinates panel: typed numbers, reset rotation, snap to grid now (UI path: door props <id> <field> <text>)
    s.ok("construct", "props", slab, "x", "1.37")
    s.sleep(0.8)
    it = item(s, slab)
    s.check("typed X 1.37 m", abs(it["pos"][0] - 137) < 0.6, pos=it.get("pos"))
    s.ok("construct", "props", slab, "roll", "-10")
    s.sleep(0.8)
    it = item(s, slab)
    s.check("typed roll -10", abs(it.get("roll", 0) + 10) < 0.01 and abs(it.get("pitch", 0) - PITCH) < 0.01, item=it)
    s.ok("construct", "grid", 25)
    s.ok("construct", "props", slab, "snapnow", "enter")
    s.sleep(0.8)
    it = item(s, slab)
    s.check("snap to grid now: x 125, angles on the 15-degree step", abs(it["pos"][0] - 125) < 0.1 and
            abs(it.get("roll", 0) + 15) < 0.01 and abs(it.get("pitch", 0) - 15) < 0.01, item=it)
    s.ok("construct", "save", FILE)
    s.ok("construct", "new")
    s.ok("construct", "load", FILE)
    it = item(s, slab)
    s.check("save / load keeps pitch and roll", abs(it.get("pitch", 0) - 15) < 0.01 and abs(it.get("roll", 0) + 15) < 0.01, item=it)
    s.ok("construct", "props", slab, "resetrot", "enter")
    s.sleep(0.8)
    it = item(s, slab)
    s.check("reset rotation: level and facing +z", not it.get("pitch") and not it.get("roll") and abs(it.get("yaw", 1)) < 0.01, item=it)
    s.ok("construct", "props", "off")

    # nudge: the way you face (camera looking +x) vs the world axes
    s.ok("construct", "grid", 100)
    s.ok("construct", "cam", -800, 300, 600, 90, -10)
    p0 = item(s, slab)["pos"]
    s.ok("construct", "nudgeaxes", "view")
    s.ok("construct", "nudge", slab, "fwd")
    p1 = item(s, slab)["pos"]
    s.check("nudge forward, facing +x: +1 m in x", abs(p1[0] - p0[0] - 100) < 0.1 and abs(p1[2] - p0[2]) < 0.1, before=p0, after=p1)
    s.ok("construct", "nudgeaxes", "world")
    s.check("status says world", s.ok("construct", "status").get("nudge") == "world")
    s.ok("construct", "nudge", slab, "fwd")
    p2 = item(s, slab)["pos"]
    s.check("world axes: forward is +z whatever you face", abs(p2[2] - p1[2] - 100) < 0.1 and abs(p2[0] - p1[0]) < 0.1, before=p1, after=p2)
    s.ok("construct", "nudge", slab, "right")
    p3 = item(s, slab)["pos"]
    s.check("world axes: right is -x (as if facing +z)", abs(p3[0] - p2[0] + 100) < 0.1, before=p2, after=p3)
