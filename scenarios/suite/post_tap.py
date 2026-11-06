"""Post (2026-11-05): tapping Q at 10 Hz captures the dev room's data post in ~7.8 s (4 Hz 8.6 s)."""
import os, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _post as P

NAME = "data post: 10 Hz taps capture"
NEEDS = "dev"
TAGS = ("post", "input", "quick")


def run(s):
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    s.warp("dev")  # a fresh room = a fresh post
    p = P.rec(s, 0)
    pp = P.post_pos(s, p)
    s.teleport(pp[0], pp[1], pp[2] - 100, settle=1.0)  # 1 m south of it
    s.check("post starts free", P.state(s, p)["owner"] == -1, **P.state(s, p))
    t0 = time.time()
    took = P.tap(s, 10, 14, until=lambda: P.state(s, p)["dest"] >= 80)
    st = P.state(s, p)
    s.number("capture_s", took, " s")
    s.check("captured", st["dest"] >= 80 and st["owner"] != -1, **st)
    s.check("in time (Post: 7.8 s at 10 Hz)", took < 9.5, took=took, want="< 9.5 s")
    s.write("dev.keys", 0, undo=False)
