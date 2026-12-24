r"""VsMove2 2026-11-26 (parity m01-PF11): raw mouse degrees per count in a VS, and s111's east dip by the closed door 2.
- Mouse: in a VS the camera sits at zoomNow 1.40625 with no zoom (LP2's VS view), and [Mouse] AimScaleWithZoom divided
  VSSensitivity by it: 0.05 deg per count became 0.0356 (dev.turn 600 -> 424 deg/s, the "0.71"). feel\mouse.cpp now
  divides by the zoom relative to the VS's unzoomed view. Checked with dev.mouseRaw (raw counts in sMouse lX, the real
  mouse path): on foot and in a VS 0.050 deg per count, the camera turns what the counts ask.
- Dip: real LP1 (game\LP1t, s111 uVs04, start -640 1580 -31330 heading 90, W 2.5 s) walks over the dip in front of the
  closed door 2 (uOm8300, tilted 35 deg) at y 1575..1591; LP1's door box holds a VS as an upright cylinder of its own
  radius. Ours pushed a point horizontally and the VS sank to y 1446. lp1_doors.cpp PushVsCylinder (VS preset LP1 /
  Hybrid, [LP1Test] VsDoorLp1): ~1545 (still ~35 cm under LP1; LP1's VS also bridges the dip on its footprint)."""
import math
import time

NAME = "VS raw mouse 0.05 deg per count (no VS zoom scaling); s111 east dip: the VS rides on door 2"
NEEDS = None
TAGS = ("lp1", "s111", "vs", "vsmove2")
XFAIL = None
DIP = (-640.0, 1580.0, -31330.0, 90.0)


def wrap(a):
    return (a + 180.0) % 360.0 - 180.0


def cam_yaw(s):
    c = s.call("read", "camera")
    p, t = c.get("pos"), c.get("target")
    return math.degrees(math.atan2(t[0] - p[0], t[2] - p[2])) if p and t else 0.0


def body_yaw(s):
    q = s.call("read", "player.mQuat").get("value") or [0, 0, 0, 1]
    return math.degrees(2 * math.atan2(q[1], q[3]))


def hint(s):
    try:
        if s.read("lp1.hintState", 0) == 2:
            s.call("write", "lp1.hintClose", "1")
            s.sleep(1.0)
    except Exception:  # noqa
        pass


def raw_turn(s, counts=10, secs=1.5):
    """dev.mouseRaw counts per camera update for secs: (degrees per count the camera code used, camera turn / asked)"""
    for c in ("feel.sightCounts", "feel.sightYaw"):
        s.call("write", c, 0)
    y0, acc, prev = cam_yaw(s), 0.0, None
    s.call("write", "dev.mouseRaw", counts)
    t0 = time.time()
    try:
        prev = y0
        while time.time() - t0 < secs:
            y = cam_yaw(s)
            acc += wrap(y - prev)
            prev = y
            time.sleep(0.01)
    finally:
        s.call("write", "dev.mouseRaw", 0)
    time.sleep(0.2)
    y = cam_yaw(s)
    acc += wrap(y - prev)
    n = s.read("feel.sightCounts", 0)
    d = s.read("feel.sightYaw", 0)
    return (d / n if n else 0.0), (abs(acc) / abs(d) if d else 0.0), n


def board(s):
    us = s.call("units", "list", "--kind", "V", "--class", "uVs04").get("units", [])
    if not us:
        return False
    v = us[0]["pos"]
    q = s.call("read", "unit:%s.mQuat" % us[0]["ref"]).get("value") or [0, 0, 0, 1]
    yaw = 2 * math.atan2(q[1], q[3])
    for off in (-170, 170, 110, 230):
        s.teleport(v[0] - off * math.sin(yaw), v[1] + 40, v[2] - off * math.cos(yaw), settle=1.5)
        s.call("write", "dev.keys", 128)
        t0 = time.time()
        while time.time() - t0 < 3 and "Vs04" not in str(s.call("read", "player").get("class")):
            hint(s)   # Turbo3 2026-12-23: a page that comes up now holds the game: no key works until it is closed
            time.sleep(0.05)
        s.call("write", "dev.keys", 0)
        if "Vs04" in str(s.call("read", "player").get("class")):
            break
        s.log("    not in the VS from %d cm: you at %s, the VS at %s, act %s, hint state %s" % (
            off, s.call("read", "player").get("pos"), v, s.call("read", "player.mActNo").get("value"), s.read("lp1.hintState", 0)))
    t0 = time.time()
    while time.time() - t0 < 8 and s.call("read", "player.mActNo").get("value") != 0:
        hint(s)
        time.sleep(0.2)
    for _ in range(3):
        hint(s)
        time.sleep(0.5)
    return "Vs04" in str(s.call("read", "player").get("class"))


def align(s, yaw, timeout=8.0):
    t0 = time.time()
    try:
        while time.time() - t0 < timeout:
            ec, eb = wrap(cam_yaw(s) - yaw), wrap(body_yaw(s) - yaw)
            if abs(ec) < 0.7 and abs(eb) < 2:
                break
            s.call("write", "dev.turn", max(-150, min(150, 4 * ec)))
            time.sleep(0.03)
    finally:
        s.call("write", "dev.turn", 0)
    time.sleep(0.6)


def run(s):
    for k, v in (("god", "on"), ("notarget", "on")):
        s.call("cheat", k, v)
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    for f in ("dev.keys", "dev.turn", "dev.mouseRaw"):
        s.cleanups.append(lambda f=f: s.call("write", f, 0))
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    s.ini("Rules.VsMovement", "LP1")
    s.warp("lp1 111")
    s.sleep(2.0)
    hint(s)
    sens_foot, sens_vs = s.read("feel.sensFoot", 0.05), s.read("feel.sensVS", 0.05)

    dpc, ratio, n = raw_turn(s)
    s.number("foot_deg_per_count", round(dpc, 4), " (Sensitivity %.3f)" % sens_foot)
    s.check("on foot: raw mouse at [Mouse] Sensitivity, camera turns what it asks",
            abs(dpc - sens_foot) < 0.001 and abs(ratio - 1) < 0.05 and n > 500, dpc=round(dpc, 4), ratio=round(ratio, 3), counts=n)

    s.check("boarded s111's uVs04", board(s))
    if "Vs04" not in str(s.call("read", "player").get("class")):
        return
    dpc, ratio, n = raw_turn(s)
    s.number("vs_deg_per_count", round(dpc, 4), " (VSSensitivity %.3f; before the fix %.4f)" % (sens_vs, sens_vs / 1.40625))
    s.check("in a VS: raw mouse at [Mouse] VSSensitivity, no VS zoom scaling (was x 1/1.406)",
            abs(dpc - sens_vs) < 0.001 and abs(ratio - 1) < 0.05 and n > 500, dpc=round(dpc, 4), ratio=round(ratio, 3), counts=n)
    s.check("feel.zoomBase is the VS view's 1.40625", abs(s.read("feel.zoomBase", 0) - 1.40625) < 0.01)

    x, y, z, yaw = DIP
    s.teleport(x, y, z, settle=0.8)
    align(s, yaw)
    s.teleport(x, y, z, settle=1.0)
    rows = []
    # Turbo3 2026-12-23: 2.6 s of game time and until it is past the dip. On a busy PC 2.6 s on the wall ended before the
    # dip (no sample there at all, "min_y 0")
    s.call("write", "dev.keys", 1)
    g0, t0 = s.gnow(), time.time()
    try:
        while s.gnow() - g0 < 2.6 or (time.time() - t0 < 10 and rows and rows[-1] and rows[-1][0] < 720):
            rows.append(s.call("read", "player").get("pos"))
            time.sleep(0.01)
    finally:
        s.call("write", "dev.keys", 0)
    over = [p for p in rows if p and 470 <= p[0] <= 720 and -31600 <= p[2] <= -31380]
    lo = min((p[1] for p in over), default=0)
    s.number("dip_min_y", round(lo), " (LP1 1575..1591, before the fix 1446)")
    s.check("east dip: the VS walks over the dip on door 2 (min y over x 470..720 >= 1520)", len(over) > 5 and lo >= 1520,
            min_y=round(lo), n=len(over))
