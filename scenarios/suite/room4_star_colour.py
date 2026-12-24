r"""Room1 2026-12-24 (m01-CS31): LP1's star in d70000, and the size of the troopers' visor lamps in d22x00.
- d70000 keys LP1's star filter with 0.168 more saturation (mEnableStarHSV, bright pass PS 0x48ffc): the red strip beside the lantern
  at f1919. With LP1's soft bloom in the lantern room (f0-2032) it replaces the fitted lantern bloom (lp1_demo HOT_BLOOM), which
  burnt the glass out to white in the close-up f1000.
- The visor lamps are LP1 quads 2.4 x 0.8 cm facing out of the lens (plane 4). They were drawn as square sprites, so far too much
  of the lens was hot and every arm of the star at f899 was 2 to 3 times LP1's (lp1_demo_fx VISOR_QUADS).
Boxes at 960 x 540. LP1: f1919 strip (171, 79, 59), f1000 glass (247, 237, 138); f899 red pixels at 360 high 1166, before 2256, now 1419.
FAILs with [LP1Test] DemoGlare=0 (strip), LP1DEMO_HOT_BLOOM=d70000:0.9/1.0 (glass), LP1FX_EXACT_QUADS without the visors (f899).
Data: lp1_demo.py build, lp1_demo_fx.py, lp1_demo_post.py for d70000 and d22x00."""
import time

NAME = "d70000: LP1's red star at the lantern; d22x00: visor lamps as thin as LP1's"
NEEDS = "lp1 223"
TAGS = ("room4", "demo")
XFAIL = None


def _image(path, size):
    from PIL import Image
    for k in range(40):   # the door writes the shot after its reply
        try:
            return Image.open(path).convert("RGB").resize(size, Image.LANCZOS)
        except Exception:
            if k == 39:
                raise
            time.sleep(0.1)


def _mean(im, box):
    px = im.crop(box).tobytes()
    return [round(sum(px[c::3]) / (len(px) / 3.0), 1) for c in range(3)]


def _pause_at(s, demo, frames):
    """yields each frame, paused, of one play of the demo"""
    for i in range(80):
        st = s.call("mission", "demo", "status").get("state")
        if st == "idle":
            break
        if st == "playing":
            s.call("mission", "demo", "skip")
        s.sleep(0.5)
    s.call("demopost", "reload")
    s.ok("mission", "demo", "play", demo)
    for frame in frames:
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
        yield frame
        s.call("time", "resume")
    s.call("mission", "demo", "skip")


def run(s):
    s.warp("lp1 223")
    s.write("shot.hideParty", 1)
    was = s.call("demopost").get("gl_on", 1)   # DemoGlare=0 in the ini must fail, not be switched on here
    s.check("[LP1Test] DemoGlare is on", was == 1, gl_on=was)
    if was != 1:
        return
    s.cleanups.append(lambda: (s.call("time", "resume"), s.call("time", "scale", 1), s.call("demopost", "tune", "gl", 1),
                               s.call("mission", "demo", "skip")))
    for frame in _pause_at(s, "d22x00", (899,)):
        px = _image(s.shot(), (640, 360)).tobytes()
        red = sum(1 for i in range(0, len(px), 3) if px[i] > 150 and px[i] - px[i + 1] > 70)
        s.check("d22x00 f899 goggles: red light like LP1's, not half the lens (LP1 1166, square lamps 2256)", 900 < red < 1800, red=red)
    for frame in _pause_at(s, "d70000", (1000, 1919)):
        if frame == 1000:
            v = _mean(_image(s.shot(), (960, 540)), (470, 340, 560, 500))
            s.check("d70000 f1000 lantern glass is yellow, not burnt out (blue: LP1 138, before 227)", v[2] < 202 and v[0] > 220, rgb=v)
            continue
        got = []
        for on in (0, 1):
            s.call("demopost", "tune", "gl", on)
            s.sleep(0.5)
            got.append(_mean(_image(s.shot(), (960, 540)), (85, 235, 115, 380)))
        off, on = got
        s.check("d70000 f1919 red star strip beside the lantern (LP1 (171, 79, 59))",
                on[0] > off[0] + 25 and on[0] > 1.6 * on[1] and on[0] < 215, off=off, on=on)
