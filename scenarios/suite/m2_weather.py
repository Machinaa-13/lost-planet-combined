r"""Flake4 2026-11-08: Mission 2 runs LP1's own camera weather (core04 in s102 / s105 / s106, core03 in s123, cored0 in
s124; s121 has none in LP1) instead of 1-08's LP2 weather, converted like s104's core00 (lp1_effects.py --stage ...),
and 1-08's weather (shown with [LP1Test] Effects=0) follows LP1's masked weather zones (lp1_weather.cpp WeatherMasks:
s124's start snows, as in LP1; before, a colour-only zone switched it off). Also LP1's event op 0x18 hit effect in s105
(lp1_event_fx.py: offline ray + sh0700, door fx event 28). Needs lpc\fx\<stage>\fx.txt for the six stages."""
NAME = "Mission 2: LP1 camera weather per stage, masked LP2 weather zones, event hit effect"
NEEDS = None
TAGS = ("lp1", "fx", "mission2", "flake4")
XFAIL = None

CORE = {"s102": "core04", "s105": "core04", "s106": "core04", "s121": None, "s123": "core03", "s124": "cored0"}


def run(s):
    s.call("cheat", "god", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    for st, core in CORE.items():
        s.warp("lp1 " + st[1:])
        s.sleep(3.0)
        fx = s.ok("fx", "status")
        cores = [x for x in fx.get("sets", []) if x.startswith("core ")]
        if core:
            s.check("%s: LP1 effects running with LP1's camera weather %s" % (st, core),
                    fx.get("active") and len(cores) == 1 and ("\\" + core + " ") in cores[0], sets=len(fx.get("sets", [])), core=cores)
            s.check("%s: weather tiles on at the start" % st, fx.get("core_tiles_on", 0) > 0, tiles=fx.get("core_tiles_on"))
        else:
            s.check("%s: no LP1 camera weather (LP1 has none here)" % st, not cores, cores=cores)
        s.check("%s: 1-08's weather uses LP1's masked zones" % st, fx.get("lp2_weather_masked") is True,
                state=fx.get("lp2_weather_zone_state"))
        if st == "s124":
            s.check("s124 start: by LP1's zones it snows (1-08's weather would be on)", fx.get("lp2_weather_zone_state") == 1,
                    state=fx.get("lp2_weather_zone_state"))
    s.warp("lp1 105")
    s.sleep(2.0)
    seq = s.event_seq()
    before = s.ok("fx", "status").get("event_hits_spawned", 0)
    s.ok("fx", "event", 28)
    a = s.wait_event("lp1_log", since=seq, timeout=10, text="*effect 28: LP1 shot hit*hit effect lpc*ev_sh0700_v0*")
    after = s.ok("fx", "status").get("event_hits_spawned", 0)
    s.check("s105 event effect 28: LP1's hit effect spawned at LP1's hit point", a.get("ok") and after == before + 1,
            spawned=after - before)
