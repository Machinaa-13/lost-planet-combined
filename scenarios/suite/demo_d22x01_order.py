r"""Cine7 2026-11-26 (parity m01-CS25 / CS26). Two LP1 effect rules in d22x01, converted by lp1_effects / lp1_demo_fx:
1. LP1 draws each element in the pass its header byte +3 names (3 -> 5, 0 -> 6, 2 -> 7, 1 -> 10), depth-sorted only
   inside a pass. f712: the dark puffs (G-eye_ashimoto, 15_s group 1, layer 1 = pass 10) draw over the smoke haze
   (building_smk2, 15_s group 4, layer 2 = pass 7). Sorted by depth alone the haze covered them (puffs invisible).
   Check: the puff element's sort bias (draw +0x14) is below the haze's (drawn later), and at f712 hiding the puffs
   brightens the frame's lower left (they show).
2. LP1 key curve 1 = the emitter's box over its emit ticks: the freeze road (03_s groups 1 / 3) runs 20 m down the
   street. Converted as slices. Check: 03_s_g1 has 12 elements whose emitters span >= 15 m; at f476 the frame is the
   white-out LP1 shows (mean >= 150 of 255; LP1 ~215, before ~60).
Data: lp1_demo.py build d22x01, lp1_demo_fx.py d22x01, lp1_demo.py build d22x01."""
import os as _os, struct as _struct, sys as _sys, time
_HERE = _os.path.dirname(_os.path.abspath(__file__))
_sys.path.insert(0, _os.path.join(_HERE, "..", "..", "lp1-port"))

NAME = "d22x01: LP1 draw passes (puffs over the haze at f712), freeze-road shape curve (white-out at f476)"
NEEDS = "lp1 223"
TAGS = ("cine7", "demo")
XFAIL = None
ROOT = _os.path.normpath(_os.path.join(_HERE, "..", "..", ".."))


def _u32(s, a):
    for k in range(5):
        try:
            return s.call("read", "@0x%X:u32" % a).get("value") or 0
        except Exception:
            if k == 4:
                raise
            time.sleep(0.3)


def _efl(game, name):
    import lp2_efl as L
    p = _os.path.join(game, "lpc", "fx", "demo", "d22x01", name + ".efl")
    return L.parse(p)[1] if _os.path.exists(p) else []


def _mean(path, box=(0.0, 0.0, 1.0, 1.0)):
    from PIL import Image
    for k in range(40):   # the door writes the shot after its reply
        try:
            im = Image.open(path).convert("L").resize((320, 180))
            break
        except Exception:
            if k == 39:
                raise
            time.sleep(0.1)
    x0, y0, x1, y1 = int(box[0] * 320), int(box[1] * 180), int(box[2] * 320), int(box[3] * 180)
    px = list(im.crop((x0, y0, x1, y1)).getdata())
    return sum(px) / float(len(px))


def _play_to(s, f):
    s.call("time", "resume")
    s.call("time", "scale", 4)
    t0, fr = time.time(), 0
    while time.time() - t0 < 120:
        d = s.call("mission", "demo", "status")
        fr = d.get("frame", 0) or 0
        if d.get("state") == "playing" and fr >= f - 60:
            s.call("time", "scale", 1)
        if d.get("state") == "playing" and fr >= f - 0.8:
            break
        s.sleep(0.02)
    s.pause()
    s.sleep(0.4)
    return fr


def run(s):
    import stage_mod
    game = _os.path.join(ROOT, "game", s.copy, "nativePC")
    # --- data
    puff, haze = _efl(game, "d22x01_15_s_g1"), _efl(game, "d22x01_15_s_g4")
    bias = lambda els: [_struct.unpack_from("<f", e.blocks[1], 0x14)[0] for e in els if e.blocks[1]]
    bp, bh = bias(puff), bias(haze)
    s.check("puff / haze lists converted", bool(bp) and bool(bh), puff=bp, haze=bh)
    s.check("puffs (LP1 pass 10) sort after the haze (pass 7)", bool(bp) and bool(bh) and max(bp) < min(bh), puff=bp, haze=bh)
    road = _efl(game, "d22x01_03_s_g1")
    zs = [_struct.unpack_from("<3f", e.blocks[0], 0x30)[2] + _struct.unpack_from("<f", e.blocks[0], 0x90 + 16)[0] for e in road]
    s.number("road_elements", len(road))
    s.check("freeze road written as slices (LP1 curve 1)", len(road) >= 12, n=len(road))
    s.check("freeze road reaches >= 15 m (LP1 box z 200 +- 2000 at tick 30)", bool(zs) and max(zs) >= 1500, z_max=max(zs) if zs else None)
    # --- run
    s.warp("lp1 223")
    for i in range(80):
        st = s.call("mission", "demo", "status").get("state")
        if st == "idle":
            break
        if st == "playing":
            s.call("mission", "demo", "skip")
        s.sleep(0.5)
    sdl = stage_mod.Sdl(open(_os.path.join(game, "lpc", "demo", "d22x01", "d22x01.sdl"), "rb").read())
    names = {i: sdl.name(r) for i, r in enumerate(sdl.recs) if (r[0] & 0xFF) in (2, 3)}
    s.write("shot.hideParty", 1)
    s.ok("mission", "demo", "play", "d22x01")
    s.cleanups.append(lambda: (s.call("time", "resume"), s.call("time", "scale", 1), s.call("mission", "demo", "skip")))
    fr = _play_to(s, 476)
    s.number("frame_476", fr)
    m476 = _mean(s.shot())
    s.number("mean_f476", m476)
    s.check("f476 white-out (LP1 ~215; without the curve ~60)", m476 >= 150, mean=round(m476, 1))
    fr = _play_to(s, 712)
    s.number("frame_712", fr)
    unit = 0
    for x in s.call("units", "list", "--kind", "all", "--line", 5, "--raw", "--limit", 50).get("units", []):
        if "Scheduler" not in x["class"]:
            continue
        sc = int(x["addr"], 16)
        n, tab = _u32(s, sc + 0x24), _u32(s, sc + 0x38)
        if n < 5 or not tab:
            continue
        for i, nm in names.items():
            if i < n and nm == "G-eye_ashimoto" and (_u32(s, tab + 0x34 * i + 4) & 0xFF) == 2:
                unit = _u32(s, tab + 0x34 * i + 8)
    s.check("G-eye_ashimoto's effect unit found", unit != 0)
    if not unit:
        return
    box = (0.02, 0.72, 0.28, 0.98)   # the left puff, beside the soldier
    with_puffs = _mean(s.shot(), box)
    old = _u32(s, unit + 4)
    s.call("write", "@0x%X:u32" % (unit + 4), str(old & ~0x800), unsafe=True)   # draw bit off
    s.sleep(0.4)
    without = _mean(s.shot(), box)
    s.call("write", "@0x%X:u32" % (unit + 4), str(old), unsafe=True)
    s.number("puff_box_with", with_puffs)
    s.number("puff_box_without", without)
    s.check("the dark puffs show over the haze (hiding them brightens the box by >= 10)", without - with_puffs >= 10,
            diff=round(without - with_puffs, 1))
