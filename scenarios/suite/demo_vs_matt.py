r"""Doors1 2026-12-24 (Cine14's list of what is still obvious, number 7): the VS armour in the cut-scenes is matt, not wet foil.
d22x00 at 201 s and d22x06 at 17 s: LP2 reflected the borrowed area's cube (a bright room with hard edges) in the plates, crumpled
by the normal map. Now these scenes' VSs carry one even cube at LP1's level (lp1_demo.py VS_CUBE).
Checks, on real LP1's pictures of the same frames (work\scratch\cine15\lp1): the plates' median level is 0.5 to 1.75 x LP1's
(before: 1.7 to 4.3 x), and the knee's brightest 2 % at d22x06 f500 is not white (LP1 84, before 255).
In play the VSs have had their own even cube since 2026-11-26 (lp1_vs08.py): not checked here.
Data: lp1_demo.py build d22x00, lp1_demo.py build d22x06."""
import os
import sys

NAME = "VS armour in d22x00 / d22x06: matt like LP1's"
NEEDS = "lp1 223"
TAGS = ("cine9", "demo", "vsmatt")
XFAIL = None

# scene, LP1's true frame (its pictures 6045 and 500: cine15's times.json), name, box at 1280 x 720, LP1's median, ours before
PLATES = (("d22x00", 6057, "plate, low", (180, 330, 310, 420), 53, 179), ("d22x00", 6057, "plate, right", (210, 240, 300, 330), 111, 250),
          ("d22x06", 501, "knee", (860, 420, 980, 560), 23, 99))
KNEE_P98 = 170      # LP1 84, before 255


def run(s):
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    import _guard as G
    import demo_post_filters as P
    s.warp("lp1 223")
    s.write("shot.hideParty", 1)
    s.cleanups.append(lambda: (s.call("time", "resume"), s.call("time", "scale", 1), s.call("mission", "demo", "skip")))
    done, im = None, None
    for scene, frame, name, box, lp1, before in PLATES:
        if done != (scene, frame):
            if done:
                s.call("time", "resume")
                s.call("mission", "demo", "skip")
            fr = P._play_to(s, scene, frame)
            f = s.shot()
            im, done = G.picture(f), (scene, frame)
        v = sorted(im.crop(box).convert("L").getdata())
        med, p98 = v[len(v) // 2], v[int(len(v) * 0.98)]
        s.number("%s_f%d_%s" % (scene, frame, name.replace(", ", "_")), med, " (LP1 %d, before %d)" % (lp1, before))
        s.check("%s f%d %s: LP1's level (0.5 to 1.75 x %d)" % (scene, frame, name, lp1), 0.5 * lp1 <= med <= 1.75 * lp1, level=med,
                brightest=p98, frame=fr, file=f)
        if name == "knee":
            s.check("d22x06 f501 knee: no white glare (LP1 84, before 255)", p98 <= KNEE_P98, brightest=p98, file=f)
