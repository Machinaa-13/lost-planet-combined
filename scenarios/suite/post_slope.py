"""Post (2026-11-05): standing still creeps downhill on LP1 slopes (s104 post 0, ~25 deg: 5.8-7.4 cm/s idle), the
reason Chris's data post activation slid out of range. Open (cScrAdj ground hold): a known failure."""
import math, time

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
