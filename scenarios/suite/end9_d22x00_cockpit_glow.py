r"""End9 2026-12-10 (m01-CS06). The cockpit monitors in d22x00 / d22x02 were pale cyan where LP1's are green, and the
buttons under them glowed red where LP1's pulse green / green / green / orange / red.
- Screens (omc017 materials 4 / 5, LP1 "glow" materials without a normal map): LP2 lit them with the scene and our post
  (exposure x2, a flat white bloom, colour correction) washed the green out. lp1_demo.convert_model (GLOW_ID) gives them
  LP2's _TM glow: white _TM, black _MM, the base map x 0.15 ("_GL" copy) and glow colour (6.3, 8, 4.4).
- Buttons: d22x00_03_v elements 4-13 carry red as their file colour and LP1 key curve 2 (colour over time) pulses them;
  lp1_effects now reads that curve (colour_keys, held at the keys' mean colour for demo sets).
- The dark veil over the screen (element 72, one emit, envelope "hold while the emitter runs") now holds to the set's
  end (lp1_demo_fx HOLD_WORLD_SETS); it lived 14 ticks before.
- LP1 type 2 quads keep their width (+0x120; the sprite took the height only), camera-facing ones their roll (+0x140)
  and plane 0-3 quads stand / lie as in LP1 (quad_lp2; quads up to 20 cm only): the veil (16.1 x 8.5, plane 0) covers the screen instead of a
  round patch mid-screen, the text lines are full length, the bar graph lies on its side (lp1_effects QUAD_ASPECT).
- Overhead lamp tubes: d22x00_03b_v's 89 additive orange sprites summed to lime yellow (211, 211, 34) in LP2's HDR
  buffer; their colour alpha x 0.18 (lp1_demo_fx SET_BRIGHT) gives (211, 164, 13), LP1 (248, 194, 6), green / red 0.78.
Checks: the converted data, then d22x00 f6382 (paused): screen mean near LP1's (34, 185, 95) (before: (164, 232, 242)),
buttons green (before: red (214, 104, 97)). Room1 2026-12-23: the screen's text lines pulse every 8 frames (fade in 4,
hold 2, out 2: LP1's own envelope), blue 50 to 72 on main 6b9b1cd6, so one shot at a random point of the pulse passed or failed by
luck (f6380.9: 54.8). The checks now take the brightest frame of one full pulse (>= 8 frames from f6376.5); limits as before. Regions at 1920x1080: screen [560:840, 230:620], buttons [960:1010, 280:480].
Data: lp1_demo.py build d22x00 / d22x02, lp1_demo_fx.py d22x00 d22x02, lp1_demo.py build again."""
import os as _os, struct as _struct, sys as _sys, time
_HERE = _os.path.dirname(_os.path.abspath(__file__))
_sys.path.insert(0, _os.path.join(_HERE, "..", "..", "lp1-port"))

NAME = "d22x00 f6382: green cockpit monitor and green / orange / red buttons (LP1 glow + colour keys)"
NEEDS = "lp1 223"
TAGS = ("end9", "demo")
XFAIL = None
ROOT = _os.path.normpath(_os.path.join(_HERE, "..", "..", ".."))
LP1_SCREEN = (34, 185, 95)
PULSE = 8   # frames


def _means(path):
    from PIL import Image
    for k in range(40):   # the door writes the shot after its reply
        try:
            im = Image.open(path).convert("RGB").resize((1920, 1080))
            break
        except Exception:
            if k == 39:
                raise
            time.sleep(0.1)

    def mean(box):
        px = list(im.crop(box).getdata())
        return tuple(round(sum(p[c] for p in px) / float(len(px)), 1) for c in range(3))
    lamp = [p for p in im.crop((0, 0, 700, 120)).getdata() if sum(p) > 300]
    lamp = tuple(round(sum(p[c] for p in lamp) / float(max(1, len(lamp))), 1) for c in range(3))
    return mean((230, 560, 620, 840)), mean((280, 960, 480, 1010)), lamp


def _mod_glow(path):
    """[(material, word 1, base map, mask, glow map)] of omc017's materials with the glow bit"""
    d = open(path, "rb").read()
    h = _struct.unpack_from("<HHHHIIIIIIIIIIIII", d, 4)
    nmat, ntex, o_tex = h[2], h[8], h[12]
    names = [d[o_tex + 64 * i:o_tex + 64 * i + 64].split(b"\0")[0].decode("latin1").split("\\")[-1] for i in range(ntex)]
    o_mat = o_tex + 64 * ntex
    out = []
    for k in range(nmat):
        w = _struct.unpack_from("<9I", d, o_mat + 0xA0 * k)
        if w[1] & 0x40 and w[8]:
            out.append((k, hex(w[1]), names[w[3] - 1], names[w[5] - 1], names[w[8] - 1]))
    return out


def run(s):
    import lp2_efl
    lpc = _os.path.join(ROOT, "game", s.copy, "nativePC", "lpc")
    mod = _os.path.join(lpc, "demo", "model", "omc017.mod")
    glow = _mod_glow(mod) if _os.path.exists(mod) else []
    s.check("omc017 screens (materials 4 / 5) use the _TM glow", [g[0] for g in glow if g[4] == "lpc_white_TM"
                                                                   and g[3] == "lpc_black_MM" and g[2].endswith("_GL")]
            == [4, 5], glow=glow)
    efl = _os.path.join(lpc, "fx", "demo", "d22x00", "d22x00_03_v.efl")
    cols, hold72, veil = [], None, None
    if _os.path.exists(efl):
        els = lp2_efl.parse(efl)[1]
        for i in range(4, 9):
            c = _struct.unpack_from("<I", els[i].blocks[1], 0x48)[0]
            cols.append((c & 0xFF, c >> 8 & 0xFF, c >> 16 & 0xFF))
        hold72 = _struct.unpack_from("<H", els[72].blocks[2], 0x4)[0]
        veil = (els[72].kinds[1], _struct.unpack_from("<ff", els[72].blocks[1], 0x1C0)[0] if els[72].kinds[1] == 2
                else None, _struct.unpack_from("<ff", els[72].blocks[1], 0x1C8)[0] if els[72].kinds[1] == 2 else None)
    s.check("buttons 4-6 green, 7 orange, 8 red (LP1 colour keys)",
            len(cols) == 5 and all(g > r and g > b for r, g, b in cols[:3]) and cols[3][0] > cols[3][2]
            and cols[3][1] > cols[3][2] and cols[4][0] > 2 * cols[4][1], colours=cols)
    s.check("screen veil (element 72) holds to the set's end", hold72 == 0xFFFF, hold=hold72)
    s.check("screen veil is a standing quad wider than tall (LP1 16.1 x 8.5)", veil is not None and veil[0] == 2
            and veil[1] > veil[2] > 0, veil=veil)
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
    while time.time() - t0 < 600:
        d = s.call("mission", "demo", "status")
        fr = d.get("frame", 0) or 0
        if d.get("state") == "playing" and fr < 6230 and not fast:
            s.call("time", "scale", 6)
            fast = True
        if d.get("state") == "playing" and fr >= 6230 and fast:
            s.call("time", "scale", 1)
            fast = False
        if d.get("state") == "playing" and fr >= 6376.3:   # the monitor's shot is f6376 .. f6390
            break
        s.sleep(0.01 if fr > 6350 else 0.2)
    pulse = []   # Room1 2026-12-23: (frame, means) over one full pulse
    while len(pulse) < 2 * PULSE and (not pulse or pulse[-1][0] - pulse[0][0] < PULSE):
        s.pause()
        s.sleep(0.4)
        fr = s.call("mission", "demo", "status").get("frame", 0) or 0
        pulse.append((fr, _means(s.shot())))
        s.call("time", "resume")
        s.sleep(0.03)
    s.pause()
    s.check("one full pulse seen (8 frames, all inside the monitor's shot)",
            pulse[-1][0] - pulse[0][0] >= PULSE and pulse[-1][0] < 6390, frames=[round(q[0], 1) for q in pulse],
            blue=[q[1][0][2] for q in pulse])
    fr, (screen, buttons, lamp) = max(pulse, key=lambda q: sum(q[1][0]))
    s.number("frame", fr)
    s.number("screen_g", screen[1])
    s.number("buttons_g", buttons[1])
    s.check("monitor green like LP1 (34, 185, 95), not pale cyan (164, 232, 242)",
            all(abs(a - b) < 35 for a, b in zip(screen, LP1_SCREEN)), screen=screen)
    s.number("lamp_gr", lamp[1] / max(1.0, lamp[0]))
    s.check("overhead lamps orange like LP1 (green / red 0.78), not lime (1.0)", 0.6 < lamp[1] / max(1.0, lamp[0]) < 0.9,
            lamp=lamp)
    s.check("buttons glow green, not red (214, 104, 97)", buttons[1] > buttons[0] + 30 and buttons[1] > buttons[2] + 60,
            buttons=buttons)
