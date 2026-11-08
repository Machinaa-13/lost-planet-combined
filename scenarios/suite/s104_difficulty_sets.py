"""Match (2026-11-07, Mirror's s104 compare): LP1 places its ObjSet records per difficulty (userData[15] mask, LP1
0x009AB110; converter -> record +0xB4). On Normal s104 has 3 uOm7003 barrels (LP1: the mask-2 set; ours had all 13)
and no group-2 uAk00 / second group-44 uAk09 (masks 8 / 0xC). lp1_match.cpp refuses the other levels' records.
Needs lpc\\s104\\ObjSet_lp1.osf from lp1_osf.py after Match's change (mask bytes at +0xB4)."""
NAME = "s104: LP1 difficulty sets (Normal)"
TAGS = ("lp1", "mission", "s104", "objset")
XFAIL = None


def count(s, cls, **kw):
    r = s.units("--class", cls, "--kind", "all", "--limit", "0")
    return len(r) if isinstance(r, list) else len(r.get("units", []))


def run(s):
    s.call("cheat", "god", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    seq = s.event_seq()
    s.warp("lp1 104")
    g = s.wait_event("lp1_log", since=seq, timeout=15, text="*LP1 difficulty sets*")
    s.check("difficulty gate reported at the stage load", g.get("ok"))
    s.wait_frames(60)
    n = count(s, "uOm7003")
    s.number("barrels", n)
    s.check("3 barrels on Normal (LP1's mask-2 set)", n == 3, n=n)
    # every group is created (asleep) at the load: s104's uAk00 records are group 42 (mask 0), group 41 (0) and
    # group 2 (mask 8, Extreme only) -> 2 on Normal
    a = count(s, "uAk00")
    s.number("uAk00", a)
    s.check("no Extreme-only uAk00 (group 2)", a == 2, n=a)
