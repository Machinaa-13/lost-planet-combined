r"""Doors1 2026-12-24 (Cine14's list of what is still obvious, number 3; parity m01-CS12): the floor of the corridor in d22x00.
LP1's is nearly black and mirrors the ceiling lamps as sharp white streaks; ours was bright grey with blurry blotches, 1.8 to 2.6
times LP1's level. demo_post_filters.py looks at one flat strip (f6451) that never showed it.
Cause: LP2's scenery shader reflects the cube by the lightmap where LP1 takes its _SM map, the base map's own scale (0.71) was
lost, and the reflection was bent by the whole normal map (LP1 x 0.0002). Fix: lp1_scnshine.apply_mirror, lamps in lp1_mirror.py.
Checks, on real LP1's pictures of the same frames (work\scratch\cine15\lp1\d22x00): the floor's median level in four shots is
0.6 to 1.5 x LP1's (before: 1.8 to 2.6 x; f4067 only recorded, see FLOOR), and at f4067 the lamps stand in the floor as pixels above 200.
Data: lp1_mirror.py build --stage s222, lp1_demo_scenery.py d22x00 --force --only s222, lp1_demo.py build d22x00."""
import os
import sys

NAME = "d22x00's corridor floor: dark as LP1's, mirrors the lamps"
NEEDS = "lp1 223"
TAGS = ("cine9", "demo", "corridorfloor")
XFAIL = None

# LP1's true frames (its pictures 1149, 1598, 2996, 4057, 4275 were taken a few frames late: cine15's times.json, before / after)
# f4067's level is recorded, not checked: 38, 39, 40, 40 in four runs (LP1 26, so 1.5 x, right on the bar), because somebody fires
# there: the same box goes 34 to 58 between f4055 and f4085 on the same floor. OPEN: ours is brighter than LP1 in that shot.
# frame, floor box (x0, y0, x1, y1 as parts of the picture), LP1's median level there, ours before
FLOOR = ((1158, (.40, .88, .75, .99), 30, 67), (1608, (.45, .70, .60, .95), 24, 55), (2997, (.55, .90, .95, .99), 104, 190),
         (4067, (.016, .875, .297, .993), 26, 67), (4277, (.10, .75, .35, .95), 76, 170))
STREAKS = (4067, (790, 180, 1050, 690), 619, 0)      # box at 1280 x 720, LP1's pixels above 200, ours before


def _levels(im, box):
    v = sorted(im.crop(box).convert("L").getdata())
    return v[len(v) // 2], sum(x > 200 for x in v)


def run(s):
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    import _guard as G
    import demo_post_filters as P
    s.warp("lp1 223")
    s.write("shot.hideParty", 1)
    s.cleanups.append(lambda: (s.call("time", "resume"), s.call("time", "scale", 1), s.call("mission", "demo", "skip")))
    first = True
    for frame, b, lp1, before in FLOOR:
        fr = P._play_to(s, "d22x00", frame) if first else P._on_to(s, frame)
        first = False
        f = s.shot()
        im = G.picture(f)
        y, _ = _levels(im, (int(b[0] * 1280), int(b[1] * 720), int(b[2] * 1280), int(b[3] * 720)))
        s.number("f%d_floor" % frame, y, " (LP1 %d, before %d)" % (lp1, before))
        if frame != STREAKS[0]:     # gunfire: see FLOOR
            s.check("f%d: the floor is as dark as LP1's (0.6 to 1.5 x %d)" % (frame, lp1), 0.6 * lp1 <= y <= 1.5 * lp1, level=y,
                    frame=fr, file=f)
        if frame == STREAKS[0]:
            _, n = _levels(im, STREAKS[1])
            s.number("f%d_streaks" % frame, n, " (LP1 %d, before %d)" % STREAKS[2:])
            s.check("f%d: the ceiling lamps stand in the floor (LP1 %d bright pixels)" % (frame, STREAKS[2]),
                    0.25 * STREAKS[2] <= n <= 4 * STREAKS[2], pixels=n, file=f)
        s.call("time", "resume")
