"""Turbo3 2026-12-23: reeling in the wire while hanging on it (act (0, 0x2C), 0x00C5E160): the wire (+0x1800) gets 1 cm shorter per call, 6 with ground
below. 180 cm in half a second at 60 fps, 720 at 240 without the fix. The act is held by hand."""
import math
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from _fpssafe import DT, Raw, compare  # noqa: E402

NAME = "FpsSafe: the wire reels in as fast at 240 fps as at 60"
NEEDS = None
TAGS = ("fpssafe", "player", "s223")
XFAIL = None


def run(s):
    s.warp("lp1 223")
    r = Raw(s)
    s.sleep(3)
    r.pause()
    a = r.me()

    def reel(fps):
        r.setact(a, 0, 0x2C, 1)
        r.wr(a + 0x1800, 2000.0)
        for _ in range(fps // 2):
            r.setact(a, 0, 0x2C, 1)
            r.step(fps)
        d = 2000 - r.rd(a + 0x1800)
        r.setact(a, 0, 0, 0)
        r.step(fps, fps // 4)
        return d
    compare(s, r, "reel_cm", "cm in 0.5 s", reel, off=3)
