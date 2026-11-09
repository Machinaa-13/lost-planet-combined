r"""Odds 2026-11-08 (leftover item 2, Ak10's open item): Green Eye's ported attacks knocked you down but took no life.
LP1 (game\LP1m, s223 Normal): group 10's lunge took 1000 of 1000 life and, with life raised to 100000, all 100000 (a
lethal hit, not a value); standing next to it while it idles / stomps took 0. LP1's damage core 0x00716950 takes the
whole life of a human for hits flagged 0x10000000 / 0x40000000 (the catwalk hits' data +0x18 = 0x90000000). LP2's
core ignores both, so lp1_odds.cpp takes the whole life after it for the lunge / catwalk volumes ([LP1Test]
Ak10Lethal=1); not with cheat god. Ak10's real lunge rarely meets you in a test (kind 9 volumes), so this uses the
test command "mission odds strike <lunge|stomp> 2 2": the same LP2 shell with LP1's converted data, at you.
Checks: stomp: life unchanged; lunge: you die ("Killed by ..." from the owner), god: you live."""
# Odds 2026-11-08
NAME = "Green Eye's lunge is lethal as in LP1 (LP1 attack volume data, mission odds strike)"
NEEDS = None
TAGS = ("lp1", "mission", "s223", "ak10", "odds")
XFAIL = None


def run(s):
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    s.warp("lp1 105")   # any LP1 stage with an Akrid to own the volume
    s.call("cheat", "god", "on")
    n0 = s.ok("mission", "odds").get("lethal_hits", 0)
    s.ok("mission", "odds", "strike", "lunge", "2", "2")
    s.sleep(1.0)
    s.check("god on: the lunge is not lethal", s.ok("mission", "odds").get("lethal_hits", 0) == n0)
    s.call("cheat", "god", "off")
    s.ok("mission", "odds", "strike", "stomp", "2", "2")
    s.sleep(1.0)
    s.check("stomp: not lethal", s.ok("mission", "odds").get("lethal_hits", 0) == n0)
    n1 = n0
    for i in range(4):   # a hit only lands when you are not still reeling from the last one: try a few times
        s.sleep(3.0)
        s.ok("mission", "odds", "strike", "lunge", "2", "2")
        s.sleep(1.0)
        n1 = s.ok("mission", "odds").get("lethal_hits", 0)
        if n1 > n0:
            break
    s.number("lethal_hits", n1 - n0)
    s.check("lunge: lethal (LP1 takes the whole life)", n1 == n0 + 1, hits=n1 - n0)
    s.sleep(8.0)   # respawn at the checkpoint
