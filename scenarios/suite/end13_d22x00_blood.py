r"""End13 2026-12-22 (Eyes1, m01-CS03: the green Akrid blood pools missing in d22x00 f2923 / f3029 / f3119 / f4279).
d22x00 runs a second scheduler in parallel (uSchedulerEdit effect_sdl -> event\d22x00\d22x00_efc, 8199 frames like the
main one; the only one in M0/M1): 40 bullet marks, the taieki0-6 blood pools (d22x00_28_a / 32_a / 40_a at floor
positions), debris and haze. lp1_demo dropped it; SUB_SCHEDULERS merges its records into the demo's SDL. The pools are
LP1 plane-2 quads of 0.5-3.5 m lying on the floor: lp1_demo_fx FLOOR_QUADS draws them flat (quad_lp2, no soft fade).
Measured at f3029 (green pixels G > 90, G - R > 20, G - B > -5, lower half of 1280 x 720): LP1 22118, before 490,
as standing sprites 48445, flat 9178.
Checks: the switches, then d22x00 paused at f3029: green pixels on the lower half > 4000.
Data: lp1_demo.py build d22x00, lp1_demo_fx.py d22x00, lp1_demo.py build d22x00."""

import os as _os, sys as _sys, time
_HERE = _os.path.dirname(_os.path.abspath(__file__))
_sys.path.insert(0, _os.path.join(_HERE, "..", "..", "lp1-port"))

NAME = "d22x00 green Akrid blood pools on the floor (sub-scheduler d22x00_efc merged)"
NEEDS = "lp1 223"
TAGS = ("end13", "demo")
XFAIL = None


def _green(path):
    from PIL import Image
    for k in range(40):   # the door writes the shot after its reply
        try:
            im = Image.open(path).convert("RGB").resize((1280, 720))
            break
        except Exception:
            if k == 39:
                raise
            time.sleep(0.1)
    im = im.crop((0, 360, 1280, 720))
    return sum(1 for r, g, b in im.getdata() if g > 90 and g - r > 20 and g - b > -5)


def _to(s, frame):
    t0, fr = time.time(), 0
    while time.time() - t0 < 400:
        st = s.call("mission", "demo", "status")
        fr = st.get("frame", 0) or 0
        if st.get("state") == "playing" and fr >= frame - 1.5:
            break
        s.sleep(0.01 if fr > frame - 30 else 0.2)
    s.pause()
    s.sleep(0.6)
    return fr


def run(s):
    import lp1_demo as D, lp1_demo_fx as F
    s.check("lp1_demo: sub-schedulers merged (SUB_SCHEDULERS)", D.SUB_SCHEDULERS)
    s.check("lp1_demo_fx: the d22x00 blood pools lie flat (FLOOR_QUADS, FLOOR_MODE lp2)",
            "d22x00_32_a" in F.FLOOR_QUADS and F.FLOOR_MODE == "lp2", mode=F.FLOOR_MODE)
    s.warp("lp1 223")
    for i in range(80):
        st = s.call("mission", "demo", "status").get("state")
        if st == "idle":
            break
        if st == "playing":
            s.call("mission", "demo", "skip")
        s.sleep(0.5)
    s.write("shot.hideParty", 1)
    s.ok("mission", "demo", "play", "d22x00")
    s.cleanups.append(lambda: (s.call("time", "resume"), s.call("time", "scale", 1), s.call("mission", "demo", "skip")))
    f = _to(s, 3029)
    n = _green(s.shot())
    s.number("frame", f)
    s.number("green_f3029", n)
    s.check("f3029: green blood on the floor (LP1 22118, before 490)", n > 4000, green=n, frame=f)
