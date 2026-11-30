r"""Cine9 2026-11-29 (Chris, Mission 0 cut-scenes: "the troopers' goggle eyes glow but blink"). d22x00's visor lamps
(07_h on head joint 10: two type-2 lens discs, hold 2 + fade 2 ticks, and two type-0 glow sprites, hold 2 + fade 12) emit
every tick forever and hold "while the element runs" (LP1 fade +0xC): a steady lamp in LP1. LP2's envelope hold flag
holds only while the emitter emits, so our one-slot pool's particle faded, died and came back a tick later: the red
glow dipped to a quarter every 4 ticks (pixels 3126 -> 786 at 1600x900) and the big glow decayed over 14 ticks.
lp1_demo_fx.py (held_static) writes such elements with an envelope hold of 0xFFFF ticks and the flag off.
Checks: the converted d22x00_07_h_j10 elements hold 0xFFFF; at d22x00 f899 (the troopers' line-up, the frame Chris
shot) the red-glow pixel count over 15 single-tick steps never dips below 80 % of its neighbours (blinking: ~33 %;
the slow zoom of the shot lowers the count ~2 % a tick in LP1 and ours).
Data: lp1_demo_fx.py d22x00 (needs lp1_demo.py build's fx_sets.txt)."""
import os as _os, struct as _struct, sys as _sys, time
_HERE = _os.path.dirname(_os.path.abspath(__file__))
_sys.path.insert(0, _os.path.join(_HERE, "..", "..", "lp1-port"))

NAME = "d22x00 f899: the troopers' visor glow is steady (no 4-tick blink)"
NEEDS = "lp1 223"
TAGS = ("cine9", "demo")
XFAIL = None
ROOT = _os.path.normpath(_os.path.join(_HERE, "..", "..", ".."))


def _glow(path):
    """red-glow pixels (R > 150 and R - G > 70) on a 360-high copy of the shot (any aspect)"""
    from PIL import Image
    for k in range(40):   # the door writes the shot after its reply
        try:
            im = Image.open(path).convert("RGB")
            im = im.resize((max(1, im.width * 360 // im.height), 360))
            break
        except Exception:
            if k == 39:
                raise
            time.sleep(0.1)
    return sum(1 for r, g, b in im.getdata() if r > 150 and r - g > 70)


def run(s):
    import lp2_efl as L
    game = _os.path.join(ROOT, "game", s.copy, "nativePC")
    p = _os.path.join(game, "lpc", "fx", "demo", "d22x00", "d22x00_07_h_j10.efl")
    els = L.parse(p)[1] if _os.path.exists(p) else []
    holds = [(_struct.unpack_from("<H", e.blocks[2], 4)[0], _struct.unpack_from("<H", e.blocks[2], 0xE)[0] & 1)
             for e in els if e.blocks[2]]
    s.check("visor lamps converted (07_h_j10: 4 elements)", len(els) >= 4, n=len(els))
    s.check("visor lamps hold 0xFFFF ticks, LP2 hold flag off", bool(holds) and all(h == 0xFFFF and not f for h, f in holds),
            holds=holds)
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
    s.call("time", "scale", 4)
    t0, fr = time.time(), 0
    while time.time() - t0 < 180:
        d = s.call("mission", "demo", "status")
        fr = d.get("frame", 0) or 0
        if d.get("state") == "playing" and fr >= 840:
            s.call("time", "scale", 1)
        if d.get("state") == "playing" and fr >= 898:
            break
        s.sleep(0.02)
    s.pause()
    s.sleep(0.4)
    s.number("frame", fr)
    counts = []
    for k in range(15):
        counts.append(_glow(s.shot()))
        s.step(1, 1.0)
        s.sleep(0.3)
    s.number("glow_max", max(counts), " px")
    s.number("glow_min", min(counts), " px")
    dips = [counts[k] / float(max(counts[k - 1], counts[k + 1]) or 1) for k in range(1, len(counts) - 1)]
    s.number("worst_dip", min(dips) if dips else 0)
    s.check("visor glow on screen (troopers' line-up; ~500 px at 360 high)", max(counts) >= 150, counts=counts)
    s.check("steady over 15 ticks (no tick below 80 % of its neighbours; the blink dropped to ~33 %)",
            bool(dips) and min(dips) >= 0.8, counts=counts, worst=round(min(dips), 2) if dips else None)
