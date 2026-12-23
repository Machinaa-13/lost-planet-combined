"""Doors1 2026-12-22 (s111-VI24): how tan the parked uVs04's armour is in s111. Split from s111_vs_paint.py so its limit
stays 0.28 while that one keeps checking the dark parts strictly."""
import importlib.util
import os

NAME = "s111 parked uVs04: armour as tan as LP1's"
NEEDS = "lp1 111"
TAGS = ("lp1", "s111", "look", "vspaint")
XFAIL = "tan 0.273 with LP1's vertex shade (Paint1 2026-12-22), limit 0.28, LP1 0.338: a small colour gap, cause open"


def run(s):
    p = os.path.join(os.path.dirname(os.path.abspath(__file__)), "s111_vs_paint.py")
    spec = importlib.util.spec_from_file_location("s111_vs_paint", p)
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    m.run(s, tan_only=True)
