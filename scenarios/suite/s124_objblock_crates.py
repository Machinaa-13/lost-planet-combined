r"""Squad7 2026-12-23 (job "objblock"): s124 with LP1's rule that placed objects don't block the nav mesh
(lp1_objblock.cpp, [LP1Test] Lp1ObjNavBlock=0). LP2 marks the polygons under every object's collision shapes
(cObjAdj::updatePush 0x400000, uOm::updateNavArea 0x80000) and its soldiers path around them; LP1 has no such marks.
With the marks gone the pirates may path over the spots where crates stand: do they run into them? You wake groups
12 / 13 / 14 (set zones 9 / 10 / 11; god on, they fight you) and their positions are sampled every 0.5 s for 12 s per
group. "Inside a crate" = within 50 cm of an object's centre in plan and 150 cm in height (a crate is ~1 m wide).
Checks: pirates are up, none is inside a crate, and they move (not all standing)."""
NAME = "s124: pirates of groups 12-14 don't run into the crates with LP1's no-block rule"
NEEDS = None
TAGS = ("lp1", "mission", "s124", "objblock")

import math
import time

ZONES = [(12, (-16258.9, -12715.2, 82155.6)), (13, (-16273.2, -12700.3, 83746.3)), (14, (-13813.5, -12478.0, 84727.6))]
CRATES = ("uOm8639", "uOm860e", "uOm8646", "uOm8601", "uOm8607", "uOm860f", "uOm8602", "uOm8613")


def run(s):
    s.call("cheat", "god", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    s.warp("lp1 124")
    s.sleep(1.0)
    objs = []
    for c in CRATES:
        objs += [u for u in s.call("units", "--class", c, "--raw", "--limit", "0").get("units", []) if u.get("pos")]
    s.number("objects", len(objs))
    tracks = {}
    for g, stand in ZONES:
        s.teleport(*stand, settle=0.5)
        t0 = time.time()
        while time.time() - t0 < 12.0:
            for u in s.call("units", "--class", "uHm43", "--raw", "--limit", "0").get("units", []):
                if u.get("pos") and math.dist(u["pos"], stand) < 4000:
                    tracks.setdefault(u["addr"], []).append(u["pos"])
            s.sleep(0.5)
    inside = []
    closest = 1e9
    moved = 0
    for addr, tr in tracks.items():
        if math.dist(tr[0], tr[-1]) > 150:
            moved += 1
        for p in tr:
            for o in objs:
                q = o["pos"]
                d = math.hypot(p[0] - q[0], p[2] - q[2])
                closest = min(closest, d)
                if d < 50 and abs(p[1] - q[1]) < 150:
                    inside.append((addr, o["class"], [round(x) for x in p]))
    s.number("pirates", len(tracks))
    s.number("pirates_moved", moved)
    s.number("closest_to_object_cm", round(closest))
    s.number("samples_inside_object", len(inside))
    s.check("pirates of groups 12-14 are up", len(tracks) >= 3, n=len(tracks))
    s.check("no pirate inside a crate", not inside, inside=inside[:6])
    s.check("pirates move", moved >= 1, moved=moved)
