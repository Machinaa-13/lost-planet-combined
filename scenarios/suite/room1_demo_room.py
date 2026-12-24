r"""Room1 2026-12-22 (Chris on d11x00: "a little too blue ... make it look like lp1"; m01-CS11 / CS27). Three faults of the
briefing room and cave cut-scenes d11x00 / d70000:
1. The cave blue / the room's levels: LP1 keys a scenery set's mLightMapScale per cut (cave (0.56, 0.46, 0.31), room
   0.70..1.2); ours ignored it and a fitted blue grade hid that. lp1_demo LM_SCALE: one copy of the set per scale.
2. Door frames, doors: glowing white. s700_BM_HQ-01 is an "_HQ" base map (picture in alpha); lp1_demo_scenery bakes it.
3. The stools (omc700) white-cyan: no mask in LP1 = no reflection; LP2 mirrored its cube. lp1_demo FLAT_MM_FILL.
Checks: the converted data, then d11x00 paused at f916 (stool, door frame) and f1040 (cave) against LP1's own frames.
4. People LP1 shades are not blown out: f1221 Luka's face (was 224, LP1 140); since 2026-12-23 by the shadow on the soft light
   (DLL, [LP1Test] DemoShadowSoft), before that by fitted halves.
5. The glow (Chris: "the other cutscene has no glow"), on s223: d70000's lantern lights the wall (LP1DEMO_POINT_LIGHT) and has
   its red halo (LP1DEMO_HOT_BLOOM), and d22x00's cockpit has LP1's brightness, which needs both LP1's bloom
   (LP1DEMO_BLOOM) and LP1's exposure (lp1_demo_look.json: lum 2.222, no fitted "pre" curve).
NOT checked: window stripes and cast shadows, the blur (LP1DEMO_DOF_COUNT), d22x01 / d22x02 / d22x06.
Data: lp1_demo_scenery.py d11x00 / d70000 --force --only s700; lp1_demo.py build d70000 d11x00 d22x00 d22x02."""
import os as _os, sys as _sys, time
_HERE = _os.path.dirname(_os.path.abspath(__file__))
_sys.path.insert(0, _os.path.join(_HERE, "..", "..", "lp1-port"))

NAME = "LP1 cut-scene rooms: warm cave, no glowing doors or stools (d11x00); lantern light and glow (d70000); cockpit brightness (d22x00)"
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


def _idle(s):
    for i in range(80):
        st = s.call("mission", "demo", "status").get("state")
        if st == "idle":
            break
        if st == "playing":
            s.call("mission", "demo", "skip")
        s.sleep(0.5)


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
    # Room1 2026-12-23: wp01's lamp is LP1's own (core.arc model\\wp\\wp01); by file name alone it got wp41's, a copy of that file
    lamp = [open(_os.path.join(lpc, "demo", "model", w, "wplight_BM.tex"), "rb").read() for w in ("wp01", "wp41")]
    s.check("gun wp01 has its own lamp texture, not wp41's", lamp[0] != lamp[1], sizes=[len(x) for x in lamp])
    import lp1_demo
    here = _os.path.dirname(lpc)
    s.check("lp1_demo build --out finds its scenery and effects in a copy, and says so when a folder has none",
            not lp1_demo.missing_sources(here, ["d22x06"]) and lp1_demo.missing_sources(_HERE, ["d22x06"]))
    s.warp("lp1 111")
    _idle(s)
    s.write("shot.hideParty", 1)
    s.cleanups.append(lambda: (s.call("time", "resume"), s.call("time", "scale", 1), s.call("mission", "demo", "skip")))
    s.ok("mission", "demo", "play", "d11x00")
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
    s.ok("time", "resume")
    s.warp("lp1 223")   # d70000 and d22x00 are played on s223 (the exposure is the stage's where a demo has none)
    _idle(s)
    s.write("shot.hideParty", 1)
    s.ok("mission", "demo", "play", "d70000")
    _goto(s, 1922)
    v = _rgb(s.shot(), HALO_1922)
    s.check("d70000 f1922 red halo beside the lantern: red over 130 and over 1.5 x green (LP1 151, 2.2 x; without 101, 1.1 x)",
            v[0] > 130 and v[0] > 1.5 * v[1], rgb=v)
    s.ok("time", "resume")
    _goto(s, 2307)
    v = _rgb(s.shot(), WALL_2307)
    s.check("d70000 f2307 lantern lights the wall orange: red over 1.4 x blue (LP1 1.9; without 0.7)", v[0] > 1.4 * v[2], rgb=v)
    s.ok("time", "resume")
    _idle(s)
    s.ok("mission", "demo", "play", "d22x00")
    _goto(s, 5851)
    v = _rgb(s.shot(), (0, 0, 640, 300))
    s.check("d22x00 f5851 cockpit as bright as LP1 (23.3, within 15 %)", 19.8 < sum(v) / 3 < 26.8, rgb=v)


# 640 x 360 boxes; mean LP1 / before / now: stool 39 / 134 / 30, left frame 50 / 108 / 26, right frame 82 / 191 / 48
CHECKS_916 = (("stool", (110, 255, 175, 300), 75), ("left door frame", (75, 20, 105, 130), 75),
              ("right door frame", (340, 5, 360, 110), 120))
HALO_1922, WALL_2307 = (62, 200, 88, 290), (570, 30, 630, 130)
