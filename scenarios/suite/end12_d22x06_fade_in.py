r"""End12 2026-12-22 (lead: "d22x06 f421 is much darker in ours than in LP1", the opening cut-scene). Cut 2 (410-580)
fades in from black through d22x06's uImagePlaneFilter (black, alpha 1 at 410 -> 0 at 445, interpolated). LP1 blends
the fade on the displayed picture: at f428 LP1 shows 0.47 of the shot's full brightness (linear: 0.51). LP2 draws the
plane before the tone curve, so ours showed (1 - a)^2.2: 0.20 at f428, 0.04 at f421 (near black). lp1_demo FADE_GAMMA
(2.2) maps black fade alphas to 1 - (1 - a)^(1 / 2.2) and resamples interpolated stretches every 3 frames.
Measured on the fixed build: f421 0.24, f428 0.45, f435 0.66, f442 0.92 (LP1 linear 0.31 / 0.51 / 0.71 / 0.91).
Checks: lp1_demo.FADE_GAMMA, then d22x06 paused at f428 and at f455 (fade over): mean luma ratio 0.35..0.62.
Data: lp1_demo.py build d22x06."""
import os as _os, sys as _sys, time
_HERE = _os.path.dirname(_os.path.abspath(__file__))
_sys.path.insert(0, _os.path.join(_HERE, "..", "..", "lp1-port"))

NAME = "d22x06 cut 2 fade-in from black follows LP1's displayed ramp (f428 at about half brightness, not near black)"
NEEDS = "lp1 223"
TAGS = ("end12", "demo")
XFAIL = None


def _luma(path):
    from PIL import Image
    for k in range(40):   # the door writes the shot after its reply
        try:
            im = Image.open(path).convert("L").resize((1280, 720))
            break
        except Exception:
            if k == 39:
                raise
            time.sleep(0.1)
    h = im.histogram()
    return round(sum(i * v for i, v in enumerate(h)) / float(max(1, sum(h))), 1)


def _to(s, frame):
    t0, fr = time.time(), 0
    while time.time() - t0 < 300:
        st = s.call("mission", "demo", "status")
        fr = st.get("frame", 0) or 0
        if st.get("state") == "playing" and fr >= frame - 1.5:
            break
        s.sleep(0.01 if fr > frame - 30 else 0.2)
    s.pause()
    s.sleep(0.6)
    return fr


def run(s):
    import lp1_demo as D
    s.check("lp1_demo: black image-plane fades corrected for LP2's tone curve (FADE_GAMMA 2.2)",
            abs(D.FADE_GAMMA - 2.2) < 1e-6, gamma=D.FADE_GAMMA)
    s.warp("lp1 223")
    for i in range(80):
        st = s.call("mission", "demo", "status").get("state")
        if st == "idle":
            break
        if st == "playing":
            s.call("mission", "demo", "skip")
        s.sleep(0.5)
    s.write("shot.hideParty", 1)
    s.ok("mission", "demo", "play", "d22x06")
    s.cleanups.append(lambda: (s.call("time", "resume"), s.call("time", "scale", 1), s.call("mission", "demo", "skip")))
    f1 = _to(s, 428)
    a = _luma(s.shot())
    s.resume()
    f2 = _to(s, 455)
    b = _luma(s.shot())
    s.number("frame_fade", f1)
    s.number("frame_full", f2)
    s.number("luma_f428", a)
    s.number("luma_f455", b)
    r = a / b if b else 0.0
    s.number("ratio", round(r, 3))
    s.check("f428 at about half the shot's brightness like LP1 (0.47; before 0.20)", 0.35 <= r <= 0.62,
            ratio=round(r, 3), fade=a, full=b)
