"""Forge1 (2026-12-08): Construct, the map editing mode (notes/construct.md). In the dev room, through door commands
only: edit mode on, place a player spawn / a weapon / a Vital Suit / an enemy spawner, move, rotate, delete, undo, redo,
save, clear, load = the same layout, live units back, play-test starts you at the placed spawn, off.
Construct is off by default ([Construct] Enabled=0): the scenario turns it on for the session (door 'construct enable')
and saves to its own file (lpc\\construct\\scenario_basics.json, deleted at the end), never the dev room's own layout."""
import os

NAME = "construct: place, move, delete, undo, save, reload = same layout, play-test spawn (dev room)"
NEEDS = "dev"
TAGS = ("construct",)

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
FILE = "scenario_basics"


def layout(s):
    r = s.ok("construct", "list")
    return [(i["type"], i.get("class", ""), tuple(round(v) for v in i["pos"]), round(i["yaw"]) % 360, bool(i.get("live")))
            for i in r["items"]]


def run(s):
    s.ok("construct", "enable")
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    s.cleanups.append(lambda: s.call("construct", "off"))
    s.cleanups.append(lambda: s.call("construct", "new"))
    path = os.path.join(ROOT, "game", s.copy, "nativePC", "lpc", "construct", FILE + ".json")
    s.cleanups.append(lambda: os.path.exists(path) and os.remove(path))

    p = s.pos()
    x0, y0, z0 = p[0], p[1], p[2]
    s.ok("construct", "new")
    s.ok("construct", "edit")
    st = s.ok("construct", "status")
    s.check("edit mode", st["mode"] == "edit", mode=st["mode"])

    # place: spawn 3 m behind, a machine gun, a VS, an enemy spawner (marker only in edit)
    s.ok("construct", "place", "spawn", x0, y0, z0 - 300, 0)
    s.ok("construct", "place", "uWp30", x0 + 200, y0, z0 + 200, 90)
    s.ok("construct", "place", "uVs00", x0, y0, z0 + 900, 180)
    s.ok("construct", "place", "uHm41", x0 - 800, y0, z0 + 1400, 0)
    s.sleep(1.0)
    L = layout(s)
    s.number("items", len(L))
    s.check("4 items placed", len(L) == 4, layout=L)
    live = {t: lv for t, _, _, _, lv in L}
    s.check("weapon and VS are live units", live.get("weapon") and live.get("vs"), layout=L)
    s.check("spawn and spawner are markers in edit", not live.get("spawn") and not live.get("spawner"), layout=L)

    # move, rotate, delete, undo, redo
    ids = [i["id"] for i in s.ok("construct", "list")["items"]]
    wp, vs, sp = ids[1], ids[2], ids[3]
    s.ok("construct", "move", wp, x0 + 300, y0, z0 + 100, 45)
    s.ok("construct", "rotate", vs, 90)
    s.ok("construct", "delete", sp)
    L1 = layout(s)
    s.check("moved", any(t == "weapon" and p == (round(x0 + 300), round(y0), round(z0 + 100)) and yw == 45
                         for t, _, p, yw, _ in L1), layout=L1)
    s.check("rotated", any(t == "vs" and yw == 270 for t, _, _, yw, _ in L1), layout=L1)
    s.check("deleted", len(L1) == 3, layout=L1)
    s.ok("construct", "undo")
    s.check("undo brings it back", len(layout(s)) == 4)
    s.ok("construct", "redo")
    s.check("redo deletes it again", len(layout(s)) == 3)
    s.sleep(0.5)
    before = [x[:4] for x in layout(s)]

    # save, clear, load
    s.ok("construct", "save", FILE)
    s.check("saved file", os.path.exists(path), path=path)
    import json
    saved = json.load(open(path, encoding="utf-8"))
    s.check("file holds the layout", saved.get("format") == "lpc-construct" and len(saved.get("items", [])) == 3,
            items=len(saved.get("items", [])))
    s.ok("construct", "new")
    s.check("cleared", len(layout(s)) == 0)
    s.ok("construct", "load", FILE)
    s.sleep(1.0)
    L2 = layout(s)
    after = [x[:4] for x in L2]
    s.check("reload = same layout", sorted(after) == sorted(before), before=before, after=after)
    s.check("live units back after load", all(lv for t, _, _, _, lv in L2 if t in ("weapon", "vs")), layout=L2)

    # play-test: you start at the placed spawn
    s.ok("construct", "play")
    s.sleep(1.5)
    q = s.pos()
    d = ((q[0] - x0) ** 2 + (q[2] - (z0 - 300)) ** 2) ** 0.5
    s.number("play_spawn_dist_cm", d, " cm")
    s.check("play starts at the spawn", d < 150, pos=q, want=[x0, y0, z0 - 300])
    s.check("play mode", s.ok("construct", "status")["mode"] == "play")
    s.ok("construct", "off")
    s.check("off", s.ok("construct", "status")["mode"] == "off")
