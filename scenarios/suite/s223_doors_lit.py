r"""Doors1 2026-12-23 (s223-OB17): s223's NEVEC doors (uOm8317) seen from both sides are as bright as in LP1. One door slipped
through before: closed, seen from the hall, it was black (10 of LP1's 57) while the two doors of lp1_object_light were fine.
1. the light rule: LP1's shadow lights dim a light only by the light's OWN LP1 group, so at every door the lights of LP1's
   scenery group 2 (own 0x2) keep all of their light, and the closed door's 0x2000 lights are dimmed by its shadow light
2. the scenery sun loses nothing in LP2's cast shadow (ShadowGroup0 0; it was 0.82)
3. pictures, 6.5 m in front of the door's middle: brightness of the panel against real LP1 at the same pose (LP1d 2026-12-23,
   filter 1 / 1). Doors that stand open in either game at that point are left out. The tower door stands open until you
   step on the walkway behind it (LP1 flag 13/23), then shuts for good: go there first and check that it is down."""
import importlib.util
import math
import os

import numpy as np

NAME = "s223's NEVEC doors are as bright as LP1's from both sides"
NEEDS = None
TAGS = ("lp1", "s223", "look", "objlight", "doorslit")
XFAIL = None

# name, door x y z, yaw, side, LP1's mean luma of the box
VIEWS = [
    ("tower door, closed", (6512, 2371, -60479), 182, 180, 72.0),
    ("walkway door front", (17431, 1488, -50290), 0, 0, 56.2),
    ("walkway door back", (17431, 1488, -50290), 0, 180, 25.1),
    ("street door front", (15980, 71, -55681), 89, 0, 59.0),
    ("street door back", (15980, 71, -55681), 89, 180, 38.7),
]
SHUTS = (6515, 2400, -60050)     # on the walkway: the tower door comes down behind you
LOW, HIGH = 0.70, 1.40      # of LP1's brightness
BOX = (130, 55, 190, 125)   # of 320 x 180: the panel


def _light():
    p = os.path.join(os.path.dirname(os.path.abspath(__file__)), "lp1_object_light.py")
    spec = importlib.util.spec_from_file_location("lp1_object_light", p)
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m


def door_y(s, at):
    """how high the door's unit is now (mode 1 lifts the whole unit), or None"""
    for u in s.call("lights", "units", "uOm8317").get("units", []):
        a = int(u.split()[0], 16)
        x, y, z = (s.call("read", "@0x%X:f32" % (a + o)).get("value") for o in (0x30, 0x34, 0x38))
        if None not in (x, y, z) and abs(x - at[0]) < 5 and abs(z - at[2]) < 5:
            return y
    return None


def door_rest(s, at, limit=15.0):
    """door_y once it has stopped moving: the same height four times in a row, 0.5 s apart, for at most <limit> s.
    A busy train caught the tower door at 2424.6 on its way down to 2371 (2026-12-23)"""
    last, same = door_y(s, at), 0
    for _ in range(int(limit / 0.5)):
        s.sleep(0.5)
        y = door_y(s, at)
        same = same + 1 if None not in (y, last) and abs(y - last) < 0.1 else 0
        last = y
        if same >= 3:
            break
    return last


def rule(s, name, at, yaw):
    """the lights at LP1's light point of the door (the joint at its hinge edge)"""
    t = math.radians(yaw)
    p = (at[0] + 148.6 * math.cos(t), at[1], at[2] - 148.6 * math.sin(t))
    rows = [r.split() for r in s.call("lights", "shadows", *["%.1f" % v for v in p]).get("lights", [])]
    own2 = [r for r in rows if not int(r[3], 16) & 0x2000]
    kinds = {r[1] for r in own2}
    s.check("1. %s: LP1's group-2 sun and hemisphere are known and keep all their light" % name,
            {"uInfiniteLight", "uHemiSphereLight"} <= kinds and all(float(r[5]) == 1.0 for r in own2), lights=[" ".join(r) for r in own2])
    return [float(r[5]) for r in rows if int(r[3], 16) & 0x2000]


def run(s):
    L = _light()
    for a in ("god", "notarget"):
        s.call("cheat", a, "on")
        s.cleanups.append(lambda a=a: s.call("cheat", a, "off"))
    s.cleanups.append(lambda: s.call("freecam", "off"))
    s.warp("lp1 223")
    s.check("LP1's plain picture is on (no filter)", L.plain_look(s))
    s.call("write", "shot.hideHud", 1)
    s.cleanups.append(lambda: s.call("write", "shot.hideHud", 0))

    s.teleport(*SHUTS, settle=4.0)
    y = door_rest(s, VIEWS[0][1])
    s.check("the tower door is shut", y is not None and abs(y - VIEWS[0][1][1]) < 5, height=y, shut=VIEWS[0][1][1])
    keep = rule(s, *VIEWS[0][:3])
    s.check("1. the closed door's shadow light still dims the 0x2000 lights", bool(keep) and max(keep) < 0.9, keep=sorted(set(keep)))
    rule(s, *VIEWS[1][:3])
    rule(s, *VIEWS[3][:3])
    suns = []
    for u in s.call("lights", "units", "uInfiniteLight").get("units", []):
        a = int(u.split()[0], 16)
        at, g = (s.call("read", "@0x%X:u32" % (a + o)).get("value") for o in (0x24, 0x28))
        if at is not None and g is not None and int(g) & 0x2000 and int(at) & 8:
            suns.append(s.call("read", "@0x%X:f32" % (a + 0x30)).get("value"))
    s.check("2. the scenery sun loses nothing in LP2's cast shadow (ShadowGroup0 0)", len(suns) == 1 and suns[0] == 0, suns=suns)

    for name, (x, y, z), yaw, side, lp1 in VIEWS:
        t = math.radians(yaw + side)
        dx, dz = math.sin(t), math.cos(t)
        s.teleport(x + dx * 500 + dz * 250, y + 30, z + dz * 500 - dx * 250, settle=3.0)
        s.call("freecam", "on")
        s.call("freecam", "pose", *["%.2f" % v for v in (x + dx * 650, y + 290, z + dz * 650, x, y + 250, z)], "50")
        s.sleep(1.5)
        px = L.shot(s)
        s.call("freecam", "off")
        if px is None:
            s.check("3. %s: picture" % name, False)
            continue
        h, w = px.shape[0] / 180.0, px.shape[1] / 320.0
        b = px[int(BOX[1] * h):int(BOX[3] * h), int(BOX[0] * w):int(BOX[2] * w)].reshape(-1, 3)
        v = float((b @ np.array([.299, .587, .114])).mean())
        s.check("3. %s: %d..%d %% of LP1's brightness" % (name, LOW * 100, HIGH * 100), LOW <= v / lp1 <= HIGH, luma=round(v, 1), lp1=lp1)
