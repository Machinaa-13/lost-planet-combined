"""Turbo3 2026-12-23: uVs42's falling bomblets (uShell11::stepFall 0x00E16210): speed y -4.2 per call. 20 m in 2.5 s at 60 fps, in 0.8 s at 240
without the fix. The fall starts over every 5 time units (0x00E154B0), a timer that rounds up to whole frames: that stays,
so 240 fps with the fix is up to 20 % slower (2.96 s), hence the wider bar."""
import math
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from _fpssafe import DT, Raw, compare  # noqa: E402

NAME = "FpsSafe: uVs42's bomblets fall about as fast at 240 fps as at 60"
NEEDS = None
TAGS = ("fpssafe", "vs", "s622")
XFAIL = None


def run(s):
    s.warp("lp1 622")
    r = Raw(s)
    vs = r.spawn("uVs42", settle=3)
    r.pause()
    base = r.pos(vs)

    def fall(fps):
        old = set(r.units("uShell11"))
        r.wr(vs + 0x1643, 0x80, "u8")        # mShotReq: fire
        r.step(240, 3)
        new = [x for x in r.units("uShell11") if x not in old]
        if not new:
            return 0.0
        b = new[-1]
        r.put(b, (base[0], base[1] + 6000, base[2]))
        r.put(b, (0, 0, 0), at=0xC30)
        r.wr(b + 0x1434, base[1] + 1000)     # ground height
        r.wr(b + 0x1A, 1, "u8")
        r.wr(b + 0x1B, 0, "u8")
        r.step(fps)
        y0, n = r.pos(b)[1], 0
        while n < fps * 5 and y0 - r.pos(b)[1] < 2000:
            r.step(fps)
            n += 1
        return 1000.0 * n / fps
    compare(s, r, "fall_20m_ms", "ms", fall, off=2.5, tol=0.22)
