r"""Map104 2026-12-02: a Sepia (uAk0B) bite on an s104 object does LP1's damage. Real LP1 (LP1t hitlog, parking lot,
work\scratch\map104\lp1drums.json): bite 120 on a drum of life 200 (two bites, then the 700 blast). Ours before: LP2's
bite 45 on our /10 lives (drum 20, car 40): one bite broke a drum. lp1_tough.cpp now gives objects the [Melee] factor
(uAk0B 0.26667: 45 -> 12). Stands among the parking-lot drums / cars by group 5's nests for up to 90 s."""
import time
NAME = "s104: Sepia bites on drums / cars do LP1's damage (12 = LP1 120 / 10)"
NEEDS = "lp1 104"
TAGS = ("lp1", "map104", "objects")
XFAIL = None


def run(s):
    s.ok("cheat", "god", "on"); s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.party(False); s.cleanups.append(lambda: s.party(True))
    s.ok("mission", "objdmg", "on"); s.cleanups.append(lambda: s.call("mission", "objdmg", "off"))
    s.teleport(-5747, -17975, 2156, settle=2.0)    # zone set 4: group 5 (the parking-lot nests)
    s.teleport(-11250, -18300, 560)                # between the drums
    bites = []
    t0 = time.time()
    while time.time() - t0 < 90 and len(bites) < 2:
        log = s.ok("mission", "objdmg").get("log", [])
        bites = [h for h in log if (h.get("data30") or "").startswith("42340000 003203E8")]   # LP2's uAk0B bite (45.0)
        s.sleep(2.0)
    s.number("bites_seen", len(bites))
    for h in bites:
        s.check("bite on %s does 12 (LP2's 45 x 0.26667)" % h.get("victim"), abs(h.get("dmg", 0) - 12) < 0.6, dmg=h.get("dmg"))
    s.check("tough: object melee rule on", bool(s.ok("mission", "tough").get("object_melee")))
