"""Forge4 (2026-12-09): Construct kill zones and teleporters (notes/construct.md "Kill zones and teleporters"). In the dev
room, door only: in play-test a hard kill zone sends you back to the player spawn at once; a soft one gives you 10 s
(leave in time and nothing happens); a teleporter pad sends you to the other pad of its channel and doesn't send you
straight back; a pad of another channel does nothing; size, kind and channel survive save / load. Construct is off by
default: the scenario turns it on for the session and saves to its own file (deleted at the end)."""
import math
import os

NAME = "construct: kill zones (hard / soft) and teleporters (dev room)"
NEEDS = "dev"
TAGS = ("construct",)
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
FILE = "scenario_zones"


def new_id(r):
    return int(r["new"].split()[0][1:])


def near(p, x, z, r=80):
    return math.hypot(p[0] - x, p[2] - z) < r


def run(s):
    s.ok("construct", "enable")
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    s.cleanups.append(lambda: s.call("construct", "off"))
    s.cleanups.append(lambda: s.call("construct", "new"))
    path = os.path.join(ROOT, "game", s.copy, "nativePC", "lpc", "construct", FILE + ".json")
    s.cleanups.append(lambda: os.path.exists(path) and os.remove(path))
    s.ok("construct", "new")
    s.ok("construct", "place", "spawn", 0, 0, -600, 0)
    s.ok("construct", "place", "killzone", 0, 0, 600, 0)
    soft = new_id(s.ok("construct", "place", "killzone", -900, 0, 600, 0))
    s.ok("construct", "prop", soft, "soft", "on")
    s.ok("construct", "prop", soft, "width", 600)
    a = new_id(s.ok("construct", "place", "teleporter", 800, 0, -600, 0))
    b = new_id(s.ok("construct", "place", "teleporter", 800, 0, 1500, 180))
    c = new_id(s.ok("construct", "place", "teleporter", -800, 0, -600, 0))
    s.ok("construct", "prop", a, "channel", 2)
    s.ok("construct", "prop", b, "channel", 2)
    s.ok("construct", "prop", c, "channel", 3)   # alone on its channel
    s.ok("construct", "play", "nobake")
    k0 = s.ok("construct", "status")["zone_kills"]

    s.teleport(0, 30, 600, settle=0.6)
    p = s.pos()
    st = s.ok("construct", "status")
    s.check("hard kill zone: back at the player spawn at once", near(p, 0, -600) and st["zone_kills"] == k0 + 1, pos=p, toast=st.get("toast"))

    s.teleport(-1100, 30, 600, settle=2.0)   # inside the soft zone (6 m wide)
    st = s.ok("construct", "status")
    p = s.pos()
    s.check("soft kill zone: a countdown, you stay", near(p, -1100, 600) and "Out of bounds" in str(st.get("toast")), pos=p, toast=st.get("toast"))
    s.teleport(-900, 30, -200, settle=0.5)
    st = s.ok("construct", "status")
    s.check("leaving in time: back in bounds", "Back in bounds" in str(st.get("toast")), toast=st.get("toast"))
    s.teleport(-900, 30, 600, settle=8.0)
    early = s.ok("construct", "status")["zone_kills"] - k0
    s.sleep(2.8)
    # Turbo3 2026-12-23: the count first, then the place: the send-back once fell between the two reads (kills 2, still
    # in the zone). And not before 8 s, so "10 s" is measured, not assumed
    st = s.ok("construct", "status")
    p = s.pos()
    s.check("staying 10 s: back at the spawn", early == 1 and near(p, 0, -600) and st["zone_kills"] == k0 + 2, pos=p,
            kills=st["zone_kills"] - k0, kills_at_8s=early)

    t0 = s.ok("construct", "status")["teleports"]
    s.teleport(800, 30, -600, settle=0.6)
    p = s.pos()
    s.check("teleporter: on to the other pad of channel 2", near(p, 800, 1500) and s.ok("construct", "status")["teleports"] == t0 + 1, pos=p)
    s.sleep(1.5)
    p = s.pos()
    s.check("and it doesn't send you straight back", near(p, 800, 1500), pos=p)
    s.teleport(-800, 30, -600, settle=0.8)
    p = s.pos()
    s.check("a pad alone on its channel does nothing", near(p, -800, -600) and s.ok("construct", "status")["teleports"] == t0 + 1, pos=p)

    s.ok("construct", "save", FILE)
    s.ok("construct", "new")
    s.ok("construct", "load", FILE)
    L = {i["id"]: i for i in s.ok("construct", "list")["items"]}
    z = L.get(soft, {})
    s.check("save / load keeps size, kind and channel", z.get("soft") is True and z.get("size") == [600, 300, 400]
            and L.get(a, {}).get("channel") == 2 and L.get(c, {}).get("channel") == 3, zone=z, tp=L.get(a))
    s.ok("construct", "off")
