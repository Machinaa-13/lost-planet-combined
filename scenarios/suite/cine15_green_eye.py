r"""Cine14 2026-12-24 (parity m01-CS25 / CS26). The Green Eye's attack in d22x01, four rules of LP1:
1. Motion 7 = LP2 motion kind 4: the breath hangs at the diving mouth, not in a column behind it (f392).
2. Header layer 1 = drawn after the exposure and the grade ([LP1Test] FxLatePass, element pass 16): dark puffs at f712.
3. A cloud over the over-white breath stays white in LP1 (lp1_demo_fx LATE_UNDER): the white core at f305.
4. Type 6 = LP2's chain ribbon: the drool strands at the jaw (06_a_j0) live at f712.
Mean grey of a box, LP1 / before / now: f305 238 / 157 / 229-254, f392 152 / 58 / 124-162, f712 52 / 62 / 52 and 35 / 60 / 48
(still open: the right-hand puff, 38 / 62 / 56). Particles are random per play.
Data: lp1_demo.py build d22x01, lp1_demo_fx.py d22x01, lp1_demo.py build d22x01."""
import time

NAME = "d22x01: the Green Eye's breath at its mouth, white core, dark puffs, strands"
NEEDS = "lp1 223"
TAGS = ("cine15", "cine9", "demo")
XFAIL = None
# frame: [(what, box, lowest, highest, LP1, before)]
BOXES = [(305, [("white core", (.75, .6, .98, .98), 200, 256, 238, 157)]),
         (392, [("breath at the mouth", (.36, .62, .56, .9), 95, 256, 152, 58)]),
         (712, [("left puff", (.02, .72, .28, .98), 0, 56, 52, 62), ("puff beside the soldier", (.24, .78, .4, .98), 0, 54, 35, 60)])]


def _u32(s, a):
    for k in range(5):
        try:
            return s.call("read", "@0x%X:u32" % a).get("value") or 0
        except Exception:
            if k == 4:
                raise
            time.sleep(0.3)


def _mean(path, b):
    from PIL import Image, ImageStat
    for k in range(40):   # the door writes the shot after its reply
        try:
            im = Image.open(path).convert("L")
            w = im.height * 16 // 9   # the 16:9 middle
            x0, h = (im.width - w) // 2, im.height
            return ImageStat.Stat(im.crop((x0 + int(b[0] * w), int(b[1] * h), x0 + int(b[2] * w), int(b[3] * h)))).mean[0]
        except Exception:
            if k == 39:
                raise
            time.sleep(0.1)


def _on_to(s, frame):
    s.call("time", "resume")
    t0, fr = time.time(), 0
    while time.time() - t0 < 120:
        d = s.call("mission", "demo", "status")
        fr = d.get("frame", 0) or 0
        if d.get("state") == "playing":
            if fr >= frame - 0.8:
                break
            s.call("time", "scale", 1 if fr >= frame - 60 else 4)
        s.sleep(0.02)
    s.pause()
    s.sleep(0.4)
    return fr


def _sets(s):
    """{demo effect file: (unit address, first element instance)}"""
    out = {}
    for u in s.call("units", "--class", "uPlanetEffect*", "--kind", "all", "--limit", 400, "--fields", "mParentNo").get("units", []):
        b = int(s.call("read", "unit:%s+0x0:f32" % u["ref"])["addr"], 16)
        p = _u32(s, b + 0xF0)
        if not p:
            continue
        t = b""
        for i in range(24):
            t += _u32(s, p + 4 + 4 * i).to_bytes(4, "little")
            if 0 in t:
                break
        t = t.split(b"\0")[0].decode("latin1").lower()
        if "d22x01" in t:
            out[t.split("\\")[-1]] = (b, _u32(s, b + 0x1CC))
    return out


def _alive(s, el):
    q, n = _u32(s, el), 0
    while q and n < 60:
        q, n = _u32(s, q + 4), n + 1
    return n


def run(s):
    s.warp("lp1 223")
    quiet = 0
    for i in range(160):   # the stage's own opening scenes
        st = s.call("mission", "demo", "status").get("state")
        quiet = quiet + 1 if st == "idle" else 0
        if quiet >= 10:
            break
        if st == "playing":
            s.call("mission", "demo", "skip")
        s.sleep(0.5)
    s.write("shot.hideParty", 1)
    s.cleanups.append(lambda: (s.call("time", "resume"), s.call("time", "scale", 1), s.call("mission", "demo", "skip")))
    s.ok("mission", "demo", "play", "d22x01")
    for frame, boxes in BOXES:
        s.number("frame_%d" % frame, _on_to(s, frame))
        shot = s.shot()
        for what, box, lo, hi, lp1, before in boxes:
            m = _mean(shot, box)
            s.number("f%d %s" % (frame, what), m)
            s.check("f%d %s: %d..%d (LP1 %d, before %d)" % (frame, what, lo, hi, lp1, before), lo <= m <= hi, mean=round(m, 1))
    sets = _sets(s)
    puff, jaw = sets.get("d22x01_15_s_g1"), sets.get("d22x01_06_a_j0")
    s.check("puffs drawn after the grade (element pass 16)", bool(puff) and _u32(s, puff[1] + 0x1D8) >> 24 == 16,
            passno=puff and _u32(s, puff[1] + 0x1D8) >> 24)
    n = _alive(s, jaw[1]) if jaw else 0
    s.number("jaw_strands_alive", n)
    s.check("the jaw's strands are alive (06_a_j0, first element >= 10)", n >= 10, n=n)
