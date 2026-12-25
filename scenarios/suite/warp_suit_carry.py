r"""Mods1 2026-12-24 (dll\src\teng_supplier.cpp SpawnKept): the dev warp while you sit in a Vital Suit. LP2 takes the suit
along to the next area; from an LP1 stage or the dev room to an LP2 map that suit isn't there and there was no player at
all. Now you arrive on foot. Between LP2 maps nothing changes."""
NAME = "Warp while sitting in a Vital Suit: always a player, in the suit where it exists"
NEEDS = "dev"
TAGS = ("warp", "vs", "mods1", "warpsuit")
XFAIL = None

import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _mods1 as M  # noqa: E402


def you(s):
    return [u["class"] for u in s.units("--raw") if u.get("you")]


def run(s):
    s.cleanups.append(lambda: s.warp("dev"))
    for start, cls, to in (("dev", "uVs05", "lp2 1 3"), ("lp1 104", "uVs05", "lp2 1 11")):
        s.warp(start)
        M.setup(s, god=True)
        M.ride(s, cls)
        s.warp(to)
        me = you(s)
        s.check("%s in %s -> %s: you are there, on foot" % (start, cls, to), len(me) == 1 and me[0].startswith("uHm"), you=me)
        w = M.raw(s, M.raw(s, 0x01852068, "u32") + 0x1688, "u32")
        s.check("with a weapon in your hand", bool(w))
    M.setup(s, god=True)
    M.ride(s, "uVs21")
    s.warp("lp2 1 3")
    s.check("LP2 1-11 in uVs21 -> 1-3: still in it, as in LP2", you(s) == ["uVs21"], you=you(s))
