r"""Map111 2026-12-02: with the dev cheat `notarget` on, real LP1 still drops s111's uAk40 from the ceiling ONCE after its
wake (Board3, game\LP1u: 3.6 s into the crawl, "also with LP1's notarget on", then never back up). Ours kept it crawling
on the ceiling for the whole tour (VsMove2 had switched the drop assist off under notarget because it dropped the boss
onto a VS under test every 3.6 s). lp1_boss.cpp now lets the timer drop run once per boss under notarget (no hit drops,
no repeats); a boss of a new area instance at a reused address gets its own drop (AreaExitCount)."""
NAME = "s111: under notarget uAk40 drops from the ceiling once after its wake (LP1), and stays down"
NEEDS = "lp1 111"
TAGS = ("lp1", "map111", "boss")
XFAIL = None


def boss_y(s):
    u = s.ok("units", "--class", "uAk40").get("units", [])
    return u[0]["pos"][1] if u else None


def run(s):
    s.ok("cheat", "god", "on"); s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.ok("cheat", "notarget", "on"); s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.party(False); s.cleanups.append(lambda: s.party(True))
    s.teleport(120, 1568, -31865, settle=2.0)     # zone h2
    s.teleport(874, 1579, -32286, settle=0.5)     # zone s0: group 6, uAk40 wakes on the ceiling
    down_at, ys = None, []
    for i in range(50):                           # LP1: drop ~3.6 s into the crawl (+ the wake's upright turn)
        s.sleep(0.5)
        y = boss_y(s)
        ys.append(y)
        if y is not None and y < 2300:
            down_at = (i + 1) * 0.5
            break
    s.number("boss on the floor after", down_at, "s")
    s.check("the boss came down from the ceiling under notarget (LP1 drops it once)", down_at is not None and down_at <= 20,
            down_at=down_at, ys=[round(y) for y in ys if y is not None][-6:])
    stay = []
    for _ in range(16):
        s.sleep(0.5)
        stay.append(boss_y(s))
    s.check("it stays on the floor (no climb back / re-drop loop)", all(y is not None and y < 2500 for y in stay),
            ys=[round(y) for y in stay if y is not None])
