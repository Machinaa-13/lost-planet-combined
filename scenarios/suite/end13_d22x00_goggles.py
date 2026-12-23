r"""End13 2026-12-22 (Eyes1, m01-CS04 reopened: NEVEC goggles orange-white, with orange ribbons and ghost discs in the
air behind them, d22x00 f1334 / f4312 / f4374 / f4682 / f6610). d22x00_07_h (the goggle lenses on joint 10, 7 placings)
has two type-13 elements (LP1 trail + glare block). Converted as LP2 trails they kept a 20-point world history, so
head turns and camera cuts drew ribbons from where the lens had been (G23 = those two left out: all ribbons gone;
G8 = the joint-0 type-1 trail left out: no change). lp1_demo_fx TYPE13_TRAILS=0 keeps only their glare halo in demos.
The glare halo beside the lenses read as a white disc in close-ups: NO_HALO_SETS d22x00_07_h. (A first fix, lens
layers at 0.3, took the troopers' f899 glow to ~10 red pixels: demo_visor_glow failed in train 9; back to 1.0.)
Measured at f6610 (orange pixels R > 110, R - B > 45, G - B > 10, 1280 x 720): LP1 1300, before 6236, after 1252.
Checks: the two switches, then d22x00 paused at f6610: orange pixels < 3000.
Data: lp1_demo.py build d22x00, lp1_demo_fx.py d22x00, lp1_demo.py build d22x00."""
import os as _os, sys as _sys, time
_HERE = _os.path.dirname(_os.path.abspath(__file__))
_sys.path.insert(0, _os.path.join(_HERE, "..", "..", "lp1-port"))

NAME = "d22x00 NEVEC goggles: no orange ribbons across cuts, lenses not white discs"
NEEDS = "lp1 223"
TAGS = ("end13", "demo")
XFAIL = None


def _orange(path):
    from PIL import Image
    for k in range(40):   # the door writes the shot after its reply
        try:
            im = Image.open(path).convert("RGB").resize((1280, 720))
            break
        except Exception:
            if k == 39:
                raise
            time.sleep(0.1)
    return sum(1 for r, g, b in im.getdata() if r > 110 and r - b > 45 and g - b > 10)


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
    import lp1_demo_fx as F
    s.check("lp1_demo_fx: demo type-13 elements give only their glare halo (TYPE13_TRAILS off)", not F.TYPE13_TRAILS)
    s.check("lp1_demo_fx: d22x00_07_h without the type-13 glare halo, lens layers at 1.0 (f899 glow, demo_visor_glow)",
            "d22x00_07_h" in F.NO_HALO_SETS and F.SET_BRIGHT.get("d22x00_07_h", 1.0) == 1.0, k=F.SET_BRIGHT.get("d22x00_07_h"))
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
    f = _to(s, 6610)
    n = _orange(s.shot())
    s.number("frame", f)
    s.number("orange_f6610", n)
    s.check("f6610: no orange ribbon / disc behind the soldier (LP1 1300, before 6236)", n < 3000, orange=n, frame=f)
