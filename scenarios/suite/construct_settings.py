"""Forge3 (2026-12-09): Construct item settings, occluded markers and readable names (notes/construct.md "Item
settings"). In the dev room, door only: a weapon with a set amount of ammo and a respawn time comes back after it's
gone; an enemy spawner keeps its count alive and changes type; play-test from outside edit mode starts at the spawn
with the lowest start order; settings survive undo and save / load; a spawn behind a wall is "occluded" (drawn faint),
one in plain view is not; the library names the Akrid. Construct is off by default: the scenario turns it on for the
session and saves to its own file (deleted at the end)."""
import os

NAME = "construct: item settings (ammo, respawn, spawner count / type, start order), occluded markers, names (dev room)"
NEEDS = "dev"
TAGS = ("construct",)

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
FILE = "scenario_settings"


def items(s):
    return {i["id"]: i for i in s.ok("construct", "list")["items"]}


def wait_for(s, cond, seconds):
    t = s.gnow() + seconds
    while s.gnow() < t:
        v = cond()
        if v:
            return v
        s.sleep(0.25)
    return cond()


def run(s):
    s.ok("construct", "enable")
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    s.cleanups.append(lambda: s.call("construct", "off"))
    s.cleanups.append(lambda: s.call("construct", "new"))
    path = os.path.join(ROOT, "game", s.copy, "nativePC", "lpc", "construct", FILE + ".json")
    s.cleanups.append(lambda: os.path.exists(path) and os.remove(path))
    s.ok("construct", "new")
    s.ok("construct", "off")

    pal = s.ok("construct", "palette")["palette"]
    names = {p["class"]: p["label"] for p in pal}
    s.check("the library names the Akrid and the VS", "Chryatis" in names.get("uAk00", "") and "Dongo" in names.get("uAk09", "")
            and "PTX-140" in names.get("uVs00", ""), uAk00=names.get("uAk00"), uAk09=names.get("uAk09"), uVs00=names.get("uVs00"))

    # a machine gun with 50 rounds that comes back 3 s after it's gone
    wp = int(s.ok("construct", "place", "uWp30", 300, 0, 180, 0)["new"].split()[0][1:])
    s.ok("construct", "prop", wp, "ammo", 50)
    s.ok("construct", "prop", wp, "respawn", 3)
    r = wait_for(s, lambda: items(s)[wp].get("rounds") == 50 and items(s)[wp], 3.0)
    s.check("the pickup carries the set ammo (50 rounds)", bool(r), item=items(s)[wp])
    s.ok("construct", "undo")
    s.check("undo takes the respawn time back", items(s)[wp].get("respawn", 0) == 0, item=items(s)[wp])
    s.ok("construct", "redo")

    # enemy spawner: 3 alive at once, then another type
    sp = int(s.ok("construct", "place", "uAk00", 0, 0, 900, 0)["new"].split()[0][1:])
    s.ok("construct", "prop", sp, "count", 3)
    s.ok("construct", "prop", sp, "respawn", 3)
    # player spawns: order 2 on the left, order 1 on the right
    s.ok("construct", "place", "spawn", -300, 0, -200, 0)
    first = int(s.ok("construct", "place", "spawn", 300, 0, -200, 0)["new"].split()[0][1:])
    second = first - 1
    s.ok("construct", "prop", second, "order", 2)
    s.ok("construct", "prop", first, "order", 1)

    s.ok("construct", "play", "nobake")
    me = s.pos()
    s.check("play-test (not from edit) starts at the spawn with order 1", abs(me[0] - 300) < 30 and abs(me[2] + 200) < 30, pos=me)
    r = wait_for(s, lambda: items(s)[sp].get("alive") == 3, 4.0)
    s.check("the spawner keeps 3 enemies alive", bool(r), item=items(s)[sp])
    s.ok("construct", "gone", sp)
    s.sleep(0.5)
    n1 = items(s)[sp].get("alive")
    r = wait_for(s, lambda: items(s)[sp].get("alive") == 3, 6.0)
    s.check("one killed: back to 3 after its respawn time", n1 == 2 and bool(r), right_after=n1, item=items(s)[sp])
    s.ok("construct", "prop", sp, "type", "uAk09")
    r = wait_for(s, lambda: items(s)[sp].get("class") == "uAk09" and items(s)[sp].get("alive") == 3, 4.0)
    s.check("type changed to Dongo, still 3", bool(r), item=items(s)[sp])

    s.ok("construct", "gone", wp)
    s.sleep(0.5)
    gone = not items(s)[wp].get("live")
    r = wait_for(s, lambda: items(s)[wp].get("live") and items(s)[wp].get("rounds") == 50, 6.0)
    s.check("the weapon came back after 3 s, with its 50 rounds", gone and bool(r), gone_first=gone, item=items(s)[wp])

    # save / load keeps the settings
    s.ok("construct", "save", FILE)
    s.ok("construct", "new")
    s.ok("construct", "load", FILE)
    L = list(items(s).values())
    got = sorted((i.get("class", ""), i.get("ammo", 0), i.get("respawn", 0), i.get("count", 1), i.get("order", 0)) for i in L)
    want = sorted([("uWp30", 50, 3, 1, 0), ("uAk09", 0, 3, 3, 0), ("", 0, 0, 1, 2), ("", 0, 0, 1, 1)])
    s.check("save / load keeps every setting", got == want, got=got, want=want)

    # magnets: a platform placed next to another (grid off, camera 12 deg off-axis) lines up flush and square
    s.ok("construct", "new")
    s.ok("construct", "place", "platform", 0, 0, 2000, 0)
    s.ok("construct", "edit")
    s.ok("construct", "grid", 0)
    s.cleanups.append(lambda: s.call("construct", "grid", 50))
    s.ok("construct", "pick", "platform")
    s.ok("construct", "cam", 290, 600, 1400, 12, -44.5)
    s.sleep(0.5)
    st = s.ok("construct", "status")
    s.ok("construct", "place")
    L = sorted(items(s).values(), key=lambda i: i["id"])
    new = L[-1]
    s.check("magnets: the new platform sits flush beside the first, square to it",
            len(L) == 2 and abs(new["pos"][0] - 400) < 1 and abs(new["pos"][2] - 2000) < 1 and new["yaw"] % 360 in (0, 0.0),
            placed=new, cursor=st.get("cursor"))
    s.ok("construct", "off")

    # occlusion: a spawn behind a wall is faint, one in plain view is not
    s.ok("construct", "new")
    wall = s.ok("construct", "place", "wall", 0, 0, 1000, 0)
    hid = int(s.ok("construct", "place", "spawn", 0, 0, 1400, 0)["new"].split()[0][1:])
    vis = int(s.ok("construct", "place", "spawn", 600, 0, 800, 0)["new"].split()[0][1:])
    s.ok("construct", "edit")
    s.ok("construct", "cam", 0, 160, 300, 0, 0)
    r = wait_for(s, lambda: (lambda L: L[hid].get("occluded") is True and L[vis].get("occluded") is False)(items(s)), 3.0)
    L = items(s)
    s.check("a spawn behind the wall is occluded, one in view is not", bool(r), behind=L[hid].get("occluded"),
            in_view=L[vis].get("occluded"), wall=wall.get("new"))
    s.ok("construct", "off")
