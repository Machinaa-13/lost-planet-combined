"""Kin2 (2026-11-07, Mirror's / Match's LP1 comparisons): LP1-stage nests and spawners work without a target, as
LP1's do (LP2's thinks wait for one). With notarget on (as in Mirror's LP1 runs):
  s104 group 5: 5 uAk0E (userData[0] 10..18 m) make one uAk0B each at the wake -> 3 placed + 5 = 8 (LP1 8);
  s102 groups 2 / 3: the 4 uAk31 (placed again by lp1_osf.py) release one uAk89 each -> 7 placed + 4 = 11 (LP1 11);
  s102 group 16: 3 uAk0D generators (one moved back from s105 by lp1_osf's group-whole rule) -> 4 + 4 + 10 = 18
  uAk01 (LP1 18).
Needs lp1_akrid.cpp and lpc\\s102\\ObjSet_lp1.osf from lp1_osf.py after Kin2's change (uAk31, group whole)."""
NAME = "s104 / s102: LP1 nests, generators and uAk31 without a target"
NEEDS = None
TAGS = ("lp1", "s104", "s102", "akrid")
XFAIL = None


def count(s, cls):
    r = s.units("--class", cls, "--kind", "all", "--limit", "0")
    return len(r) if isinstance(r, list) else len(r.get("units", []))


def run(s):
    s.call("cheat", "god", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.call("cheat", "notarget", "on")
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.warp("lp1 104")
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    s.teleport(-5746.6, -17974.7, 2156.0, settle=6)    # zone s4: wakes group 5
    s.teleport(-15760.9, -17238.6, -3067.3, settle=4)  # zone s0: group 1
    n = count(s, "uAk0B")
    s.number("s104_uAk0B", n)
    # group 1 (1 nest, ud0 0) may add up to 4 more over time; group 5 alone gives 8
    s.check("s104 nests made their wake children (LP1: group 5 = 8, group 1 <= 4)", 8 <= n <= 12, n=n)
    s.warp("lp1 102")
    s.teleport(23235, -17173, 2415, settle=8)          # zone s0: groups 2 / 3 (uAk31)
    a31 = count(s, "uAk31")
    a89 = count(s, "uAk89")
    s.number("s102_uAk31", a31)
    s.number("s102_uAk89", a89)
    s.check("4 uAk31 placed", a31 == 4, n=a31)
    s.check("uAk31 released their uAk89 (LP1 11)", a89 >= 11, n=a89)
    s.teleport(3706, -17170, 548, settle=8)            # zone s7: groups 11 / 16 (Mirror's views\s102.txt)
    a01 = count(s, "uAk01")
    s.number("s102_uAk01", a01)
    # group 11 makes 30 (LP1 26..30), group 16 18 (LP1 18): 48 in LP1 at this point
    s.check("groups 11 + 16 generators: >= 44 uAk01 (LP1 44..48; ours had 8 for group 16)", a01 >= 44, n=a01)
