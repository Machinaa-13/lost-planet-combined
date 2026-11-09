r"""Odds 2026-11-08 (leftover item 1): s123's two windmill rotors (uOm8207) turn as in LP1 (uOm8207::vfunc_53
0x0087B460: roll += 0.2 deg per 1/30 s = 6 deg/s, from the record's angle + userData[0] x 19 deg). Ours: a flipbook of
360 baked models per rotor (work\lp1-port\lp1_spin.py -> lpc\s123\spin.txt + spin\rotor<n>_<k>.mod), swapped by
lp1_odds.cpp ([LP1Test] Spin=1). Checks: both rotors placed and drawn, all frames load, the angle advances ~6 deg/s
and the shown frame changes. Direction checked by eye against LP1 (game\LP1m shots odds_rotor_lp1_a/b: both turn
counter-clockwise seen from the arena side)."""
# Odds 2026-11-08
NAME = "s123: windmill rotors turn 6 deg/s (LP1 uOm8207)"
NEEDS = None
TAGS = ("lp1", "mission", "objects", "odds")
XFAIL = None


def run(s):
    s.warp("lp1 123")
    s.sleep(6.0)
    a = s.ok("mission", "odds")
    r0 = a.get("rotors", [])
    s.number("rotors", len(r0))
    s.check("2 rotors placed and drawn", len(r0) == 2 and all(x.get("drawn") for x in r0), rotors=r0)
    s.check("all frames loaded", all(x.get("loaded") == x.get("frames") for x in r0), loaded=[x.get("loaded") for x in r0])
    s.sleep(5.0)
    r1 = s.ok("mission", "odds").get("rotors", [])
    for x, y in zip(r0, r1):
        d = (y["angle"] - x["angle"]) % 360.0
        s.number("rotor%d_deg_in_5s" % x["n"], round(d, 1))
        s.check("rotor %d turned 20..40 deg in 5 s (LP1 30)" % x["n"], 20.0 <= d <= 40.0, deg=d)
        s.check("rotor %d swapped its model" % x["n"], y["swaps"] > x["swaps"] and y["shown"] != x["shown"], before=x, after=y)
    s.check("doors table has no uOm8207 props any more", not [d for d in s.ok("mission", "doors").get("doors", []) if d.get("cls") == "uOm8207"])
