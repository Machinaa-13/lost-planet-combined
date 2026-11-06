"""Post (2026-11-05): holding Q gives one loop only in LP2 (no key repeat), so a held key never captures.
Planned fix: [Feel] DataPostHold (feel/datapost.cpp, not built). Until then this is a known failure."""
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
