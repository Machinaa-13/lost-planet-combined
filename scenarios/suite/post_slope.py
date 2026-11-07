"""Post (2026-11-05): standing still creeps downhill on LP1 slopes (s104's sloped post at (-10871, -18375), ~25 deg:
5.8-7.4 cm/s idle); an 8 s activation from the downhill side slid out of range (stopped at 64/80 after 41 cm): Chris's
"sometimes on an incline you start to slide when you are doing a data post".
Post2 (2026-11-06): [Feel] DataPostStandFirm=1 (feel/datapost.cpp) holds your x / z through the activation: a whole
capture from the downhill side moves you < 2 cm. The idle creep itself (everywhere on slopes, not data-post specific)
is only recorded here as a number (idle_creep), not checked: a separate finding."""
import math, os, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _post as P

NAME = "s104 post 0 slope: no idle creep"
NEEDS = "lp1 104"
TAGS = ("post", "movement", "collision")
XFAIL = "idle creep on slopes (Post: 5.8-7.4 cm/s; cScrAdj ground hold not looked at yet)"


def run(s):
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    s.teleport(-10871, -16198 + 60, -18375, settle=2.0)
    a = s.pos()
    s.sleep(4.0)
    b = s.pos()
    v = math.dist(a, b) / 4.0
    s.number("idle_creep", v, " cm/s")
    s.check("idle creep < 1 cm/s", v < 1.0, creep=v, dy=b[1] - a[1])
