"""Diff1 2026-12-10 (P9): Missions 0 / 1 on Extreme as LP1 (level 3): s104 / s111 difficulty sets, enemy senses, enemy
shell aim threshold, your damage from the mound uAk00. Checks and LP1 numbers: _diff1.py. Ends with the difficulty back,
your life 100 / 100, god / notarget off, party on."""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _diff1 as D  # noqa: E402

NAME = "LP1 stages on Extreme = LP1 level 3 (sets, senses, aim, damage taken)"
NEEDS = None
TAGS = ("lp1", "mission", "s104", "s111", "difficulty")
XFAIL = None


def run(s):
    D.run_level(s, 3)
