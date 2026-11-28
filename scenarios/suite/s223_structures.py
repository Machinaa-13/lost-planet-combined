"""Flicker2 (2026-11-24, WP-D / parity s223-CO02, s223-OB03): s223's uOm8604 NEVEC structures have LP1's collision.

LP1 keeps you out of each structure's push box (rObjAdj, collision\\om\\om8604: 13.7 x 20.7 x 18.7 m body + roof
block); real LP1 stops you at (12538, 75, -53760) walking -x into structure 9 (Walker leg 24, game\\LP1 run 2026-11-08).
Ours: one walk collision file + ScrList slot per structure (lp1_doors.py WALK_SEPARATE), switched off when the
structure breaks (lp1_break.cpp walkslot). Checks: walking into structure 9 from +x stops within 30 cm of LP1's stop
point, from -z at its z face; after `mission break 9 break` both walks get through; `mission break 9 reset` restores."""
import os
import sys

WORK = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(WORK, "lp1ref"))
import walk as W  # noqa: E402

NAME = "s223 uOm8604 structures: LP1 push-box collision, gone when broken"
NEEDS = "lp1 223"
TAGS = ("lp1", "s223", "collision", "walk", "structures")
LP1_STOP = (12538.0, 75.0, -53760.0)
LEGS = [
    {"name": "outside +x into structure 9", "kind": "spot", "start": [12900, 86, -53769],
     "points": [[12900, 86, -53769], [11900, 69, -53750]], "actions": [], "nav": "none", "len_cm": 1000},
    {"name": "from -z into structure 9", "kind": "spot", "start": [11806, 70, -54700],
     "points": [[11806, 70, -54700], [11806, 70, -52000]], "actions": [], "nav": "none", "len_cm": 2700},
]


def walk(s, side, leg):
    # Crumble3 2026-11-28: the legs cross h0 / h29 / s5, which start the Green Eye chain (13/12 ... 13/10, group 100);
    # since Flow4 put its acts on LP1's clock, the group-100 Green Eye's turn (wake + 19 s, LP1 18.9) sweeps the legs'
    # area exactly during the "broken" walks and shoves the walker. Structures, not the Green Eye, are tested here:
    # delete its groups (the stage script's group delete) before every leg.
    for g in (10, 100):
        s.call("mission", "delete", g)
    side.teleport(leg["start"])
    yaw = W.yaw_to(leg["points"][0], leg["points"][1])
    for _ in range(40):
        st = side.state()
        e = W.wrap(yaw - st["yaw"]) if st else 0
        if abs(e) < 6:
            break
        side.steer(e)
        s.sleep(W.TICK)
    side.steer(0.0)
    return W.walk_leg(side, leg, s.log)


def run(s):
    side = W.Ours(s.copy, s.agent)
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    s.cleanups.append(side.release)
    side.skip_demos(6.0)
    side.c("cheat", "god", "on")
    side.c("cheat", "notarget", "on")
    s.cleanups.append(lambda: side.c("cheat", "god", "off"))
    s.cleanups.append(lambda: side.c("cheat", "notarget", "off"))
    s.cleanups.append(lambda: s.call("mission", "break", 9, "reset"))
    side.seq = side.c("events", "seq")["next"]
    side.stage = "s223"
    s.ok("mission", "break", 9, "reset")
    r = walk(s, side, LEGS[0])
    end = r["stuck"][-1]["pos"] if r["stuck"] else r["end"]
    dx = abs(end[0] - LP1_STOP[0]) if end else 1e9
    s.number("stop_x", round(end[0]) if end else -1)
    s.check("intact, +x: stopped at LP1's stop point (x 12538 +- 30 cm)", not r["reached"] and dx <= 30,
            end=[round(v) for v in end] if end else None, lp1=LP1_STOP)
    r = walk(s, side, LEGS[1])
    end = r["stuck"][-1]["pos"] if r["stuck"] else r["end"]
    s.check("intact, -z: stopped at the box's z face (z < -54200)", not r["reached"] and end and end[2] < -54200,
            end=[round(v) for v in end] if end else None)
    s.ok("mission", "break", 9, "break")
    for k, leg in enumerate(LEGS):
        r = walk(s, side, leg)
        s.check("broken: walks through (%s)" % leg["name"], r["reached"], why=r["why"],
                end=[round(v) for v in r["end"]] if r["end"] else None)
    s.ok("mission", "break", 9, "reset")
    r = walk(s, side, LEGS[0])
    s.check("reset: blocked again", not r["reached"])
