r"""Room1 2026-12-23 (m01-CS33 / CS31 / CS06): three things that were black, dark or dull in the first mission's cut-scenes.
- Door labels (d22x00 f1386): the numbers and stickers on the big doors were black. LP1 draws those materials blended (render
  flag 0x100); our stage converter writes LP2's alpha test (0x80000103), which only draws right as the stage's own scenery. As a
  demo's rModel it is solid black. lp1_demo BLEND_MARKS gives the demo its own .mod with LP2's blend word 0x80000083.
- Keypad and dials (d22x00 f5702): LP1 quads of plane 1 (side panels) stood edge-on; lp1_demo_fx COCKPIT_QUADS = LP1's own planes.
- The door itself: lp1_demo.set_moves. LP2 drops a moving set that carries LP1's draw mode (cast-shadow work, 2026-12-23).
- Tubes and monitor (d22x02 f126): the sets vs00r3 / vs00r4 died after 14 ticks (HOLD_WORLD_SETS), so the tubes were dull and the
  monitor a flat bright green.
Regions at 1280x720, LP1 / before / now: label "36" (125, 156, 177) / (36, 48, 55) / (95, 119, 135); key (28, 102, 78) /
(3, 6, 4) / (31, 109, 84); monitor and tube of f126 in the checks.
Switches off (LP1DEMO_BLEND_MARKS=0, LP1FX_EXACT_QUADS / LP1FX_HOLD_WORLD_SETS without the cockpit sets) = FAIL.
Data: lp1_demo_fx.py d22x00 d22x01 d22x02, lp1_demo.py build d22x00 / d22x01 / d22x02."""
import os as _os, struct as _struct, sys as _sys, time
_HERE = _os.path.dirname(_os.path.abspath(__file__))
_sys.path.insert(0, _os.path.join(_HERE, "..", "..", "lp1-port"))

NAME = "d22x00 / d22x02: door labels in colour, keypad lit, tubes and monitor as in LP1"
NEEDS = "lp1 223"
TAGS = ("room2", "demo")
XFAIL = None
TUBE, TUBE_LP1, TUBE_OLD = (1110, 105, 1270, 150), (213, 97, 34), (119, 68, 26)
MONITOR, MON_LP1, MON_OLD = (980, 370, 1040, 470), (38, 133, 89), (61, 252, 110)
ROOT = _os.path.normpath(_os.path.join(_HERE, "..", "..", ".."))


def _mean(path, box):
    from PIL import Image
    for k in range(40):   # the door writes the shot after its reply
        try:
            im = Image.open(path).convert("RGB").resize((1280, 720))
            break
        except Exception:
            if k == 39:
                raise
            time.sleep(0.1)
    px = im.crop(box).tobytes()
    n = len(px) // 3
    return tuple(round(sum(px[c::3]) / float(n), 1) for c in range(3))


def _veil_keys(fx):
    """sort offsets (draw +0x14, bigger = farther) of d22x00_03_v's veil (72) and of the text and bars (67-71)"""
    import lp2_efl
    p = _os.path.join(fx, "d22x00", "d22x00_03_v.efl")
    els = lp2_efl.parse(p)[1] if _os.path.exists(p) else []
    return [_struct.unpack_from("<f", els[i].blocks[1], 0x14)[0] for i in (72, 67, 68, 69, 70, 71)] if len(els) > 72 else []


def _keys_ok(fx):
    k = _veil_keys(fx)
    return len(k) == 6 and k[0] > max(k[1:])


def _play(s, demo, frames):
    """play demo, pause at each frame and return the shots"""
    for i in range(80):
        st = s.call("mission", "demo", "status").get("state")
        if st == "idle":
            break
        if st == "playing":
            s.call("mission", "demo", "skip")
        s.sleep(0.5)
    s.ok("mission", "demo", "play", demo)
    out = []
    for frame in frames:
        t0, fast = time.time(), False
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
        out.append(s.shot())
        s.call("time", "resume")
    s.call("mission", "demo", "skip")
    return out


def run(s):
    import lp2_efl
    lpc = _os.path.join(ROOT, "game", s.copy, "nativePC", "lpc")
    mod = _os.path.join(lpc, "demo", "d22x00", "scr", "s222_door.mod")
    words = []
    if _os.path.exists(mod):
        d = open(mod, "rb").read()
        h = _struct.unpack_from("<HHHHIIIIIIIIIIIII", d, 4)
        words = [_struct.unpack_from("<I", d, h[12] + 64 * h[8] + 0xA0 * k)[0] for k in range(h[2])]
    s.check("the demo's own door set blends its labels (0x80000083), no alpha test left",
            0x80000083 in words and 0x80000103 not in words, words=[hex(w) for w in words])
    fx = _os.path.join(lpc, "fx", "demo")
    kinds = []
    p = _os.path.join(fx, "d22x00", "d22x00_03_v.efl")
    if _os.path.exists(p):
        els = lp2_efl.parse(p)[1]
        kinds = [els[i].kinds[1] for i in range(16, 34)]
    s.check("side panel lights are quads on LP1's planes", kinds == [2] * 18, kinds=kinds)
    hold = {}
    for n in ("d22x02_vs00r3_g1", "d22x02_vs00r4"):   # the monitor's dark veil, the tubes
        p = _os.path.join(fx, "d22x02", n + ".efl")
        if _os.path.exists(p):
            hold[n] = sorted({_struct.unpack_from("<H", e.blocks[2], 4)[0] for e in lp2_efl.parse(p)[1] if e.blocks[2]})
    s.check("tube sprites and monitor veil hold to the set's end", len(hold) == 2 and all(v == [0xFFFF] for v in hold.values()),
            hold=hold)
    s.warp("lp1 223")
    s.write("shot.hideParty", 1)
    s.cleanups.append(lambda: (s.call("time", "resume"), s.call("time", "scale", 1), s.call("mission", "demo", "skip")))
    a, b = _play(s, "d22x00", (1386, 5702))
    door = _mean(a, (400, 200, 850, 500))
    s.check("the big door is there (59, 74, 76), not a black hole (4, 8, 8)", door[1] > 40, door=door)
    label, key = _mean(a, (768, 300, 820, 330)), _mean(b, (142, 502, 176, 522))
    s.check("door number light like LP1 (125, 156, 177), not black (36, 48, 55)", min(label) > 75, label=label)
    s.check("keypad key teal like LP1 (28, 102, 78), not dark (3, 6, 4)", key[1] > 60 and key[1] > key[0] + 30, key=key)
    s.check("the monitor's bars lie over the dark veil, as LP1's depth order has them", _keys_ok(fx), keys=_veil_keys(fx))
    c, = _play(s, "d22x02", (126,))
    tube, mon = _mean(c, TUBE), _mean(c, MONITOR)
    s.check("tube glows like LP1 %s, not dull %s" % (TUBE_LP1, TUBE_OLD), tube[0] > (TUBE_LP1[0] + TUBE_OLD[0]) / 2, tube=tube)
    s.check("monitor dark green like LP1 %s, not flat bright %s" % (MON_LP1, MON_OLD),
            mon[1] < (MON_LP1[1] + MON_OLD[1]) / 2, monitor=mon)
