"""Indoor (2026-11-28): s223's camera weather (core30) indoors = real LP1's: present everywhere, but only a faint haze,
no snow. Chris saw snow drawn inside the Mission 0 building.

LP1's rule (uPlanetEffectWeather::tick 0x009042C0): a weather tile tests its corners and the camera ray only when its
centre is in a SceneBox zone that sets the weather (FUN_00695EE0(.., 2, ..)); no such zone = the tile runs. s223 has none
(all 32 zones are colour-only, SUCCESS 0x80), so LP1 runs all 11 tiles everywhere, indoors too. Read live in real LP1
(game\\LP1d, work\\scratch\\indoor\\indoor_lp1.py) at these spots: 11 of 11 tile units emitting, core30's picture
contribution (shot vs weather units hidden) 0.3-0.9 luma mean, no pixel > 30. The camera ray itself, where LP1 does use it,
is the BULLET collision (tama: the rScrList mType-2 row with mPara2 2 = sCollision list mask 2) with LP1's special-face
attribute rule (0x0043AFB0), so col.bin now holds tama (s223 26,814 faces; Lumen6's atari set had 3,416, no ceilings).
Checks per indoor spot: all 11 tiles on (LP1), core30's contribution faint (no flakes / streaks), and col.bin = the tama
set with the in-zone rule on. Needs the s223 effect data from lp1_effects.py (col.bin)."""
import os, sys
NAME = "s223 indoor weather = LP1's (all tiles, faint haze, no snow); tile ray = bullet collision, only in weather zones"
NEEDS = "lp1 223"
TAGS = ("lp1", "fx", "indoor")
XFAIL = None

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "lp1-port"))
import lp1_lookimg as I   # Lumen3's pure-Python PNG reader (320x180, luma)

# player spots inside the NEVEC facility (start corridor, upper room, catwalk, glass hatch, hangar floor)
SPOTS = [("start corridor", (18900, 30, -49000)), ("upper room", (17064, 1443, -50021)),
         ("catwalk", (17448, 1518, -52000)), ("glass hatch", (17444, 1489, -53400)), ("hangar", (17017, -37, -54000))]


def contribution(s):
    """paused frame with the core weather drawn vs hidden (fx hide 0): (mean |luma diff|, % of 320x180 pixels > 12)"""
    s.ok("write", "shot.hideHud", "1"); s.sleep(0.5)
    s.ok("time", "pause"); s.sleep(0.4)
    try:
        a = s.shot(); s.sleep(1.3)
        s.ok("fx", "hide", "0"); s.sleep(0.3)
        b = s.shot(); s.sleep(1.2)
    finally:
        s.call("fx", "hide", "clear"); s.call("time", "resume")
    A, B = I.small(a), I.small(b)
    d = [abs(I.luma(p) - I.luma(q)) for p, q in zip(A, B)]
    return sum(d) / len(d), 100.0 * sum(1 for x in d if x > 12) / len(d)


def no_demo(s):
    """skip the opening demos (a mission-start warp plays d22x06 / d22x00) until gameplay"""
    for _ in range(6):
        st = s.call("mission", "demo", "status")
        if st.get("state") != "playing":
            return True
        s.call("mission", "demo", "skip"); s.sleep(4.0)
    return False


def run(s):
    s.check("in gameplay (no opening demo playing)", no_demo(s))
    fx = s.ok("fx", "status")
    if not fx.get("active") or not any(x.startswith("core lpc\\fx\\s223\\core30") for x in fx.get("sets", [])):
        # like s104_weather_tiles / fx_flake_size: a copy with [LP1Test] Effects=0 (the gate's smoke copy) or without the
        # s223 effect data has no LP1 weather to check
        s.check("LP1 effects off or no s223 effect data in this copy ([LP1Test] Effects=%s, run lp1_effects.py --stage "
                "s223): checks skipped" % fx.get("enabled"), True, active=fx.get("active"), sets=len(fx.get("sets", [])))
        return
    s.check("s223 core weather loaded (core30)", True, sets=len(fx.get("sets", [])))
    if not fx.get("ray_faces"):
        s.check("no col.bin in this copy (run lp1_effects.py --stage s223): ray checks skipped", True)
    else:
        s.check("camera-ray set is LP1's bullet collision (tama, > 20000 faces; atari had 3416)", fx["ray_faces"] > 20000,
                faces=fx["ray_faces"])
    s.check("LP1's no-zone rule on (ray / corners only inside weather zones)", fx.get("ray_in_zone_only") == 1,
            value=fx.get("ray_in_zone_only"))
    s.party(False); s.cleanups.append(lambda: s.party(True))
    s.cleanups.append(lambda: s.call("write", "shot.hideHud", "0"))
    worst = 0.0
    for name, p in SPOTS:
        no_demo(s); s.call("write", "lp1.hintClose", 1)
        s.teleport(*p, settle=4.0)
        s.call("write", "lp1.hintClose", 1)
        bits = int(s.ok("fx", "indoor", "status").get("core_tiles_on", 0))
        on = [k for k in range(11) if bits >> k & 1]
        s.check("%s: all 11 weather tiles on, as real LP1 (no weather zone in s223)" % name, len(on) == 11, on=on)
        mean, big = contribution(s)
        worst = max(worst, mean)
        s.number("haze_%s" % name.replace(" ", "_"), round(mean, 2), "luma")
        s.check("%s: weather is a faint haze like LP1's (LP1 0.3-0.9 luma, no flakes)" % name, mean < 2.0 and big < 0.5,
                mean=round(mean, 2), px_over_12=round(big, 2))
    s.number("haze_worst", round(worst, 2), "luma")
