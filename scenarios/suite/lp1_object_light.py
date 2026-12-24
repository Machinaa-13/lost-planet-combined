r"""Doors1 2026-12-22 (s223-OB17, s104-OB07): LP1's own light values reach doors and placed objects, and LP1's shadow
lights dim each unit at its own place. Before: s223's NEVEC doors were near black with no red in the logo (our object sun
was a quarter of LP1's, its hemisphere half, the scenery group's sun missing), s104's boulders too.
1. s223: the street door (15980 71 -55681) and the stair-top door (8125 1857 -60641), camera poses of the LP1 photos
   (work\scratch\eyes1\shots\lp1\s223\spots door_street_l / door_stair_b): the panel's brightness and the red of the logo
   against LP1's; the wall beside each door must stay LP1's.
2. s104: with you at the start (in no shadow light), the light answers of units inside one (the wreck 995 -17410 7044 at
   LP1's 0.6, the garage) are dimmed: lights shadows' count goes up, your own scale stays 1."""
import math
import os
import re

import numpy as np

NAME = "LP1's light on doors and objects; shadow lights per unit"
NEEDS = None
TAGS = ("lp1", "s223", "s104", "look", "objlight")
XFAIL = None

# stop x y z, view yaw, boxes in a 640 x 360 picture, LP1's panel, red and wall there
SPOTS = {
    "street door": ((15675, 101, -55700), -46.736 + 90, dict(panel=(100, 110, 155, 180), red=(0, 270, 60, 318), wall=(380, 130, 495, 170)),
                    24.4, 51.7, 154.1),
    "stair-top door": ((7900, 1887, -60630), -67.277 + 180, dict(panel=(400, 130, 530, 230), red=(370, 295, 500, 345), wall=(10, 100, 200, 300)),
                       51.7, 77.1, 47.2),
}


def shot(s):
    from PIL import Image
    a = s.call("shot")
    for _ in range(40):
        s.sleep(0.25)
        try:
            im = Image.open(a["file"])
            im.load()
            break
        except (OSError, KeyError):
            continue
    else:
        return None
    px = np.asarray(im.convert("RGB").resize((640, 360)), float)
    im.close()
    try:
        os.remove(a["file"])
    except OSError:      # still being written out: leave it
        pass
    return px


def numbers(px, boxes):
    """panel / wall: mean luma; red: R - G of the reddest tenth of the logo box"""
    o = {}
    for k, (x0, y0, x1, y1) in boxes.items():
        p = px[y0:y1, x0:x1].reshape(-1, 3)
        if k == "red":
            o[k] = round(float(np.sort(p[:, 0] - p[:, 1])[-len(p) // 10:].mean()), 1)
        else:
            o[k] = round(float((p @ np.array([.299, .587, .114])).mean()), 1)
    return o


def plain_look(s):
    """LP1's plain picture for the numbers (as s223_lp1_lights); the copy's own filter values come back at the end"""
    st = s.ok("interior", "status")
    g, f = st.get("filter_gamma", 0.4), st.get("filter_saturation", 0.1)
    s.cleanups.append(lambda: s.call("write", "ini:LP1Look.FilterSaturation", "%g" % f))
    s.cleanups.append(lambda: s.call("write", "ini:LP1Look.FilterGamma", "%g" % g))
    s.call("write", "ini:LP1Look.FilterGamma", "1")
    s.call("write", "ini:LP1Look.FilterSaturation", "1")
    for _ in range(30):   # the DLL reads these keys every 10 s
        s.sleep(0.5)
        st = s.ok("interior", "status")
        if st.get("filter_gamma") == 1 and st.get("filter_saturation") == 1:
            return True
    return False


def dimmed(s):
    st = s.call("lights", "shadows").get("status", "")
    m = re.search(r"per unit (\w+), (\d+) answers dimmed;.*scale\(0x2000\) ([\d.]+)", st)
    return (float(m.group(3)), m.group(1), int(m.group(2)), st) if m else (None, "?", 0, st)


def doors(s, stair_red=False):
    """the two s223 doors; stair_red: only the stair-top logo's red (lp1_object_light_stair.py, a known failure)"""
    s.call("cheat", "god", "on")
    s.call("cheat", "notarget", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.cleanups.append(lambda: s.call("freecam", "off"))

    s.warp("lp1 223")
    s.check("LP1's plain picture is on (no filter)", plain_look(s))
    s.call("write", "shot.hideHud", 1)
    s.cleanups.append(lambda: s.call("write", "shot.hideHud", 0))
    for name, (at, yaw, boxes, lp1_panel, lp1_red, lp1_wall) in SPOTS.items():
        stair = name.startswith("stair")
        if stair_red and not stair:
            continue
        s.teleport(*at, settle=4.0)
        x, y, z = at[0], at[1] + 230, at[2]
        a = math.radians(yaw)
        s.call("freecam", "on")
        s.call("freecam", "pose", *["%.2f" % v for v in (x, y, z, x + math.sin(a) * 1000, y - 40, z + math.cos(a) * 1000)], "50")
        s.sleep(1.0)
        px = shot(s)
        s.call("freecam", "off")
        n = numbers(px, boxes) if px is not None else {"panel": 0, "red": 0, "wall": 0}
        red = ("1. s223 %s: the logo's red shows (60 %% of LP1's or more)" % name, n["red"] >= 0.6 * lp1_red)
        if stair_red:
            s.check(*red, lp1=lp1_red, **n)
            return
        s.check("1. s223 %s: panel as bright as LP1's (60..150 %%)" % name, 0.6 <= n["panel"] / lp1_panel <= 1.5, lp1=lp1_panel, **n)
        if stair:
            s.number("stair_top_red", n["red"], " (LP1 %.0f; checked in lp1_object_light_stair)" % lp1_red)
        else:
            s.check(*red, lp1=lp1_red, **n)
        s.check("1. s223 %s: the wall beside it is LP1's (25 %%)" % name, abs(n["wall"] / lp1_wall - 1) < 0.25, lp1=lp1_wall, **n)


def run(s):
    doors(s)
    s.warp("lp1 104")
    s.sleep(3.0)
    scale, per, n0, st = dimmed(s)
    s.sleep(2.0)
    n1 = dimmed(s)[2]
    s.check("2. s104 start: you stand in no shadow light, units inside one are dimmed", per == "on" and scale == 1.0 and n1 > n0, status=st, more=n1 - n0)
