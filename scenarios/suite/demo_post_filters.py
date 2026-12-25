r"""Cine9 2026-12-02 (parity m01-CS07 / CS10): LP1's cut-scene post filters at Present (src\lp1\lp1_demopost.cpp).
d22x00 cut 1 (f806, the archive footage): LP1 is black-and-white with scanlines 3 px dark / 3 px light (dark rows x 0.7);
we were sepia / teal with none (LP2's uTVNoiseFilter draws no scanlines and halves the frame height while on). Now the
colour-space turn, the TV noise / scanlines and the HSV shift run as LP1's shaders; d22x01 f839 (cut 9) gets LP1's zoom
feedback blur.
Checks: demopost lists cs / tv / hsv at f806 and LP2's TV draw is skipped; the shot's row means repeat with a 6-row
period (dark third / light third contrast >= 15 %), and the photo is near grey (mean saturation low); at d22x01 f839 a
feedback pass is active.
Guard1 2026-12-22 (m01-CS12, had no test): d22x00 plays on to f6451, the glossy corridor floor (LP1's strip y 650..720 is
64.9 bright, 48 before the mirrors' cubes; Cine9's fix 63.1), and f1598's right wall as a number (LP1 66.1, fix 43.7: the
walls stay darker than LP1).
Data: lp1_demo_post.py (lp1_post.txt per demo), lp1_demo.py build (picture planes after the grade, motion blur)."""
import time

NAME = "LP1 cut-scene post filters: d22x00 archive footage B/W + scanlines, d22x01 feedback blur"
NEEDS = "lp1 223"
TAGS = ("cine9", "demo")
XFAIL = None


def _open(path):
    from PIL import Image
    for k in range(40):
        try:
            return Image.open(path).convert("RGB")
        except Exception:
            if k == 39:
                raise
            time.sleep(0.1)


def _play_to(s, demo, frame):
    for i in range(80):
        st = s.call("mission", "demo", "status").get("state")
        if st == "idle":
            break
        if st == "playing":
            s.call("mission", "demo", "skip")
        s.sleep(0.5)
    s.ok("mission", "demo", "play", demo)
    s.call("time", "scale", 4)
    t0, fr = time.time(), 0
    while time.time() - t0 < 240:
        d = s.call("mission", "demo", "status")
        fr = d.get("frame", 0) or 0
        if d.get("state") == "playing" and fr >= frame - 60:
            s.call("time", "scale", 1)
        if d.get("state") == "playing" and fr >= frame - 1:
            break
        s.sleep(0.02)
    s.pause()
    s.sleep(0.5)
    return fr


def _on_to(s, frame, speed=8):
    """the running cut-scene on to `frame` (fast), paused there"""
    s.call("time", "scale", speed)
    t0, fr = time.time(), 0
    while time.time() - t0 < 120:
        d = s.call("mission", "demo", "status")
        fr = d.get("frame", 0) or 0
        if d.get("state") != "playing" or fr >= frame - 1:
            break
        if fr >= frame - 100:
            s.call("time", "scale", 1)
        s.sleep(0.02)
    s.pause()
    s.sleep(0.5)
    return fr


def corridor(s):
    """m01-CS12 on real LP1's frames (work\\scratch\\cine2\\audit\\d22x00\\lp1_f1598.png, lp1_f6451.png)"""
    import os
    import sys
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    import _guard as G
    # no look change here: a cut-scene has its own grade (FilterGamma / FilterSaturation 1, 0.5 and 0.4 / 0.1 all give the
    # floor 60-61), and an `interior reload` while it plays replaces that grade (floor 101)
    fr = _on_to(s, 1598)
    f = s.shot()
    _, y, sd = G.region(G.picture(f), (900, 0, 1280, 720))
    s.number("f1598_right_wall", y, " (LP1 66)")
    s.call("time", "resume")
    # Doors1 2026-12-24: LP1's picture "f6451" is our frame 6457 (6448..6460 shot; the picture above the floor matches 0.77 there, 0.44 at 6451, where
    # our camera still stands lower). Cine14's time table, made without the floor, gives 6 to 14 frames there too (LP1 6416 = ours
    # 6421-6423, 6529 = 6542-6544). With LP1's darker floor (lp1_scnshine.apply_mirror) the strip is 64-67 at 6457, 45 at 6451:
    # the check fails at the old frame. The old frame's level stays recorded, without a bar.
    _on_to(s, 6451)
    s.number("f6451_same_number_floor", G.region(G.picture(s.shot()), (0, 650, 1280, 720))[1], " (not LP1's moment, no bar)")
    s.call("time", "scale", 1)
    s.call("time", "resume")
    fr = _on_to(s, 6457, speed=1)
    f = s.shot()
    rgb, y, sd = G.region(G.picture(f), (0, 650, 1280, 720))
    s.number("f6457_floor", y, " (LP1 f6451: 64.9)")
    s.check("m01-CS12: the corridor floor reflects the lights as in LP1 (LP1 f6451 = ours 6457: 64.9, +-10 %%; %d before)" % 48,
            abs(y - 64.9) <= 0.10 * 64.9, luma=y, spread=sd, rgb=rgb, frame=fr, file=f)
    s.call("time", "resume")


def run(s):
    s.warp("lp1 223")
    s.write("shot.hideParty", 1)
    s.cleanups.append(lambda: (s.call("time", "resume"), s.call("time", "scale", 1), s.call("mission", "demo", "skip")))
    fr = _play_to(s, "d22x00", 806)
    s.number("frame", fr)
    st = s.call("demopost")
    kinds = [a.get("kind") for a in st.get("active", [])]
    s.check("demopost active at d22x00 f806: cs, tv, hsv, hz (film weave)", all(k in kinds for k in ("cs", "tv", "hsv", "hz")), kinds=kinds,
            error=st.get("error"))
    s.check("LP2's own TV noise draw skipped for the demo", bool(st.get("lp2_tv_skip")))
    im = _open(s.shot())
    w, h = im.size
    g = im.convert("L")
    px = g.load()
    rows = [sum(px[x, y] for x in range(w // 3, 2 * w // 3, 2)) / float(len(range(w // 3, 2 * w // 3, 2))) for y in range(h)]
    # phase of the 6-row pattern: rows y with (y // 3) even are the dark ones (TVMask row 0 = 0)
    dark = [rows[y] for y in range(h // 4, 3 * h // 4) if (y // 3) % 2 == 0]
    light = [rows[y] for y in range(h // 4, 3 * h // 4) if (y // 3) % 2 == 1]
    md, ml = sum(dark) / len(dark), sum(light) / len(light)
    s.number("scan_dark", md)
    s.number("scan_light", ml)
    s.check("scanlines: dark rows >= 15 % below light rows (LP1 alpha 0.3)", ml > 1 and md < 0.85 * ml, dark=md, light=ml)
    small = im.resize((160, 90))
    sat = sum((max(p) - min(p)) for p in small.getdata()) / float(160 * 90)
    s.number("mean_saturation", sat)
    s.check("archive footage near grey (mean max-min < 20 levels)", sat < 20, sat=sat)
    s.call("time", "resume")
    corridor(s)
    s.call("mission", "demo", "skip")
    fr = _play_to(s, "d22x01", 839)
    st = s.call("demopost")
    kinds = [a.get("kind") for a in st.get("active", [])]
    s.check("d22x01 f839: feedback blur active", "fb" in kinds, kinds=kinds, frame=fr)
    # Cine9 round 2: LP1's demo motion blur draws in LP1 cut-scenes with [Feel] MotionBlur=0 (d22x01 666..801)
    s.check("LP1 demo motion blur drew (uEventMotionBlurFilter, d22x01 f666-801)", (st.get("motion_blur_draws") or 0) > 0,
            draws=st.get("motion_blur_draws"))
    s.call("time", "resume")
    s.call("mission", "demo", "skip")
    # d22x06's HSV (LP1 priority 20) runs before its level correct (32): both drawn at Present, the area's colour
    # correct keeps only the pre curve
    fr = _play_to(s, "d22x06", 265)
    st = s.call("demopost")
    kinds = [a.get("kind") for a in st.get("active", [])]
    s.check("d22x06 f265: HSV then LP1's level correct at Present (owns the grade)", bool(st.get("owns_grade"))
            and kinds[:2] == ["hsv", "lcg"], kinds=kinds, owns=st.get("owns_grade"), frame=fr)
