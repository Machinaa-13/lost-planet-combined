r"""Cine9 2026-12-02 (parity m01-CS07 / CS10): LP1's cut-scene post filters at Present (src\lp1\lp1_demopost.cpp).
d22x00 cut 1 (f806, the archive footage): LP1 is black-and-white with scanlines 3 px dark / 3 px light (dark rows x 0.7);
we were sepia / teal with none (LP2's uTVNoiseFilter draws no scanlines and halves the frame height while on). Now the
colour-space turn, the TV noise / scanlines and the HSV shift run as LP1's shaders; d22x01 f839 (cut 9) gets LP1's zoom
feedback blur.
Checks: demopost lists cs / tv / hsv at f806 and LP2's TV draw is skipped; the shot's row means repeat with a 6-row
period (dark third / light third contrast >= 15 %), and the photo is near grey (mean saturation low); at d22x01 f839 a
feedback pass is active.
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
