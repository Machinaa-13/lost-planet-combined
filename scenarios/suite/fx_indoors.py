"""Flake3 (2026-11-07): LP1 snow stays out of interiors (Chris: "effects like snow shouldn't be inside the warehouse").
src\\lp1\\lp1_fx.cpp, notes\\engine\\effects.md "Snow indoors (Flake3)".
s104: walking (teleporting) from outside into the warehouse, every core weather tile is off and all its element emitters
are parked (the bug: an "off" tile went on snowing where it was last on, i.e. inside); inside the hall the picture with
the LP1 effects on is the same as with them off (no snow / haze inside), while at the outdoor start it is not (the
blizzard is still there); the indoor cull has its grid, LP1's weather zones and the units it tests. s121: LP1 has no
core weather there, so 1-08's LP2 weather is hidden (Mirror: "snow streaks inside the tunnel")."""
import os, sys
NAME = "LP1 snow stays out of interiors (s104 warehouse, s121 tunnel)"
NEEDS = "lp1 104"
TAGS = ("lp1", "render", "fx")
XFAIL = None

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "lp1-port"))
import lp1_lookimg as I   # Lumen3's pure-Python PNG reader (320x180, luma)

OUTSIDE = (-12700, -17100, -14400)     # in front of the warehouse's south opening
INSIDE = (-13500, -17150, -11500)      # in the hall
HALL_IN = (-13766, -16950, -10574, -15200, -17000, -10330)   # free camera, looking across the hall
START = (2179, -17283, 7280, 1000, -17400, 6000)             # s104 start, outdoors (control)


def differ(a, b):
    """% of 320x180 pixels whose luma differs by more than 12"""
    A, B = I.small(a), I.small(b)
    return 100.0 * sum(1 for p, q in zip(A, B) if abs(I.luma(p) - I.luma(q)) > 12) / len(A)


def fx_pair(s, pose):
    """shot with the LP1 effects on and off at a free-camera pose: % of pixels that differ"""
    s.ok("freecam", "pose", *pose, 50)
    s.sleep(4.0)
    on = s.shot(); s.sleep(1.0)
    s.ok("fx", "off"); s.sleep(3.0)
    off = s.shot(); s.sleep(1.0)
    s.ok("fx", "on"); s.sleep(6.0)
    return differ(on, off)


def run(s):
    st = s.ok("fx", "indoor")
    s.check("indoor cull on, grid and LP1 weather zones loaded (s104)", st.get("on") and "cells" in st.get("grid", "")
            and st.get("lp1_weather_zones", 0) > 0 and st.get("lp1_core_weather") == "yes",
            grid=st.get("grid"), zones=st.get("lp1_weather_zones"), core=st.get("lp1_core_weather"))
    s.party(False); s.cleanups.append(lambda: s.party(True))

    # walk in: outside first (tiles on), then into the hall
    s.teleport(*OUTSIDE, settle=4.0)
    out = s.ok("fx", "indoor")
    s.number("tiles_on_outside", out.get("core_tiles_on", 0))
    s.teleport(*INSIDE, settle=3.0)
    ins = s.ok("fx", "indoor")
    s.check("inside the hall: no core weather tile on", ins.get("core_tiles_on") == 0, tiles=ins.get("core_tiles_on"))
    s.check("inside the hall: every core emitter parked", ins.get("core_emitters", 0) > 0 and
            ins.get("core_emitters_parked") == ins.get("core_emitters"),
            parked=ins.get("core_emitters_parked"), total=ins.get("core_emitters"))
    s.check("cull table has our units", ins.get("units", 0) > 0, units=ins.get("units"))

    s.ok("freecam", "on"); s.cleanups.append(lambda: s.call("freecam", "off"))
    d_in = s.number("hall_fx_on_vs_off_pct", round(fx_pair(s, HALL_IN), 2), " %")
    s.check("inside the hall: the LP1 effects add nothing visible (< 1.5 % of pixels)", d_in < 1.5, pct=d_in)
    s.ok("freecam", "off")
    s.teleport(1849, -17447, 7403, settle=3.0)
    s.ok("freecam", "on")
    d_out = s.number("start_fx_on_vs_off_pct", round(fx_pair(s, START), 2), " %")
    s.check("outdoor start: the blizzard is still there (> 15 % of pixels)", d_out > 15.0, pct=d_out)
    s.ok("freecam", "off")

    # s121: no LP1 core weather -> 1-08's weather hidden
    s.warp("lp1 121")
    st = s.ok("fx", "indoor")
    s.check("s121: LP1 has no core weather, 1-08's weather stays hidden", str(st.get("lp1_core_weather", "")).startswith("none"),
            core=st.get("lp1_core_weather"))
