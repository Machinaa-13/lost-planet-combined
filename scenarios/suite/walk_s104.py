"""Walker (2026-11-08, notes\\walk-report.md): walk, don't teleport. Chris's s104 trouble spots (parking passage and
warehouse doorway behind LP1's VS-only walls, the parking-lot drift to the mound) plus the first legs of the mission
route, on foot with work\\lp1ref\\walk.py's walker (W + steering, stuck = < 50 cm in 3 s after one jump). Checks per
leg: reached, no fall, and not slower than real LP1 on the same leg (work\\lp1ref\\routes\\s104.lp1.json, from
`walk.py baseline s104`) by more than 25 % + 2 s. Opt-in (long): `run.py ... --tags walk` / gate `--scenarios walk`."""
import os
import sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from _walk import walk_legs  # noqa: E402

NAME = "walk: s104 trouble spots + first route legs on foot (vs LP1's times)"
NEEDS = "lp1 104"
TAGS = ("walk", "lp1", "collision")
OPT_IN = True
XFAIL = "Ledge 2026-11-24: leg 2 stalls at an obstacle LP1 jumps over; the walker's jump (dev.keys) goes the wrong way in ours because dev.keys doesn't feed LP2's key-command move vector (cThinkPlayer::vfunc_59 0x00938BC0): a test-input limit, not the game"
LEGS = ("spots", "0-2")


def run(s):
    walk_legs(s, "s104", LEGS)
