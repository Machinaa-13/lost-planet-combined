r"""Stage2 2026-11-07 (Mirror's Mission 2 gap #8): LP1-only objects drawn as props (lp1_doors.py PROPS, kind 'prop':
drawn, no push-out, never removed): s102 29 (Doors1: 8 more LP1 never draws; uOm861b..e shop signs, uOm8620 street lamps, uOm8621..8629 street signs,
uOm8200 dead soldiers; its 2 uOm8300 stand open in LP1 and are left out), s105 2 (Doors1 2026-12-24), s124 26 (uOm864a/b/c windows of the brick
building), s123 2 (uOm8207 windmill rotors, still). Needs lpc\<stage>\doors.txt from the new lp1_doors.py."""
NAME = "Mission 2: LP1-only props placed (s102 29, s105 2, s124 26, s123 2)"
NEEDS = None
TAGS = ("lp1", "mission", "objects", "stage2")
XFAIL = None

WANT = {"102": 29, "105": 2, "124": 26, "123": 0}   # Odds 2026-11-08: s123's 2 rotors turn now (lp1_spin.py, m2_windmill_turns.py), not props


def run(s):
    for st, n in WANT.items():
        s.warp("lp1 " + st)
        s.wait_frames(30)
        d = s.ok("mission", "doors")
        ds = d.get("doors", [])
        props = [x for x in ds if x.get("kind") == "prop"]
        drawn = [x for x in props if x.get("drawn") and x.get("unit")]
        s.number("s%s_props" % st, len(props))
        s.check("s%s: %d props, all drawn" % (st, n), len(props) == n and len(drawn) == n, props=len(props), drawn=len(drawn))
        s.check("s%s: props never block" % st, not any(x.get("blocking") for x in props))
