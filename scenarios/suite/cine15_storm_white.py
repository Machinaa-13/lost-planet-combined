r"""Cine14 2026-12-24 (parity m01-CS09): d22x02's snow storm is LP1's white, not dark grey. Three causes: LP1's own bloom
(threshold 0, offset 20, colour 2) was only drawn in d22x00 / d70000; LP2 bakes the outdoor set s221 1.2 x too bright and
without LP1's occlusion maps (white snow ground under that bloom); the storm's fog colour was halved (x 1.5 now, FITTED).
Checks, mean grey of a box at 1600 x 900 (LP1 / before): f2061 sky left of the VS 229 / 123, f2895 sky 203 / 112, f3291 the
whole picture, only snow clouds, 209 / 137; upper limits so the ground does not burn out: f2498 snow beside the VS 105 / 132.
Clouds are random per play (about 5 levels). Data: lp1_demo.py, lp1_demo_fog.py, lp1_demo_post.py (d22x02)."""
import time

NAME = "d22x02: the snow storm is LP1's white (f2061, f2895, f3291), its ground is not burnt out"
NEEDS = "lp1 223"
TAGS = ("cine15", "demo", "look")
XFAIL = None
# frame: (box at 1600 x 900, lowest, highest, LP1, before)
BOXES = {2061: ((0, 60, 480, 480), 160, 245, 229, 123), 2498: ((900, 300, 1600, 800), 90, 160, 105, 132),
         2895: ((0, 60, 1600, 620), 165, 225, 203, 112), 3291: ((0, 60, 1600, 840), 180, 225, 209, 137)}


def _mean(path, box):
    from PIL import Image, ImageStat
    for k in range(40):   # the door writes the shot after its reply
        try:
            im = Image.open(path).convert("L")
            w = im.height * 16 // 9   # the 16:9 middle
            x0 = (im.width - w) // 2
            return ImageStat.Stat(im.crop((x0, 0, x0 + w, im.height)).resize((1600, 900)).crop(box)).mean[0]
        except Exception:
            if k == 39:
                raise
            time.sleep(0.1)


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
    for f, (box, lo, hi, lp1, was) in sorted(BOXES.items()):
        fr = _on_to(s, f)
        p = s.shot()
        v = _mean(p, box)
        s.number("f%d" % f, v, " (LP1 %d, before %d)" % (lp1, was))
        s.check("f%d: brightness between %d and %d (LP1 %d, before %d)" % (f, lo, hi, lp1, was), lo <= v <= hi, mean=v, frame=fr, file=p)
