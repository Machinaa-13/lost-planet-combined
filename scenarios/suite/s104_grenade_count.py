r"""Nades 2026-12-23: a hand grenade throw uses one grenade on LP1 stages. LP2 counts 100 units a throw (weapon row +0x4E),
LP1's start set gives 10 grenades; written as units they were ONE throw (Mods1, LP2j: 10 -> 0 after the first). LP1's
parameter rows (uWp08 0x00CB0440 / 0x00CB0188): 10 in a start set or pickup, 20 at most, 1 a throw; real LP1 (LP1o,
Loadout1): s104 start 10, s104 -> s111 keeps what you carry, Retry 10.
  1. s104 start: 10 (HUD 10); two throws: 9, then 8, two grenades fly.
  2. every grenade pickup of the stage holds 10; taking one with 8 gives 18; with 18 it gives 20 (the most).
  3. s104 -> s111 keeps the count, and one throw there uses one.
  4. s223 (Mission 0): no grenades at the start (LP1); a grenade pack holds 10; two throws: 8.
  5. an LP2 chapter: LP2's own units again (100 a throw, 1000 at most), a throw uses one.
Fails without the change ([LP1Test] GrenadeThrows=0): the second throw does nothing."""
NAME = "Hand grenades on LP1 stages: 10 at the start, one per throw, 20 at most (s104, s111, s223)"
NEEDS = None
TAGS = ("lp1", "s104", "s223", "s111", "loadout", "grenade", "nades")
XFAIL = None


def slot(s):
    """the weapon in a slot of yours that is a uWp15"""
    for i in range(8):
        w = s.read("@player+0x%X:u32" % (0x1688 + 4 * i)) or 0
        if w and (s.call("read", "@0x%08X:u32" % (w + 0x1C), unsafe=True).get("value") or 0) >> 16 == 0x0415:
            return w
    return 0


def rounds(s, w):
    v = s.call("read", "@0x%08X:u32" % (w + 0x20FC), unsafe=True).get("value") or 0
    return v & 0xFFFF, v >> 16   # magazine, carried


def row(s, w, off):
    r = s.call("read", "@0x%08X:u32" % (w + 0x2184), unsafe=True).get("value") or 0
    v = s.call("read", "@0x%08X:u32" % (r + off), unsafe=True).get("value") if r else None
    return None if v is None else v & 0xFFFF


def set_count(s, n):
    s.ok("write", "@0x%08X:u32" % (slot(s) + 0x20FC), n | (n << 16), unsafe=True)


def throw(s):
    """one throw; True when a grenade flew (uShell01)"""
    s.ok("write", "dev.fire", "2")
    s.sleep(0.12)
    s.ok("write", "dev.fire", "0")
    seen = False
    for _ in range(12):
        s.sleep(0.12)
        seen = seen or bool(s.call("units", "--kind", "all", "--class", "uShell01*", "--limit", "4").get("units"))
    s.sleep(2.0)
    return seen


def left(s):
    """your throws left. The door finds you through the gameplay camera, which goes missing for a moment on an overloaded PC
    (lib.py player()): wait for the player first, so -1 means "no grenade" and never "no player just now"."""
    s.player()
    for _ in range(20):
        v = s.read("lp1.loadoutThrows")
        if v >= 0 or slot(s) == 0 and s.call("read", "player").get("available"):
            return v
        s.sleep(0.1)
    return v


def two_throws(s, tag, start):
    a, h0 = left(s), s.read("hud.leftCount")
    f1 = throw(s)
    b, h1 = left(s), s.read("hud.leftCount")
    f2 = throw(s)
    c, h2 = left(s), s.read("hud.leftCount")
    s.check(tag + ": %d, then %d, then %d after two throws, both flew" % (start, start - 1, start - 2),
            (a, b, c) == (start, start - 1, start - 2) and f1 and f2, count=(a, b, c), flew=(f1, f2))
    s.check(tag + ": the HUD shows the same numbers", (h0, h1, h2) == (start, start - 1, start - 2), hud=(h0, h1, h2))


def packs(s):
    ws = s.call("units", "--class", "uWp15", "--fields", "mpParent", "--raw").get("units", [])
    return [w for w in ws if w.get("line") == 38 and not (w.get("fields") or {}).get("mpParent") and any(w["pos"])]


def take_one(s):
    """a fresh grenade pack at your feet (door give), picked up with LP2's action"""
    g = s.ok("give", "uWp15", "ground")
    pa = int(g["unit"], 16)
    s.sleep(1.5)
    p = [w for w in s.call("units", "--class", "uWp15", "--raw").get("units", []) if int(w["addr"], 16) == pa]
    if p:
        s.teleport(p[0]["pos"][0] + 40, s.pos()[1], p[0]["pos"][2], settle=1.2)
    s.write("rc.press", 9)
    s.sleep(4.0)


def run(s):
    s.ini("Rules.Loadout", "Game")
    s.ini("Rules.KeepWeapons", "Off")
    for k in ("god", "notarget"):
        s.cleanups.append(lambda k=k: s.call("cheat", k, "off"))
    s.cleanups.append(lambda: s.party(True))
    s.cleanups.append(lambda: s.write("dev.fire", 0))

    def quiet():
        s.call("cheat", "god", "on")
        s.call("cheat", "notarget", "on")
        s.party(False)
        for _ in range(40):
            d = s.call("mission", "demo")
            if d.get("state") == "playing":
                s.call("mission", "demo", "skip")
            elif d.get("state") in (None, "idle"):
                break
            s.sleep(0.5)
        s.sleep(3.0)

    # 1. Mission 1's start
    s.warp("lp1 104", fresh=True)
    quiet()
    two_throws(s, "s104 start", 10)

    # 2. pickups
    ps = packs(s)
    n = [rounds(s, int(w["addr"], 16))[1] for w in ps]
    s.check("s104: every grenade pickup holds LP1's 10", len(ps) >= 4 and all(v == 10 for v in n), n=n,
            types=sorted({"%08X" % (s.call("read", "@0x%08X:u32" % (int(w["addr"], 16) + 0x1C), unsafe=True).get("value") or 0) for w in ps}))
    take_one(s)
    s.check("a pack taken with 8: 18", left(s) == 18, count=left(s))
    take_one(s)
    s.check("a pack taken with 18: 20, LP1's most", left(s) == 20, count=left(s))

    # 3. the next stage of the mission
    set_count(s, 5)
    s.warp("lp1 111")
    quiet()
    a = left(s)
    f = throw(s)
    s.check("s104 -> s111 keeps 5, a throw leaves 4", a == 5 and f and left(s) == 4, count=(a, left(s)), flew=f)

    # 4. Mission 0
    s.warp("lp1 223", fresh=True)
    quiet()
    s.check("s223 start: no grenades (LP1)", left(s) == -1, count=left(s))
    take_one(s)
    two_throws(s, "s223 with a pack", 10)

    # 4b. [Rules] Loadout = Custom: LP2's units again, the 8 throws you had stay 8
    s.ini("Rules.Loadout", "Custom")
    s.warp("lp1 104")
    quiet()
    a = left(s)
    s.check("Loadout = Custom in s104: LP2's units, still 8 throws", a == 8 and rounds(s, slot(s))[1] == 800, throws=a,
            units=rounds(s, slot(s))[1])
    s.ini("Rules.Loadout", "Game")
    s.warp("lp1 223", fresh=True)
    quiet()
    take_one(s)
    two_throws(s, "s223 again", 10)

    # 5. (you come with 8 throws from s223) an LP2 chapter keeps LP2's units
    s.warp("lp2 1 1")
    quiet()
    w = slot(s)
    if not w:
        s.ok("give", "uWp15")
        s.sleep(2.0)
        w = slot(s)
    a, u = left(s), rounds(s, w)[1]
    s.check("LP2 1-1: LP2's row (100 a throw, 1000 at most)", (row(s, w, 0x4E), row(s, w, 0x34)) == (100, 1000), units=u, throws=a)
    s.check("LP2 1-1: the 8 throws you left s223 with", a == 8, units=u, throws=a)
    f = throw(s)
    s.check("LP2 1-1: a throw takes 100 units", f and rounds(s, w)[1] == u - 100, before=u, after=rounds(s, w)[1])
