r"""End13 2026-12-23 (m01-CS04, d22x00 f899, the troopers' line-up): the red glare streak through the goggles.
- LP1 draws it with its star filter (uToneMapFilter; ours: Room1's lp1_glare.cpp). d22x00 keys mStarThreshold 0.55 for f761-1040
  (4.0 elsewhere), so only in this shot do ordinary bright pixels such as the lenses streak. Without the pass the red area was
  ~900 at 360 high (LP1 1161); End13's earlier lens work never made the streak (it is not a lens element).
- The lens sprites (d22x00_07_h) stay at 1.0: LP1's sprite-shader half (SET_BRIGHT 0.5) was measured here and is not LP1's for
  them (lens mean colour LP1 (233, 139, 132), 1.0 (234, 133, 118), 0.5 (159, 79, 77)). The type-13 glare halo adds nothing at f899.
- Known excess: 1733 red at 1.0 (1.49 x LP1): the star's arms run longer on the two small troopers and below the big one's lenses.
Checks on one paused frame (f898.5), glare pass off and on: with the pass on the red area is 0.75..1.6 x LP1's 1161 (0.5 lenses:
497, fail); with it off it is under 0.6 x the on count (917 / 1733). FAIL with [LP1Test] DemoGlare=0 (first check) or
LP1FX_SET_BRIGHT=...,d22x00_07_h:0.5 (second).
Data: lp1_demo.py build d22x00, lp1_demo_fx.py d22x00, lp1_demo.py build d22x00, lp1_demo_post.py d22x00."""
import os as _os, shutil as _shutil, sys as _sys, time
_HERE = _os.path.dirname(_os.path.abspath(__file__))
_sys.path.insert(0, _os.path.join(_HERE, "..", "..", "lp1-port"))

NAME = "d22x00 f899: the goggles' red glare streak (LP1's star filter) near LP1's size"
NEEDS = "lp1 223"
TAGS = ("end13", "demo")
XFAIL = None
ROOT = _os.path.normpath(_os.path.join(_HERE, "..", "..", ".."))
LP1_RED = 1161   # work\scratch\cine9\lp1\d22x00_f0899.11.png, same rule
FRAME = 898.5


def _red(path):
    """red-glow pixels (R > 150 and R - G > 70) on a 360-high copy of the shot (any aspect)"""
    from PIL import Image
    for k in range(40):   # the door writes the shot after its reply
        try:
            im = Image.open(path).convert("RGB")
            im = im.resize((max(1, round(im.width * 360 / im.height)), 360), Image.LANCZOS)
            break
        except Exception:
            if k == 39:
                raise
            time.sleep(0.1)
    return sum(1 for r, g, b in im.getdata() if r > 150 and r - g > 70)


def run(s):
    s.warp("lp1 223")
    for i in range(80):
        st = s.call("mission", "demo", "status").get("state")
        if st == "idle":
            break
        if st == "playing":
            s.call("mission", "demo", "skip")
        s.sleep(0.5)
    s.write("shot.hideParty", 1)
    was = s.call("demopost").get("gl_on", 1)   # DemoGlare=0 in the ini must fail, not be switched on here
    s.call("demopost", "reload")
    s.ok("mission", "demo", "play", "d22x00")
    s.cleanups.append(lambda: (s.call("time", "resume"), s.call("time", "scale", 1), s.call("demopost", "tune", "gl", was),
                               s.call("mission", "demo", "skip")))
    s.call("time", "scale", 4)
    t0, fr = time.time(), 0
    while time.time() - t0 < 240:
        d = s.call("mission", "demo", "status")
        fr = d.get("frame", 0) or 0
        if d.get("state") == "playing" and fr >= FRAME - 60:
            s.call("time", "scale", 1)
        if d.get("state") == "playing" and fr >= FRAME:
            break
        s.sleep(0.01 if fr > FRAME - 30 else 0.1)
    s.pause()
    s.sleep(0.6)
    s.number("frame", fr)
    keep = _os.environ.get("END13_GOGGLE_SHOTS", "")   # folder to keep the two shots in (pictures for Chris)
    counts = {}
    for v in ((0, 1) if was else (0,)):
        s.call("demopost", "tune", "gl", v)
        s.sleep(0.6)
        p = s.shot()
        counts[v] = _red(p)
        if keep:
            _os.makedirs(keep, exist_ok=True)
            _shutil.copyfile(p, _os.path.join(keep, "f899_gl%d.png" % v))
    s.number("red_off", counts[0], " px")
    s.number("red_on", counts.get(1, 0), " px")
    on = counts.get(1, 0)
    s.check("glare pass on (LPC.ini [LP1Test] DemoGlare=1)", bool(was), gl_on=was)
    s.check("red streak area near LP1's (0.75..1.6 x %d)" % LP1_RED, 0.75 * LP1_RED <= on <= 1.6 * LP1_RED, red_on=on, lp1=LP1_RED)
    s.check("the streak comes from the glare pass (off < 0.6 x on)", on > 0 and counts[0] < 0.6 * on, red_off=counts[0], red_on=on)
