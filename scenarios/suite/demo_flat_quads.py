r"""Cine9 2026-12-22 (m01-CS28 d22x01, m01-CS08 d22x06). LP1's effect quads (types 2 / 14) lie in their own plane and never
turn to the camera; ours were camera-facing sprites. In d22x01 the ice wave's 450 white mist sheets (03_s, 3 m wide, flat on
the road) stood up as a white wall that hid the frozen troopers; in d22x06 the sky's cloud sheets stood up as blobs.
lp1_demo_fx EXACT_QUADS + lp1_effects.quad_exact write LP2 kind-2 quads with LP1's plane.
Checks: the converted data; then d22x01 near f476 (paused): the frozen trooper's legs (box in the 800 x 450 frame) are
there and not covered: pure white cloud before (luma 254), LP1 162 (work\scratch\cine2\audit\d22x01\lp1_f0473.png).
Reopened by the lead the same day: the leg box passed on a picture that was one white block from the soldier to the right
edge. Causes: our bloom (LP1 switches it off f397-515; ours was 3 x too strong everywhere), ended motions looping (the Green
Eye stood 15 m off, its breath with it), the breath flying under the road, effects 1 / 0.77 too bright. So now also, with the
feedback blur off (it keeps the last live frame in a paused picture): f484 ice and floor have structure (spread), the back
wall is hazy, the soldier is not covered; f363 / f560 the road is not white. LP1's numbers beside each check.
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
WALL, ICE, FLOOR = (420, 10, 560, 90), (340, 130, 600, 270), (300, 330, 780, 445)
BODY = (430, 120, 560, 200)   # f484: the frozen soldier's back


SHADE, SKYTOP = (60, 408, 90, 424), (0, 0, 800, 50)


def _pct(path, box, q):
    from PIL import Image
    v = sorted(Image.open(path).convert("L").resize((800, 450)).crop(box).getdata())
    return v[min(len(v) - 1, len(v) * q // 100)]


def _luma(path, box, spread=False):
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
    if spread:
        n, m = float(sum(h)), sum(i * c for i, c in enumerate(h)) / float(sum(h))
        return round((sum(c * (i - m) ** 2 for i, c in enumerate(h)) / n) ** 0.5, 1)
    return round(sum(i * n for i, n in enumerate(h)) / float(sum(h)), 1)


def run(s):
    import lp2_efl
    lpc = _os.path.join(ROOT, "game", s.copy, "nativePC", "lpc")
    planes = {}
    for demo, n in (("d22x01", "d22x01_03_s_g1"), ("d22x06", "d22x06_30_s_g0")):
        els = lp2_efl.parse(_os.path.join(lpc, "fx", "demo", demo, n + ".efl"))[1]
        planes[n] = sorted((e.kinds[1], _struct.unpack_from("<I", e.blocks[1], 0x1A0)[0] & 15 if len(e.blocks[1]) >= 0x1A4 else -1) for e in els if e.kinds[1] in (0, 2))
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
    s.call("demopost", "tune", "fb", 0)
    s.cleanups.append(lambda: s.call("demopost", "tune", "fb", 1))

    def upto(frame):
        s.call("time", "resume")
        t0, fr = time.time(), 0
        while time.time() - t0 < 120:
            st = s.call("mission", "demo", "status")
            fr = st.get("frame", 0) or 0
            if st.get("state") != "playing" and fr > 0 or fr >= frame - 1.5:
                break
            s.sleep(0.01 if fr > frame - 30 else 0.1)
        s.pause()
        s.sleep(0.6)
        return s.call("mission", "demo", "status").get("frame", 0) or 0, s.shot()

    fr, p = upto(363)
    road = _luma(p, WALL)
    s.check("f363: the road is not white (upper right luma < 135; before 157, LP1 85)", road < 135, frame=fr, road=road)
    fr, p = upto(FRAME)
    back, legs = _luma(p, BACK), _luma(p, LEGS)
    s.number("frame", round(fr, 2)); s.number("back_luma", back); s.number("legs_luma", legs)
    s.check("paused on the frozen trooper's shot (f473-480)", 473 <= fr <= 480, frame=fr)
    s.check("his legs are not covered by white cloud (luma < 220; before 254, LP1 162)", legs < 220, legs=legs)
    fr, p = upto(484)
    n = {k: (_luma(p, b), _luma(p, b, True)) for k, b in (("wall", WALL), ("ice", ICE), ("floor", FLOOR), ("body", BODY))}
    for k, v in n.items():
        s.number("f484_" + k, v[0])
        s.number("f484_%s_spread" % k, v[1])
    s.check("f484: the ice spikes are not one flat white (spread > 20; before 0-2, LP1 51)", n["ice"][1] > 20, frame=fr, ice=n["ice"])
    s.check("f484: the floor is not one flat white (spread > 20; before 0, LP1 48)", n["floor"][1] > 20, frame=fr, floor=n["floor"])
    s.check("f484: LP1's white haze lies on the back wall (luma 180-250, LP1 224; the old data passes this one too)", 180 < n["wall"][0] < 250, wall=n["wall"])
    s.check("f484: the haze does not cover the frozen soldier (his back < 200)", n["body"][0] < 200, body=n["body"])
    fr, p = upto(560)
    road = _luma(p, LEGS)
    s.check("f560 'Retreat!': the road is not white (lower left luma < 195; before 213-232, LP1 142)", road < 195, frame=fr, road=road)

    # d22x06: LP1's sky dome got s223's red stage light (light group clash, lp1_demo SKY_UNLIT) and 3 x LP1's bloom
    s.call("time", "resume")
    s.call("mission", "demo", "skip")
    for i in range(60):
        if s.call("mission", "demo", "status").get("state") == "idle":
            break
        s.sleep(0.5)
    s.ok("mission", "demo", "play", "d22x06")
    fr, p = upto(265)
    sky = _luma(p, WALL)
    s.number("d22x06_f265_sky", sky)
    s.check("d22x06 f265: dark clouds, not a white sky (luma < 130; before 181-247, LP1 62)", sky < 130, frame=fr, sky=sky)
    fr, p = upto(656)
    town = _luma(p, LEGS)
    s.number("d22x06_f656_town", town)
    s.check("d22x06 f656: the town is not washed out (roofs lower left, luma < 125; before 143, LP1 72)", town < 125, frame=fr, town=town)
    # LP1's occlusion and own light scale on the set (lp1_demo SCENERY_LM): the shaded snow by the front roof, lower left. The
    # limit holds at BrightnessLP1 1 and 1.5 (without them 142 / 157, with them 48 / 65). The sky's glow is only noted: its
    # clouds are random per play (95 % point 221-255 with the same data)
    shade = _luma(p, SHADE)
    s.number("d22x06_f656_shade", shade)
    s.number("d22x06_f656_glow", _pct(p, SKYTOP, 95))
    s.check("d22x06 f656: the snow in the houses' shade is dark (lower left, luma < 100; before 142, LP1 50)", shade < 100, frame=fr, shade=shade)
