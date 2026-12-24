r"""EnemyLife 2026-12-23: LP1's enemy life per level on LP1 stages (lp1_enemylife.cpp, [LP1Test] EnemyLifeLevel; notes
engine\ai-and-think.md "Difficulty: what LP1 changes per level"). LP1 uCharacter::vfunc_05 0x00704890 multiplies an
enemy's (control status 3) life by 0x009A32A0: Easy x0.7, Normal x1, Hard x1.15, Extreme x1.35. LP2 has its own step
(cInfoGame::scaleEnemyLife 0x00F73950, runtime factors by kind). Ours now: LP2's Normal life x LP1's factor.
Before (switch 0, LP2's factors) for one Dongo and the Green Eye on Easy / Extreme, then after (switch 1) on all four
levels: s104 Dongo / Sepia / nests / Trilid / Chryatis, s111 boss uAk40, s223 Green Eye (uAk20). Solo co-op factor
forced (mission tough humans 1 bots 0). MG body hit = 10 (Tough2), so hits to kill = life / 10."""
import math

NAME = "LP1 stages: enemy life x LP1's factor per level (0.7 / 1 / 1.15 / 1.35), once per unit"
NEEDS = None
TAGS = ("lp1", "mission", "s104", "s111", "s223", "difficulty", "enemylife")
XFAIL = None

LP2_VALUE = {0: 3, 1: 0, 2: 1, 3: 2}   # LP1 level -> LP2 cInfoGame difficulty
LEVELS = {0: "Easy", 1: "Normal", 2: "Hard", 3: "Extreme"}
FACTOR = {0: 0.7, 1: 1.0, 2: 1.15, 3: 1.35}
S104 = ("uAk09", "uAk0B", "uAk0E", "uAk0D", "uAk01", "uAk00")


def skip_demos(s, secs=8.0):
    t = 0.0
    while t < secs:
        if s.call("mission", "demo").get("state") == "playing":
            s.call("mission", "demo", "skip")
            s.sleep(1.5)
            t += 1.5
        else:
            s.sleep(0.5)
            t += 0.5


def lives(s, classes):
    seen = {}
    for x in s.units("--kind", "A", "--limit", "400"):
        if x["class"] in classes and x.get("lifeMax") is not None and x["lifeMax"] > 1:
            seen.setdefault(x["class"], set()).add(round(x["lifeMax"]))
    return seen


def s104(s, classes=S104):
    s.warp("lp1 104")
    s.ok("cheat", "god", "on")
    s.ok("cheat", "notarget", "on")
    s.sleep(1.5)
    seen = {}
    for x, y, z in ((-12342.8, -17250, -14985.7), (-5746.6, -17950, 2156), (-2780.4, -17550, 9803.5), (-3836.2, -9800, -28571.4)):
        s.teleport(x, y, z)
        s.sleep(2.5)
        for k, v in lives(s, classes).items():
            seen.setdefault(k, set()).update(v)
    return {k: min(v) for k, v in seen.items()}


def s111(s):
    s.warp("lp1 104")
    s.warp("lp1 111")
    s.ok("cheat", "god", "on")
    s.ok("cheat", "notarget", "on")
    s.teleport(874, 1579, -32286, settle=0.5)
    for _ in range(30):
        us = s.units("--class", "uAk40")
        if us and us[0].get("lifeMax"):
            return {"uAk40": round(us[0]["lifeMax"])}
        s.sleep(0.5)
    return {}


def s223(s):
    s.warp("lp1 223", fresh=True)
    skip_demos(s)
    s.ok("cheat", "god", "on")
    s.ok("cheat", "notarget", "on")
    s.ok("party", "off")
    s.teleport(12476.8, 102.1, -54292.2)
    s.sleep(0.5)
    s.ok("mission", "flag", "13", "10", "1")
    s.call("mission", "fire", "s5")
    skip_demos(s, 6.0)
    for _ in range(40):
        want = [u.get("pos") for u in s.call("mission", "ak10").get("units", []) if u.get("record") == 2]   # group 100
        us = s.call("units", "--class", "uAk20").get("units", [])
        if us and want:
            us.sort(key=lambda u: math.dist(u["pos"], want[0]))
            if us[0].get("lifeMax"):
                return {"uAk20": round(us[0]["lifeMax"])}
        s.sleep(0.5)
    return {}


def level(s, lv, rule, which=("s104", "s111", "s223"), classes=S104):
    s.write("game.difficulty", LP2_VALUE[lv])
    s.write("lp1.enemyLifeLevel", rule)
    out = {}
    if "s104" in which: out.update(s104(s, classes))
    if "s111" in which: out.update(s111(s))
    if "s223" in which: out.update(s223(s))
    s.log("    %s, %s: %s" % (LEVELS[lv], "LP1's factor" if rule else "LP2's factors", out))
    return out


def run(s):
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.cleanups.append(lambda: s.call("mission", "tough", "auto"))
    s.cleanups.append(lambda: s.party(True))
    old = s.read("lp1.enemyLifeLevel", 1)
    s.cleanups.append(lambda: s.write("lp1.enemyLifeLevel", old, undo=False))
    s.ok("mission", "tough", "humans", "1", "bots", "0")
    # LP2's own factors (runtime .data read by scaleEnemyLife 0x00F73950), for the note: boss / human / VS / Akrid / Akrid attr
    dats = {"Normal": (0x1851794, 0x18518f0, 0x18518a8, 0x18517fc, 0x1851790), "Hard": (0x1851680, 0x18517bc, 0x18518ac, 0x18516b8, 0x1851874),
            "Extreme": (0x18517d0, 0x1851674, 0x185161c, 0x18516c8, 0x1851664), "Easy": (0x1851688, 0x185189c, 0x18516a0, 0x18518d4, 0x1851860)}
    for k, addrs in dats.items():
        s.log("    LP2 %s factors: %s" % (k, [s.read("@0x%08X:f32" % a) for a in addrs]))
    # before: LP2's own factors, one Dongo and the Green Eye on Easy / Extreme
    before = {lv: level(s, lv, 0, ("s104", "s223"), ("uAk09",)) for lv in (0, 3)}
    after = {lv: level(s, lv, 1) for lv in (1, 0, 2, 3)}
    base = after[1]
    s.check("Normal lives found (s104 / s111 / s223)", len(base) >= 6, base=base)
    for lv in (0, 3):
        for c in ("uAk09", "uAk20"):
            b, a = before[lv].get(c), after[lv].get(c)
            s.number("%s_%s_hits_before" % (c, LEVELS[lv]), None if b is None else math.ceil(b / 10))
            s.number("%s_%s_hits_after" % (c, LEVELS[lv]), None if a is None else math.ceil(a / 10))
    for lv in (0, 2, 3):
        for c, n in sorted(base.items()):
            got = after[lv].get(c)
            want = n * FACTOR[lv]
            s.check("%s %s: life %s = Normal %d x LP1's %.2f (%.0f)" % (c, LEVELS[lv], got, n, FACTOR[lv], want),
                    got is not None and abs(got - want) <= max(1.0, 0.002 * want), got=got, want=round(want, 1))
