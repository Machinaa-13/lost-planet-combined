"""Forge6 (2026-12-10): Construct selection, groups, prefabs, magnets for tilted blocks, tilted kill zones
(notes/construct.md "Round 6"). Dev room, door only (plus the fake pad for LB + A):
- select by ids, by a box on the ground, and by pointing (LB + A); the selection moves, turns about its centre (spawns
  stay upright and only turn), tilts, duplicates (copies keep their layout), deletes and locks as one undo step;
- a prefab saved from the selection is a file of its own, placed again after `new` turned to a given yaw, and placed
  on another map (LP2 chapter 1-1);
- a tilted slab carried next to an equally tilted slab snaps flush onto its plane;
- a kill zone tilted 30 deg kills by its turned box: the floor under its raised front is safe, under its back is not."""
import math
import os

NAME = "construct: selection, groups, prefabs (also on another map), tilted magnets, tilted kill zones (dev room)"
NEEDS = "dev"
TAGS = ("construct",)
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
PREFAB = "Scenario Kit"


def new_id(r):
    return int(r["new"].split()[0][1:])


def items(s):
    return {i["id"]: i for i in s.ok("construct", "list")["items"]}


def near(a, b, tol=1.0):
    return all(abs(x - y) < tol for x, y in zip(a, b))


def run(s):
    st = s.ok("construct", "enable")
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    s.cleanups.append(lambda: s.call("construct", "off"))
    s.cleanups.append(lambda: s.call("construct", "new"))
    s.cleanups.append(lambda: s.call("construct", "grid", 50))
    s.cleanups.append(lambda: s.call("construct", "carry", "off"))
    pf = os.path.join(ROOT, "game", s.copy, "nativePC", "lpc", "construct", "prefabs", PREFAB + ".json")
    s.cleanups.append(lambda: os.path.exists(pf) and os.remove(pf))
    s.ok("construct", "new")
    s.ok("construct", "edit")
    a = new_id(s.ok("construct", "place", "platform", 0, 0, 1000, 0))
    b = new_id(s.ok("construct", "place", "platform", 400, 0, 1000, 0))
    sp = new_id(s.ok("construct", "place", "spawn", 200, 0, 1400, 0))

    # --- the selection moves / turns / tilts as one
    s.ok("construct", "select", a, b, sp)
    s.check("three selected", s.ok("construct", "status").get("selected") == [a, b, sp])
    s.ok("construct", "group", "move", 0, 0, 500)
    L = items(s)
    s.check("group move: all three +5 m in z", near(L[a]["pos"], [0, 0, 1500]) and near(L[b]["pos"], [400, 0, 1500]) and near(L[sp]["pos"], [200, 0, 1900]),
            got={k: v["pos"] for k, v in L.items()})
    s.ok("construct", "undo")
    L = items(s)
    s.check("one undo puts all three back", near(L[a]["pos"], [0, 0, 1000]) and near(L[sp]["pos"], [200, 0, 1400]))
    s.ok("construct", "group", "rotate", 90)
    L = items(s)
    s.check("group turn 90 deg about its centre (200, 1200): platform to (0, 1400), spawn to (400, 1200), both yaw 90",
            near(L[a]["pos"], [0, 0, 1400]) and near(L[sp]["pos"], [400, 0, 1200]) and abs(L[a]["yaw"] - 90) < 0.01 and abs(L[sp]["yaw"] - 90) < 0.01,
            a=L[a], spawn=L[sp])
    s.ok("construct", "undo")
    s.ok("construct", "group", "pitch", 15)
    L = items(s)
    s.check("group tilt: the blocks tilt 15 deg, the spawn stays upright", abs(L[a].get("pitch", 0) - 15) < 0.01 and abs(L[b].get("pitch", 0) - 15) < 0.01
            and "pitch" not in L[sp], a=L[a], spawn=L[sp])
    s.ok("construct", "undo")

    # --- box select, pointing (LB + A on the pad), lock, delete, duplicate
    s.ok("construct", "select", "none")
    s.ok("construct", "select", "box", -100, 900, 500, 1100)
    s.check("box select takes the two platforms, not the spawn", sorted(s.ok("construct", "status")["selected"]) == sorted([a, b]))
    s.ok("construct", "cam", 200, 500, 700, 0, -math.degrees(math.atan2(500 - 90, 700)))   # pointing at the spawn's marker (90 cm up)
    s.sleep(0.4)
    hov = s.ok("construct", "status").get("hover")
    s.ok("construct", "pad", "lb+a", 0, 0, 0, 0, 0, 0, 0.1)
    s.sleep(0.8)
    sel = s.ok("construct", "status")["selected"]
    s.check("LB + A on the pad adds what you point at", hov == sp and sp in sel and len(sel) == 3, hover=hov, selected=sel)
    s.ok("construct", "group", "lock")
    r = s.call("construct", "group", "move", 0, 0, 100)
    s.check("a locked group refuses to move (with the reason)", not r.get("ok") and "locked" in str(r.get("error")), r=r)
    s.ok("construct", "group", "lock")
    n0 = len(items(s))
    s.ok("construct", "group", "delete")
    s.check("group delete removes all three", len(items(s)) == n0 - 3)
    s.ok("construct", "undo")
    L = items(s)
    s.check("undo brings all three back", len(L) == n0 and a in L and b in L and sp in L)
    s.ok("construct", "select", a, b)
    s.ok("construct", "grid", 0)
    s.ok("construct", "cam", 1500, 600, 0, 0, -40)
    s.ok("construct", "group", "dup")
    st = s.ok("construct", "status")
    s.check("duplicate: two copies in hand", st.get("carrying") == 2, carrying=st.get("carrying"))
    s.ok("construct", "drop")
    L = items(s)
    new = sorted(k for k in L if k not in (a, b, sp))
    s.check("the copies keep their layout (4 m apart in x, same height and facing)", len(new) == 2 and
            near([L[new[1]]["pos"][k] - L[new[0]]["pos"][k] for k in range(3)], [400, 0, 0], 0.5) and L[new[0]]["yaw"] == L[new[1]]["yaw"],
            copies=[L[k] for k in new])
    for k in new:
        s.ok("construct", "delete", k)

    # --- prefabs
    s.ok("construct", "select", a, b, sp)
    s.ok("construct", "prefab", "save", *PREFAB.split())
    s.check("prefab saved as its own file", os.path.exists(pf), file=pf)
    s.check("the library lists it", PREFAB in s.ok("construct", "status").get("prefabs", []))
    s.ok("construct", "new")
    s.ok("construct", "prefab", "place", PREFAB, 0, 0, 3000, 90)
    L = sorted(items(s).values(), key=lambda i: i["id"])
    pa = [i for i in L if i["type"] == "piece"]
    ps = [i for i in L if i["type"] == "spawn"]
    s.check("placed after new, turned 90 deg: platforms at (-200, 3200) / (-200, 2800), spawn at (200, 3000)",
            len(L) == 3 and near(pa[0]["pos"], [-200, 0, 3200]) and near(pa[1]["pos"], [-200, 0, 2800]) and near(ps[0]["pos"], [200, 0, 3000])
            and abs(pa[0]["yaw"] - 90) < 0.01, got=L)
    s.check("and selected", len(s.ok("construct", "status")["selected"]) == 3)

    # --- magnets for tilted blocks: a tilted slab carried next to another snaps flush onto its plane
    s.ok("construct", "new")
    S, C = math.sin(math.radians(15)), math.cos(math.radians(15))
    t1 = new_id(s.ok("construct", "place", "floor", 0, 32.4, 600, 0))
    s.ok("construct", "pitch", t1, 15)
    t2 = new_id(s.ok("construct", "place", "floor", 2000, 0, 2000, 0))
    s.ok("construct", "pitch", t2, 15)
    want = [0, 32.4 + 400 * S, 600 + 400 * C]   # the next slab along its slope
    aim = [want[0] + 35, want[1] - 25, want[2] + 30]
    cam = [aim[0], aim[1] + 300, aim[2] - 500]
    d = [aim[k] - cam[k] for k in range(3)]
    yaw = math.degrees(math.atan2(d[0], d[2]))
    pitch = math.degrees(math.atan2(d[1], math.hypot(d[0], d[2])))
    s.ok("construct", "carry", "on", math.sqrt(sum(x * x for x in d)) / 100.0)
    s.ok("construct", "cam", cam[0], cam[1], cam[2], yaw, pitch)
    s.ok("construct", "grab", t2)
    s.sleep(0.4)
    s.ok("construct", "drop")
    s.ok("construct", "carry", "off")
    L = items(s)
    s.check("tilted magnet: the second slab continues the first one's slope", near(L[t2]["pos"], want, 1.0) and abs(L[t2].get("pitch", 0) - 15) < 0.05
            and abs(L[t2].get("roll", 0)) < 0.05, got=L[t2], want=[round(x, 1) for x in want])

    # --- kill zones tilt: the turned box decides
    s.ok("construct", "new")
    s.ok("construct", "place", "spawn", 0, 0, -600, 0)
    z = new_id(s.ok("construct", "place", "killzone", 0, 0, -1500, 0))
    s.ok("construct", "pitch", z, 30)
    s.ok("construct", "save", "scenario_groups")
    s.ok("construct", "new")
    s.ok("construct", "load", "scenario_groups")
    path = os.path.join(ROOT, "game", s.copy, "nativePC", "lpc", "construct", "scenario_groups.json")
    s.cleanups.append(lambda: os.path.exists(path) and os.remove(path))
    s.check("save / load keeps the zone's tilt", abs(items(s)[z].get("pitch", 0) - 30) < 0.01)
    s.ok("construct", "play", "nobake")
    k0 = s.ok("construct", "status")["zone_kills"]
    s.teleport(0, 30, -1330, settle=1.0)
    p = s.pos()
    s.check("under the raised front of the tilted zone: safe (a level box would kill)", math.hypot(p[0], p[2] + 1330) < 80 and
            s.ok("construct", "status")["zone_kills"] == k0, pos=p)
    s.teleport(0, 30, -1650, settle=1.0)
    p = s.pos()
    s.check("under its back: back to the spawn", math.hypot(p[0], p[2] + 600) < 80 and s.ok("construct", "status")["zone_kills"] == k0 + 1, pos=p)
    s.ok("construct", "edit")

    # --- the prefab on another map (LP2 chapter 1-1)
    s.ok("construct", "new")
    s.warp("lp2 1 1", timeout=120)
    s.cleanups.append(lambda: s.warp("dev"))
    s.ok("construct", "edit")
    me = s.pos()
    s.ok("construct", "prefab", "place", PREFAB, me[0], me[1], me[2] + 800, 0)
    s.sleep(1.0)
    L = items(s)
    pieces = [i for i in L.values() if i["type"] == "piece"]
    s.check("the prefab places on another map, its blocks live", len(L) == 3 and len(pieces) == 2 and all(i.get("live") for i in pieces),
            got=list(L.values()))
    s.ok("construct", "new")
