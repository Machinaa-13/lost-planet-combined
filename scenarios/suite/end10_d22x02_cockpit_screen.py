r"""End10 2026-12-22 (m01-CS06, d22x02 f2277). In d22x02 the cockpit monitor stayed a flat pale cyan (98, 169, 150) where
LP1 shows a dark green screen with text lines (18, 67, 42). LP1 draws the text and the dark veil with the set
d22x02_vs00r2 (groups 0 / 1 / 2), started by three mEffectEmitters on omc017_Cockpit (2223-2488); the lamp sprites
are d22x02_vs00r4 on the same model. Two things kept them off the screen:
- Position: the emitters have no mJointNo and every instance has joint -1. LP1 puts such sets on joint 0 of the model
  (as d22x00's uEffectEdit records on omc017, which already worked); ours wrote no mParentNo, so LP2 used the unit's own
  origin. lp1_demo EMITTER_JOINT0 (omc017_Cockpit) writes mParentNo 0.
- Near fade: sets whose instances are all joint -1 got the blanket near-camera fade of demo world sets (draw flags04 bit
  0x4: invisible closer than 2.56 m); the camera sits < 1 m from the screen. LP1 fades them only by their own
  renderFlags 0x10 (none set). lp1_demo_fx NO_FADE_SETS (d22x02_vs00r2, d22x02_vs00r4).
Checks: the converted data, then d22x02 f2277 (paused): the screen region near LP1's (18, 67, 42) (before
(98, 169, 150)). Region at 1920x1080: [200:500, 540:740] (x, y).
End11 2026-12-22: + d22x02_182 (the spark streaks past the camera at f2277, e01) in NO_FADE_SETS: its g1-g3 files too.
Data: lp1_demo.py build d22x02, lp1_demo_fx.py d22x02."""
import os as _os, struct as _struct, sys as _sys, time
_HERE = _os.path.dirname(_os.path.abspath(__file__))
_sys.path.insert(0, _os.path.join(_HERE, "..", "..", "lp1-port"))

NAME = "d22x02 f2277: dark green cockpit monitor with LP1's text lines (cockpit emitter sets on joint 0, no near fade)"
NEEDS = "lp1 223"
TAGS = ("end10", "demo")
XFAIL = None
ROOT = _os.path.normpath(_os.path.join(_HERE, "..", "..", ".."))
LP1_SCREEN = (18, 67, 42)
FRAME = 2277


def _mean(path, box):
    from PIL import Image
    for k in range(40):   # the door writes the shot after its reply
        try:
            im = Image.open(path).convert("RGB").resize((1920, 1080))
            break
        except Exception:
            if k == 39:
                raise
            time.sleep(0.1)
    px = list(im.crop(box).getdata())
    return tuple(round(sum(p[c] for p in px) / float(len(px)), 1) for c in range(3))


def run(s):
    import lp2_efl
    fx = _os.path.join(ROOT, "game", s.copy, "nativePC", "lpc", "fx", "demo", "d22x02")
    fades = {}
    for n in ("d22x02_vs00r2_g0", "d22x02_vs00r2_g1", "d22x02_vs00r4", "d22x02_182_g1", "d22x02_182_g2", "d22x02_182_g3"):   # End11: + 182 (sparks)
        p = _os.path.join(fx, n + ".efl")
        if _os.path.exists(p):
            els = lp2_efl.parse(p)[1]
            fades[n] = sum(1 for e in els if e.blocks[1] and _struct.unpack_from("<I", e.blocks[1], 4)[0] & 0x4)
    s.check("cockpit sets (screen, lamps, End11: 182 sparks) carry no near-camera fade (flags04 0x4)", len(fades) == 6 and not any(fades.values()),
            fades=fades)
    sdl = _os.path.join(ROOT, "game", s.copy, "nativePC", "lpc", "demo", "d22x02", "d22x02.sdl")
    d = open(sdl, "rb").read() if _os.path.exists(sdl) else b""
    s.check("d22x02 scheduler has the cockpit emitters", b"omc017_Cockpit_fx" in d)
    s.warp("lp1 223")
    for i in range(80):
        st = s.call("mission", "demo", "status").get("state")
        if st == "idle":
            break
        if st == "playing":
            s.call("mission", "demo", "skip")
        s.sleep(0.5)
    s.write("shot.hideParty", 1)
    s.ok("mission", "demo", "play", "d22x02")
    s.cleanups.append(lambda: (s.call("time", "resume"), s.call("time", "scale", 1), s.call("mission", "demo", "skip")))
    t0, fr, fast = time.time(), 0, False
    while time.time() - t0 < 600:
        st = s.call("mission", "demo", "status")
        fr = st.get("frame", 0) or 0
        if st.get("state") == "playing" and fr < FRAME - 150 and not fast:
            s.call("time", "scale", 6)
            fast = True
        if st.get("state") == "playing" and fr >= FRAME - 150 and fast:
            s.call("time", "scale", 1)
            fast = False
        if st.get("state") == "playing" and fr >= FRAME - 1.5:
            break
        s.sleep(0.01 if fr > FRAME - 30 else 0.2)
    s.pause()
    s.sleep(0.6)
    s.number("frame", fr)
    screen = _mean(s.shot(), (200, 540, 500, 740))
    s.number("screen_g", screen[1])
    s.check("monitor dark green like LP1 (18, 67, 42), not pale cyan (98, 169, 150)",
            all(abs(a - b) < 30 for a, b in zip(screen, LP1_SCREEN)), screen=screen)
