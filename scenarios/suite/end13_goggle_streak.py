r"""End13 2026-12-23 (m01-CS04, d22x00 f899, the troopers' line-up): the red glare streak through the goggles.
- LP1 draws it with its star filter (uToneMapFilter, Room1's lp1_glare.cpp): d22x00 keys mStarThreshold 0.55 for f761-1040
  (4.0 elsewhere), so only in this shot do the lenses streak.
- What goes into that filter is the lens sprites' colour. LP1's sprite shader halves it (XfPrim PS x 0.5) before the scene
  exposure; ours has the same exposure (lum 2.222) without the half, so d22x00_07_h gets SET_BRIGHT 0.5 like the tube sprites
  (lp1_demo_fx.py). At 1.0 the lenses fed the star filter twice LP1's light: red area 2256 at 360 high, LP1 1161.
Checks on one paused frame (f898.5), glare pass off and on: with the pass on the red count is within 25 % of LP1's 1161; with it
off it is less than half the on count (the streak comes from the pass). The picture checks FAIL with [LP1Test] DemoGlare=0,
the count check with LP1FX_SET_BRIGHT without d22x00_07_h.
Data: lp1_demo.py build d22x00, lp1_demo_fx.py d22x00, lp1_demo.py build d22x00, lp1_demo_post.py d22x00."""
import os as _os, shutil as _shutil, sys as _sys, time
_HERE = _os.path.dirname(_os.path.abspath(__file__))
_sys.path.insert(0, _os.path.join(_HERE, "..", "..", "lp1-port"))

NAME = "d22x00 f899: the goggles' red glare streak at LP1's size (star filter on LP1-level lenses)"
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
    s.check("red streak area near LP1's (%d +- 25 %%)" % LP1_RED, 0.75 * LP1_RED <= on <= 1.25 * LP1_RED, red_on=on, lp1=LP1_RED)
    s.check("the streak comes from the glare pass (off < half of on)", on > 0 and counts[0] < 0.5 * on, red_off=counts[0], red_on=on)
