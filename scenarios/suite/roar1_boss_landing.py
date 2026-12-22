r"""Roar1 2026-12-10 (parity s111-AU04 / s111 boss): where s111's uAk40 lands after its first drop, and its roar.
LP1 (game\LP1x, work\scratch\roar1\drops_lp1_*.json; 15 drops from Hive2's s0 spot (874, 1579, -32286), you standing):
the ceiling act's step 3 crawls over you until cThink::findNearestPlayer says < 13 m, then drops; the boss lands
2.5-6.2 m from you and roars (act (1, 0x40), motion 0x50) at once in 5 of 15, within 4 s in 7 of 15.
Ours before: LP2's search answers a weighted distance (x 0.5), so the drop came in step 3's first frame from ~28 m; the
boss landed 10-24 m away facing ~95 deg off and roared in 4 of 10 only after turning (1.1-8.2 s). Fix: lp1_boss.cpp
CeilNearest ([LP1Test] BossDropDistance=1) answers the true 3D distance at that one call (0x00A72076)."""
import math
import time

NAME = "s111: uAk40 drops within 13 m of you and lands near you (LP1's drop distance)"
NEEDS = None
TAGS = ("lp1", "s111", "boss", "roar1")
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

    def pos():
        v = [s.read("@0x%X:f32" % (A + 0x30 + 4 * i)) for i in range(3)]
        return None if None in v else v

    rows, last, t0 = [], None, time.time()
    drop_from, land_at, landed, roar = None, None, None, None
    while time.time() - t0 < 26:
        w = s.read("@0x%X:u32" % (A + 0x18)) or 0
        k = ((w >> 8) & 0xFF, (w >> 16) & 0xFF, (w >> 24) & 0xFF)
        if k != last:
            t = round(time.time() - t0, 2)
            rows.append((t,) + k)
            if k == (2, 0x40, 4) and drop_from is None:
                drop_from = pos()
            if last and last[0] == 2 and k[0] != 2 and landed is None:
                landed, land_at = pos(), t
            if k[:2] == (1, 0x40) and land_at is not None and roar is None:
                roar = round(t - land_at, 2)
            last = k
        if roar is not None or (land_at is not None and time.time() - t0 > land_at + 8):
            break
        s.sleep(0.03)
    s.log("    acts: " + ", ".join("%.2f (%d, 0x%02X) %d" % r for r in rows[:20]))
    d0 = math.dist(drop_from, ME) if drop_from else None
    d1 = math.hypot(landed[0] - ME[0], landed[2] - ME[2]) if landed else None
    if d0 is not None:
        s.number("drop_start_distance", round(d0), " cm (LP1: under 1300, the step-3 test)")
    if d1 is not None:
        s.number("landing_distance_2d", round(d1), " cm (LP1 254-624 in 15 drops; ours before 940-2400)")
    s.number("roar_after_landing", roar if roar is not None else -1, " s (-1 = none in 8 s; LP1: 0.0 in 5 of 15, <= 4 s in 7)")
    s.check("the drop starts within 13 m of you (LP1's step-3 distance; ours was ~28 m)", d0 is not None and d0 < 1350, d0=d0)
    s.check("it lands within 8 m of you (LP1 2.5-6.2 m; ours was 9.4-24 m)", d1 is not None and d1 < 800, d1=d1)
