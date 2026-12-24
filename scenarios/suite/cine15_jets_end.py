r"""Cine14 2026-12-24 (parity m01-CS36): d22x02's thruster jets go out when LP1 puts them out. An actor emitter ends its set by
"finish" (LP2 0x005B3AB0), which only stops the emission; our steady elements (lp1_demo_fx.held_static: hold 0xFFFF ticks) lived
on for 36 minutes: the jets burned on the VS standing in the storm (f2061-2657) and shone through the title (f3138). The
elements now carry LP2's own "particles fade out when the emitter ends" (common +0x1E0 bit 0).
Checks: every element held for ever in the six cut-scenes has that bit; the jets burn at f200; at f2498 (the VS from above,
both wings in the picture) the warm bright pixels are LP1's 0.8 per mille (before 9.6); at f3138 the title is clean below the letters.
Data: lp1_demo_fx.py (all six demos)."""
import glob as _glob, os as _os, struct as _struct, sys as _sys, time
_HERE = _os.path.dirname(_os.path.abspath(__file__))
_sys.path.insert(0, _os.path.join(_HERE, "..", "..", "lp1-port"))

NAME = "d22x02: the VS's thruster jets go out with LP1's (f2498, f3138)"
NEEDS = "lp1 223"
TAGS = ("cine15", "demo")
XFAIL = None
ROOT = _os.path.normpath(_os.path.join(_HERE, "..", "..", ".."))
DEMOS = ("d22x06", "d22x00", "d22x01", "d22x02", "d70000", "d11x00")


def _open(path):
    from PIL import Image
    for k in range(40):   # the door writes the shot after its reply
        try:
            im = Image.open(path).convert("RGB")
            return im.resize((max(1, im.width * 360 // im.height), 360))
        except Exception:
            if k == 39:
                raise
            time.sleep(0.1)


def _warm(path, y0=0):
    """per mille of warm bright pixels (R > 200, R - B > 35) below row y0 of 360"""
    im = _open(path)
    px = list(im.crop((0, y0, im.width, 360)).getdata())
    return 1000.0 * sum(1 for r, g, b in px if r > 200 and r - b > 35) / len(px)


def _on_to(s, frame):
    s.call("time", "resume")
    t0, fr = time.time(), 0
    while time.time() - t0 < 180:
        d = s.call("mission", "demo", "status")
        fr = d.get("frame", 0) or 0
        if d.get("state") == "playing":
            if fr >= frame - 1:
                break
            s.call("time", "scale", 1 if fr >= frame - 100 else 6)
        s.sleep(0.02)
    s.pause()
    s.sleep(0.5)
    return fr


def run(s):
    import lp2_efl as L
    fx = _os.path.join(ROOT, "game", s.copy, "nativePC", "lpc", "fx", "demo")
    held, no_end = 0, []
    for d in DEMOS:
        for p in _glob.glob(_os.path.join(fx, d, "*.efl")):
            for e in L.parse(p)[1]:
                env = e.blocks[2]
                if env and len(env) >= 0x10 and _struct.unpack_from("<H", env, 4)[0] == 0xFFFF:
                    held += 1
                    if not _struct.unpack_from("<I", e.blocks[0], 0x1E0)[0] & 1:
                        no_end.append(d + "/" + _os.path.basename(p))
    s.check("every element held for ever ends with its emitter", held > 1000 and not no_end, held=held, without=len(no_end),
            files=sorted(set(no_end))[:5])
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
    s.ok("mission", "demo", "play", "d22x02")
    fr = _on_to(s, 200)
    f = s.shot()
    v = _warm(f)
    s.number("f200_warm", v, " (LP1 1.5)")
    s.check("f200: the jets burn", v > 1.0, warm=v, frame=fr, file=f)
    fr = _on_to(s, 2498)
    f = s.shot()
    v = _warm(f)
    s.number("f2498_warm", v, " (LP1 0.8, before 9.6)")
    s.check("f2498: the jets are out (LP1 0.8 per mille warm bright pixels, before 9.6)", v < 3.0, warm=v, frame=fr, file=f)
    fr = _on_to(s, 3138)
    im = _open(s.shot())
    low = [max(p) - min(p) for p in im.crop((0, 240, im.width, 360)).getdata()]
    v = 1000.0 * sum(1 for c in low if c > 25) / len(low)
    s.number("f3138_coloured", v, " (LP1 0)")
    s.check("f3138: nothing coloured shines through under the title", v < 1.0, coloured=v, frame=fr)
