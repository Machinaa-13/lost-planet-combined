r"""Foes 2026-12-02 (lead's item 1, MissionDiff s223): LP1's Akrid don't react to the Green Eye's 0-damage volumes (its
stomp / rear-up knock and the lunge's stagger ring, LP1 data 0x00CA4188). Ours before: s223's uAk01 swarm entered hit
reaction (3, 0) 35x per tour at the first lunge, 12x at group 100's stomps (LP1: never, 2 references). lp1_akreact.cpp
drops a mode-3 request for an Akrid while such a volume is live (veto in feel\swapmove.cpp's action-request hook).
Here: wake group 30 (its nests trickle uAk01), then a stagger-ring volume (door `mission ak10 strike`, data 0x00CA4188,
radius 4500) on you among them: no uAk01 enters mode 3, the veto counts."""
import os
import sys
import time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _squad3 as Q  # noqa: E402

NAME = "s223: Akrid don't react to the Green Eye's 0-damage knock volumes (LP1)"
NEEDS = None
TAGS = ("lp1", "s223", "akreact")
XFAIL = None


def modes(s):
    us = s.units("--class", "uAk01", "--kind", "all", "--fields", "mActNo") or []
    return [((u.get("fields") or {}).get("mActNo") or 0) & 0xFF for u in us]


def run(s):
    Q.start(s)
    # Turbo3 2026-12-23: LP1's hint pages show once per game session: after another s223 scenario page 2 (the Dongo's
    # T-ENG) was already seen, never came, and closing it was an error. Forget it, so it comes here every time
    s.ok("mission", "flag", 1, 1, 0)
    s.ok("mission", "flag", 2, 1, 0)
    fl = Q.Flags(s)
    Q.walk(s, Q.TO_S1, fl)
    s.sleep(3)
    s.ok("mission", "kill", "20")
    # the T-ENG hint page comes 3 s (game time) after the Dongo's death and pauses the game (as LP1): close it
    s.check("the T-ENG hint page came", s.wait("lp1.hintState", "==", 2, timeout=20).get("ok"))
    s.call("write", "lp1.hintClose", 1)
    s.wait("lp1.hintState", "==", 0, timeout=5)
    s.teleport(16861.8, 40, -56208.5, settle=0.5)
    s.sleep(10)   # group 30's nests trickle (LP1: 23 by ~11 s)
    n = len(modes(s))
    s.number("uAk01", n)
    s.check("group 30's nests made uAk01", n >= 8, n=n)
    seq = s.event_seq()
    s.ok("mission", "ak10", "strike", "9", "0", "4500", "0", "0", "0", "0x00CA4188")
    seen3, t0 = 0, time.time()
    while time.time() - t0 < 2.0:
        seen3 = max(seen3, sum(1 for m in modes(s) if m == 3))
        s.sleep(0.1)
    s.number("uAk01_in_mode3", seen3)
    s.check("no uAk01 in hit reaction mode 3 after the knock volume (LP1: never)", seen3 == 0, seen=seen3)
    # the vetoes are logged in LPC.log ("lp1 akreact: ... dropped"); 2026-12-02 LP2i: 8+ lines at the strike
