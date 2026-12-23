"""Doors1 2026-12-22 (s223-OB17): the red of the NEVEC logo on s223's stair-top door against LP1's. Split from
lp1_object_light.py so its limit stays 60 % while that one checks the rest strictly. Not the lamp behind the door (off / x2
changes nothing on its front) and not a shadow light (none there)."""
import importlib.util
import os

NAME = "LP1's light: the stair-top door's red logo"
NEEDS = None
TAGS = ("lp1", "s223", "look", "objlight")
XFAIL = "red 37.5 of LP1's 77 = 49 % (limit 60 %; was none): readable, darker than LP1, cause open (Doors1 2026-12-22)"


def run(s):
    p = os.path.join(os.path.dirname(os.path.abspath(__file__)), "lp1_object_light.py")
    spec = importlib.util.spec_from_file_location("lp1_object_light", p)
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    m.doors(s, stair_red=True)
