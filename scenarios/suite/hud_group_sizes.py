"""HUD sizes (HudScale2 2026-12-24, Chris: "hud scaling would be cool"): [UI] HudScale and one size per group
([UI] HudSizeVitals / Weapon / Radar / Reticle / Radio / Names, percent). Needs [UI] NewHud=1 at start.
On one paused frame (an LP2 chapter, then an LP1 stage): the door's shot (no UI) and shots with our UI at HUD scale
0.5 / 0.75 / 1.0 / 1.5 / 2.0 / 2.5 and with each group alone at 150 %. The HUD's pixels are where the two differ.
Checks: the HUD's area grows with the scale (0.75 < 1.0 < 1.5); at 2.5 nothing of it touches the screen's edge; most
groups at 150 % make the HUD's area bigger (radio only while a call is up).
At 1.0 also a picture of the HUD alone over black ([UI] HudTestBlack=1), for the pixel comparison between builds.
Pictures: work\\scratch\\hudscale\\shots\\<place>_<case>.png (HUDS_OUT = another folder)."""
import os
import shutil
import sys
import time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from _flow import shotui

NAME = "HUD sizes: HUD SCALE and the size per group follow, grow inward, stay on screen"
NEEDS = None
TAGS = ("hud", "hudscale")
XFAIL = None
ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", ".."))
GROUPS = ["Vitals", "Weapon", "Radar", "Reticle", "Radio", "Names"]
SCALES = ["0.5", "0.75", "1.0", "1.5", "2.0", "2.5"]


def _load(p):
    from PIL import Image
    for k in range(40):
        try:
            return Image.open(p).convert("RGB")
        except Exception:
            time.sleep(0.1)
    raise RuntimeError("no picture " + p)


def _hud_mask(base, ui):
    """pixels where our UI drew (differs from the shot without it by more than 24 in any channel)"""
    from PIL import ImageChops
    d = ImageChops.difference(base, ui).convert("L")
    return d.point(lambda v: 255 if v > 24 else 0)


def _area(mask):
    return sum(1 for v in mask.getdata() if v)


def _edge_touch(mask, px=2):
    w, h = mask.size
    m = mask.load()
    n = 0
    for x in range(w):
        for y in list(range(px)) + list(range(h - px, h)):
            n += m[x, y] > 0
    for y in range(h):
        for x in list(range(px)) + list(range(w - px, w)):
            n += m[x, y] > 0
    return n


def run(s):
    out = os.environ.get("HUDS_OUT", os.path.join(ROOT, "work", "scratch", "hudscale", "shots"))
    os.makedirs(out, exist_ok=True)
    s.cleanups.append(lambda: s.call("time", "resume"))   # the ini writes are undone by the runner
    s.ini("UI.HudAlways", "1")   # no idle fade: the same alpha in every picture
    s.ini("UI.PartnerNames", "Off")   # names over partners sit where the partners are (any edge): not part of the layout
    for place, warp in (("lp2", "lp2 1 3"), ("lp1", "lp1 104")):
        s.warp(warp, timeout=120)
        s.call("cheat", "god", "on")
        s.sleep(8.0)
        s.pause()
        s.sleep(0.6)
        base = _load(s.shot())
        base.save(os.path.join(out, "%s_noui.png" % place))
        areas = {}

        def take(case):
            s.sleep(0.5)
            f = shotui(s, "hudscale_%s_%s" % (place, case))
            if not f:
                raise RuntimeError("no screenshot with our UI")
            shutil.copyfile(f, os.path.join(out, "%s_%s.png" % (place, case)))
            m = _hud_mask(base, _load(f))
            areas[case] = _area(m)
            return m

        for v in SCALES:
            s.ini("UI.HudScale", v)
            m = take("scale" + v)
            if v == "2.5":
                s.number("%s_edge_px_2.5" % place, _edge_touch(m))
                s.check("%s: at HUD SCALE 2.5 nothing touches the screen's edge" % place, _edge_touch(m) == 0, edge=_edge_touch(m))
        s.ini("UI.HudScale", "1.0")
        # the HUD alone over black at 1.0 ([UI] HudTestBlack, tests only): two builds' pictures are compared pixel by pixel
        # (the scene behind differs from run to run, the HUD must not)
        s.ini("UI.HudTestBlack", "1")
        s.sleep(0.5)
        f = shotui(s, "hudscale_%s_black" % place)
        if f:
            shutil.copyfile(f, os.path.join(out, "%s_black1.0.png" % place))
        s.ini("UI.HudTestBlack", "0")
        for g in GROUPS:
            s.ini("UI.HudSize" + g, "150")
            take("size" + g)
            s.ini("UI.HudSize" + g, "100")
        for k, v in sorted(areas.items()):
            s.number("%s_area_%s" % (place, k), v, " px")
        s.check("%s: the HUD grows with HUD SCALE (0.75 < 1.0 < 1.5)" % place,
                areas["scale0.75"] < areas["scale1.0"] < areas["scale1.5"], areas={k: areas[k] for k in ("scale0.75", "scale1.0", "scale1.5")})
        bigger = [g for g in GROUPS if areas["size" + g] > areas["scale1.0"]]
        s.check("%s: each group at 150 %% makes the HUD bigger" % place, len(bigger) >= 4, bigger=bigger)
        s.call("time", "resume")
