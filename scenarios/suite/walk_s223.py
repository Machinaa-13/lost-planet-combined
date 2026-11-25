"""Walker (2026-11-08, notes\\walk-report.md): s223's start pit is left only by grappling (the LP1 leader's spot,
foot (17133, 70, -48420) -> wire at the walkway rim), then the walkway to the platform, on foot with
work\\lp1ref\\walk.py's walker (aim yaw + pitch with dev.turn / dev.turnY, rc.press 6). Checks: the grapple lifts you
> half the climb, each leg reached, not slower than real LP1 (routes\\s223.lp1.json) by more than 25 % + 2 s.
Opt-in: `run.py ... --tags walk` / gate `--scenarios walk`."""
import os
import sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from _walk import walk_legs  # noqa: E402

NAME = "walk: s223 start-pit grapple to the walkway and on to the platform (vs LP1's times)"
NEEDS = "lp1 223"
TAGS = ("walk", "lp1", "grapple")
OPT_IN = True
XFAIL = "Ledge 2026-11-24: leg 43 ends behind Wayne's squad: uHm41 soldiers stand at the walkway top (x 17190..17400) and block the walker, LP1's squad stands clear (squad placement, not movement; uphill pace is LP1's now, lp1_move.cpp)"
LEGS = ("spots", "1-3")


def run(s):
    walk_legs(s, "s223", LEGS)
