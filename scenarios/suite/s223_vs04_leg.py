r"""Squad7 2026-11-28 (parity s223-SQ02 / SQ03, VsMove2's uVs04 leg): the squad uVs04's 13/21 leg as LP1's.
Real LP1 (Squad5's LP1i, work\scratch\squad5\lp1_vsdrop.jsonl: stand in the bay, set 13/21): it walks straight north
from (694, 2198, -54210) at ~150 cm/s, x within 678..712, walks off the bay's 4.76 m drop at z ~-53660 3.9 s in, lands
on the 1722 platform and stops at (689, 1722, -53411) 5.3 s after 13/21. Ours before: west along the bay edge to the
ramp at x ~236 (its walk path knows no way down the drop)."""
NAME = "s223 squad uVs04: LP1's straight 13/21 walk off the bay drop to (689, 1722, -53411)"
NEEDS = None
TAGS = ("lp1", "s223", "squad7", "squadvs")
XFAIL = None

import math
import os
import sys
import time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _squad3 as Q  # noqa: E402

LP1_END = (689, 1722, -53411)


def run(s):
    Q.start(s)
    s.teleport(900, 2230, -55400, settle=2.0)   # the VS bay, as Squad5's LP1 run
    s.ok("mission", "flag", "13", "21", "1")
    t0 = time.time()
    track = []
    while time.time() - t0 < 10.0:
        for m in Q.squad(s).get("members", []):
            if m.get("id") == 7 and m.get("pos"):
                track.append((time.time() - t0, m["pos"]))
        s.sleep(0.1)
    s.check("uVs04 seen", len(track) > 10, n=len(track))
    if len(track) < 10:
        return
    minx = min(p[0] for _, p in track)
    maxx = max(p[0] for _, p in track)
    end = track[-1][1]
    drop = next((t for t, p in track if p[1] < 2100), None)
    stop = next((t for t, p in track if math.dist(p, end) < 15), None)
    s.number("x_min", minx, " cm")
    s.number("x_max", maxx, " cm")
    s.number("end_off_lp1", round(math.dist(end, LP1_END)), " cm")
    s.number("off_the_drop_after", round(drop, 1) if drop else -1, " s")
    s.number("stopped_after", round(stop, 1) if stop else -1, " s")
    s.check("walks straight north (x 600..780 all the way; before: west to x ~236)", minx > 600 and maxx < 780, minx=minx, maxx=maxx)
    s.check("ends within 1 m of LP1's stop (689, 1722, -53411)", math.dist(end, LP1_END) < 100, end=end)
    s.check("off the drop 3.2..4.8 s after 13/21 (LP1 3.9-4.4 s)", drop is not None and 3.2 <= drop <= 4.8, drop=drop)
    s.check("stopped 4.6..6.6 s after 13/21 (LP1 5.3 s)", stop is not None and 4.6 <= stop <= 6.6, stop=stop)
