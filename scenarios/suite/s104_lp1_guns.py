r"""Guns1 2026-12-23: your machine gun, shotgun and VS gatling shoot as LP1's on LP1 stages (lp1_guns.cpp, [LP1Test]
GunsLp1). Real LP1 (LP1b, s104, work\scratch\guns\lp1\*.json / *.bin; the bullets recorded frame by frame):
  machine gun  reach 38 m (7 of 7 hits at 36 m, 1 of 7 from 38 m on), standing no scatter, the aim climbs 0.21 deg a shot,
               walking +-1.2 deg; a Dongo's back 600 a hit (x6; ours 60)
  shotgun      15 pellets, reach 16 m from the muzzle (its data: stagger 110, knock-back 135), 15 of 15 pellets at 3 m,
               9 of 15 at 9 m, 5 of 15 at 16 m
  VS gatling   0.142 s a shot (4.27 time units), standing no scatter (0.02 deg), walking +-0.55 deg, reach 100 m
LP2's own values, which LP2's stages must keep: 70 m; 30 m, 80 / 60, half the pellet cone; 0.167 s, always scattered,
180 m. Fails without the change (GunsLp1=0, or `mission guns off`)."""
import math
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import vs_exit_lp1 as X  # noqa: E402

NAME = "LP1's machine gun, shotgun and VS gatling on LP1 stages (reach, scatter, rate, knock-back), LP2's on LP2 stages"
NEEDS = None
TAGS = ("lp1", "s104", "weapons", "guns", "tough")
XFAIL = None
START = (1849.3, -17447.2, 7403.8)


def fire(s, secs, walk=False, taps=0, vs=False):
    """the shots fired (door `mission guns shots`): hold the trigger for secs, or `taps` single shots"""
    seq = s.call("mission", "guns").get("next")
    if walk:
        s.call("write", "dev.keys", 1)
        s.sleep(0.7)
    if taps:
        for _ in range(taps):
            s.call("write", "dev.fire", "1")
            s.sleep(0.15)
            s.call("write", "dev.fire", "0")
            s.sleep(1.4)
    elif vs:
        s.call("mission", "guns", "vsfire", "0x200")
        s.sleep(secs)
        s.call("mission", "guns", "vsfire", "0")
    else:
        s.call("write", "dev.fire", "1")
        s.sleep(secs)
        s.call("write", "dev.fire", "0")
    if walk:
        s.call("write", "dev.keys", 0)
    s.sleep(0.6)
    return s.call("mission", "guns", "shots", "since", seq).get("shots", [])


def scatter(shots):
    """largest sideways step of the aim from one shot to the next, degrees (sideways: a machine gun's kick lifts the aim,
    that is no scatter)"""
    d = [math.degrees(math.atan2(x["dir"][0], x["dir"][2])) for x in shots]
    return max([abs((q - p + 180) % 360 - 180) for p, q in zip(d, d[1:])] or [0.0])


def climb(shots):
    """how far the aim climbs per shot, degrees"""
    p = [math.degrees(math.asin(x["dir"][1])) for x in shots]
    return (p[-1] - p[0]) / (len(p) - 1) if len(p) > 1 else 0.0


def ends(shots):
    """how far apart the bullets' end points are (cm, the widest axis)"""
    e = [[f + x["reach"] * d for f, d in zip(x["from"], x["dir"])] for x in shots]
    return max([max(c) - min(c) for c in zip(*e)] or [1e9])


def reach(shots):
    return [round(x["reach"] / 100.0, 1) for x in shots]


def run(s):
    s.cleanups.append(lambda: s.party(True))
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.cleanups.append(lambda: s.call("write", "dev.fire", "0"))
    s.cleanups.append(lambda: s.call("write", "dev.keys", 0))
    s.cleanups.append(lambda: s.call("mission", "guns", "vsfire", "0"))
    s.cleanups.append(lambda: s.call("mission", "guns", "log", "off"))
    s.cleanups.append(lambda: s.call("mission", "tough", "pin", "off"))
    s.cleanups.append(lambda: s.call("mission", "tough", "dmglog", "off"))
    s.warp("lp1 104", fresh=True)
    X.skip_demos(s)
    s.ok("cheat", "god", "on")
    s.ok("cheat", "notarget", "on")
    s.party(False)
    st = s.call("mission", "guns", "log", "on")
    s.check("LP1's guns are on ([LP1Test] GunsLp1) and hooked", bool(st.get("on") and st.get("hooked")), **{k: st.get(k) for k in ("on", "hooked", "stage")})

    # machine gun
    s.ok("give", "mg")
    s.teleport(*START, settle=1.5)
    a = fire(s, 2.0)
    s.ok("give", "mg")
    b = fire(s, 2.0, walk=True)
    s.number("mg_scatter_standing_deg", round(scatter(a), 3))
    s.number("mg_scatter_walking_deg", round(scatter(b), 3))
    s.check("machine gun: every bullet flies 38 m standing (LP1 38, LP2 70)", len(a) > 10 and all(abs(r - 38) < 0.6 for r in reach(a)), n=len(a), m=sorted(set(reach(a)))[:4])
    s.check("machine gun standing: no scatter (LP1)", len(a) > 10 and scatter(a) < 0.4, deg=round(scatter(a), 3))
    s.number("mg_climb_deg_per_shot", round(climb(a), 3))
    s.check("machine gun: the aim climbs as in LP1 (0.21 deg a shot, single bursts 0.07-0.32; LP2 0.44-0.48)", len(a) > 10 and 0.12 < climb(a) < 0.32, deg=round(climb(a), 3))
    s.check("machine gun walking: LP1's scatter (+-80 cm at 38 m; LP2 none)", len(b) > 10 and 0.8 < scatter(b) < 4.5, deg=round(scatter(b), 3))

    # shotgun
    s.ok("give", "shotgun")
    s.sleep(1.5)
    s.teleport(*START, settle=1.0)
    p = fire(s, 0, taps=3)
    groups = [p[i:i + 15] for i in range(0, len(p) - len(p) % 15, 15)]
    cone = [math.degrees(math.acos(max(-1.0, min(1.0, sum(u * v for u, v in zip(g[0]["dir"], x["dir"])))))) for g in groups for x in g[1:]]
    s.number("shotgun_pellet_cone_max_deg", round(max(cone or [0]), 2))
    s.check("shotgun: 15 pellets a shot", len(groups) >= 2 and len(p) % 15 == 0, pellets=len(p))
    s.check("shotgun: LP1's stagger 110 and knock-back 135 (LP2 80 / 60)", bool(p) and all(x["shrink"] == 110 and x["blown"] == 135 for x in p),
            got=[(x["shrink"], x["blown"]) for x in p[:2]])
    # a pellet flies to its own point in a +-4 m box around the point 16 m out (LP1's shell set-up): 12 m less the muzzle
    # offset at the nearest, sqrt(20^2 + 2 x 4^2) = 20.8 m at the farthest
    s.check("shotgun: pellets reach 16 m +-4 (LP2 30 +-2)", bool(p) and all(11.5 < r < 20.8 for r in reach(p)) and 14.0 < sum(reach(p)) / len(p) < 18.0, m=sorted(set(reach(p)))[:3] + sorted(set(reach(p)))[-2:])
    s.check("shotgun: LP1's pellet cone (+-400 cm at 16 m; LP2 +-200 at 30 m = at most 6.6 deg)", max(cone or [0]) > 10, deg=round(max(cone or [0]), 2))

    # the VS gatling
    s.ok("give", "mg")
    X.board(s, "uVs05", lambda u: True)
    s.check("in s104's uVs05", s.call("read", "player").get("class") == "uVs05")
    for _ in range(8):   # LP1's hint window comes up a moment after boarding and holds the game
        s.call("write", "lp1.hintClose", 1)
        s.sleep(0.5)
    s.call("mission", "tough", "throw", "mgreset")
    a = fire(s, 2.0, vs=True)
    units = s.call("mission", "tough", "throw").get("gat_gap_units") or 0
    s.sleep(1.5)
    b = fire(s, 1.6, walk=True, vs=True)
    s.number("gatling_gap_units", round(units, 3))
    s.number("gatling_end_points_standing_cm", round(ends(a), 1))
    s.number("gatling_scatter_walking_deg", round(scatter(b), 3))
    s.check("VS gatling: 4.1..4.45 time units a shot (LP1 4.27 = 0.142 s; LP2 5.0 = 0.167 s)", 4.1 <= units <= 4.45, units=round(units, 3))
    s.check("VS gatling: reach 100 m (LP2 180)", len(a) > 8 and all(abs(r - 100) < 1.5 for r in reach(a)), n=len(a), m=sorted(set(reach(a)))[:4])
    # the turning barrel moves the start a little; the bullets still meet in one point (measured 1.5 cm; LP2 250-320 cm)
    s.check("VS gatling standing: no scatter, all bullets end within 20 cm at 100 m (LP2 2.5-3 m)", len(a) > 8 and ends(a) < 20, cm=round(ends(a), 1))
    s.check("VS gatling walking: LP1's scatter (+-80 cm at 100 m)", len(b) > 6 and 0.2 < scatter(b) < 2.0, deg=round(scatter(b), 3))

    # LP2's own stage: LP2's machine gun again
    s.warp("lp2 1 1")
    s.ok("cheat", "god", "on")
    s.ok("give", "mg")
    s.sleep(1.5)
    a = fire(s, 1.0)
    s.check("on an LP2 stage the machine gun has LP2's 70 m again", len(a) > 4 and all(abs(r - 70) < 1.0 for r in reach(a)), n=len(a), m=sorted(set(reach(a)))[:4])
