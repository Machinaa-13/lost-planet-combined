"""Mission 2's pirates and their Vital Suits shoot with LP1's enemy numbers (EnemyGuns 2026-12-24; src\\lp1\\lp1_guns.cpp,
[LP1Test] EnemyGunsLp1). LP1's exe: weapon rows + 0x98, shot rows 2 / 5 / 9 / 12 of 0x00CB5018; damage here = LP1's / 10.
Machine gun 5.5 a hit (LP2 4), VS gatling 7 (3.5), shotgun pellet 8 (2.5), rifle 35 (30) and 18 ticks between shots (120),
rocket launcher 90 ticks (180). Your own guns stay as they are."""
NAME = "Mission 2: pirates and their VS shoot with LP1's damage, pushes, reach and pauses"
NEEDS = None
TAGS = ("lp1", "s106", "guns", "enemyguns")
XFAIL = None

# held gun: type id's class, (row field, LP1's value) ...
ROWS = {
    "uWp30": {"interval": 4, "range": 3800, "area": 0, "walk": 80},
    "uWp31": {"interval": 30, "range": 1600, "area": 0, "walk": 40, "magazine": 80},
    "uWp32": {"interval": 18, "range": 20000, "area": 0, "walk": 10, "magazine": 60},
    "uWp33": {"interval": 90, "range": 15000, "area": 0, "walk": 80},
    "uWp41": {"interval": 6, "range": 10000, "area": 0, "walk": 80},
}
SHOTS = {2: (5.5, 40, 30), 0x1A: (7, 50, 100)}


def u16(s, a):
    return s.read("@0x%X:u8" % a) + 256 * s.read("@0x%X:u8" % (a + 1))


def row(s, u):
    r = int(s.read("@0x%X:u32" % (int(u["addr"], 16) + 0x2184)))
    return {"interval": u16(s, r + 0x1A), "range": s.read("@0x%X:f32" % (r + 0x1C)), "magazine": u16(s, r + 0x32),
            "area": u16(s, r + 0x3E), "walk": u16(s, r + 0x40)}


def run(s):
    s.warp("lp1 106", fresh=True)
    s.ok("cheat", "god", "on")
    s.party(False)
    s.sleep(1.0)
    guns = [u for u in s.units("list", "--raw", "--limit", "3000", "--all") if u["class"] in ROWS]
    enemy = {}
    for u in guns:   # held by an enemy (a gun on an empty suit, or on the ground, keeps LP2's row)
        a = int(u["addr"], 16)
        h = s.read("@0x%X:u32" % (a + 0x2194)) or 0
        if s.read("@0x%X:u8" % (a + 0xCD0)) == 3 and h and s.read("@0x%X:u8" % (h + 0xCD0)) == 3:
            enemy.setdefault(u["class"], u)
    s.check("s106 has pirates with machine gun, shotgun, rifle and rocket launcher, and a VS gatling", len(enemy) == 5, got=sorted(enemy))
    for c, u in sorted(enemy.items()):
        if c == "uWp41":
            continue   # below: a suit that isn't awake yet points at the row for you, LP2 picks the enemy's in the fight
        got = row(s, u)
        s.check("%s in an enemy's hands: LP1's row" % c, all(abs(got[k] - v) < 0.5 for k, v in ROWS[c].items()), got=got, want=ROWS[c])
    for name, a, want in (("VS rocket", 0x018934B0, (300, 70)), ("VS missile", 0x018936C0, (100, 70))):
        got = (s.read("@0x%X:f32" % a), s.read("@0x%X:f32" % (a + 0x48)))
        s.check("enemy %s: LP1's damage and start speed" % name, got == want, got=got, want=want)
    s.check("enemy VS missiles: 105 ticks between shots (LP2's reload takes 135)", u16(s, 0x0187A308 + 0x36) == 105, got=u16(s, 0x0187A308 + 0x36))
    laser = [s.read("@0x%X:f32" % (0x01898520 + 0x58 * i)) for i in range(9)]
    s.check("VS laser: LP1's damage for you / online / enemies, uncharged, half and full", laser == [100, 90, 90, 120, 120, 90, 200, 180, 90], got=laser)
    mine = [u for u in guns if u["class"] == "uWp30" and s.read("@0x%X:u8" % (int(u["addr"], 16) + 0xCD0)) == 1]
    s.check("your own machine gun keeps its row", mine and row(s, mine[0])["area"] == 0 and row(s, mine[0])["walk"] == 20,
            got=[row(s, u) for u in mine[:1]])

    s.ok("mission", "guns", "log", "on")
    seen = {}
    zones = {z["zone"]: z["centre"] for z in s.ok("mission", "zones")["zones"]}
    s.ok("cheat", "notarget", "off")
    for z, ty in (("s3", 2), ("s2", 2), ("s15", 0x1A), ("s13", 0x1A)):
        if ty in seen:
            continue
        since = int(s.ok("mission", "guns")["next"])
        c = zones[z]
        s.teleport(c[0], c[1] + 80, c[2])
        for _ in range(24):
            s.sleep(0.5)
            q = [x for x in s.ok("mission", "guns", "shots", "since", str(since))["shots"] if int(x["type"]) == ty]
            if len(q) >= 5:
                seen[ty] = q
                break
    s.ok("mission", "guns", "log", "off")
    for ty, want in SHOTS.items():
        got = sorted({(round(x["damage"], 2), x["shrink"], x["blown"]) for x in seen.get(ty, [])})
        s.check("%s: damage, stagger, knock-back as LP1's enemy row" % ("pirate's machine gun" if ty == 2 else "enemy VS gatling"),
                got == [want], got=got, want=want, n=len(seen.get(ty, [])))

    awake = [u for u in s.units("list", "--raw", "--limit", "3000", "--all") if u["class"] == "uWp41"
             and s.read("@0x%X:u8" % (int(u["addr"], 16) + 0xCD0)) == 3 and s.read("@0x%X:u32" % (int(u["addr"], 16) + 0x2184)) != 0x01884BC0]
    s.check("a VS gatling in the fight", bool(awake), n=len(awake))
    if not awake:
        return
    u = awake[0]
    got = row(s, u)
    s.check("uWp41 in an enemy's hands: LP1's row", all(abs(got[k] - v) < 0.5 for k, v in ROWS["uWp41"].items()), got=got, want=ROWS["uWp41"])

    s.ok("mission", "guns", "enemy", "off")   # and LP2's own numbers come back
    s.sleep(0.5)
    s.check("switched off: LP2's rows again", row(s, u)["interval"] == 5 and s.read("@0x018936C0:f32") == 100 and s.read("@0x01893708:f32") == 10 and
            u16(s, 0x0187A308 + 0x36) == 135,
            got=(row(s, u), s.read("@0x01893708:f32")))
    s.ok("mission", "guns", "enemy", "on")
