r"""Foes 2026-12-02 (parity m01-EN02): the Akrid ice death with LP1's arguments (lp1_akdeath.cpp). Real LP1 (game\LP1n,
work\scratch\foes\dongo_lp1_a.json): s223's tutorial Dongo killed 3 s after its wake falls 1.65 s (act (4, 0)), freezes
1.03 s (ice act step 1, 30 frames: LP1 never scales them by the Akrid's size), then holds 15 frames on Mission 0 (LP2
450) before it shatters; the T-ENG hint page pauses the game during that hold in both games.
Ours before: freeze 0.51 s (LP2 multiplies by the Dongo's 0.5 size), hold timer 450."""
import os
import sys
import time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _squad3 as Q  # noqa: E402

NAME = "s223: tutorial Dongo's ice death with LP1's freeze time and Mission 0 hold"
NEEDS = None
TAGS = ("lp1", "s223", "akdeath")
XFAIL = None


def run(s):
    Q.start(s)
    fl = Q.Flags(s)
    Q.walk(s, Q.TO_S1, fl)
    u, t0 = None, time.time()
    while time.time() - t0 < 20 and not u:
        us = s.units("--class", "uAk09", "--raw", "--kind", "all", "--dead")
        u = us[0] if us else None
        s.sleep(0.2)
    s.check("the tutorial Dongo woke", u is not None)
    if not u:
        return
    a = u["addr"]
    s.sleep(3)
    s.ok("mission", "kill", "20")
    rows, last, tk, timer2 = [], None, time.time(), None
    while time.time() - tk < 12:
        w = s.read("@0x%X:u32" % (int(a, 16) + 0x18)) or 0
        k = ((w >> 8) & 0xFF, (w >> 16) & 0xFF, (w >> 24) & 0xFF)
        if k != last:
            rows.append((round(time.time() - tk, 2),) + k)
            last = k
        if k == (4, 0x16, 2) and timer2 is None:
            timer2 = s.read("@%s:uCharacter.mFTimer0" % a)
        if k == (4, 0x16, 2) and timer2 is not None:
            break
        s.sleep(0.03)
    s.log("    acts: " + ", ".join("%.2f (%d, 0x%02X) %d" % r for r in rows))
    at = {(m, ac, st): t for t, m, ac, st in rows}
    f1, f2 = at.get((4, 0x16, 1)), at.get((4, 0x16, 2))
    if f1 is not None and f2 is not None:
        s.number("freeze", f2 - f1, " s (LP1 1.03)")
    s.check("freeze 0.85..1.25 s (LP1 30 frames, not scaled by size)", f1 is not None and f2 is not None and 0.85 <= f2 - f1 <= 1.25,
            f1=f1, f2=f2)
    s.check("Mission 0 hold timer <= 15 frames (LP1; LP2 450)", timer2 is not None and timer2 <= 15.01, timer2=timer2)
