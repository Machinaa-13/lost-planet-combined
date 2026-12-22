"""The LP1 radio window's size in the Lost Planet theme (Chris 2026-12-22: "make it smaller it takes too much of the
screen"): [UI] RadioScale=65 percent of LP1's 432 px (of 1280), bottom edge where LP1 has it (y 676 of 720). Measured on
a screenshot: the orange band along the window's bottom edge."""
import os
import sys
import time
from PIL import Image
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from _flow import shotui

NAME = "Lost Planet theme: the radio window is drawn smaller (RadioScale)"
NEEDS = None
TAGS = ("hud", "lp1", "radio", "radioscale")
XFAIL = None


def sub(s):
    st = s.call("mission", "status")
    return (st.get("subtitle") or "") if isinstance(st, dict) else ""


def band(path):
    """(width share, y share) of the longest orange run in the lower middle; 16:9 shots"""
    im = Image.open(path).convert("RGB")
    w, h = im.size
    best = (0, 0)
    for y in range(int(h * 0.85), int(h * 0.96)):
        run = 0
        for x in range(int(w * 0.25), int(w * 0.75)):
            r, g, b = im.getpixel((x, y))
            run = run + 1 if (r > 140 and 60 < g < 160 and b < 80) else 0
            if run >= best[0]:
                best = (run, y)
    return best[0] / w, best[1] / h


def run(s):
    s.warp("lp1 104")
    s.call("cheat", "god", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.sleep(12.0)   # the stage's own opening lines
    t0 = time.time()
    while sub(s) and time.time() - t0 < 20:
        time.sleep(0.2)
    s.ok("mission", "say", "33", "40")
    t0 = time.time()
    while not sub(s) and time.time() - t0 < 10:
        time.sleep(0.1)
    s.check("radio line 33:40 up", bool(sub(s)), line=sub(s)[:40])
    s.sleep(1.2)
    f = shotui(s, "radio_scale")   # the door's own shot is taken before our UI is drawn
    if not f:
        raise RuntimeError("no screenshot with our UI")
    width, y = band(f)
    s.number("window_width_share", round(width, 3))
    s.check("window 65 % of LP1's width (0.219 of the screen; LP1 0.338)", 0.20 < width < 0.24, width=round(width, 3), shot=f)
    s.check("its bottom edge where LP1 has it (0.939 of the height)", 0.925 < y < 0.945, y=round(y, 3))
