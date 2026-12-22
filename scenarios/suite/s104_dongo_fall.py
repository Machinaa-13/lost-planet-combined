r"""Dead3 2026-12-22 (parity m01-EN02): a Dongo (uAk00) killed on s104 falls onto its belly before it freezes, as LP1's.
LP1's death act (0x007343E0 case 0) plays the fall motion 0x75 and leaves step 1 for the ice carcass act only when
motion layer 0 has finished; LP2's (0x00A002A0) leaves at once (byte +0x1F14 = 0) and its ice act stops the motion:
ours froze standing on its legs. lp1_akdeath.cpp hkAk00Death: step 1 waits for the motion's end (max 8 s),
[LP1Test] Lp1DongoFall=1. Measured (work\scratch\dead3\dongo_fall1.json): the hub joint (13, the thorax / abdomen
junction) drops from ~290 to ~110 cm above the body's origin within 3 s, then the ice act (0x16) holds it there.
  1. s104, wake the first Dongo (notarget off until it leaves its burrow), kill it (mLife 0).
  2. it stays in the death act >= 1 s (the fall), the hub ends < 200 cm above the unit's origin, the ice act follows,
     and the hub doesn't move in the frozen second half (no motion loop)."""
NAME = "s104 Dongo falls onto its belly before it freezes (LP1's death act waits for the fall motion)"
NEEDS = None
TAGS = ("s104", "dongo_fall")
XFAIL = None

import time


def rd(s, a, off, t):
    return s.read("@0x%X+0x%X:%s" % (a, off, t))


def run(s):
    s.call("cheat", "god", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    s.warp("lp1 104", fresh=True)
    s.teleport(-2780, -17440, 9803, settle=3)
    s.call("cheat", "notarget", "off")
    s.teleport(-5700, -17750, 3400, settle=0.5)
    us = []
    for _ in range(40):
        us = [u for u in s.units("--kind", "A", "--raw", "--limit", "0") if u["class"] == "uAk00" and u.get("dist", 99) < 30]
        if us and us[0]["pos"][1] > -17850 and abs(us[0]["pos"][0] + 5920.6) > 50:
            break
        s.sleep(1.0)
    s.check("1. a Dongo came out", bool(us))
    if not us:
        return
    s.sleep(3.0)
    s.call("cheat", "notarget", "on")
    a = int(us[0]["addr"], 16)

    def hub_up():
        arr = rd(s, a, 0x254, "u32")
        y = rd(s, a, 0x34, "f32")
        hy = rd(s, arr + 13 * 0x90, 0x84, "f32") if arr else None
        return None if hy is None or y is None else hy - y

    before = hub_up()
    s.write("unit:%s.mLife" % us[0]["ref"], 0, unsafe=True, undo=False)
    t0, log = time.time(), []
    while time.time() - t0 < 8.0:
        w = rd(s, a, 0x18, "u32") or 0
        log.append((round(time.time() - t0, 2), ((w >> 8) & 0xFF) * 256 + ((w >> 16) & 0xFF), hub_up()))
        s.sleep(0.25)
    death = [t for t, act, _ in log if act == 0x400]   # (4, 0x00)
    ice = [t for t, act, _ in log if act == 0x416]     # (4, 0x16)
    late = [h for t, act, h in log if t >= 5.0 and h is not None]
    s.number("hub_before_cm", round(before or 0))
    s.number("hub_after_cm", round(late[-1]) if late else -1)
    s.number("death_act_s", round(max(death) if death else 0, 2))
    s.check("2. the death act ran >= 1 s (the fall motion; ours was 0.5 s)", bool(death) and max(death) >= 1.0,
            death_until=max(death) if death else None)
    s.check("2. the ice act followed", bool(ice), first_ice=min(ice) if ice else None)
    s.check("2. on its belly: hub < 200 cm above the origin (standing ~290)", bool(late) and late[-1] < 200,
            before=round(before or 0), after=round(late[-1]) if late else None)
    s.check("2. frozen still: the hub moves < 10 cm over the last 3 s", bool(late) and max(late) - min(late) < 10,
            spread=round(max(late) - min(late), 1) if late else None)
