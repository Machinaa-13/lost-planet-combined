"""Turbo3 2026-12-23: uAk62 (LP2 4-09): its wait timer (unit +0x18FC, 0x00961AF0) loses 1 per call: 60 per second at 60 fps, 240 at 240
without the fix (its 10 s wait lasts 2.5 s)."""
import math
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from _fpssafe import DT, Raw, compare  # noqa: E402

NAME = "FpsSafe: uAk62's timer runs as fast at 240 fps as at 60"
NEEDS = None
TAGS = ("fpssafe", "akrid", "lp2")
XFAIL = None


def run(s):
    s.warp("lp2 4 9")
    r = Raw(s)
    a = r.spawn("uAk62", settle=3)
    r.pause()

    def lost(fps):
        r.wr(a + 0xD80, int(r.rd(a + 0xD80, "u32")) | 0x20000, "u32")
        r.wr(a + 0x18FC, 1000.0)
        r.step(fps, fps)
        return 1000 - r.rd(a + 0x18FC)
    lost(60)
    compare(s, r, "timer_per_s", "units per second", lost, off=3)
