r"""Guns1 2026-12-23: your machine gun, shotgun and VS gatling shoot as LP1's on LP1 stages (lp1_guns.cpp, [LP1Test]
GunsLp1). Real LP1 (LP1b, s104, work\scratch\guns\lp1\*.json / *.bin; the bullets recorded frame by frame):
  machine gun  reach 38 m (7 of 7 hits at 36 m, 1 of 7 from 38 m on), standing no scatter, the aim climbs 0.21 deg a shot,
               walking spread 0.66 deg (sd sideways); a Dongo's back 600 a hit (x6; ours 60)
  shotgun      15 pellets, reach 16 m from the muzzle (its data: stagger 110, knock-back 135), 15 of 15 pellets at 3 m,
               9 of 15 at 9 m, 5 of 15 at 16 m
  VS gatling   0.142 s a shot (4.27 time units), standing no scatter (0.02 deg), walking +-0.55 deg, reach 100 m
LP2's own values, which LP2's stages must keep: 70 m; 30 m, 80 / 60, half the pellet cone; 0.167 s, always scattered,
180 m. Fails without the change (GunsLp1=0, or `mission guns off`)."""
import math
import os
import statistics
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import vs_exit_lp1 as X  # noqa: E402

NAME = "LP1's machine gun, shotgun and VS gatling on LP1 stages (reach, scatter, rate, knock-back), LP2's on LP2 stages"
NEEDS = None
TAGS = ("lp1", "s104", "weapons", "guns", "tough")
XFAIL = None
START = (1849.3, -17447.2, 7403.8)


def hold(s, secs):
    """secs seconds on the GAME's clock. On a starved PC (train 2026-12-24, LP2q) one frame took 7.3 s and a whole 2 s burst
    fell inside it: the trigger was up again before the game looked, 0 shots. Returns the longest stand-still seen (s)"""
    g0 = g = s.gnow()
    w0 = moved = time.time()
    still = 0.0
    while (g - g0 < secs or time.time() - w0 < secs / max(s.speed, 0.1)) and time.time() - w0 < 60:
        time.sleep(0.02)
        n, now = s.gnow(), time.time()
        still = max(still, now - moved)
        if n != g:
            g, moved = n, now
    return still


STILL = [0.0]     # the longest stand-still in the last fire()


def fire(s, secs, walk=False, taps=0, vs=False):
    """the shots fired (door `mission guns shots`): hold the trigger for secs, or `taps` single shots"""
    seq = s.call("mission", "guns").get("next")
    if walk:
        s.call("write", "dev.keys", 1)
        hold(s, 0.7)
    if taps:
        for _ in range(taps):
            s.call("write", "dev.fire", "1")
            hold(s, 0.15)
            s.call("write", "dev.fire", "0")
            s.sleep(1.4)
    elif vs:
        s.call("mission", "guns", "vsfire", "0x200")
        STILL[0] = hold(s, secs)
        s.call("mission", "guns", "vsfire", "0")
    else:
        s.call("write", "dev.fire", "1")
        hold(s, secs)
        s.call("write", "dev.fire", "0")
    if walk:
        s.call("write", "dev.keys", 0)
    s.sleep(0.6)
    got = s.call("mission", "guns", "shots", "since", seq).get("shots", [])
    me = s.pos()   # the door lists everybody's shots: keep the ones that start at you (an LP2 1-1 run had a 9th one, 64 m)
    return [x for x in got if math.dist(x["from"], me) < 900]


def scatter(shots):
    """largest sideways step of the aim from one shot to the next, degrees (sideways: a machine gun's kick lifts the aim,
    that is no scatter)"""
    d = [math.degrees(math.atan2(x["dir"][0], x["dir"][2])) for x in shots]
    return max([abs((q - p + 180) % 360 - 180) for p, q in zip(d, d[1:])] or [0.0])


def sd(shots):
    """standard deviation of the aim sideways, degrees"""
    d = [math.degrees(math.atan2(x["dir"][0], x["dir"][2])) for x in shots]
    return statistics.pstdev(d) if len(d) > 9 else 1e9


def climb(shots):
    """how far the aim climbs per shot, degrees"""
    p = [math.degrees(math.asin(x["dir"][1])) for x in shots]
    return (p[-1] - p[0]) / (len(p) - 1) if len(p) > 1 else 0.0


def cam_pitch(s):
    for _ in range(20):   # right after a warp the camera can be away for a moment
        c = s.ok("read", "camera")
        if "pos" in c:
            break
        s.sleep(0.25)
    d = [b - a for a, b in zip(c["pos"], c["target"])]
    return math.degrees(math.asin(d[1] / math.sqrt(sum(v * v for v in d))))


def kick(s, taps):
    """how far each single shot lifts the camera, degrees (mean); a shotgun's own pellets scatter too much to show it"""
    p = [cam_pitch(s)]
    for _ in range(taps):
        s.call("write", "dev.fire", "1")
        s.sleep(0.12)
        s.call("write", "dev.fire", "0")
        s.sleep(1.4)
        p.append(cam_pitch(s))
    return (p[-1] - p[0]) / taps


def wide(shots):
    """how far apart the bullets' end points are sideways (cm)"""
    e = [[f + x["reach"] * d for f, d in zip(x["from"], x["dir"])] for x in shots]
    if not e:
        return 1e9
    dx, dz = shots[0]["dir"][0], shots[0]["dir"][2]
    n = math.hypot(dx, dz)
    c = [(q[0] * dz - q[2] * dx) / n for q in e]
    return max(c) - min(c)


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

    # camera kick of single shots (first: the camera is level here; it stays up, and stops at its upper limit)
    # LP1 shotgun 0.70 deg a shot (7 shots, 0.06..1.17); its rifle has the same x3 in its row. LP2: shotgun 3.8, rifle 3.5
    for gun in ("shotgun", "rifle"):
        s.player()
        s.ok("give", gun)
        s.sleep(1.5)
        s.teleport(*START, settle=1.0)
        n0 = s.call("mission", "guns").get("kicks", 0)
        k = kick(s, 6)
        n = s.call("mission", "guns").get("kicks", 0) - n0
        s.check("%s: a shot lifts the camera about as LP1's (0.7 deg; LP2 3.5-3.8)" % gun, n >= 4 and 0.1 < k < 1.6, deg=round(k, 3), kicks=n)

    # machine gun
    s.player()   # waits for the gameplay camera
    s.ok("give", "mg")
    s.teleport(*START, settle=1.5)
    a = fire(s, 2.0)
    s.player()   # waits for the gameplay camera
    s.ok("give", "mg")
    b = []   # sideways sd of three walking bursts; real LP1 0.66
    for _ in range(3):
        s.teleport(*START, settle=1.0)
        b.append(sd(fire(s, 2.0, walk=True)))
        s.player()
        s.ok("give", "mg")
        s.sleep(1.0)
    b = sum(b) / len(b)
    s.number("mg_scatter_standing_deg", round(scatter(a), 3))
    s.number("mg_scatter_walking_sd_deg", round(b, 3))
    s.check("machine gun: every bullet flies 38 m standing (LP1 38, LP2 70)", len(a) > 10 and all(abs(r - 38) < 0.6 for r in reach(a)), n=len(a), m=sorted(set(reach(a)))[:4])
    s.check("machine gun standing: no scatter (LP1)", len(a) > 10 and scatter(a) < 0.4, deg=round(scatter(a), 3))
    s.number("mg_climb_deg_per_shot", round(climb(a), 3))
    # Tank 2026-12-23: LP1's camera kick. Real LP1 0.19-0.28 a shot; ours over 28 shots 0.20-0.22, with LP2's kick 0.44-0.45
    # (`mission guns kick lp2`, [LP1Test] KickLp1=0), with none 0.00
    s.check("machine gun: the aim climbs as LP1's (0.21 deg a shot; LP2 0.45)", len(a) > 10 and 0.10 < climb(a) < 0.34, deg=round(climb(a), 3), n=len(a))
    # LP2 alone is 0.42-0.54: close, so this only guards against too much (80 cm in the row gave 0.88-1.43)
    s.check("machine gun walking: about LP1's spread (sideways sd 0.66 deg), not above 0.9", b < 0.9, deg=round(b, 3))

    # shotgun
    s.player()   # waits for the gameplay camera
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
    # LP1's shell set-up: the middle pellet flies 16 m, each other one to its own point in a +-400 cm box (world axes) around
    # that point (10 shots measured: middle 1600 cm every time, box up to 398)
    mid = [g[0]["reach"] for g in groups]
    box = [abs((x["from"][k] + x["reach"] * x["dir"][k]) - (g[0]["from"][k] + g[0]["reach"] * g[0]["dir"][k]))
           for g in groups for x in g[1:] for k in range(3)]
    s.check("shotgun: the middle pellet reaches 16 m (LP2 30), the others end in LP1's box around it (+-400 cm; LP2 +-200)",
            bool(mid) and all(abs(m - 1600) < 10 for m in mid) and 250 < max(box) < 402, mid_cm=[round(m) for m in mid], box_cm=round(max(box or [0])))
    s.check("shotgun: LP1's pellet cone (+-400 cm at 16 m; LP2 +-200 at 30 m = at most 6.6 deg)", max(cone or [0]) > 10, deg=round(max(cone or [0]), 2))

    # the VS gatling
    s.player()   # waits for the gameplay camera
    s.ok("give", "mg")
    X.board(s, "uVs05", lambda u: True)
    s.check("in s104's uVs05", s.call("read", "player").get("class") == "uVs05")
    for _ in range(8):   # LP1's hint window comes up a moment after boarding and holds the game
        s.call("write", "lp1.hintClose", 1)
        s.sleep(0.5)
    for again in range(5):   # the DLL's gap counter leaves out steps of 8 units (0.27 s) and more: a burst in which the
        s.call("mission", "tough", "throw", "mgreset")   # game stood still counts too short (3.32), so take another one
        a = fire(s, 2.0, vs=True)
        units = s.call("mission", "tough", "throw").get("gat_gap_units") or 0
        if STILL[0] < 0.2:
            break
        s.sleep(1.5)
    s.number("gatling_bursts_repeated_because_the_pc_stood_still", again)
    s.sleep(1.5)
    b = fire(s, 1.6, walk=True, vs=True)
    s.number("gatling_gap_units", round(units, 3))
    s.number("gatling_end_points_standing_cm", round(ends(a), 1))
    s.number("gatling_step_per_shot_cm", [round(math.dist(*[[f + x["reach"] * d for f, d in zip(x["from"], x["dir"])] for x in pr]), 1) for pr in zip(a, a[1:])])
    s.number("gatling_scatter_walking_deg", round(scatter(b), 3))
    s.check("VS gatling: 4.1..4.45 time units a shot (LP1 4.27 = 0.142 s; LP2 5.0 = 0.167 s)", 4.1 <= units <= 4.45, units=round(units, 3))
    s.check("VS gatling: reach 100 m (LP2 180)", len(a) > 8 and all(abs(r - 100) < 1.5 for r in reach(a)), n=len(a), m=sorted(set(reach(a)))[:4])
    # sideways, as for the machine gun: the end points also jump between two heights ~25 cm apart, whatever spot the bullet
    # starts from (sideways 1 cm in the same burst): most likely the kick on the aim, not scatter. LP2's scatter box is as
    # wide as it is high (250-320 cm), so it fails this as well.
    s.number("gatling_end_points_sideways_cm", round(wide(a), 1))
    s.check("VS gatling standing: no scatter, all bullets end within 20 cm sideways at 100 m (LP2 2.5-3 m)", len(a) > 8 and wide(a) < 20, cm=round(wide(a), 1), any_axis=round(ends(a), 1))
    s.check("VS gatling walking: LP1's scatter (+-80 cm at 100 m)", len(b) > 6 and 0.2 < scatter(b) < 2.0, deg=round(scatter(b), 3))

    # LP2's own stage: LP2's machine gun again
    s.warp("lp2 1 1")
    t0 = time.time()   # on a busy PC the warp call comes back while s104 is still up (2026-12-24: 38 m, shot in s104)
    while time.time() - t0 < 120 and s.call("mission", "guns").get("stage") is not False:
        s.sleep(0.5)
    s.check("LP2's stage is up", s.call("mission", "guns").get("stage") is False, waited=round(time.time() - t0, 1))
    s.ok("cheat", "god", "on")
    s.player()   # waits for the gameplay camera
    s.ok("give", "mg")
    s.sleep(1.5)
    a = fire(s, 1.0)
    s.check("on an LP2 stage the machine gun has LP2's 70 m again", len(a) > 4 and all(abs(r - 70) < 1.0 for r in reach(a)), n=len(a), m=sorted(set(reach(a)))[:4])
