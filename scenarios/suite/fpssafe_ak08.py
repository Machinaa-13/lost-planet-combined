"""Turbo3 2026-12-23: uAk08's turn during its tackle (act (2, 0), 0x00A217C0): at most 6 degrees per call.
360 degrees/s at 60 fps, 1440 at 240 without the fix."""
import math
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from _fpssafe import DT, Raw, compare  # noqa: E402

NAME = "FpsSafe: uAk08's tackle turns as fast at 240 fps as at 60"
NEEDS = None
TAGS = ("fpssafe", "akrid", "s205")
XFAIL = None


def run(s):
    s.warp("lp1 205")
    r = Raw(s)
    a = r.spawn("uAk08")
    r.pause()
    base, want = r.pos(a), math.radians(170)

    def turn(fps):
        r.put(a, base)
        r.setact(a, 2, 0, 1)
        r.put(a, (0, 0, 1), at=0x23E0)       # the way it flies now
        n = deg = 0
        while n < fps * 2 and deg < 160:
            r.put(a, (math.sin(want), 0, math.cos(want)), at=0x2510)   # the way it wants to go
            r.step(fps)
            n += 1
            deg = abs(math.degrees(math.atan2(r.rd(a + 0x23E0), r.rd(a + 0x23E8))))
        return deg * fps / n
    compare(s, r, "turn_deg_s", "degrees/s", turn, off=3)
