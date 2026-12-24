"""Turbo3 2026-12-23: Mission 0's first big tutorial, LP1's "Thermal Energy (T-ENG) and the Harmonizer" (hint page 2),
after every kill of the tutorial Dongo, not only the first. s223_akrid_no_knock.py lost it now and then ("write
lp1.hintClose 1: set failed"): it had looked 4.5 s after the kill, but the page's 3.0 s don't count the time a stalled
game stands still (dt capped at 0.1 s; a stalling copy: up after 9.3 .. 9.9 s), and its copy had often shown the page
already (global 1/1 and 2/1 last the session, as in LP1). The page itself always came: 27 kills by the door 0 .. 4 s
after zone s1 (on one core, short of memory, stalling) and 4 by the player's own gun.
Here: mission start -> s1 -> the kill 0 / 0.5 / 2 s later -> the page, three times; then a kill, a checkpoint restart
inside the page's 3 s (the Dongo and both flags are back) and the next kill brings it."""
import os
import sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _squad3 as Q  # noqa: E402

NAME = "s223: the T-ENG hint page comes after every kill of the tutorial Dongo (and after a restart inside its 3 s)"
TAGS = ("lp1", "mission", "s223", "hints")
XFAIL = None


def kill(s, wait):
    """zone s1, then the Dongo's life 0 `wait` s later; the event number before it"""
    seq = s.event_seq()
    s.ok("mission", "flag", 14, 2, 1)          # the leader's step before s1 (zone s1 needs 14/2)
    s.ok("mission", "fire", "s1")
    if wait:
        s.sleep(wait)
    s.ok("mission", "kill", 20)
    return seq


def page(s, seq, what):
    up = s.wait("lp1.hintState", "==", 2, timeout=20)
    texts = [e.get("text", "") for e in s.events(seq, "lp1_log")]
    s.check(f"{what}: 13/15 set", any("flag kind 13 no 15 set" in t for t in texts))
    s.check(f"{what}: hint page 2 up", up.get("ok") and s.read("lp1.hint") == 2,
            hints=[t[:120] for t in texts if "hints:" in t])   # "waits: <why>" is in here when something holds it back
    if up.get("ok"):
        s.ok("write", "lp1.hintClose", 1)
        s.wait("lp1.hintState", "==", 0, timeout=5)


def fresh(s):
    s.ok("mission", "flag", 1, 1, 0)           # seen in this session: forget it, before the mission start's checkpoint
    s.ok("mission", "flag", 2, 1, 0)           # saves the flags (a restart brings the checkpoint's flags back)
    Q.start(s)


def run(s):
    for wait in (0, 0.5, 2):
        fresh(s)
        page(s, kill(s, wait), f"kill {wait} s after s1")
    fresh(s)
    kill(s, 0.5)
    s.wait("lp1.hintState", "==", 1, timeout=5)   # queued, its 3 s running
    seq = s.event_seq()
    s.ok("mission", "restart")
    w = s.wait_event("lp1_log", since=seq, timeout=40, text="*checkpoint arrival from reload*")
    s.check("restarted from the checkpoint", w.get("ok"))
    s.sleep(2)
    s.check("no page without a new kill", s.read("lp1.hintState") == 0)
    page(s, kill(s, 0.5), "kill after the restart")
