r"""Cine14 2026-12-24 (parity m01-CS03). LP1's muzzle flashes hang together with the gun; two rules of LP1:
1. +0x114 bit 2 = the picture turned 90 degrees on its ribbon / sprite (primitive flag 0x8000, LP2 animation word 0x1000).
   Without it only the outer half of the star's rays showed: loose blobs around the soldier (d22x00 f4436-4447).
2. A mode-2 ribbon ends at the instance point without the element's own offset (DLL RibbonInitDetour, [LP1Test]
   FxRibbonTail): d22x02's gun flame started twice as far out as the muzzle.
Number: the loose share = bright pixels (grey >= 170, 320 x 180) that do not touch the biggest bright area / all bright pixels, median
over those of 12 frames that show the star (>= 3000 bright pixels; the rays are random per shot). Without the fixes 46 / 49 / 58 / 65 / 79 %
(five runs), with them 2 / 2 / 2 / 7 / 17 %, LP1 1 % (its one picture, f4431). NOT usable: the loose pixels alone (mean or median of all 12
frames): a run without the fix gave 270 and one 407, below the 800 first used as the limit, because dark frames count as good ones.
Data: lp1_demo.py build / lp1_demo_fx.py / lp1_demo.py build for d22x00 and d22x02."""
import statistics
import time

NAME = "muzzle flashes: the star's rays and the VS gun's flame start at the muzzle (d22x00, d22x02)"
NEEDS = "lp1 223"
TAGS = ("cine16", "cine9", "demo")
XFAIL = None


def _detached(path, box=(.3, .05, 1, 1), lim=170, w=320):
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
    on = {(x, y) for x in range(int(box[0] * im.width), int(box[2] * im.width))
          for y in range(int(box[1] * im.height), int(box[3] * im.height)) if px[x, y] >= lim}
    areas = []
    while on:
        todo, n = [on.pop()], 0
        while todo:
            x, y = todo.pop()
            n += 1
            for q in [(x + i, y + j) for i in (-1, 0, 1) for j in (-1, 0, 1)]:
                if q in on:
                    on.remove(q)
                    todo.append(q)
        areas.append(n)
    areas.sort(reverse=True)
    return (areas[0], sum(areas[1:])) if areas else (0, 0)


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
    res = []
    for f in range(4436, 4448):
        _on_to(s, f)
        res.append(_detached(s.shot()))
    star = [r[1] / sum(r) for r in res if sum(r) >= 3000]
    s.number("star_frames", len(star))
    s.check("the star shows in at least 2 of 12 frames", len(star) >= 2, res=res)
    loose = 100 * statistics.median(star) if star else 100.0
    s.number("loose_share", loose)
    s.check("the rays hang together with the flash: loose share <= 25 % (LP1 1, before 46 .. 79)", loose <= 25, share=round(loose, 1))
