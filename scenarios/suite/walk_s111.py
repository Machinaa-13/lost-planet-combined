"""Ledge (2026-11-24, notes\\walk-report.md): walk, don't teleport, in s111 (the hive): the two trouble spots (hive
entrance to the nests, nests to the boss hall) plus the first legs of the mission route, on foot with
work\\lp1ref\\walk.py's walker. Checks per leg: reached, no fall, and not slower than real LP1 on the same leg
(work\\lp1ref\\routes\\s111.lp1.json, from `walk.py baseline s111`) by more than 25 % + 2 s. Legs LP1 doesn't finish
either are recorded only. Opt-in (long): `run.py ... --tags walk` / gate `--scenarios walk`."""
import os
import sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from _walk import walk_legs  # noqa: E402

NAME = "walk: s111 hive spots + first route legs on foot (vs LP1's times)"
NEEDS = "lp1 111"
TAGS = ("walk", "lp1", "collision")
OPT_IN = True
LEGS = ("spots", "0-2")


def run(s):
    walk_legs(s, "s111", LEGS)
