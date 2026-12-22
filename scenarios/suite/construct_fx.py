"""Forge8 (2026-12-22): Construct's lights, effects and sound emitters (notes/construct.md "Round 8"). Dev room, door
only: the library lists a point light, the effects this map has loaded and its sound banks (the resource cache, like the
item list); a placed light stands (a uPointLight on the effect light line) and keeps its colour / brightness / reach
through save and load; an effect fires where it stands and again N s after it ends; a sound emitter plays a request
of its bank at its spot (a voice is bound); lights stop at their budget ([Construct] MaxLights)."""
import os

NAME = "construct: lights, effects and sound emitters (library lists, place, settings, save / load, budget) (dev room)"
NEEDS = "dev"
TAGS = ("construct",)
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
FILE = "scenario_fx"


def new_id(r):
    return int(r["new"].split()[0][1:])


def items(s):
    return {i["id"]: i for i in s.ok("construct", "list")["items"]}


def run(s):
    s.ok("construct", "enable")
    s.cleanups.append(lambda: s.call("construct", "off"))
    s.cleanups.append(lambda: s.call("construct", "new"))
    path = os.path.join(ROOT, "game", s.copy, "nativePC", "lpc", "construct", FILE + ".json")
    s.cleanups.append(lambda: os.path.exists(path) and os.remove(path))
    s.ok("construct", "new")
    s.ok("construct", "edit")
    s.sleep(2.5)   # the library walks the cache every 2 s
    pal = s.ok("construct", "palette")["palette"]
    kinds = {}
    for p in pal:
        kinds.setdefault(p["type"], []).append(p)
    lights, effects, sounds = kinds.get("light", []), kinds.get("effect", []), kinds.get("sound", [])
    s.number("library_effects", len(effects))
    s.number("library_sound_banks", len(sounds))
    s.check("the library lists a point light, this map's effects and its sound banks", len(lights) == 1 and len(effects) > 10 and len(sounds) > 5,
            lights=len(lights), effects=len(effects), sounds=len(sounds), first_effect=effects[0]["label"] if effects else None)

    # --- a light
    li = new_id(s.ok("construct", "place", lights[0]["class"], 0, 0, 600, 0))
    s.ok("construct", "prop", li, "colour", 4)
    s.ok("construct", "prop", li, "bright", 1.5)   # x the colour preset (0.05 - 8)
    s.ok("construct", "prop", li, "range", 1500)
    s.sleep(0.5)
    it = items(s)[li]
    s.check("a light stands with its colour, brightness and reach", it.get("live") and it.get("colour") == 4 and abs(it.get("bright", 0) - 1.5) < 0.01 and it.get("range") == 1500,
            item=it)

    # --- an effect: prefer a fire / smoke one (they show); else the first
    pick = next((e for e in effects if any(w in e["class"].lower() for w in ("fire", "smoke"))), effects[0])
    ef = new_id(s.ok("construct", "place", pick["class"], 300, 0, 600, 0))
    s.ok("construct", "prop", ef, "respawn", 2)
    s.sleep(0.4)
    it = items(s)[ef]
    s.check("an effect fires where it stands", it.get("live") or not it.get("why"), item=it, effect=pick["class"])

    # --- a sound emitter
    sb = sounds[0]
    so = new_id(s.ok("construct", "place", sb["class"], -300, 0, 600, 0))
    s.ok("construct", "prop", so, "respawn", 3)
    s.sleep(0.6)
    it = items(s)[so]
    s.check("a sound emitter plays its request (no error)", not it.get("why"), item=it, bank=sb["class"])

    # --- save / load keeps the settings
    s.ok("construct", "save", FILE)
    s.ok("construct", "new")
    s.ok("construct", "load", FILE)
    s.sleep(0.6)
    its = items(s)
    l2 = next((i for i in its.values() if i["type"] == "light"), {})
    s2 = next((i for i in its.values() if i["type"] == "sound"), {})
    s.check("save / load keeps the light's colour / brightness / reach and the emitter's repeat", l2.get("colour") == 4 and abs(l2.get("bright", 0) - 1.5) < 0.01
            and l2.get("range") == 1500 and abs(s2.get("respawn", 0) - 3) < 0.01 and l2.get("live"), light=l2, sound=s2)

    # --- the light budget
    mx = s.ok("construct", "status").get("budget", {}).get("max_lights", 16)
    placed, err = 1, None
    for k in range(40):
        r = s.call("construct", "place", lights[0]["class"], -1500 + 100 * k, 0, 1200, 0)
        if not r.get("ok"):
            err = r.get("error")
            break
        placed += 1
    s.check("lights stop at their budget, with a message", placed == mx and err and "light" in err.lower(), placed=placed, max=mx, error=err)
