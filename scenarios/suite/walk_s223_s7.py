r"""Dead3 2026-12-10: s223's walkway and stairs at s7 (south of the Green Eye's corridor), on foot with the walker.
A "floor hole" was reported at (9400..10200, y ~380, z -60641) (Dead2, round 3): not one. LP1's own walk collision
(ataris223, 3422 faces) has no floor there either: the corridor floor (y 72) ends at the wall z -60460, the walkway at
y 888 runs x 10000..11400 (z -60550..-60700) and the stairs climb west to y 1226 at x 9400; the space under them is
open. Our converted ataris223.sbc has the same heights on a 50 cm grid over x 9000..11600, z -61000..-60000 (0 of
1040 points differ; work\scratch\dead3\hole4.py). The "LP1 stands at y 365" reading came from the LP1 tour's s7
teleport (9500, 930, -60625): 240 cm under the stair surface (1169 there), so LP1's player dropped into that space.
Legs (work\lp1ref\routes\s223.json): 30 h10 -> h17 (up to the walkway), 31 h17 -> s7 (the stairs), 32 s7 -> h24,
33 on. Checks: each leg reached on foot without a fall, where LP1's baseline reaches it (else recorded only)."""
import os
import sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from _walk import walk_legs  # noqa: E402

NAME = "walk: s223 walkway and stairs at s7 (no floor hole; same walk collision as LP1)"
NEEDS = "lp1 223"
TAGS = ("walk_s223_s7",)
XFAIL = None
LEGS = ("30-33",)


def run(s):
    walk_legs(s, "s223", LEGS)
