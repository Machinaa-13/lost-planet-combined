"""A walking enemy Vital Suit hurts what it steps on (Guns, 2026-12-24). Real LP1 (LP1b, s105): an uVs05 that walks does 300 a
hit to what is at its feet, nothing while it stands. LP2's rows for the legs of uVs04, uVs05 and uVs06 say 0 (uVs30's and
uVs31's are LP1's already). Ours: LP1's 350 / 300 / 200 divided by 10 on LP1 stages ([LP1Test] EnemyGunsLp1). s106's walking
suit is an uVs31: it gets uVs05's row for the test (the feet switch on row 0 in both, seen on a walking uVs05).
Fails without the change: the same feet do 0."""
import math

NAME = "Mission 2: an enemy Vital Suit's walking legs hurt as LP1's (uVs05 30, LP2's 0)"
NEEDS = None
TAGS = ("lp1", "s106", "vs", "guns", "enemyguns")
XFAIL = None
LEGS = {"uVs04": (0x0186E140, 35.0), "uVs05": (0x0186DD10, 30.0), "uVs06": (0x01870C30, 20.0)}
TABLE = 0xD54   # uCharacter's attack rows


def rows(s):
    return {k: s.read("@0x%X:f32" % a) for k, (a, _) in LEGS.items()}


def reread(s, a):
    """the feet copy their row when a step switches them on and keep it while the suit walks on: LP2's own marks (+0x1824) off,
    and it switches them on again with the row as it is now"""
    for i in range(8):
        if s.read("@0x%X:u32" % (a + 0x182C + 12 * i)) == 1:
            s.write("@0x%X:u8" % (a + 0x1824 + i), 0, unsafe=True, undo=False)


def at_feet(s, suit, secs, want):
    """you just ahead of the walking suit: what its body did to you, until `want` hits"""
    a = int(suit["addr"], 16)
    pos = lambda: [s.read("@0x%X:f32" % (a + 0x30 + 4 * i)) for i in range(3)]
    reread(s, a)
    s.sleep(0.5)
    nxt = str(int(s.call("mission", "tough", "dmg")["next"]))
    q, got, g0, walked = pos(), [], s.gnow(), 0.0
    while s.gnow() - g0 < secs and len(got) < want:
        p = pos()
        d = (p[0] - q[0], p[2] - q[2])
        k = math.hypot(*d)
        walked += k
        h = (d[0] / k, d[1] / k) if k > 2 else (0, 0)
        s.call("teleport", p[0] + h[0] * 120, p[1] + 15, p[2] + h[1] * 120)
        q = p
        s.sleep(0.12)
        got = [round(c["in"], 1) for c in s.call("mission", "tough", "dmg", "since", nxt).get("calls", [])
               if c.get("class") == "you" and c.get("att") == suit["class"]]
    return got, round(walked)


def run(s):
    s.cleanups += [lambda: s.call("cheat", "notarget", "off"), lambda: s.call("cheat", "god", "off"), lambda: s.party(True),
                   lambda: s.call("mission", "guns", "enemy", "on"), lambda: s.call("mission", "tough", "dmglog", "off")]
    s.warp("lp1 106", fresh=True)
    s.ok("cheat", "god", "on")
    s.party(False)
    s.player()
    s.sleep(1.0)
    s.check("the legs' damage is LP1's", rows(s) == {k: v for k, (_, v) in LEGS.items()}, got=rows(s))
    s.ok("mission", "tough", "dmglog", "on")
    zones = {z["zone"]: z["centre"] for z in s.ok("mission", "zones")["zones"]}
    s.ok("cheat", "notarget", "off")
    for z in ("s15", "s13"):   # the second one wakes the suits
        c = zones[z]
        s.teleport(c[0], c[1] + 80, c[2])
        s.sleep(4.0)
    suit = [u for u in s.units("list", "--class", "uVs31", "--raw", "--limit", "50") if any(u["pos"]) and
            s.read("@0x%X:u8" % (int(u["addr"], 16) + 0xCD0)) == 3]
    if not s.check("the manned uVs31 is there", bool(suit)):
        return
    a = int(suit[0]["addr"], 16)
    s.write("@0x%X:u32" % (a + TABLE), LEGS["uVs05"][0], unsafe=True, undo=False)
    got, walked = at_feet(s, suit[0], 40, 2)
    s.number("hits_with_lp1s_row", "%s in %d cm of walking" % (got, walked))
    s.check("uVs05's walking legs take 30 from you (LP1 300)", bool(got) and set(got) == {30.0}, got=got, walked=walked)
    s.write("@0x%X:u32" % (a + TABLE), LEGS["uVs06"][0], unsafe=True, undo=False)
    got, walked = at_feet(s, suit[0], 40, 1)
    s.number("hits_with_uvs06s_row", "%s in %d cm of walking" % (got, walked))
    s.check("uVs06's take 20 (LP1 200)", bool(got) and set(got) == {20.0}, got=got, walked=walked)
    s.ok("mission", "guns", "enemy", "off")
    s.sleep(0.5)
    s.check("switched off: LP2's 0", set(rows(s).values()) == {0.0}, got=rows(s))
    got, walked = at_feet(s, suit[0], 25, 1)
    s.number("hits_with_lp2s_row", "%s in %d cm of walking" % (got, walked))
    s.check("and the same feet take nothing", walked > 1000 and not [x for x in got if x], got=got, walked=walked)
