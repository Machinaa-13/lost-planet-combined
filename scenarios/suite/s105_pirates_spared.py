r"""Odds 2026-11-08 (leftover item 4, Fence's s105 find): three uHm43 of group 23 died after zone s6 / h8 (LP1 0).
Cause (lp1_odds.cpp death watch): group 23's uAk89 (LP2 class code, power group 3) killed them (75 / 112.5 a hit,
LP2 life 120), and a pirate's stray shot hit another (60). LP1 (game\LP1m): the uAk89 targets the pirates for 26 s and
they shoot it from 7456 to 1872, no pirate loses any life: LP1's computer side is one team (+0xD86 = 3). Fix: on LP1
stages an enemy human takes no damage from another computer-side unit ([LP1Test] SameSideSpare=1). Checks: wake group
23 the way the compare tour does, 25 s, no uHm43 killed, hits were spared."""
# Odds 2026-11-08
NAME = "s105: group 23's pirates survive their uAk89 (LP1's enemies don't hurt each other)"
NEEDS = None
TAGS = ("lp1", "mission", "s105", "odds")
XFAIL = None


def run(s):
    s.call("cheat", "god", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.call("notarget", "on")
    s.cleanups.append(lambda: s.call("notarget", "off"))
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    s.warp("lp1 105")
    before = s.ok("mission", "odds").get("spared_hits", 0)
    seq = s.event_seq()
    s.teleport(-6126.0, -16523.0, -5445.0)
    w = s.wait_event("lp1_log", since=seq, timeout=10, text="*group 23 woken*")
    s.check("zone s6 wakes group 23", w.get("ok"))
    s.sleep(6.0)
    s.teleport(-7302.0, -16850.0, -4375.0)   # h8: event 1:6, as Fence's tour
    # Turbo3 2026-12-23: the hits come from their uAk89, and the pirates kill it 15..25 s after it woke: in one run of
    # three before it had hit any of them ("spared 0"), and nobody can after that. So its life is kept full until the
    # first such hit (at most 90 s); at least 25 s in all, and no pirate may die in any of it
    ak = [u["ref"] for u in s.units("--class", "uAk89", "--kind", "all") if u.get("life")]
    s.check("their uAk89 is awake", bool(ak))
    t = 0.0
    while t < 25.0 or (t < 90.0 and s.ok("mission", "odds").get("spared_hits", 0) <= before):
        for r in ak:
            m = s.call("read", "unit:%s.mLifeMax" % r).get("value")
            if m:
                s.call("write", "unit:%s.mLife" % r, m, unsafe=True)
        s.sleep(1.0)
        t += 1.0
    s.number("fight_s", t, " s")
    evs = s.events(seq)
    killed = [e for e in evs if e.get("kind") == "unit_killed" and e.get("class") == "uHm43"]
    for e in killed[:4]:
        s.log("   killed: %s" % e)
    after = s.ok("mission", "odds").get("spared_hits", 0)
    s.number("uhm43_killed", len(killed))
    s.number("spared_hits", after - before)
    s.check("no uHm43 killed (LP1 0)", not killed, killed=len(killed))
    s.check("same-side hits were spared", after > before, spared=after - before)
