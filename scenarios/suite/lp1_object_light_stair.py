"""Doors1 2026-12-22 (s223-OB17): the red of the NEVEC logo on s223's stair-top door against LP1's. Split from
lp1_object_light.py so its limit stays 60 % while that one checks the rest strictly. Not the lamp behind the door (off / x2
changes nothing on its front) and not a shadow light (none there)."""
import importlib.util
import os

NAME = "LP1's light: the stair-top door's red logo"
NEEDS = None
TAGS = ("lp1", "s223", "look", "objlight")
XFAIL = None   # was 37.5 of 77 (49 %) until LP1's scenery sun kept its light in LP2's cast shadow (2026-12-23): 48.5


def run(s):
    p = os.path.join(os.path.dirname(os.path.abspath(__file__)), "lp1_object_light.py")
    spec = importlib.util.spec_from_file_location("lp1_object_light", p)
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    m.doors(s, stair_red=True)
