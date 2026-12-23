"""Look8 (2026-12-22): the known gap of s104_snow_shade.py. The car's shadow on s104's snow should be closer to LP1's share of
the light with LP1's rule than without it. It isn't: 0.75 with, 0.42 without, LP1 0.58 (medians of 12 pictures). Same check
and bar as the first version of s104_snow_shade.py, where it failed. notes\\lp1-rules\\look.md 4, row s104-VI27."""
import os
import sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import s104_snow_shade as base  # noqa: E402
NAME = "s104 snow: the car's shadow is closer to LP1's with LP1's rule"
NEEDS = None
TAGS = ("lp1", "render", "look", "snowshade")
XFAIL = "GAP s104-VI27: ours is too light (0.75 of the sunlit snow, LP1 0.58), LP2's was as far too dark (0.42)"


def run(s):
    base.run(s, {"car": base.VIEWS["car"]}, ("car",))
