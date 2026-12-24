"""Turbo3 2026-12-23: uAk05's flinch slide (act (3, 0), 0x00A149A0): speed 20, x 0.95 per call. 190 cm at 60 fps, 48 cm at 240 without the fix.
The start speed is written by hand (the game sets it on hits from some directions only); the braking is the game's."""
import math
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from _fpssafe import DT, Raw, compare  # noqa: E402

NAME = "FpsSafe: uAk05 slides as far at 240 fps as at 60 when it flinches"
NEEDS = None
TAGS = ("fpssafe", "akrid", "s204")
XFAIL = None


def run(s):
    s.warp("lp1 204")
    r = Raw(s)
    a = r.spawn("uAk05")
    r.pause()

    def slide(fps):
        r.setact(a, 3, 0, 0)
        r.step(fps)
        r.put(a, (20, 0, 0), at=0xC30)
        total = 0.0
        for _ in range(fps * 2):
            if r.act(a) != (3, 0, 1):
                break
            total += r.rd(a + 0xC30) * DT[fps]
            r.step(fps)
        return total
    compare(s, r, "slide_cm", "cm", slide, off=3)
