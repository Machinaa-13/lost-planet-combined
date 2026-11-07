"""Post (2026-11-05): LP2 has no key repeat, so a held Q is one press = one loop (~0.67 s), never a capture.
Post2 (2026-11-06): [Feel] DataPostHold=1 (feel/datapost.cpp, default on) turns a held action key into presses at
[Feel] DataPostHoldRate=10/s: holding captures as fast as 10 Hz taps (post_tap: ~7.7-7.8 s), within 10 %.
DataPostHold=0 is checked too (LP2's own: the activation stops soon after the first loop)."""
import os, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _post as P

NAME = "data post: holding Q captures"
NEEDS = "dev"
TAGS = ("post", "input")
XFAIL = "hold = one loop in LP2; DataPostHold (Post's plan) not built"


def run(s):
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    s.warp("dev")
    p = P.rec(s, 0)
    pp = P.post_pos(s, p)
    s.teleport(pp[0], pp[1], pp[2] - 100, settle=1.0)
    s.write("dev.keys", 128, undo=False)
    s.cleanups.append(lambda: s.write("dev.keys", 0, undo=False))
    r = s.wait("@0x%X:i32" % (p + 0x2084), ">=", 80, timeout=10)
    s.write("dev.keys", 0, undo=False)
    st = P.state(s, p)
    s.number("dest_after_10s_hold", st["dest"])
    s.check("held 10 s: captured", r.get("met"), **st)
