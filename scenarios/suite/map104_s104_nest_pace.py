r"""Map104 2026-12-02 (parity s104-TI07): s104 group 41's two uAk0E nests make one uAk0B each per tick, never two at
once. LP1 (Retour2 run4 a): one per nest at the wake, then one every 2.8 s (86.9 / 89.7 / 92.5 / 95.3). Ours before:
0.03 / 3.16 x2 / 6.13 (our 2.8 s no-target tick and LP2's own think, ~3.03 s, on the same frame). lp1_akrid.cpp:
the no-target tick stays out while LP2's think acts on the nest ([LP1Test] Lp1NestHandover)."""
import time
NAME = "s104 nests: one child per nest per tick (no double spawns)"
NEEDS = "lp1 104"
TAGS = ("lp1", "map104", "akrid")
XFAIL = None


def count(s):
    u = s.call("dev", "units").get("units", [])
    return sum(1 for x in u if x.get("class") == "uAk0B" and x.get("group") == 41 and not x.get("dormant"))


def run(s):
    s.ok("cheat", "god", "on"); s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.party(False); s.cleanups.append(lambda: s.party(True))
    n0 = count(s)
    s.check("group 41 asleep at the start (no uAk0B yet)", n0 == 0, n=n0)
    s.teleport(-2780, -17449, 9804)          # zone s7 wakes group 41 (2 uAk0E, mInitNum 4 each)
    t0 = time.time(); last = 0; steps = []
    while time.time() - t0 < 11.0:
        n = count(s)
        if n != last:
            steps.append((round(time.time() - t0, 2), n - last)); last = n
        s.sleep(0.05)
    s.number("steps", str(steps))
    s.check("children came (8 = 2 nests x 4)", last == 8, steps=steps)
    s.check("never more than one per nest at a time (step of at most 2)", all(d <= 2 for _, d in steps), steps=steps)
    s.check("at least 3 separate ticks", len(steps) >= 3, steps=steps)
    gaps = [round(b[0] - a[0], 2) for a, b in zip(steps, steps[1:])]
    s.number("tick_gaps", str(gaps))
    # LP1 2.8 / 2.8 / 2.8; ours 3.1 / 2.8 / 2.85 (the first tick waits for the nest's wake act to end)
    s.check("LP1's 2.8 s between the later ticks (2.6..3.0; LP2's own think was 3.03)", all(2.6 <= g <= 3.0 for g in gaps[1:]), gaps=gaps)
    s.check("first gap under 3.3 s", bool(gaps) and gaps[0] < 3.3, gaps=gaps)
