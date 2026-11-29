"""Roll 2026-11-28: the same checks as roll_feel_lp2.py on an LP1 stage (s104 start, flat), plus the double roll:
a swap pressed between two chained rolls ([Rules] DoubleRoll) waits for the second roll's end. Helpers: _roll.py."""
import os
import sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _roll as R  # noqa: E402

NAME = "roll: swap held until the (double) roll ends, crouch key from crouch (LP1 s104)"
NEEDS = "lp1 104"
TAGS = ("roll", "feel")
XFAIL = None
START = (1849.5, -17447.2, 7404.7)  # s104 start, flat (move_run.py)


def run(s):
    R.setup(s)
    home = START
    R.find_line(s, home)
    R.leg_roll_swap(s, home, R.GUN, tag="gun: ")
    R.leg_roll_swap(s, home, R.GUN, double=True, tag="double roll: ")
    R.leg_roll_swap(s, home, R.TENG, tag="T-ENG: ")
    R.leg_roll_swap(s, home, R.TENG, tag="T-ENG back: ")
    R.leg_roll_during_swap(s, home, tag="reverse: ")
    R.leg_crouch(s, home, tag="crouch: ")
