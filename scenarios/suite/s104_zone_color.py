"""Geo 2026-11-26: LP1's SceneBox effect colour per zone on s104 (lp1_zonecolor.cpp). LP1 gives gameplay effects the
colour / intensity / rate of the most specific zone with SUCCESS 0x80 at their position; ours answers LP2's
sSceneBox2 query from those zones. Checks: the zones are loaded (lp1_effects.py zone lines with colour), the warehouse
point reads LP1's dim zone (7a736e x1.0 rate 0.6) and the start reads the outdoor zone (e3a887 x0.6 rate 0.75), and
effects made by firing in the warehouse store LP1's colour (not aArea_1_08's b4d9f7)."""
NAME = "s104 LP1 zone effect colour"
NEEDS = None
TAGS = ("lp1", "s104", "zonecolor")
XFAIL = None

WAREHOUSE = (-13775.0, -17000.0, -11330.0)
START = (2176.0, -17250.0, 7270.0)


def run(s):
    s.call("cheat", "god", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.warp("lp1 104")
    s.sleep(2.0)
    st = s.call("zonecolor")
    s.check("zones with effect colour loaded", st.get("zones", 0) >= 30, zones=st.get("zones"), lines=st.get("zone_lines"))
    s.check("active on s104", bool(st.get("active")), active=st.get("active"))
    here = (s.call("zonecolor", "at", *WAREHOUSE).get("here") or {})
    s.check("warehouse zone = LP1's 7a736e x1.0 rate 0.6", here.get("color") == "7a736e" and abs(here.get("rate", 0) - 0.6) < 0.01,
            here=here)
    here = (s.call("zonecolor", "at", *START).get("here") or {})
    s.check("start zone = LP1's e3a887 x0.6 rate 0.75", here.get("color") == "e3a887" and abs(here.get("rate", 0) - 0.75) < 0.01,
            here=here)
    s.ok("teleport", *WAREHOUSE)
    s.sleep(1.5)
    s.call("write", "dev.fire", "1")
    s.sleep(1.5)
    s.call("write", "dev.fire", "0")
    s.sleep(0.5)
    last = s.call("zonecolor").get("last_units") or []
    s.check("effects fired in the warehouse store LP1's colour", any("7a736e" in x for x in last) and
            not any("b4d9f7" in x for x in last), last=last)
