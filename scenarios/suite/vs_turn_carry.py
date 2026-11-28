r"""VsMove 2026-11-26 (parity m01-PF11 / m01-PF21): your s111 uVs04 turns, stops and jumps like LP1's.
Real LP1 (game\LP1t, s111 uVs04, same start points; work\scratch\vsmove\lp1_*.json):
- turn speed 256 (LP1 uVitalSuit +0xB90; 675 deg/s): the body follows the camera at 440 deg/s within 4 deg; LP2 gave 48
  (127 deg/s). Right stick (injected XInput pad): full tilt 232 deg in 1.5 s (85 deg/s rising to ~172), 24000 -> 27 deg/s.
- W from a standstill on the bay slope (start -600 1570 -31600, heading 180): 181 cm at 0.5 s, 493 at 1 s (ours was 257 /
  564: LP2's uVs04 start motions 0x04 / 0x02); let go of W: 1..16 cm on (ours 84..177).
- W + Space at 1 s: 6 cm in the first 0.3 s of the jump (ours ~100), 471 cm at 1.2 s.
- capsule (cScrAdj) radius 150 / height 180 (LP2 180 / 120).
Fixes: lp1_vsmove.cpp ([LP1Test] VsTurnLp1 / VsStartLp1 / VsCarryLp1 / VsShapeLp1), feel\mouse.cpp ([Feel] VsStickLp1).
VsMove2 2026-11-26: these are the VS movement preset LP1 now ([Rules] VsMovement=LP1, written for the run); the default
Hybrid keeps LP2's walk start and jump-from-walk carry (snappier / keeps the momentum) and LP1's turn, stick, stop,
landing, capsule: checked at the end."""
import math
import time

NAME = "s111 uVs04: LP1's VS turn speed, stick curve, walk start / stop, jump take-off, capsule"
NEEDS = None
TAGS = ("lp1", "s111", "vs", "vsmove")
XFAIL = None
START = (-600.0, 1570.0, -31600.0, 180.0)


def wrap(a):
    return (a + 180.0) % 360.0 - 180.0


def gt(s):
    return (s.call("read", "time.gameTime").get("value") or 0) / 29.97


def body_yaw(s):
    q = s.call("read", "player.mQuat").get("value") or [0, 0, 0, 1]
    return math.degrees(2 * math.atan2(q[1], q[3]))


def cam_yaw(s):
    c = s.call("read", "camera")
    p, t = c.get("pos"), c.get("target")
    return math.degrees(math.atan2(t[0] - p[0], t[2] - p[2])) if p and t else 0.0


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


def hint(s):
    try:
        if s.read("lp1.hintState", 0) == 2:
            s.call("write", "lp1.hintClose", "1")
            s.sleep(1.0)
    except Exception:  # noqa
        pass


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
            time.sleep(0.05)
        s.call("write", "dev.keys", 0)
        if "Vs04" in str(s.call("read", "player").get("class")):
            break
    t0 = time.time()
    while time.time() - t0 < 8 and s.call("read", "player.mActNo").get("value") != 0:
        hint(s)
        time.sleep(0.2)
    for _ in range(3):
        hint(s)
        time.sleep(0.5)
    return "Vs04" in str(s.call("read", "player").get("class"))


def turn(s, field, val, secs=1.5):
    rows = []
    t0 = time.time()
    on = off = False
    try:
        while time.time() - t0 < secs + 1.0:
            t = time.time() - t0
            if not on and t >= 0.3:
                s.call("write", field, val); on = True
            if on and not off and t >= 0.3 + secs:
                s.call("write", field, 0); off = True
            rows.append((t, gt(s), body_yaw(s), cam_yaw(s)))
            time.sleep(0.01)
    finally:
        s.call("write", field, 0)
    def unwrap(i):
        out, acc, prev = [], 0.0, None
        for r in rows:
            v = wrap(r[i])
            if prev is not None:
                acc += wrap(v - prev)
            prev = v
            out.append(acc)
        return out
    by, cy = unwrap(2), unwrap(3)
    win = [k for k, r in enumerate(rows) if 0.9 <= r[0] <= 0.3 + secs - 0.05]
    a, b = win[0], win[-1]
    dt = rows[b][1] - rows[a][1] or 1.0
    return (by[b] - by[a]) / dt, (cy[b] - cy[a]) / dt, max(abs(cy[k] - by[k]) for k in win), cy[-1] - cy[0]


def walk(s, secs, extra=None, after=1.0):
    x, y, z, yaw = START
    s.teleport(x, y, z, settle=0.8)
    align(s, yaw)
    s.teleport(x, y, z, settle=1.0)
    rows = []
    t0 = time.time()
    held = True
    s.call("write", "dev.keys", 1)
    try:
        while time.time() - t0 < secs + after:
            t = time.time() - t0
            if extra:
                extra(t)
            if held and t >= secs:
                s.call("write", "dev.keys", 0); held = False
            rows.append((gt(s), s.call("read", "player").get("pos"), s.call("read", "player.mActNo").get("value")))
            time.sleep(0.008)
    finally:
        s.call("write", "dev.keys", 0)
        s.call("write", "dev.keys2", 0)
    return rows


def at(rows, i0, T):
    return min(rows, key=lambda r: abs(r[0] - rows[i0][0] - T))


def stop_run(s, attempts=3):
    """VsMove2 2026-11-28: W 2.5 s from START, then the slide after letting go. A train smoke once measured 96 cm that
    no single-branch run reproduces (12 runs: 0..11 cm); anything that knocks the VS (an act other than walk / stand
    after the release) or moves it during the stop gets a fresh try, and each try's slide and acts go into the details.
    Returns (rows of the last try, its slide, [(slide, acts after release)] of every try)."""
    tries = []
    rows, slide = None, 1e9
    for _ in range(attempts):
        rows = walk(s, 2.5)
        i0 = next(i for i, r in enumerate(rows) if r[2] == 0x200)
        i1 = next((i for i in range(i0, len(rows)) if rows[i][2] != 0x200), len(rows) - 1)
        slide = math.dist(rows[i1][1][::2], rows[-1][1][::2])
        acts = sorted({hex(r[2]) for r in rows[i1:] if r[2] is not None})
        tries.append((round(slide), acts))
        if slide <= 40:
            break
    return rows, slide, tries


def run(s):
    for k, v in (("god", "on"), ("notarget", "on")):
        s.call("cheat", k, v)
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    for f in ("dev.keys", "dev.keys2", "dev.turn", "dev.rstick"):
        s.cleanups.append(lambda f=f: s.call("write", f, 0))
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    s.ini("Rules.VsMovement", "LP1")   # VsMove2: the LP1 preset (all LP1 rules); read again once a second
    s.warp("lp1 111")
    s.sleep(2.0)
    hint(s)
    s.check("boarded s111's uVs04", board(s))
    if "Vs04" not in str(s.call("read", "player").get("class")):
        return

    ts = s.read("player.mTurnSpeed", 0)
    s.number("turn_speed", ts, " (LP1 256, LP2 48)")
    s.check("turn speed is LP1's 256", ts == 256, turn_speed=ts)
    r, h = s.read("player.mScrAdj.mRadius", 0), s.read("player.mScrAdj.mHeight", 0)
    s.check("capsule is LP1's 150 / 180 (LP2 180 / 120)", abs(r - 150) < 0.5 and abs(h - 180) < 0.5, radius=r, height=h)

    align(s, 30.0)
    br, cr, lag, _ = turn(s, "dev.turn", 600)
    s.number("mouse600_body_dps", round(br), " deg/s (camera %.0f; LP1 follows within 4 deg)" % cr)
    s.check("mouse 600 deg/s: the body follows (within 15 deg; LP2's 127 deg/s cap fell 180 deg behind)",
            abs(br - cr) < 0.1 * abs(cr) + 5 and lag < 15, body=round(br), camera=round(cr), lag=round(lag, 1))
    _, _, _, tot = turn(s, "dev.rstick", 32767)
    s.number("stick_full_deg", round(abs(tot)), " deg in 1.5 s (LP1 232, LP2 110)")
    s.check("full stick: ~232 deg in 1.5 s (LP1)", abs(abs(tot) - 232) <= 30, total=round(tot))
    _, c24, _, _ = turn(s, "dev.rstick", 24000)
    s.number("stick24000_dps", round(abs(c24)), " deg/s (LP1 27, LP2 35)")
    s.check("stick 24000: ~27 deg/s (LP1)", abs(abs(c24) - 27) <= 6, rate=round(c24))

    rows, slide, tries = stop_run(s)
    i0 = next(i for i, r in enumerate(rows) if r[2] == 0x200)
    d05 = math.dist(rows[i0][1][::2], at(rows, i0, 0.5)[1][::2])
    d10 = math.dist(rows[i0][1][::2], at(rows, i0, 1.0)[1][::2])
    s.number("walk_05s_cm", round(d05), " cm (LP1 181, LP2 257)")
    s.number("stop_slide_cm", round(slide), " cm (LP1 1..16, LP2 84..177)")
    s.check("W from a standstill: ~181 cm at 0.5 s, ~493 at 1 s (LP1)", abs(d05 - 181) <= 30 and abs(d10 - 493) <= 45,
            d05=round(d05), d10=round(d10))
    s.check("let go of W: stops within 40 cm (LP1 16)", slide <= 40, slide=round(slide), tries=tries)

    st = {"d": 0}
    def jump(t):
        if st["d"] == 0 and t >= 1.0:
            s.call("write", "dev.keys2", 2); st["d"] = 1
        if st["d"] == 1 and t >= 1.25:
            s.call("write", "dev.keys2", 0); st["d"] = 2
    rows = walk(s, 3.0, extra=jump)
    j0 = next((i for i, r in enumerate(rows) if r[2] == 0x300), None)
    s.check("jumped (act 0x0300)", j0 is not None)
    if j0 is None:
        return
    c03 = math.dist(rows[j0][1][::2], at(rows, j0, 0.3)[1][::2])
    c12 = math.dist(rows[j0][1][::2], at(rows, j0, 1.2)[1][::2])
    s.number("takeoff_carry_cm", round(c03), " cm in 0.3 s (LP1 6, LP2 ~100)")
    s.check("jump from a walk: under 40 cm in the first 0.3 s (LP1 6)", c03 <= 40, carry=round(c03))
    s.check("1.2 s into the jump: ~471 cm (LP1) within 50", abs(c12 - 471) <= 50, d=round(c12))

    # VsMove2 2026-11-26: the default preset Hybrid = LP2's walk start and jump carry, LP1's turn / stop / capsule
    s.ini("Rules.VsMovement", "Hybrid")
    s.sleep(1.5)
    st = str((s.call("mission", "vs") or {}).get("status", ""))
    s.check("VS rules follow [Rules] VsMovement (Hybrid)", "VS rules Hybrid" in st, status=st[:80])
    s.check("Hybrid: turn speed stays LP1's 256", s.read("player.mTurnSpeed", 0) == 256)
    rows, hslide, htries = stop_run(s)
    i0 = next(i for i, r in enumerate(rows) if r[2] == 0x200)
    h05 = math.dist(rows[i0][1][::2], at(rows, i0, 0.5)[1][::2])
    s.number("hybrid_walk_05s_cm", round(h05), " cm (LP2's start motions ~257, LP1 181)")
    s.check("Hybrid: LP2's snappier walk start (over 220 cm at 0.5 s)", h05 > 220, d05=round(h05))
    s.check("Hybrid: LP1's stop (within 40 cm)", hslide <= 40, slide=round(hslide), tries=htries)
    st2 = {"d": 0}
    def jump2(t):
        if st2["d"] == 0 and t >= 1.0:
            s.call("write", "dev.keys2", 2); st2["d"] = 1
        if st2["d"] == 1 and t >= 1.25:
            s.call("write", "dev.keys2", 0); st2["d"] = 2
    rows = walk(s, 3.0, extra=jump2)
    j0 = next((i for i, r in enumerate(rows) if r[2] == 0x300), None)
    if j0 is not None:
        hc = math.dist(rows[j0][1][::2], at(rows, j0, 0.3)[1][::2])
        s.number("hybrid_takeoff_carry_cm", round(hc), " cm in 0.3 s (LP2 ~100, LP1 6)")
        s.check("Hybrid: LP2's jump keeps the walk's momentum (over 50 cm in 0.3 s)", hc > 50, carry=round(hc))
