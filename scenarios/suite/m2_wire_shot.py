r"""Pirate2 2026-12-24: a pirate killed while he hangs on his wire (s121's hall, group 55) dies, comes down to the floor and
does not stay in the air; no crash."""
# Pirate2 2026-12-24
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _wire  # noqa: E402

NAME = "s121: a pirate shot on his wire dies and falls"
NEEDS = None
TAGS = ("lp1", "mission", "s121", "wire", "pirate2")
XFAIL = None


def run(s):
    _, _, shot, info, _ = _wire.descend(s, "s121", (-28101.0, -11114.0, 75723.0), 55, 1, shoot=True)
    s.check("he was killed on the wire", shot is not None, y=shot and shot["y"], pirates=info)
    left = [h for h in _wire.soldiers(s) if shot and h["u"] == shot["u"] and h["group"] == 55]
    s.check("he is dead (not among the living)", shot and not left)
    tr = (shot or {}).get("track") or []
    low = min([y for _, y, _ in tr] or [0])
    show = ["%.1f %d %X" % x for x in tr[::12]]
    s.check("his body came down to the hall's floor (-11428)", low < -11300, lowest=low, track=show)
    s.check("he let go of the wire", len(tr) > 10 and not any(0x4200 <= a <= 0x4900 and a & 0xFF == 0 for _, _, a in tr[10:]), track=show)
    s.check("still in s121", s.ok("mission", "status").get("stage") == "s121")
