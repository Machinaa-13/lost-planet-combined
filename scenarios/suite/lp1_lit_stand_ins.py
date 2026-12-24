r"""Doors1 2026-12-23 (s223-OB02, s104-VI31): LP1's own objects that LP2 doesn't have are lit like LP1's units. They were scenery
stand-ins in one flat grey, equally bright from every side; now lp1_doors.cpp draws them as lit units with LP1's light point,
shadow bits and material words ([LP1Test] DoorLit=1, lp1_doors.py LIT_UNITS).
1. s223's gate: dark in front, bright behind (LP1 61 / 229; the flat stand-in 93 / 98), the glass hatch shines (193; 63)
2. the gate opens: rises 5 m at LP1's 9 m/s, stays drawn, its light point goes with it, no push-out
3. s104: the dead soldiers (uOm8200) cast no shadow, as in LP1; the one in the shade is dark (52; 127)
4. DoorLit=0 and a reload: the flat stand-ins again, and they fail the same picture rules.
Pictures: camera on the middle of the object's box, real LP1 at the same pose (LP1d 2026-12-23, filter 1 / 1)."""
import importlib.util
import math
import os

import numpy as np

from lib import ScenarioError

NAME = "LP1's gate, glass hatch and dead soldiers are lit like LP1's"
NEEDS = None
TAGS = ("lp1", "s223", "s104", "look", "objlight", "doorslit")
XFAIL = None

LIMIT = 40                  # levels of 255 from LP1's brightness
BOX = (140, 76, 180, 104)   # of 320 x 180: the middle of the object
# name, look-at point, camera offset (x, y, z), you stand at (x, y, z), LP1's mean luma
GATE = (476.5, 2017.8, -52659.5)
FRONT = ("gate, front", GATE, (0, 198.5, -1654.6), (626.5, 1774.8, -54564.1), 61.4)
BACK = ("gate, behind", GATE, (0, 198.5, 1654.6), (326.5, 1774.8, -50754.9), 228.8)
HATCH_CLS = "uOm863f"


def _light():
    p = os.path.join(os.path.dirname(os.path.abspath(__file__)), "lp1_object_light.py")
    spec = importlib.util.spec_from_file_location("lp1_object_light", p)
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m


def doors(s):
    return s.ok("mission", "doors").get("doors", [])


def view_of(s, d, name, lp1):
    """the same camera as the LP1 pictures: on the door's +z side, aimed at the middle of its box"""
    m, p = d["matrix"], d["pos"]
    b = [float(x) for x in d_box(s, d["n"]).split(",")]
    c = [(b[i] + b[i + 3]) / 2 for i in range(3)]
    h = [(b[i + 3] - b[i]) / 2 for i in range(3)]
    mid = [sum(c[i] * m[4 * i + j] for i in range(3)) + p[j] for j in range(3)]
    ax = 2 if h[2] <= h[0] else 0
    f = [m[4 * ax], m[4 * ax + 2]]
    n = math.hypot(*f) or 1.0
    f = [f[0] / n, f[1] / n]
    big = max(h)
    dist = max(200, big * 2.4)
    near = dist > 900
    dist = 650 if near else dist
    up = dist * (.55 if big < 150 or h[1] < 60 else .12)
    sd, ss = (500, 250) if near else (dist + 250, 150)
    you = (mid[0] + f[0] * sd - f[1] * ss, p[1] + 30, mid[2] + f[1] * sd + f[0] * ss)
    return (name, mid, (f[0] * dist, up, f[1] * dist), you, lp1)


def soldier_view(s, d, name, lp1):
    """a small object: you stand 500 out and 250 aside, as in the LP1 picture"""
    name, mid, cam, you, lp1 = view_of(s, d, name, lp1)
    n = math.hypot(cam[0], cam[2])
    f = [cam[0] / n, cam[2] / n]
    return (name, mid, cam, (mid[0] + f[0] * 500 - f[1] * 250, d["pos"][1] + 30, mid[2] + f[1] * 500 + f[0] * 250), lp1)


def d_box(s, n):
    from lib import ROOT
    path = os.path.join(ROOT, "game", s.copy, "nativePC", "lpc", s.stage_now, "doors.txt")
    for l in open(path, encoding="latin1"):
        if l.startswith("door %d " % n):
            return next(t for t in l.split() if t.startswith("box="))[4:]
    raise RuntimeError("no door %d in %s" % (n, path))


def luma(s, L, v):
    name, at, cam, you, lp1 = v
    s.teleport(*you, settle=3.0)
    s.call("freecam", "on")
    s.call("freecam", "pose", *["%.2f" % x for x in [at[i] + cam[i] for i in range(3)] + list(at)], "50")
    s.sleep(1.5)
    px = L.shot(s)
    s.call("freecam", "off")
    if px is None:
        return None
    h, w = px.shape[0] / 180.0, px.shape[1] / 320.0
    b = px[int(BOX[1] * h):int(BOX[3] * h), int(BOX[0] * w):int(BOX[2] * w)].reshape(-1, 3)
    return round(float((b @ np.array([.299, .587, .114])).mean()), 1)


def near(v, y):
    return y is not None and abs(y - v[4]) <= LIMIT


def load(s, stage, lit):
    s.write("ini:LP1Test.DoorLit", 1 if lit else 0)
    for i in range(20):
        try:
            s.warp("lp1 " + stage)
            break
        except ScenarioError as e:   # first scenario after a copy's start: the title is still loading the profile
            if "loading your profile" not in str(e) or i == 19:
                raise
            s.sleep(1.0)
    s.stage_now = "s" + stage
    s.sleep(2.0)
    s.call("write", "shot.hideHud", 1)
    return doors(s)


def of(ds, cls):
    return [d for d in ds if d["cls"] == cls]


def run(s):
    L = _light()
    for a in ("god", "notarget"):
        s.call("cheat", a, "on")
        s.cleanups.append(lambda a=a: s.call("cheat", a, "off"))
    s.cleanups.append(lambda: s.call("freecam", "off"))
    s.cleanups.append(lambda: s.call("write", "shot.hideHud", 0))

    # --- s223, lit
    ds = load(s, "223", True)
    s.check("LP1's plain picture is on (no filter)", L.plain_look(s))
    gate, hatch = of(ds, "uOm8318"), of(ds, HATCH_CLS)
    if not s.check("s223: the gate and the glass hatch are lit units", len(gate) == 1 and len(hatch) == 1 and gate[0]["lit"] and hatch[0]["lit"]):
        return
    f, b = luma(s, L, FRONT), luma(s, L, BACK)
    s.check("1. the gate's front is as dark as LP1's (within %d levels)" % LIMIT, near(FRONT, f), luma=f, lp1=FRONT[4])
    s.check("1. the gate's back is as bright as LP1's", near(BACK, b), luma=b, lp1=BACK[4])
    s.check("1. behind it is at least twice as bright as in front (LP1 3.7 x)", bool(f and b) and b >= 2 * f, ratio=round(b / f, 2) if f and b else None)
    hv = view_of(s, hatch[0], "glass hatch", 193.1)
    h = luma(s, L, hv)
    s.check("1. the glass hatch shines as LP1's", near(hv, h), luma=h, lp1=hv[4])

    n = gate[0]["n"]
    y0, lp0 = gate[0]["y"], gate[0]["lp2_light_point"]
    s.teleport(626.5, 1774.8, -53400.0, settle=2.0)
    seq = s.event_seq()
    s.ok("mission", "door", str(n), "fire")
    o = s.wait_event("lp1_log", since=seq, timeout=5, text="*door %d open*" % n)
    ys, ts = [], []   # height and game time (LPC.log's events come in 0.25 s steps, too coarse for this)
    for _ in range(200):
        t0 = float(s.read("time.gameSeconds"))
        ys.append(of(doors(s), "uOm8318")[0]["y"])
        ts.append((t0 + float(s.read("time.gameSeconds"))) / 2)
        if ys[-1] >= y0 + 499.9:
            break
    top = s.wait_event("lp1_log", since=seq, timeout=4, text="*door %d (uOm8318) is all the way open*" % n)
    d = of(doors(s), "uOm8318")[0]
    s.check("2. the gate rises LP1's 5 m", o.get("ok") and top.get("ok") and abs(d["y"] - y0 - 500) < 0.5, start=y0, end=d["y"])
    s.check("2. it moves up steadily, never back", all(q >= p - 0.01 for p, q in zip(ys, ys[1:])), heights=[round(y - y0) for y in ys][:20])
    mv = [(a, y - y0) for a, y in zip(ts, ys) if 0 < y - y0 < 499.9]
    v = (mv[-1][1] - mv[0][1]) / (mv[-1][0] - mv[0][0]) if len(mv) > 4 and mv[-1][0] > mv[0][0] else 0
    s.check("2. at LP1's 900 cm/s (5 m in 0.56 s)", 810 <= v <= 990, cm_per_s=round(v), samples=len(mv))
    s.check("2. open: still drawn, its light point went up with it, nobody is pushed",
            d["drawn"] and not d["blocking"] and abs(d["lp2_light_point"][1] - lp0[1] - 500) < 5, light=d["lp2_light_point"], drawn=d["drawn"])
    s.call("mission", "close")

    # --- s104, lit
    ds = load(s, "104", True)
    dead = of(ds, "uOm8200")
    s.check("s104: the five dead soldiers are lit units", len(dead) == 5 and all(d["lit"] for d in dead))
    shade = [d for d in dead if d["n"] == 4]
    if shade:
        sv = soldier_view(s, shade[0], "dead soldier in the shade", 51.8)
        y = luma(s, L, sv)
        s.check("3. the soldier in the shade is as dark as LP1's", near(sv, y), luma=y, lp1=sv[4])
    bits = [int(s.call("read", "@0x%X:u32" % (int(d["unit"], 16) + 8)).get("value") or 0) for d in dead]
    s.check("3. LP1's dead soldiers cast no shadow and receive one (mTransMode 0x08 off, 0x04 on)", bits and all(x & 0xC == 4 for x in bits), bits=["0x%X" % x for x in bits])

    # --- the off case
    if shade:
        ds = load(s, "104", False)
        off = luma(s, L, sv)
        s.check("4. DoorLit=0: the soldier is the flat stand-in, and too bright", not any(d["lit"] for d in ds) and off is not None and not near(sv, off), luma=off, lp1=sv[4])
    ds = load(s, "223", False)
    f, b, h = luma(s, L, FRONT), luma(s, L, BACK), luma(s, L, hv)
    s.check("4. DoorLit=0: the gate is flat grey from both sides and the hatch dark", not any(d["lit"] for d in ds) and bool(f and b)
            and b < 2 * f and not near(BACK, b) and not near(hv, h), front=f, back=b, hatch=h)
