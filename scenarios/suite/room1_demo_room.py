r"""Room1 2026-12-22 (Chris on d11x00: "a little too blue ... make it look like lp1"; m01-CS11 / CS27). Three faults of the
briefing room and cave cut-scenes d11x00 / d70000:
1. The cave blue / the room's levels: LP1 keys a scenery set's mLightMapScale per cut (cave (0.56, 0.46, 0.31), room
   0.70..1.2); ours ignored it and a fitted blue grade hid that. lp1_demo LM_SCALE: one copy of the set per scale.
2. Door frames, doors: glowing white. s700_BM_HQ-01 is an "_HQ" base map (picture in alpha); lp1_demo_scenery bakes it.
3. The stools (omc700) white-cyan: no mask in LP1 = no reflection; LP2 mirrored its cube. lp1_demo FLAT_MM_FILL.
Checks: the converted data, then d11x00 paused at f916 (stool, door frame) and f1040 (cave) against LP1's own frames.
4. Until LP1's bloom and shade are in: people LP1 shades are at half light in their cut (lp1_demo SHADE_UNTIL_BLOOM): f1221
   Luka's face was blown out white (224, LP1 140).
NOT checked: the room's overall brightness (LP1's bloom is missing), window light and stripes.
Data: lp1_demo_scenery.py d11x00 / d70000 --force --only s700; lp1_demo.py build d70000 d11x00."""
import os as _os, sys as _sys, time
_HERE = _os.path.dirname(_os.path.abspath(__file__))
_sys.path.insert(0, _os.path.join(_HERE, "..", "..", "lp1-port"))

NAME = "d11x00: warm cave, no glowing door frames or stools (per-cut lightmap scale, HQ base map, no false mirror)"
NEEDS = "lp1 111"
TAGS = ("room1", "demo")
XFAIL = None
ROOT = _os.path.normpath(_os.path.join(_HERE, "..", "..", ".."))
B = chr(92)


def _rgb(path, box):
    from PIL import Image, ImageStat
    for k in range(40):   # the door writes the shot after its reply
        try:
            im = Image.open(path).convert("RGB").resize((640, 360))
            break
        except Exception:
            if k == 39:
                raise
            time.sleep(0.1)
    return [round(x, 1) for x in ImageStat.Stat(im.crop(box)).mean]


def _goto(s, frame):
    t0, fr, fast = time.time(), 0, False
    while time.time() - t0 < 300:
        st = s.call("mission", "demo", "status")
        fr, on = st.get("frame", 0) or 0, st.get("state") == "playing"
        if on and fr < frame - 150 and not fast:
            s.call("time", "scale", 6)
            fast = True
        if on and fr >= frame - 150 and fast:
            s.call("time", "scale", 1)
            fast = False
        if on and fr >= frame - 1.5:
            break
        s.sleep(0.01 if fr > frame - 30 else 0.2)
    s.pause()
    s.sleep(0.6)
    s.number("frame", fr)


def run(s):
    lpc = _os.path.join(ROOT, "game", s.copy, "nativePC", "lpc")
    for demo, sets in (("d11x00", ("s700", "s111_s")), ("d70000", ("s700",))):
        have = [f.lower() for f in _os.listdir(_os.path.join(lpc, "demo", demo))]
        n = {x: sum(f.startswith(x + "_lm") and f.endswith(".mod") for f in have) for x in sets}
        s.check("%s: copies of its scenery at LP1's per-cut lightmap scales" % demo, all(n.values()), copies=n)
    mod = open(_os.path.join(lpc, "scr", "stage7", "s700", "s700.mod"), "rb").read()
    s.check("s700 uses the baked HQ base map (door frames)", b"s700_BM_HQ-01_lpcalb" in mod)
    mod = open(_os.path.join(lpc, "demo", "model", "omc700.mod"), "rb").read()
    s.check("the stool has a black mask (no reflection, as LP1)", b"lpc_black_MM" in mod)
    s.warp("lp1 111")
    for i in range(80):
        st = s.call("mission", "demo", "status").get("state")
        if st == "idle":
            break
        if st == "playing":
            s.call("mission", "demo", "skip")
        s.sleep(0.5)
    s.write("shot.hideParty", 1)
    s.ok("mission", "demo", "play", "d11x00")
    s.cleanups.append(lambda: (s.call("time", "resume"), s.call("time", "scale", 1), s.call("mission", "demo", "skip")))
    _goto(s, 916)
    f = s.shot()
    for n, box, top in CHECKS_916:
        v = _rgb(f, box)
        s.check("f916 %s not glowing (mean under %d)" % (n, top), sum(v) / 3 < top, rgb=v)
    s.ok("time", "resume")
    _goto(s, 1040)
    v = _rgb(s.shot(), (60, 60, 220, 250))
    s.check("f1040 cave wall warm: red / green at least 0.95 (LP1 1.04, before 0.78)", v[0] >= 0.95 * v[1], rgb=v)
    s.ok("time", "resume")
    _goto(s, 1221)
    v = _rgb(s.shot(), (475, 130, 505, 165))
    s.check("f1221 Luka's face not blown out (LP1 140; full light 224)", sum(v) / 3 < 190, rgb=v)


# 640 x 360 boxes; mean LP1 / before / now: stool 39 / 134 / 30, left frame 50 / 108 / 26, right frame 82 / 191 / 48
CHECKS_916 = (("stool", (110, 255, 175, 300), 75), ("left door frame", (75, 20, 105, 130), 75),
              ("right door frame", (340, 5, 360, 110), 120))
