"""Break2 (2026-12-09, parity s104-OB02): s104's five uOm8200 gas canisters keep you off like LP1's push box.

LP1 (`notes\\lp1-rules\\units.md` uOm8200): no Havok prop; its rObjAdj is one capsule (r 40, segment (0, 0, -80)..
(0, 0, 60) in model space) that pushes characters off; the five canisters never move (4 LP1 tours). Ours:
lp1_doors.py WALK_FROM_OBJA + WALK_OBJA_TOP turn each capsule into a walk-collision column (ScrList slot 2,
lpc\\s104\\doors\\walk_props). Checks: the five canister doors carry walkslot 2; walking at canister 3 (door 3, its
segment along world x) stops at its side like LP1's capsule (40 cm + your radius) instead of walking through; and
nothing else in s104 moves because of it: no unit stands inside a column, and over 8 s no object / VS moves."""
import math
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from lib import ROOT  # noqa: E402
from s104_parking_lot import walk_to  # noqa: E402

NAME = "s104: the uOm8200 canisters stop you like LP1's push capsule; nothing else moves"
NEEDS = "lp1 104"
TAGS = ("lp1", "collision", "walk", "objects", "break2")
XFAIL = None


def local(p, m, pos):
    """world point -> the canister's model space (m = 16-float model -> world matrix, rows = model axes)"""
    d = [p[i] - pos[i] for i in range(3)]
    return [sum(d[i] * m[4 * r + i] for i in range(3)) for r in range(3)]


def inside(p, m, pos, pad=0.0):
    x, y, z = local(p, m, pos)
    return -40 - pad <= x <= 40 + pad and -250 <= y <= 250 and -120 - pad <= z <= 100 + pad


def placed_units(s):
    """ref -> unit with its address; without units whose position isn't a number (nan / inf comes as text)"""
    return {u["ref"]: u for u in s.units("--kind", "all", "--limit", "0", "--raw")
            if u.get("pos") and all(isinstance(v, (int, float)) for v in u["pos"])}


def run(s):
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    s.ok("cheat", "god", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.ok("cheat", "notarget", "on")
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.cleanups.append(lambda: s.write("dev.keys", 0, undo=False))
    s.cleanups.append(lambda: s.write("dev.turn", 0, undo=False))
    cans = [d for d in s.ok("mission", "doors")["doors"] if d.get("cls") == "uOm8200"]
    tab = os.path.join(ROOT, "game", s.copy, "nativePC", "lpc", "s104", "doors.txt")
    lines = [l for l in open(tab, encoding="latin1").read().splitlines() if "cls=uOm8200" in l] if os.path.exists(tab) else []
    s.check("five canisters, each with walk collision slot 2 (lp1_doors.py s104)",
            len(cans) == 5 and len(lines) == 5 and all(" walkslot=2" in l for l in lines),
            doors=[d["n"] for d in cans], walkslots=[l.count("walkslot=2") for l in lines])
    units0 = placed_units(s)
    own = {int(d["unit"], 16) for d in cans}   # Doors1 2026-12-23: they are units themselves now (lit uPlanetModel)
    stuck = [(u["class"], [round(v) for v in u["pos"]]) for u in units0.values()
             if any(inside(u["pos"], d["matrix"], d["pos"], 20) for d in cans) and int(str(u.get("addr") or "0"), 16) not in own]
    s.check("no unit stands inside a canister column", not stuck, units=stuck[:8])
    c3 = next((d for d in cans if d["n"] == 3), None)
    if c3:
        p = c3["pos"]
        start, goal = (p[0] - 10, p[1] + 30, p[2] + 450), (p[0] - 10, p[1], p[2] - 450)
        s.teleport(*start, settle=1.0)
        reached, best, end = walk_to(s, goal, timeout=8.0)
        lz = local(end, c3["matrix"], p)
        gap = end[2] - p[2]   # door 3's segment runs along world x: the stop is in z
        s.number("stop_gap_cm", round(gap))
        s.check("canister 3: walking at its side stops 40 cm + your radius from its axis (LP1's capsule), not through",
                not reached and 40 <= gap <= 140, gap=round(gap), end=[round(v) for v in end], local=[round(v) for v in lz])
    s.sleep(8.0)
    units1 = placed_units(s)
    moved = []
    for ref, u in units1.items():
        u0 = units0.get(ref)
        if not u0 or u.get("k") not in ("O", "V") or u.get("you"):
            continue
        d = math.dist(u["pos"], u0["pos"])
        if d > 5:
            moved.append((u["class"], round(d)))
    s.check("no object / VS moved in 8 s (canisters included)", not moved, moved=moved[:10],
            objects=sum(1 for u in units1.values() if u.get("k") in ("O", "V")))
