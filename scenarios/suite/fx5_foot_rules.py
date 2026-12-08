r"""Fx5 2026-12-08 (foot-rule regression, s223-SQ24 census). twin.txt's foot rules as lp1_fxtwin.py writes them: only
uAk00 runs LP1's foot rule (settle 0.1 s + LP1's ray; its mound match is fx5_ak00_feet); every other Akrid foot set
(uAk09 ak0907, uAk40 ak1507, uAk0B ak__10) is made on LP2's own landing contacts (ray=main, as before Fx5: a 0.1 s
settle cut the small Akrid's real steps to a third). s223: SnowFeel's per-set census (door snowfeel status "sets",
which MissionDiff now counts instead of the lossy event ring) holds every step effect: every set it makes adds up to step_effects,
and the squad makes 2 hm__50 per step (3 on LP1 raw material 0), as LP1 (pairs in its references). Needs lp1_fxtwin.py's twin.txt in the copy."""
# Fx5 2026-12-08
NAME = "Akrid foot rules per class (uAk00 LP1 rule, others LP2's contacts) + SnowFeel step census (s104, s223)"
NEEDS = None
TAGS = ("lp1", "fx", "fx5", "s104", "s223")
XFAIL = None

WANT = {"uAk00": "settle 0.10 ray lp1", "uAk09": "settle 0.00 ray main", "uAk40": "settle 0.00 ray main",
        "uAk0B": "settle 0.00 ray main"}


PATH = [(19500, 30, -49350), (19450, 30, -49205), (18900, 30, -49000), (17855, 40, -49192), (17100, 100, -48950),
        (17074, 100, -48754), (17064, 1443, -50021), (17590, 1518, -50455), (17475, 1518, -50850), (17448, 1518, -52000)]


def run(s):
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.warp("lp1 104")
    lines = s.call("fxtwin").get("feet", [])
    for cls, want in WANT.items():
        line = next((x for x in lines if x.startswith("foot %s " % cls)), "")
        s.check("%s foot rule: %s" % (cls, want), line.endswith(want), line=line)
    s.warp("lp1 223")
    s.ok("cheat", "god", "on")
    # MissionDiff's s223 tour start (you along the first route points): the squad sets off as in the tour
    for p in PATH:
        s.ok("teleport", *p)
        s.sleep(5.0)
    s.sleep(100.0 - 5.0 * len(PATH))
    sf = s.call("snowfeel", "status")
    sets = sf.get("sets", {})
    s.number("steps", int(sf.get("steps", 0)))
    s.number("squad_steps", int(sf.get("squad_steps", 0)))
    s.number("hm__50", int(sets.get("hm__50", 0)))
    s.number("hm__00", int(sets.get("hm__00", 0)))
    s.check("census: the sets add up to SnowFeel's step effects", sum(sets.values()) - sets.get("hm__10", 0) - sets.get("hm__51", 0)
            == sf.get("step_effects"), sets=sets, step_effects=sf.get("step_effects"))
    s.check("census: hm__50 = 2..3 per squad step", 2 * sf.get("squad_steps", 0) <= sets.get("hm__50", 0) <= 3 * sf.get("squad_steps", 0),
            hm50=sets.get("hm__50", 0), squad_steps=sf.get("squad_steps"))
    s.check("the squad stepped (snow kicked up by them)", sf.get("squad_steps", 0) > 0, squad_steps=sf.get("squad_steps"))
    s.check("squad units listed per step", sum(sf.get("squad_units", {}).values()) == sf.get("squad_steps"),
            units=sf.get("squad_units"))
