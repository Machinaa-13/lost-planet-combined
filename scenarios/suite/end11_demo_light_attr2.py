r"""End11 2026-12-22 (Guard1: d22x00 f6451 Akrid and Wayne at about half LP1's brightness since 12-04; also the hood in
d22x02 f2277). 2a7e15e0 (Cine11) lit LP1 demo lights by mAttr: attr 2 (SH, diffuse only) -> colour / 2 with
mDiffuseFactor 2, so that LP2's balance (diffuse x b, specular x (2 - b)) gives the full diffuse and no specular.
In LP2's cut-scenes the balance does nothing: every line-8 uInfiniteLight's mBalance (+0x2C) set to -1 and to 1 in the
paused frame (d22x00 f6451, d22x01 f712) leaves the picture unchanged to the pixel, so the halving only halved the
light. lp1_demo ATTR2_K (1.0): attr 2 keeps LP1's colour. The Green Eye's matte look stays (AK_CUBE).
Boxes (Guard1, mean luma at 1280x720): Akrid head (660,150,860,300), Wayne's back (150,300,300,420).
  LP1 47.2 / 37.1, 12-02 44.8 / 39.9, halved 26.3 / 24.6.
Checks: lp1_demo ATTR2_K, the demo's Akrid
lights still mBalance 1, the two boxes at f6451 at least 80 % of LP1.
Data: lp1_demo.py build d22x00."""
import os as _os, sys as _sys, time
_HERE = _os.path.dirname(_os.path.abspath(__file__))
_sys.path.insert(0, _os.path.join(_HERE, "..", "..", "lp1-port"))

NAME = "d22x00 f6451: cut-scene characters lit by LP1's full attr-2 light colour (Akrid head, Wayne's back vs LP1)"
NEEDS = "lp1 223"
TAGS = ("end11", "demo")
XFAIL = None
ROOT = _os.path.normpath(_os.path.join(_HERE, "..", "..", ".."))
FRAME = 6451
BOXES = {"akrid_head": ((660, 150, 860, 300), 47.2), "wayne_back": ((150, 300, 300, 420), 37.1)}
AKRID_GROUP = 0x800000


def _luma(path, box):
    from PIL import Image
    for k in range(40):   # the door writes the shot after its reply
        try:
            im = Image.open(path).convert("L").resize((1280, 720))
            break
        except Exception:
            if k == 39:
                raise
            time.sleep(0.1)
    h = im.crop(box).histogram()
    return round(sum(i * v for i, v in enumerate(h)) / float(max(1, sum(h))), 1)


def run(s):
    import lp1_demo as D
    s.check("lp1_demo: attr-2 demo lights keep their colour (ATTR2_K 1)", D.LIGHT_ATTR and D.ATTR2_K == 1.0,
            k=D.ATTR2_K)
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
    t0, fr, fast = time.time(), 0, False
    while time.time() - t0 < 900:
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
    ak, cols = [], []
    for u in s.ok("units", "--class", "uInfiniteLight", "--kind", "all", "--raw", "--limit", "0")["units"]:
        if u.get("line") != 8:
            continue
        if s.read("@%s+0x28:u32" % u["addr"], 0) == AKRID_GROUP:
            ak.append(round(s.read("@%s+0x2C:f32" % u["addr"], 0.0), 3))
            cols.append(round(s.read("@%s+0x40:f32" % u["addr"], 0.0), 3))
    s.check("the demo's Akrid lights: mBalance 1 (no specular), colour not halved (red > 0.75; halved 0.45 / 0.56)",
            len(ak) >= 2 and all(abs(b - 1.0) < 1e-3 for b in ak) and all(c > 0.75 for c in cols), balances=ak, red=cols)
    f = s.shot()
    for n, (box, lp1) in BOXES.items():
        v = _luma(f, box)
        s.number(n, v)
        s.check("%s at least 80 %% of LP1's %.1f (halved: ~25)" % (n, lp1), v >= 0.8 * lp1, value=v, lp1=lp1)
