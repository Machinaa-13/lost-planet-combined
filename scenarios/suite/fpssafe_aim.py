"""Turbo3 2026-12-23: how long a soldier needs to bring its aim onto a target (cVirtualCursor::moveCursor 0x00FBF460), 60 against 240 fps.
s223's enemy uHm41 (share 0.5 x skill 50 % per call): 283 ms to close 99 % of the gap at 60 fps, 71 ms at 240 without the fix."""
import math
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from _fpssafe import DT, Raw, compare  # noqa: E402

NAME = "FpsSafe: soldiers aim as fast at 240 fps as at 60"
NEEDS = None
TAGS = ("fpssafe", "ai", "s223")
XFAIL = None


def cursor_of(s, r, unit):
    """the soldier's cVirtualCursor, from a recording of its update 0x00FC05F0 (thiscall cursor, (unit, think))"""
    import glob
    import json
    import os
    import time
    t = time.time()
    w = s.ok("watch", "0x00FC05F0", "60", nargs=2, max=500, wait=0)
    r.step(60, 8)
    s.ok("watch-stop", w["watch_id"])
    time.sleep(0.8)
    r.step(60)
    d = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "game", s.copy, "door-watch")
    f = [x for x in glob.glob(os.path.join(d, "00FC05F0*.jsonl")) if os.path.getmtime(x) >= t - 1]
    for line in open(max(f, key=os.path.getmtime)) if f else []:
        x = json.loads(line)
        if int(x["args"][0], 16) == unit:
            return int(x["ecx"], 16)
    return 0


def run(s):
    s.warp("lp1 223")
    r = Raw(s)
    s.sleep(4)
    r.pause()
    cur = next((c for c in (cursor_of(s, r, u) for u in r.units("uHm41")[:6]) if c), 0)
    if not s.check("an enemy soldier runs the aim code", cur != 0):
        return

    def settle(fps):
        t = [r.rd(cur + o) for o in (0x70, 0x74, 0x78)]
        r.put(cur, (t[0] + 500, t[1], t[2]), at=0x60)
        for n in range(1, fps * 2):
            r.step(fps)
            if math.dist([r.rd(cur + o) for o in (0x60, 0x64, 0x68)], [r.rd(cur + o) for o in (0x70, 0x74, 0x78)]) < 5:
                break
        return 1000.0 * n / fps
    compare(s, r, "aim_99pct_ms", "ms", lambda fps: sorted(settle(fps) for _ in range(3))[1], off=3)
