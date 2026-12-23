r"""Roar2 2026-12-22 (parity s111 boss): s111's uAk40 climbs the dome on its ceiling crawl and comes down to the floor,
as LP1's does. LP1 (game\LP1x, work\scratch\roar2\lp1scr.log, you at Hive2's s0 spot (874, 1579, -32286)): from its
perch (-460, 3241, -31090) the crawl climbs to (521, 5637, -32450), comes down the far wall (1976, 4293, -34089), reaches
the floor 2.75 s in (hit flag 0x2, jump state 3) and drops (step 3) when its floor contact sets bit 0, 4.4 s in.
Ours before: stuck at (-950, 3540, -30960) and fell off facing away. Two causes: (1) LP1 loads a second walk collision
from code (cScr111::vfunc_05: scr\stage1\s111\ataris111_e3 in slot 5) that the port never loaded: lp1_doors.py s111
now writes it (CODE_COLS); (2) LP1 creates the boss at the group-6 wake, ours ran while hidden and started the crawl
from another perch: lp1_boss.cpp holds it at its set pose until the wake ([LP1Test] BossHoldAsleep=1)."""
import time

NAME = "s111: uAk40's ceiling crawl climbs the dome and comes down to the floor (LP1's path)"
NEEDS = None
TAGS = ("lp1", "s111", "boss", "roar2", "lp1_doors")   # Roar4: lp1_doors writes the dome hull
XFAIL = None
ME = (874.0, 1579.0, -32286.0)


def run(s):
    s.call("cheat", "god", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.write("cheat.notarget", 0)
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    s.warp("lp1 104")
    s.warp("lp1 111")
    s.teleport(*ME, settle=1.0)
    b, t0 = None, time.time()
    while time.time() - t0 < 10 and not b:
        us = s.units("--class", "uAk40", "--raw")
        b = us[0] if us else None
        s.sleep(0.2)
    s.check("uAk40 there after the wake", b is not None)
    if not b:
        return
    A = int(b["addr"], 16)

    def act():
        w = s.read("@0x%X:u32" % (A + 0x18)) or 0
        return (w >> 8) & 0xFF, (w >> 16) & 0xFF, (w >> 24) & 0xFF

    def pos():
        v = [s.read("@0x%X:f32" % (A + 0x30 + 4 * i)) for i in range(3)]
        return None if None in v else v

    t0 = time.time()
    while time.time() - t0 < 12 and act() != (2, 0x40, 2):
        s.sleep(0.02)
    start = pos()
    s.check("the ceiling crawl starts (act (2, 0x40) step 2)", start is not None and act() == (2, 0x40, 2))
    if start is None:
        return
    s.number("perch", [round(x) for x in start], " (LP1 (-460, 3241, -31090))")
    t1, top, floor_at, drop_at, trail = time.time(), start, None, None, []
    while time.time() - t1 < 10:
        p, k = pos(), act()
        t = round(time.time() - t1, 2)
        if p:
            trail.append((t, [round(x) for x in p]))
            if p[1] > top[1]:
                top = p
            js = s.read("@0x%X:u32" % (A + 0x17C0))
            if floor_at is None and top[1] > 5000 and p[1] < 2500 and js in (1, 3):
                floor_at = t
        if k[:2] == (2, 0x40) and k[2] >= 3:
            drop_at = t
            break
        s.sleep(0.03)
    s.log("    path: " + ", ".join("%.1f %s" % r for r in trail[::12]))
    s.number("dome_top", [round(x) for x in top], " (LP1 (521, 5637, -32450))")
    s.number("floor_after", floor_at if floor_at is not None else -1, " s (LP1 2.75)")
    s.number("drop_after", drop_at if drop_at is not None else -1, " s (LP1 4.4 by its own floor contact)")
    s.check("it climbs the dome (top above y 5000; LP1 5637, ours was stuck at 3540)", top[1] > 5000, top=top)
    s.check("it comes down to the floor within 5 s (LP1 2.75 s)", floor_at is not None and floor_at < 5, floor_at=floor_at)
    s.check("then it drops (step 3) within 8 s of the crawl's start (LP1 4.4 s)", drop_at is not None and drop_at < 8, drop_at=drop_at)
