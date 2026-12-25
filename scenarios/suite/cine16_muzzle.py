r"""Cine14 2026-12-24 (parity m01-CS03). LP1's muzzle flashes hang together with the gun; two rules of LP1:
1. +0x114 bit 2 = the picture turned 90 degrees on its ribbon / sprite (primitive flag 0x8000, LP2 animation word 0x1000).
   Without it only the outer half of the star's rays showed: loose blobs around the soldier (d22x00 f4436-4447).
2. A mode-2 ribbon ends at the instance point without the element's own offset (DLL RibbonInitDetour, [LP1Test]
   FxRibbonTail): d22x02's gun flame started twice as far out as the muzzle.
Both checks read the running game, not the picture:
- turned elements of the rifle flash d22x00_00_w (instance = unit +0x1CC + 0x230 x number, draw block +0x14, animation word +0x50):
  8 with the fix, 0 without;
- ribbon_tails in `fx status`.
The picture is logged only. The flash flickers at random and no picture number told the two states apart in every run: bright pixels loose
from the flash 2 .. 24 % with / 46 .. 79 % without the fix (one more run with the fix came within 1 % of the limit), loose pieces that
are slim and point at the muzzle 60 / 78 % with, 45 % without (live; saved pictures had looked clearer: 73 .. 92 against 19). By eye the
difference is plain: `work\scratch\cine16\loose.jpg`, rays from the muzzle against round blobs.
Data: lp1_demo.py build / lp1_demo_fx.py / lp1_demo.py build for d22x00 and d22x02."""
import time

NAME = "muzzle flashes: the star's rays and the VS gun's flame start at the muzzle (d22x00, d22x02)"
NEEDS = "lp1 223"
TAGS = ("cine16", "cine9", "demo")
XFAIL = None


def _u32(s, a):
    for k in range(5):
        try:
            return s.call("read", "@0x%X:u32" % a).get("value") or 0
        except Exception:
            if k == 4:
                raise
            time.sleep(0.3)


def _turned(s, name):
    """animation words of the elements of a playing effect file, None when it is not there"""
    for u in s.call("units", "--class", "uPlanetEffect*", "--kind", "all", "--limit", 400, "--fields", "mParentNo").get("units", []):
        b = int(s.call("read", "unit:%s+0x0:f32" % u["ref"])["addr"], 16)
        p, t = _u32(s, b + 0xF0), b""
        if not p:
            continue
        for i in range(24):
            t += _u32(s, p + 4 + 4 * i).to_bytes(4, "little")
            if 0 in t:
                break
        if t.split(b"\0")[0].decode("latin1").lower().split("\\")[-1] != name:
            continue
        first, res = _u32(s, b + 0x1CC), []
        for n in range(_u32(s, b + 0x1C0) & 0xFFFF):
            draw = _u32(s, first + 0x230 * n + 0x14)
            res.append(_u32(s, draw + 0x50) if draw else None)
        return res
    return None


def _on_to(s, frame):
    s.call("time", "resume")
    t0, fr = time.time(), 0
    while time.time() - t0 < 240:
        d = s.call("mission", "demo", "status")
        fr = d.get("frame", 0) or 0
        if d.get("state") == "playing":
            if fr >= frame - 0.8:
                break
            s.call("time", "scale", 1 if fr >= frame - 200 else 6)
        s.sleep(0.01)
    s.pause()
    s.sleep(0.3)
    return fr


def _idle(s):
    quiet = 0
    for i in range(160):
        st = s.call("mission", "demo", "status").get("state")
        quiet = quiet + 1 if st == "idle" else 0
        if quiet >= 10:
            break
        if st == "playing":
            s.call("mission", "demo", "skip")
        s.sleep(0.5)


def run(s):
    s.warp("lp1 223")
    _idle(s)
    s.write("shot.hideParty", 1)
    s.cleanups.append(lambda: (s.call("time", "resume"), s.call("time", "scale", 1), s.call("mission", "demo", "skip")))
    t0 = s.call("fx", "status").get("ribbon_tails", 0)
    s.ok("mission", "demo", "play", "d22x02")
    _on_to(s, 180)
    tails = s.call("fx", "status").get("ribbon_tails", 0) - t0
    s.number("ribbon_tails", tails)
    s.check("the guns' flames end at the gun joint (>= 20 ribbons by f180)", tails >= 20, tails=tails)
    s.call("time", "resume")
    s.call("time", "scale", 1)
    s.call("mission", "demo", "skip")
    _idle(s)
    s.ok("mission", "demo", "play", "d22x00")
    _on_to(s, 4440)
    words = _turned(s, "d22x00_00_w")
    turned = sum(1 for w in words or [] if w and w & 0x1000)
    s.number("star_turned", turned)
    s.check("the rifle flash is playing at f4440", bool(words), elements=len(words or []), shot=s.shot())
    s.check("its rays carry LP1's turned picture (8 elements, 0 without the fix)", turned == 8, words=["%X" % (w or 0) for w in words or []])
