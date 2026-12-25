r"""Cine14 2026-12-24 (parity m01-CS03). LP1's muzzle flashes hang together with the gun; two rules of LP1:
1. +0x114 bit 2 = the picture turned 90 degrees on its ribbon / sprite (primitive flag 0x8000, LP2 animation word 0x1000).
   Without it only the outer half of the star's rays showed: loose blobs around the soldier (d22x00 f4436-4447).
2. A mode-2 ribbon ends at the instance point without the element's own offset (DLL RibbonInitDetour, [LP1Test]
   FxRibbonTail): d22x02's gun flame started twice as far out as the muzzle.
Number: of the bright pieces (grey >= 170, >= 60 pixels at 320 x 180) that do not touch the muzzle, the share that is slim and points at
it (spread along the line to the muzzle > 2 x the spread across it), all pieces of 12 frames together. Without the fixes 19 / 19 / 19 %
(three runs: round blobs), with them 73 .. 92 % (six runs: rays). Smaller pieces are the goggles (<= 52) and a glint on the gun (<= 46).
The flash flickers: the size of its middle is random per shot. So how much light touches the middle says little (with the fix 2 .. 24 %
per run, single frames 77 % although every ray points at the muzzle; without it 46 .. 79 %), and a brightness mean says nothing.
LP1: one picture (f4431), its rays all touch the middle; how much LP1 varies is not measured, the particle data is the same.
Data: lp1_demo.py build / lp1_demo_fx.py / lp1_demo.py build for d22x00 and d22x02."""
import math
import time

NAME = "muzzle flashes: the star's rays and the VS gun's flame start at the muzzle (d22x00, d22x02)"
NEEDS = "lp1 223"
TAGS = ("cine16", "cine9", "demo")
XFAIL = None


MUZZLE = (204, 104)   # at 320 x 180, f4436-4447


def _pieces(path, box=(.3, .05, 1, 1), lim=170, w=320, small=60):
    """bright pieces as lists of pixels; those cut off by the picture's edge are left out"""
    from PIL import Image
    for k in range(40):   # the door writes the shot after its reply
        try:
            im = Image.open(path).convert("L")
            ww = im.height * 16 // 9   # the 16:9 middle
            x0 = (im.width - ww) // 2
            im = im.crop((x0, 0, x0 + ww, im.height)).resize((w, w * 9 // 16))
            break
        except Exception:
            if k == 39:
                raise
            time.sleep(0.1)
    px = im.load()
    W, H = im.size
    on = {(x, y) for x in range(int(box[0] * W), int(box[2] * W)) for y in range(int(box[1] * H), int(box[3] * H)) if px[x, y] >= lim}
    out = []
    while on:
        todo, g = [on.pop()], []
        while todo:
            x, y = todo.pop()
            g.append((x, y))
            for q in [(x + i, y + j) for i in (-1, 0, 1) for j in (-1, 0, 1)]:
                if q in on:
                    on.remove(q)
                    todo.append(q)
        if len(g) >= small and not any(x in (0, W - 1) or y in (0, H - 1) for x, y in g):
            out.append(g)
    return out


def _slim(g):
    """spread along the line to the muzzle / spread across it"""
    mx, my = sum(x for x, _ in g) / len(g), sum(y for _, y in g) / len(g)
    dx, dy = mx - MUZZLE[0], my - MUZZLE[1]
    d = math.hypot(dx, dy) or 1
    dx, dy = dx / d, dy / d
    along = sum(((x - mx) * dx + (y - my) * dy) ** 2 for x, y in g)
    across = sum((-(x - mx) * dy + (y - my) * dx) ** 2 for x, y in g)
    return math.sqrt(along / max(across, 1e-6))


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
    loose = []
    for f in range(4436, 4448):
        _on_to(s, f)
        loose += [_slim(g) for g in _pieces(s.shot()) if min(math.hypot(x - MUZZLE[0], y - MUZZLE[1]) for x, y in g) > 12]
    s.number("loose_pieces", len(loose))
    s.check("rays seen (>= 4 pieces in 12 frames)", len(loose) >= 4, slimness=[round(v, 1) for v in loose])
    rays = 100 * sum(v > 2 for v in loose) / max(1, len(loose))
    s.number("rays_share", rays)
    s.check("the pieces are rays from the muzzle, not round blobs: >= 50 % (with the fix 73 .. 92, before 19)", rays >= 50, share=round(rays))
