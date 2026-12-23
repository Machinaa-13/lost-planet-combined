r"""Cine9 2026-12-22 (m01-CS28 d22x01, m01-CS08 d22x06). LP1's effect quads (types 2 / 14) lie in their own plane and never
turn to the camera; ours were camera-facing sprites. In d22x01 the ice wave's 450 white mist sheets (03_s, 3 m wide, flat on
the road) stood up as a white wall that hid the frozen troopers; in d22x06 the sky's cloud sheets stood up as blobs.
lp1_demo_fx EXACT_QUADS + lp1_effects.quad_exact write LP2 kind-2 quads with LP1's plane.
Checks: the converted data; then d22x01 near f476 (paused): the frozen trooper's legs (box in the 800 x 450 frame) are
there and not covered: pure white cloud before (luma 254), LP1 162 (work\scratch\cine2\audit\d22x01\lp1_f0473.png).
NOT checked: how bright his body is. It is still too dark (back 101, LP1 184: m01-CS28, open); the numbers are recorded.
Data: lp1_demo.py build d22x01, lp1_demo_fx.py d22x01 d22x06."""
import os as _os, struct as _struct, sys as _sys, time
_HERE = _os.path.dirname(_os.path.abspath(__file__))
_sys.path.insert(0, _os.path.join(_HERE, "..", "..", "lp1-port"))

NAME = "cut-scene cloud / mist sheets lie flat as LP1 (d22x01 frozen troopers not walled in, d22x06 sky sheets)"
NEEDS = "lp1 223"
TAGS = ("cine9", "demo", "flatquads")
XFAIL = None
ROOT = _os.path.normpath(_os.path.join(_HERE, "..", "..", ".."))
FRAME = 476
BACK, LEGS = (130, 110, 205, 220), (110, 340, 230, 430)


def _luma(path, box):
    from PIL import Image
    for k in range(40):   # the door writes the shot after its reply
        try:
            im = Image.open(path).convert("L").resize((800, 450))
            break
        except Exception:
            if k == 39:
                raise
            time.sleep(0.1)
    h = im.crop(box).histogram()
    return round(sum(i * n for i, n in enumerate(h)) / float(sum(h)), 1)


def run(s):
    import lp2_efl
    lpc = _os.path.join(ROOT, "game", s.copy, "nativePC", "lpc")
    planes = {}
    for demo, n in (("d22x01", "d22x01_03_s_g1"), ("d22x06", "d22x06_30_s_g0")):
        els = lp2_efl.parse(_os.path.join(lpc, "fx", "demo", demo, n + ".efl"))[1]
        planes[n] = sorted((e.kinds[1], _struct.unpack_from("<I", e.blocks[1], 0x1A0)[0] & 15) for e in els if e.kinds[1] in (0, 2))
    s.check("sheets are oriented quads (kind 2), not camera-facing sprites (kind 0)",
            all(v and all(k == 2 for k, _ in v) for v in planes.values()), planes=planes)
    s.warp("lp1 223")
    for i in range(80):
        st = s.call("mission", "demo", "status").get("state")
        if st == "idle":
            break
        if st == "playing":
            s.call("mission", "demo", "skip")
        s.sleep(0.5)
    s.write("shot.hideParty", 1)
    s.ok("mission", "demo", "play", "d22x01")
    s.cleanups.append(lambda: (s.call("time", "resume"), s.call("time", "scale", 1), s.call("mission", "demo", "skip")))
    t0, fr = time.time(), 0
    while time.time() - t0 < 120:
        st = s.call("mission", "demo", "status")
        fr = st.get("frame", 0) or 0
        if st.get("state") == "playing" and fr >= FRAME - 1.5:
            break
        s.sleep(0.01 if fr > FRAME - 30 else 0.1)
    s.pause()
    s.sleep(0.6)
    fr = s.call("mission", "demo", "status").get("frame", 0) or 0
    p = s.shot()
    back, legs = _luma(p, BACK), _luma(p, LEGS)
    s.number("frame", round(fr, 2)); s.number("back_luma", back); s.number("legs_luma", legs)
    s.check("paused on the frozen trooper's shot (f473-480)", 473 <= fr <= 480, frame=fr)
    s.check("his legs are not covered by white cloud (luma < 220; before 254, LP1 162)", legs < 220, legs=legs)
