r"""Cine14 2026-12-24 (parity m01-CS09): d22x02's snow storm is LP1's white, not dark grey. Three causes: LP1's own bloom
(threshold 0, offset 20, colour 2) was only drawn in d22x00 / d70000; LP2 bakes the outdoor set s221 1.2 x too bright and
without LP1's occlusion maps (white snow ground under that bloom); the storm's fog colour was halved (x 1.5 now, FITTED).
Checks: mean grey of a box at 1600 x 900, the median of 3 to 6 frames per shot, because the clouds are random (single frames at f2498:
127 to 191 with everything the same; also in LP1: 105 and 138 in its two pictures of that shot). Measured medians, 6 plays:
              now         storm dark (before, one frame)   too white (fog x 2)   old burnt ground (3 plays)   LP1
  f2061       187 .. 206  123                              203 .. 225            197 .. 208                   229, 202
  f2498       142 .. 165  132                              153 .. 160            169 .. 178                   105, 138
  f2895       181 .. 198  112                              231 .. 243            184 .. 190                   203, 199
  f3291       210 .. 217  137                              233 .. 249            205 .. 219                   209, 192
So too white goes red at f2895 and f3291, too dark at f2061, f2895 and f3291, the burnt ground at f2045 alone (now 191 .. 206, burnt
236 .. 242).
f2498 is a known GAP: this one shot is lighter than LP1. It tells none of these states apart: a rough guard only, limits from LP1's
darker picture to just above the burnt ground; a weaker fog does not help there
(fog x 1.26: 157, but f2895 falls to 165). Not left over from other stages either: 5 plays after loading s104, s111, s223 = 127 .. 178,
6 without = 160 .. 181, first play of a fresh game 167 (single frames).
Data: lp1_demo.py, lp1_demo_fog.py, lp1_demo_post.py (d22x02)."""
import statistics
import time

NAME = "d22x02: the snow storm is LP1's white (f2061, f2895, f3291), its ground is not burnt out (f2045)"
NEEDS = "lp1 223"
TAGS = ("cine15", "demo", "look")
XFAIL = None
# shot: (box at 1600 x 900, frames, lowest, highest, LP1's pictures of the shot, before the fix (one frame))
SHOTS = {
    "f2061": ((0, 60, 480, 480), (2045, 2061, 2077), 165, 225, "229, 202", 123),
    "f2498": ((900, 300, 1600, 800), (2498, 2515, 2530, 2545, 2560, 2577), 105, 185, "105, 138", 132),
    "f2895": ((0, 60, 1600, 620), (2880, 2895, 2910), 165, 215, "203, 199", 112),
    "f3291": ((0, 60, 1600, 840), (3275, 3283, 3291), 180, 225, "209, 192", 137)}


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
    for name, (box, frames, lo, hi, lp1, was) in SHOTS.items():
        v = []
        for f in frames:
            _on_to(s, f)
            p = s.shot()
            v.append(_mean(p, box))
            if f == 2045:
                s.number("f2045", v[-1])
                s.check("f2045: the snow is not burnt out: <= 220 (now 191 .. 206, before 236 .. 242)", v[-1] <= 220, mean=round(v[-1], 1))
        m = statistics.median(v)
        s.number(name, m, " (LP1 %s, before %d)" % (lp1, was))
        s.check("%s: brightness, median of %d frames, between %d and %d (LP1 %s, before %d)" % (name, len(v), lo, hi, lp1, was),
                lo <= m <= hi, median=round(m, 1), frames=[round(x) for x in v], last=p)
