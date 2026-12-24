"""Forge7 (2026-12-10): Construct map settings and gametype labels (notes/construct.md "Round 7"). Dev room, door only:
the map's game speed works in play-test only (sMain mGlobalSpeed), physics gravity sets the Havok world's gravity to
that share of the area's own (and back), weather / fog switch their draw, all saved with the layout and put back when
Construct leaves; `new` returns them to normal (one undo step). Gametype labels: with the play-test previewing Post
Grab, a player spawn / weapon / kill zone labelled for Elimination only stays out (the play-test starts at the Post
Grab spawn, the Elimination weapon isn't there, its kill zone doesn't fire), unlabelled items are in every mode."""
import os

NAME = "construct: map settings (speed, physics gravity, weather, fog) and gametype labels (play-test as a mode) (dev room)"
NEEDS = "dev"
TAGS = ("construct",)
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
FILE = "scenario_mapset"


def new_id(r):
    return int(r["new"].split()[0][1:])


def items(s):
    return {i["id"]: i for i in s.ok("construct", "list")["items"]}


def core(ms):   # Forge9 12-23: the settings this scenario is about (the map settings also carry mission, level_items)
    return {k: v for k, v in ms.items() if k not in ("mission", "level_items")}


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
    st = s.ok("construct", "status")
    g0 = st.get("game_gravity")
    s.check("defaults: normal speed and gravity, weather and fog on", core(st["map_settings"]) == {"speed": 100, "gravity": 100, "weather": True,
            "fog": True, "preview": "everything"} and g0 and abs(st["havok_gravity"][1] - g0[1]) < 1e-3, st=st.get("map_settings"), g=st.get("havok_gravity"), game=g0)

    # --- map settings
    s.ok("construct", "prop", "map", "speed", 50)
    s.ok("construct", "prop", "map", "gravity", 17)
    s.ok("construct", "prop", "map", "weather", "off")
    s.ok("construct", "prop", "map", "fog", "off")
    s.sleep(0.4)
    st = s.ok("construct", "status")
    s.number("havok_gravity_y", round(st["havok_gravity"][1], 3), "m/s2")
    s.check("physics gravity 17 %: the Havok world's gravity is 0.17 x the area's", abs(st["havok_gravity"][1] - 0.17 * g0[1]) < 0.01,
            havok=st.get("havok_gravity"), game=g0)
    s.check("weather and fog off: not drawn", st.get("weather_drawn") is False and st.get("fog_drawn") is False,
            weather=st.get("weather_drawn"), fog=st.get("fog_drawn"))
    s.check("game speed waits for the play-test (edit stays at 1)", abs(st.get("global_speed", 0) - 1) < 1e-4, speed=st.get("global_speed"))
    s.ok("construct", "undo")   # fog back on (the last change)
    st = s.ok("construct", "status")
    s.check("undo takes back one setting (fog on again)", st["map_settings"]["fog"] is True and st["map_settings"]["weather"] is False, st=st["map_settings"])
    s.sleep(0.3)
    s.check("and the fog is drawn again", s.ok("construct", "status").get("fog_drawn") is True)
    s.ok("construct", "place", "spawn", 0, 0, -600, 0)
    s.ok("construct", "play", "nobake")
    s.sleep(0.4)
    st = s.ok("construct", "status")
    s.check("play-test runs at 50 %", abs(st.get("global_speed", 0) - 0.5) < 1e-4, speed=st.get("global_speed"))
    s.ok("construct", "edit")
    s.sleep(0.4)
    s.check("back to edit: full speed again", abs(s.ok("construct", "status").get("global_speed", 0) - 1) < 1e-4)
    s.ok("construct", "save", FILE)
    s.ok("construct", "new")
    s.sleep(0.4)
    st = s.ok("construct", "status")
    s.check("new: the settings go back to normal (and the world with them)", st["map_settings"]["gravity"] == 100 and st["map_settings"]["speed"] == 100
            and abs(st["havok_gravity"][1] - g0[1]) < 1e-3 and st.get("weather_drawn") is True, st=st["map_settings"], g=st.get("havok_gravity"))
    s.ok("construct", "undo")
    s.check("undo of new brings them back", s.ok("construct", "status")["map_settings"]["gravity"] == 17)
    s.ok("construct", "new")
    s.ok("construct", "load", FILE)
    s.sleep(0.4)
    st = s.ok("construct", "status")
    s.check("save / load keeps them", core(st["map_settings"]) == {"speed": 50, "gravity": 17, "weather": False, "fog": True, "preview": "everything"}
            and abs(st["havok_gravity"][1] - 0.17 * g0[1]) < 0.01, st=st["map_settings"])
    s.ok("construct", "off")
    s.sleep(0.5)
    st = s.ok("construct", "status")
    s.check("Construct off: the world is the game's own again", abs(st["havok_gravity"][1] - g0[1]) < 1e-3 and st.get("weather_drawn") is True
            and abs(st.get("global_speed", 0) - 1) < 1e-4, g=st.get("havok_gravity"), weather=st.get("weather_drawn"), speed=st.get("global_speed"))

    # --- gametype labels: play-test as Post Grab
    s.ok("construct", "edit")
    s.ok("construct", "new")
    pg = new_id(s.ok("construct", "place", "spawn", 0, 0, -600, 0))
    el = new_id(s.ok("construct", "place", "spawn", 1200, 0, -600, 0))
    s.ok("construct", "prop", pg, "modes", "postgrab")
    s.ok("construct", "prop", el, "modes", "elimination")
    s.ok("construct", "prop", el, "order", 1)          # would be the start in every mode
    w_el = new_id(s.ok("construct", "place", "uWp31", 300, 0, 0, 0))
    w_all = new_id(s.ok("construct", "place", "uWp32", -300, 0, 0, 0))
    s.ok("construct", "prop", w_el, "modes", "elimination,fugitive")
    kz = new_id(s.ok("construct", "place", "killzone", 0, 0, 600, 0))
    s.ok("construct", "prop", kz, "modes", "elimination")
    s.ok("construct", "prop", "map", "preview", "postgrab")
    s.sleep(0.5)
    L = items(s)
    s.check("labels saved per item; out-of-mode items flagged in edit", L[pg].get("modes") == ["postgrab"] and L[w_el].get("modes") == ["elimination", "fugitive"]
            and L[el].get("out_mode") and L[w_el].get("out_mode") and not L[w_all].get("out_mode") and not L[pg].get("out_mode"), items=list(L.values()))
    r = s.ok("construct", "play", "nobake")
    s.sleep(1.0)
    L = items(s)
    s.check("play-test as Post Grab starts at the Post Grab spawn", ("#%d" % pg) in str(r.get("new")), play=r.get("new"))
    s.check("the Elimination weapon stays out, the unlabelled one is there", not L[w_el].get("live") and L[w_all].get("live"),
            el=L[w_el], all=L[w_all])
    k0 = s.ok("construct", "status").get("zone_kills", 0)
    s.teleport(0, 30, 600, settle=1.0)
    st = s.ok("construct", "status")
    s.check("the Elimination-only kill zone doesn't fire", st.get("zone_kills", 0) == k0, kills=st.get("zone_kills"), before=k0)
    s.ok("construct", "edit")
    s.ok("construct", "prop", "map", "preview", "elimination")
    r = s.ok("construct", "play", "nobake")
    s.sleep(1.0)
    L = items(s)
    s.check("as Elimination: its spawn, its weapon", ("#%d" % el) in str(r.get("new")) and L[w_el].get("live"), play=r.get("new"), el=L[w_el])
    s.ok("construct", "edit")
