r"""Squad7 2026-12-09 (Chris: "Gale isn't aligned with the panel when he presses it, he looks a different direction
while pressing"; parity s223-LE05): the s223 leader's facing and spot at the door lock (14/0) and the glass hatch (14/2).
Real LP1 (Leader's game\LP1p tour, work\scratch\leader\ltour_start_lp1.json, the same player teleports as here): at
the lock his ACT 0x1100 turns him (13.43 s, yaw 100) for 0.58 s = turn motion 0xD's 17 frames, then (2, 1) kneels at
yaw 165.6 (slid onto the lock 17250 -50100); at the hatch (2, 2) starts at 17442 -53572, yaw 175.8. Ours (before):
(2, 1) at once at yaw 94-97 (the turn never played: his kneel cut it off), the hatch kneel 60-90 cm short (-53511, the
move's 90 cm arrival radius). Now LP1's turn act plays first (lp1_leadermot.cpp Lp1SquadTurnMotion, [LP1Test]
SquadTurnMotion) and his hatch run ends within 10 cm of LP1's spot.
Squad7 2026-12-22 (squad7e): the hatch kneel holds where 0x308's root took him (LP1 37 cm forward, -53609; ours had
fallen back to 3-15 cm): lp1_leadermot.cpp pins him from 0x308 frame 35 with the layer's root motion off."""
NAME = "s223 Gale faces the lock panel (LP1 165.6 deg) and kneels at LP1's hatch spot (175.8 deg)"
NEEDS = None
TAGS = ("squad7d", "squad7e", "s223")
XFAIL = None

import math
import os
import sys
import time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _squad3 as Q  # noqa: E402

STEPS = [(17855, 60, -49192, 12), (17064, 1443, -50021, 18), (17590, 1518, -50455, 3), (17475, 1518, -50850, 6),
         (17448, 1518, -52000, 4), (17448, 1518, -52500, 14)]


def leader(s):
    for m in s.call("mission", "squad").get("members", []):
        if m.get("leader") and not m.get("vs"):
            return m
    return {}


def wrap(d):
    while d > 180:
        d -= 360
    while d < -180:
        d += 360
    return d


def run(s):
    s.call("cheat", "notarget", "on")
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    Q.start(s)
    seq = s.event_seq()
    seen = {}   # act -> (t, pos, yaw) at its first sample (the kneels); turns: the last start before the lock kneel
    after = {}  # act -> (pos, yaw) ~0.6 s into it
    held = {}   # act -> (pos, yaw) ~3 s into it (the hatch hold)
    t0 = time.time()
    cur, lastTurn = None, None
    for (x, y, z, wait) in STEPS:
        s.teleport(x, y + 30, z, settle=0)
        end = time.time() + wait
        while time.time() < end:
            m = leader(s)
            a = m.get("actNo")
            if a:
                t = time.time() - t0
                if a != cur:
                    cur = a
                    if a == "0x2002" and "0x0102" not in seen:
                        lastTurn = (t, m.get("pos"), m.get("yaw"))
                if a not in seen:
                    seen[a] = (t, m.get("pos"), m.get("yaw"))
                elif a not in after and t - seen[a][0] >= 0.6:
                    after[a] = (m.get("pos"), m.get("yaw"))
                elif a not in held and t - seen[a][0] >= 3.0:
                    held[a] = (m.get("pos"), m.get("yaw"))
            s.sleep(0.08)
    if lastTurn:
        seen["0x2002"] = lastTurn
    s.check("the leader knelt at the lock (2, 1) and at the hatch (2, 2)", "0x0102" in after and "0x0202" in after,
            acts=sorted(seen))
    turns = [e for e in s.events(seq, "lp1_log") if "squad turn act by npc leader" in str(e.get("text") or e.get("msg") or "")]
    s.number("leader_turn_acts", len(turns))
    if "0x2002" in seen and "0x0102" in seen:
        s.number("lock_turn_to_kneel_s", round(seen["0x0102"][0] - seen["0x2002"][0], 2), " s")
        s.check("the lock kneel starts when his turn act ends (LP1 0.58 s; turn motion 0xD 17 frames)",
                0.35 <= seen["0x0102"][0] - seen["0x2002"][0] <= 1.0, turn=seen["0x2002"], kneel=seen["0x0102"])
    else:
        s.check("a turn act (2, 0x20) before the lock kneel", False, acts=sorted(seen))
    if "0x0102" in after:
        p, y = after["0x0102"]
        s.number("lock_kneel_yaw", round(y, 1), " deg")
        s.check("he faces the lock panel as LP1 (165.6 deg +- 15)", abs(wrap(y - 165.6)) <= 15, yaw=y, pos=p)
        s.check("on the lock (LP1 17250 -50100, within 40 cm)", math.hypot(p[0] - 17250, p[2] + 50100) <= 40, pos=p)
    if "0x0202" in seen:
        p, y = seen["0x0202"][1], seen["0x0202"][2]
        s.number("hatch_kneel_yaw", round(y, 1), " deg")
        s.number("hatch_kneel_off_cm", round(math.hypot(p[0] - 17442, p[2] + 53572)), " cm")
        s.check("at the hatch he faces it as LP1 (175.8 deg +- 15)", abs(wrap(y - 175.8)) <= 15, yaw=y)
        s.check("he kneels where LP1 starts it (17442 -53572, within 30 cm; was 60-90 cm short)",
                math.hypot(p[0] - 17442, p[2] + 53572) <= 30, pos=p)
    if "0x0202" in seen and "0x0202" in held:
        z0, z1 = seen["0x0202"][1][2], held["0x0202"][0][2]
        s.number("hatch_hold_fwd_cm", round(z0 - z1), " cm")
        s.check("the hatch kneel holds where its slide took him (LP1 37 cm forward of the start; ours fell back to 3-15)",
                25 <= z0 - z1 <= 50, start=seen["0x0202"][1], held=held["0x0202"][0])
