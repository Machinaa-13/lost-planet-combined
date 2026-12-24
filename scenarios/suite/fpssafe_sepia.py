"""Turbo3 2026-12-23: the Sepia's pull towards the surface it walks on (uAk0B 0x00A3A2B0): dir x (3.5 x dt + 1) per call, so 165 cm/s at
60 fps and 345 at 240 without the fix. Same place and wake-up as s104_sepia_lp1_ai."""
import math
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from _fpssafe import DT, Raw, compare  # noqa: E402

NAME = "FpsSafe: Sepias are pulled to walls as fast at 240 fps as at 60"
NEEDS = None
TAGS = ("fpssafe", "akrid", "sepia", "s104")
XFAIL = None


import glob
import json
import os
import struct
import time


def run(s):
    s.warp("lp1 104")
    r = Raw(s)
    s.teleport(-5746.6, -17934.7, 2156.0, settle=0)   # wakes group 5
    s.sleep(2)
    s.teleport(-9800.0, -18275.0, 400.0, settle=0)
    s.sleep(3)
    r.pause()
    d = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "game", s.copy, "door-watch")

    def pull(fps):
        """mean speed of the calls in up to 40 game seconds (stops at 30 calls)"""
        for _ in range(5):
            t = time.time()
            w = s.ok("watch", "0x00A3A2B0", "120", this=64, nargs=1, max=20000, wait=0)
            r.step(fps, 8 * fps)
            s.ok("watch-stop", w["watch_id"])
            time.sleep(0.8)
            r.step(fps)
            f = [x for x in glob.glob(os.path.join(d, "00A3A2B0*.jsonl")) if os.path.getmtime(x) >= t - 1]
            v = []
            for line in open(max(f, key=os.path.getmtime)) if f else []:
                x = json.loads(line)
                if x.get("this_before") and x.get("this_after"):
                    p, q = (struct.unpack_from("<3f", bytes.fromhex(x[k]), 0x30) for k in ("this_before", "this_after"))
                    v.append(math.dist(p, q) * fps)
            if len(v) >= 30:
                break
        return sum(v) / len(v) if v else 0.0
    compare(s, r, "pull_cm_s", "cm/s", pull, off=1.8)
