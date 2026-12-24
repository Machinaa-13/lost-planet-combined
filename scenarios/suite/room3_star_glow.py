r"""Room1 2026-12-23 (m01-CS31): LP1's star filter and soft bloom in d22x00.
- LP1's uToneMapFilter runs a star filter LP2 doesn't have, and a soft bloom on the unclipped picture. dll\src\lp1\lp1_glare.cpp
  runs LP1's passes with LP1's keys (lp1_post.txt "gl" lines).
- s222's ceiling lamps (material 64) have a light-map scale of 10 in LP1, light up to 13.1; the stage bake clipped them at 1.2, so
  nothing passed the star threshold of 4 (lp1_demo HOT_LM).
- The soft bloom runs only in d22x00's hall (lp1_demo_post BLOOM_SPANS): the cockpits and the corridor are as bright as LP1's
  without it (room2_cockpit_labels and demo_post_filters guard those).
Checks on paused pictures, the pass off and on in the same frame: the lamps of f3118 glow (LP1: white, 60 px wide), red streaks run
out of the troopers' goggles at f899. The lamp's data check FAILs with LP1DEMO_HOT_LM= (or on older data), the pictures with
[LP1Test] DemoGlare=0.
Data: lp1_demo.py build d22x00, lp1_demo_post.py d22x00."""
import os as _os, struct as _struct, sys as _sys, time
_HERE = _os.path.dirname(_os.path.abspath(__file__))
_sys.path.insert(0, _os.path.join(_HERE, "..", "..", "lp1-port"))

NAME = "d22x00: LP1's star glow on the ceiling lamps and the troopers' goggles"
NEEDS = "lp1 223"
TAGS = ("room3", "demo")
XFAIL = None
ROOT = _os.path.normpath(_os.path.join(_HERE, "..", "..", ".."))
FRAMES = {"d22x00": ((899, "goggles"), (3118, "lamps"))}


def _image(path):
    from PIL import Image
    for k in range(40):   # the door writes the shot after its reply
        try:
            return Image.open(path).convert("RGB").resize((1280, 720))
        except Exception:
            if k == 39:
                raise
            time.sleep(0.1)


def _count(im, box, test):
    px = im.crop(box).tobytes()
    return sum(1 for i in range(0, len(px), 3) if test(px[i], px[i + 1], px[i + 2]))


def _shots(s, demo):
    """{name: (pass off, pass on)} of one paused frame each"""
    for i in range(80):
        st = s.call("mission", "demo", "status").get("state")
        if st == "idle":
            break
        if st == "playing":
            s.call("mission", "demo", "skip")
        s.sleep(0.5)
    s.call("demopost", "reload")
    s.ok("mission", "demo", "play", demo)
    out = {}
    for frame, name in FRAMES[demo]:
        t0, fast, fr = time.time(), False, 0
        while time.time() - t0 < 600:
            st = s.call("mission", "demo", "status")
            fr = st.get("frame", 0) or 0
            on = st.get("state") == "playing"
            if on and fr < frame - 150 and not fast:
                s.call("time", "scale", 4)
                fast = True
            if on and fr >= frame - 150 and fast:
                s.call("time", "scale", 1)
                fast = False
            if on and fr >= frame - 1.5:
                break
            s.sleep(0.01 if fr > frame - 30 else 0.2)
        s.pause()
        s.sleep(0.6)
        s.number("%s_f%d" % (demo, frame), fr)
        pair = []
        for v in (0, 1):
            s.call("demopost", "tune", "gl", v)
            s.sleep(0.5)
            pair.append(_image(s.shot()))
        out[name] = pair
        s.call("time", "resume")
    s.call("mission", "demo", "skip")
    return out


def run(s):
    import lp1_mod
    lpc = _os.path.join(ROOT, "game", s.copy, "nativePC", "lpc")
    p = _os.path.join(lpc, "demo", "d22x00", "scr", "s222.mod")
    scale = 0.0
    if _os.path.exists(p):
        w = lp1_mod.Lp2Model(open(p, "rb").read()).materials[64]
        scale = _struct.unpack("<f", _struct.pack("<I", w[20]))[0]
    s.check("the hall's lamps keep LP1's light (peak 13.1, was 1.2)", 12.0 < scale < 14.0, scale=round(scale, 2))
    s.warp("lp1 223")
    s.write("shot.hideParty", 1)
    was = s.call("demopost").get("gl_on", 1)   # DemoGlare=0 in the ini must fail, not be switched on here
    s.check("[LP1Test] DemoGlare is on", was == 1, gl_on=was)
    if was != 1:
        return
    s.cleanups.append(lambda: (s.call("time", "resume"), s.call("time", "scale", 1), s.call("demopost", "tune", "gl", 1),
                               s.call("mission", "demo", "skip")))
    a = _shots(s, "d22x00")
    # white pixels of the ceiling (LP1 f3118 LAMP_LP1)
    white = [_count(im, (400, 0, 1280, 200), lambda r, g, c: min(r, g, c) > 230) for im in a["lamps"]]
    s.check("ceiling lamps glow like LP1's stars", white[1] > 2.5 * white[0] and white[1] > 5000, off=white[0], on=white[1])
    red = [_count(im, (0, 150, 1280, 290), lambda r, g, c: r > 60 and r - g > 30) for im in a["goggles"]]
    s.check("red streaks run out of the goggles", red[1] > 1.5 * red[0], off=red[0], on=red[1])
