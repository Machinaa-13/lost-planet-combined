r"""Map104 2026-12-02 (parity s104-CO07): standing still on an s104 slope doesn't creep downhill.
Real LP1 (game\LP1t, work\scratch\map104\lp1creep.json): at (-9466, -14666.5, -21215) and (-7955, -13586.5, -24795)
the player is at exactly the same spot after 10 s idle. Ours before the fix: 12-21 cm downhill in 10 s (2.3 cm/s,
a straight line). lp1_move.cpp rule 1b holds the spot while you stand on sloped ground."""
import math
NAME = "s104: standing still on a slope doesn't creep (LP1 stays put)"
NEEDS = "lp1 104"
TAGS = ("lp1", "map104", "movement")
XFAIL = None

SPOTS = [(-9466, -14600, -21215), (-7955, -13500, -24795)]


def run(s):
    s.ok("cheat", "god", "on"); s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.ok("cheat", "notarget", "on"); s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.party(False); s.cleanups.append(lambda: s.party(True))
    for i, p in enumerate(SPOTS):
        s.teleport(*p, settle=3.0)
        a = s.pos()
        s.sleep(10.0)
        b = s.pos()
        d = math.hypot(b[0] - a[0], b[2] - a[2])
        s.number("spot%d_creep_10s" % i, round(d, 2), " cm")
        s.check("spot %d: under 1 cm in 10 s idle (LP1 0.0; ours before 12-21)" % i, d < 1.0, a=a, b=b)
    # walking still works after standing
    a = s.pos()
    s.ok("write", "dev.keys", 1); s.sleep(1.5); s.ok("write", "dev.keys", 0); s.sleep(0.5)
    b = s.pos()
    s.check("you still walk away from the spot", math.hypot(b[0] - a[0], b[2] - a[2]) > 100.0, a=a, b=b)
