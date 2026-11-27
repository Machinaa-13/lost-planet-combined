r"""Cine6 2026-11-26 (parity m01-CS25 / CS26). d22x01 f716: LP1's smoke haze over the whole frame is building_smk2
(d22x01_15_s group 4). LP1 sets its particles' speed from key curve 13 every tick and adds gravity (-1) as a constant
push, so they rise ~7 cm a tick: at f716 (77 ticks after the set started) LP1's 35 particles sit at y 122..848 (read in
game\LP1c). LP2's accumulating gravity sent ours to 3363 and out of the frame. lp1_effects converts the curve now
(LP1FX_SPEED_CURVE=demo). Checks at f716: building_smk2's particles exist (>= 20) and none is above 1500 cm; the
freeze-road ice (freese_road2, 03_s group 3, key curve 6 = scale 1 -> 6) is converted at LP1's scale (efl scale >= 4).
Data: lp1_demo.py build d22x01, lp1_demo_fx.py d22x01, lp1_demo.py build d22x01."""
import os as _os, struct as _struct, sys as _sys, time
_HERE = _os.path.dirname(_os.path.abspath(__file__))
_sys.path.insert(0, _os.path.join(_HERE, "..", "..", "lp1-port"))

NAME = "d22x01 f716: building_smk2's haze stays at LP1's height (speed curve), freeze-road ice at LP1's scale"
NEEDS = "lp1 223"
TAGS = ("cine6", "demo")
XFAIL = None
ROOT = _os.path.normpath(_os.path.join(_HERE, "..", "..", ".."))


def _rd(s, a, t):
    for k in range(5):   # the door pipe can be busy for a moment between many small reads
        try:
            return s.call("read", "@0x%X:%s" % (a, t)).get("value")
        except Exception:
            if k == 4:
                raise
            time.sleep(0.3)


def _u32(s, a):
    return _rd(s, a, "u32") or 0


def _f32(s, a):
    return _rd(s, a, "f32") or 0.0


def run(s):
    import stage_mod
    game = _os.path.join(ROOT, "game", s.copy, "nativePC")
    efl = _os.path.join(game, "lpc", "fx", "demo", "d22x01", "d22x01_03_s_g3.efl")
    s.warp("lp1 223")
    for i in range(80):   # a fresh s223 plays its opening demos first
        st = s.call("mission", "demo", "status").get("state")
        if st == "idle":
            break
        if st == "playing":
            s.call("mission", "demo", "skip")
        s.sleep(0.5)
    sdl = stage_mod.Sdl(open(_os.path.join(game, "lpc", "demo", "d22x01", "d22x01.sdl"), "rb").read())
    names = {i: sdl.name(r) for i, r in enumerate(sdl.recs) if (r[0] & 0xFF) in (2, 3)}
    s.ok("mission", "demo", "play", "d22x01")
    s.cleanups.append(lambda: (s.call("time", "resume"), s.call("time", "scale", 1), s.call("mission", "demo", "skip")))
    s.call("time", "scale", 4)
    t0, fr = time.time(), 0
    while time.time() - t0 < 120:
        d = s.call("mission", "demo", "status")
        fr = d.get("frame", 0) or 0
        if d.get("state") == "playing" and fr >= 660:
            s.call("time", "scale", 1)
        if d.get("state") == "playing" and fr >= 714:
            break
        s.sleep(0.02)
    s.pause()
    s.number("frame", fr)
    unit = 0
    for x in s.call("units", "list", "--kind", "all", "--line", 5, "--raw", "--limit", 50).get("units", []):
        if "Scheduler" not in x["class"]:
            continue
        sc = int(x["addr"], 16)
        n, tab = _u32(s, sc + 0x24), _u32(s, sc + 0x38)
        if n < 5 or not tab:
            continue
        for i, nm in names.items():
            if i < n and nm == "building_smk2" and (_u32(s, tab + 0x34 * i + 4) & 0xFF) == 2:
                unit = _u32(s, tab + 0x34 * i + 8)
    s.check("building_smk2's effect unit found", unit != 0)
    ys = []
    if unit:
        cnt, arr = _u32(s, unit + 0x1C0) & 0xFFFF, _u32(s, unit + 0x1CC)
        for e in range(min(cnt, 4)):
            p, k = _u32(s, arr + e * 0x230), 0
            while p and k < 300:
                ys.append(_f32(s, p + 0x24))
                p, k = _u32(s, p + 4), k + 1
    s.number("smk2_particles", len(ys))
    if ys:
        s.number("smk2_y_max", max(ys), "cm")
    s.check("haze particles alive at f716 (LP1 35)", len(ys) >= 20, n=len(ys))
    s.check("haze no higher than LP1's (LP1 <= 848; old rule 3363)", bool(ys) and max(ys) < 1500, y_max=max(ys) if ys else None)
    d = open(efl, "rb").read() if _os.path.exists(efl) else b""
    big = _struct.pack("<ff", 5.0, 2.0) in d   # model block +0x20 scale (base, rand) = curve 6's last key 6 -+ 1
    s.check("freeze-road ice group 3 converted at LP1's curve scale", big, efl=_os.path.basename(efl))
