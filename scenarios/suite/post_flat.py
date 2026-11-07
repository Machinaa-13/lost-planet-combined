"""Post (2026-11-05): on flat ground (s104 data post 1) standing still doesn't move you (0 drift), and a whole
capture by taps leaves you where you stood."""
import math, os, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _post as P

NAME = "s104 post 1 flat: no drift while activating"
NEEDS = "lp1 104"
TAGS = ("post", "movement")


def run(s):
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    p = P.nearest(s, -12346, -76)  # Post2 2026-11-06: the flat post by position (record order changes between loads)
    pp = P.post_pos(s, p)
    s.teleport(pp[0], pp[1] + 60, pp[2] - 100, settle=2.0)
    a = s.pos()
    s.sleep(3.0)
    b = s.pos()
    s.number("idle_drift", math.dist(a, b) / 3.0, " cm/s")
    s.check("idle drift < 0.5 cm/s", math.dist(a, b) / 3.0 < 0.5, drift=math.dist(a, b))
    took = P.tap(s, 10, 12, until=lambda: P.state(s, p)["dest"] >= 80)
    c = s.pos()
    st = P.state(s, p)
    s.number("tap_capture_s", took, " s")
    s.number("moved_while_activating", math.dist(b, c), " cm")
    s.check("activation started", st["dest"] > 0, **st)
    s.check("moved < 5 cm while tapping", math.dist(b, c) < 5, moved=math.dist(b, c))
