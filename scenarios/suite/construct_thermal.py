"""Forge6 (2026-12-10): Construct heat / cold zones and drop to the floor (notes/construct.md "Round 6"). Dev room, door
only: in play-test a heat zone fills your thermal energy (T-ENG) at its rate, a cold zone drains it (LP1's cold); the
kind and rate survive save / load. Drop to the floor puts a floating block on the floor, a tilted one by its lowest
corner, and a selection as one (by the smallest gap, so it keeps its shape)."""
import math
import os

NAME = "construct: heat / cold zones (T-ENG in / out), drop to the floor (dev room)"
NEEDS = "dev"
TAGS = ("construct",)
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
FILE = "scenario_thermal"


def new_id(r):
    return int(r["new"].split()[0][1:])


def items(s):
    return {i["id"]: i for i in s.ok("construct", "list")["items"]}


def run(s):
    s.ok("construct", "enable")
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    s.cleanups.append(lambda: s.call("construct", "off"))
    s.cleanups.append(lambda: s.call("construct", "new"))
    path = os.path.join(ROOT, "game", s.copy, "nativePC", "lpc", "construct", FILE + ".json")
    s.cleanups.append(lambda: os.path.exists(path) and os.remove(path))
    s.ok("construct", "new")
    s.ok("construct", "edit")

    # drop to the floor
    p1 = new_id(s.ok("construct", "place", "platform", 1500, 300, 0, 0))
    s.ok("construct", "floor", p1)
    s.check("a floating platform drops onto the floor", abs(items(s)[p1]["pos"][1]) < 1, got=items(s)[p1])
    t = new_id(s.ok("construct", "place", "floor", 1500, 300, 1500, 0))
    s.ok("construct", "pitch", t, 30)
    s.ok("construct", "floor", t)
    want = 200 * math.sin(math.radians(30))   # its back bottom corner on the floor
    s.check("a tilted slab drops by its lowest corner", abs(items(s)[t]["pos"][1] - want) < 1, got=items(s)[t], want=want)
    a = new_id(s.ok("construct", "place", "platform", 3000, 300, 0, 0))
    b = new_id(s.ok("construct", "place", "platform", 3400, 500, 0, 0))
    s.ok("construct", "select", a, b)
    s.ok("construct", "floor")
    L = items(s)
    s.check("a selection drops as one (by the smaller gap)", abs(L[a]["pos"][1]) < 1 and abs(L[b]["pos"][1] - 200) < 1, a=L[a], b=L[b])
    s.ok("construct", "select", "none")

    # heat / cold zones
    s.ok("construct", "place", "spawn", 0, 0, -600, 0)
    heat = new_id(s.ok("construct", "place", "heatzone", 0, 0, 600, 0))
    cold = new_id(s.ok("construct", "place", "coldzone", 0, 0, 1600, 0))
    s.ok("construct", "prop", heat, "rate", 500)
    s.ok("construct", "prop", cold, "rate", 100)
    s.ok("construct", "save", FILE)
    s.ok("construct", "new")
    s.ok("construct", "load", FILE)
    L = items(s)
    s.check("save / load keeps the zones' kind and rate", L[heat]["class"] == "heatzone" and L[heat].get("rate") == 500 and
            L[cold]["class"] == "coldzone" and L[cold].get("rate") == 100, heat=L[heat], cold=L[cold])
    s.ok("construct", "play", "nobake")
    s.teleport(0, 30, 600, settle=2.0)
    st = s.ok("construct", "status")
    t1 = st.get("teng")
    s.check("in the heat zone: T-ENG +500 / s", st.get("teng_rate") == 500 and t1 is not None, status_rate=st.get("teng_rate"), teng=t1)
    s.teleport(0, 30, 1600, settle=0.2)
    t2a = s.ok("construct", "status").get("teng")
    s.sleep(2.0)
    st = s.ok("construct", "status")
    t2 = st.get("teng")
    s.number("cold_drain", round(t2a - t2), "T-ENG")
    s.check("in the cold zone: about 200 T-ENG gone in 2 s", st.get("teng_rate") == -100 and 150 < t2a - t2 < 260, before=t2a, after=t2)
    s.teleport(0, 30, -300, settle=1.5)
    st = s.ok("construct", "status")
    s.check("outside: nothing changes", st.get("teng_rate") == 0 and abs(st.get("teng", 0) - t2) < 20, teng=st.get("teng"), was=t2)
    s.teleport(0, 30, 600, settle=1.0)
    t3 = s.ok("construct", "status").get("teng")
    s.check("back in the heat: it fills again", t3 > t2 + 100, before=t2, after=t3)
    s.ok("construct", "edit")
