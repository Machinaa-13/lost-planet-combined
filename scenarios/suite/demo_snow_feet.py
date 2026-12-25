r"""Doors1 2026-12-24 (Cine14's list of what is still obvious, number 6; parity m01-CS38): the snow at the feet in d22x06.
LP1: the men's prints are pale rings with relief, the VS leaves white churned craters where it stepped. Ours: prints near black, no
crater (it hung under the foot and walked off with it), thin grey dust.
Causes: LP1's model effects carry their own light group (element +0xAA; ours had one no cut-scene light has), LP1's actor emitters
leave an effect in the world unless mPosType is 1 (LP2 mParentConstType 2; ours followed the joint), and the _TM map was off.
Checks, as ratios against the snow / the VS's shadow in the same picture (snowflakes and dust are random, exposure is another row):
the prints' dark part and light edge at f196, the front crater's rim at f338. Limits set from LP1's picture before the final runs.
Data: lp1_demo_fx.py d22x06, lp1_demo.py build d22x06."""
import os
import sys

NAME = "d22x06: pale footprints and the VS's crater in the snow, as LP1"
NEEDS = "lp1 223"
TAGS = ("cine9", "demo", "snowfeet")
XFAIL = None

# boxes as parts of the picture; LP1's true frames (its pictures 196 and 338: cine15's times.json)
PRINTS, SNOW = (.525, .72, .570, .85), (.44, .72, .50, .85)      # f206.5: the second man's near prints, clean snow beside them
RIM, SHADOW = (.215, .905, .29, .97), (.45, .90, .60, .98)       # f352: rim of the crater before the VS, the VS's shadow


def _at(im, box, *parts):
    v = sorted(im.crop((int(box[0] * 1280), int(box[1] * 720), int(box[2] * 1280), int(box[3] * 720))).convert("L").getdata())
    return [float(v[min(len(v) - 1, int(len(v) * p))]) for p in parts]


def run(s):
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    import _guard as G
    import demo_post_filters as P
    s.warp("lp1 223")
    s.write("shot.hideParty", 1)
    s.cleanups.append(lambda: (s.call("time", "resume"), s.call("time", "scale", 1), s.call("mission", "demo", "skip")))
    fr = P._play_to(s, "d22x06", 206)
    f = s.shot()
    im = G.picture(f)
    snow = max(1.0, _at(im, SNOW, .5)[0])
    dark, light = [v / snow for v in _at(im, PRINTS, .10, .95)]
    s.number("f206_print_dark", round(dark, 2), " (LP1 0.94, before 0.39)")
    s.number("f206_print_light", round(light, 2), " (LP1 1.07, before 1.01)")
    s.check("f206: the prints' dark part is near the snow's level (0.75 to 1.1)", 0.75 <= dark <= 1.1, value=dark, frame=fr, file=f)
    s.check("f206: the prints are not burnt out (light edge at most 1.2 x the snow)", light <= 1.2, value=light, file=f)
    s.call("time", "resume")
    fr = P._on_to(s, 352)
    f = s.shot()
    im = G.picture(f)
    rim = _at(im, RIM, .5)[0] / max(1.0, _at(im, SHADOW, .5)[0])
    s.number("f352_crater_rim", round(rim, 2), " x the shadow (LP1 1.44, before 0.97)")
    s.check("f352: the crater the VS left lies in front of it (1.15 to 1.8)", 1.15 <= rim <= 1.8, value=rim, frame=fr, file=f)
    s.call("time", "resume")
