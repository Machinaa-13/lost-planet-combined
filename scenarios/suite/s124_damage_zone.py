r"""Odds 2026-11-08 (leftover item 5): s124's uOm8303 (mode 4) = LP1's invisible damage zone: 7 capsules from
collision\om\om8303\om8303_s122, armed every 30 frames with attack data 0x00CB2698 (10 damage). Measured in LP1
(game\LP1m): stepping in takes 10 of 1000 life and knocks you out. Ours: work\lp1-port\lp1_hazard.py ->
lpc\s124\hazards.txt, lp1_odds.cpp ([LP1Test] Hazards=1): 1 % of your max life, stagger, pushed out of the capsule.
Checks: stand in capsule 4 -> a hit, life lower, pushed to >= the capsule radius from its axis; 3 m away -> no hit."""
# Odds 2026-11-08
NAME = "s124: LP1's invisible damage zone (uOm8303) hurts and pushes you out"
NEEDS = None
TAGS = ("lp1", "mission", "s124", "odds")
XFAIL = None


def run(s):
    s.call("cheat", "god", "off")
    s.call("notarget", "on")
    s.cleanups.append(lambda: s.call("notarget", "off"))
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    s.warp("lp1 124")
    o = s.ok("mission", "odds")
    hz = o.get("hazards", [])
    s.check("1 damage zone with 7 capsules", len(hz) == 1 and hz[0].get("capsules") == 7, hazards=hz)
    s.teleport(-17733.0, -11807.0, 87400.0)   # 3 m from capsule 4
    s.sleep(2.5)
    h0 = s.ok("mission", "odds").get("hazard_hits", 0)
    s.check("outside: no hit", h0 == o.get("hazard_hits", 0), hits=h0)
    s.teleport(-17733.0, -11850.0, 86417.0)   # capsule 4's middle (radius 161)
    s.sleep(1.5)
    o2 = s.ok("mission", "odds")
    hits = o2.get("hazard_hits", 0) - h0
    s.number("hits_in_1_5s", hits)
    s.check("inside: hit at least once", hits >= 1, hits=hits)
    ev = [e for e in o2.get("events", []) if e.startswith("damage zone")]
    s.check("life went down by 1 % of max", any("-> 99.0" in e or "(LP1 10 of 1000)" in e for e in ev), last=ev[-1:] if ev else None)
    p = s.pos()
    s.check("pushed out of capsule 4 (z <= 86417 - 161 or >= +161, or moved away)", abs(p[2] - 86417.0) > 150.0 or abs(p[0] + 17733.0) > 150.0, pos=p)
