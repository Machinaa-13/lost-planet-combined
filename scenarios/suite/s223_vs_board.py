r"""Board 2026-11-25 (Chris, 11-24: "the entering VS animation in the first mission doesn't work properly"; lead: s104's
uVs05 boards but won't move). Real LP1 (game\LP1u, work\scratch\board\lp1_d / lp1_e / s104 run):
  - s223 bay uVs00: E -> act 0x0002 -> human + VS act 0x0E02 for 1.81 s (the pilot climbs into the open canopy, it
    closes) with the normal follow camera behind the VS -> the VS is yours (uOm8318 sees it now), VS act 0x0105 1.25 s
    -> 1/5 (hint page PTX-140);
  - s104 uVs05: yours 1.73 s after E, then it walks (12.5 m in 2 s of W).
Ours before: LP2's ride-in camera motion (mode 0x0E from in front of the VS, orbit, 3.85 s to the normal camera),
uOm8318 + the hint at the first frame of the ride-in; s104's uVs05 stuck in act (0x22, 4) (LP2's co-op ride wait).
Now (lp1_vsboard.cpp, [LP1Test] VsBoardLp1=1)."""
import math
import time

NAME = "s223 / s104 VS entry: LP1's follow camera, 1.8 s ride-in, gate + hint after it; s104 uVs05 walks"
NEEDS = None
TAGS = ("lp1", "s223", "s104", "vs", "board")
XFAIL = None
# Turbo3 2026-12-23: game time (exact 60 fps steps): with 28 frame spikes in one train run the 1.8 s ride-in took more than
# the 5 s this scenario watched on the wall, and its end came after the waits below
GAME_CLOCK = True
BAY_VS = (715, 2198, -55034)


def skip_demos(s):
    for _ in range(60):
        d = s.call("mission", "demo")
        if d.get("state") == "playing":
            s.call("mission", "demo", "skip")
        elif d.get("state") in (None, "idle"):
            return
        s.sleep(0.5)


def board(s, behind, secs):
    """hold the action key behind the VS; rows of (t, class, act, camera mode, camera pos, hint state)"""
    s.call("write", "lp1.hintClose", 1)
    s.teleport(behind[0], behind[1], behind[2], settle=1.5)
    rows, t0, held = [], s.gnow(), True
    s.call("write", "dev.keys", 128)
    try:
        while True:
            t = s.gnow() - t0
            if t >= secs:
                break
            if held and t > 1.0:
                s.call("write", "dev.keys", 0)
                held = False
            p = s.call("read", "player")
            c = s.call("read", "camera")
            h = s.call("read", "lp1.hintState").get("value")
            rows.append((t, p.get("class"), s.call("read", "player.mActNo").get("value"), c.get("mode"), c.get("pos"), h))
            if h == 2:
                s.call("write", "lp1.hintClose", 1)
            time.sleep(0.01)
    finally:
        s.call("write", "dev.keys", 0)
    return rows


def run(s):
    s.call("cheat", "god", "on")
    s.call("cheat", "notarget", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.cleanups.append(lambda: s.call("write", "lp1.hintClose", 1))
    s.party(False)
    s.cleanups.append(lambda: s.party(True))

    # 1. s223's bay uVs00
    s.warp("lp1 104")
    s.warp("lp1 223")
    skip_demos(s)
    # Runner 2026-11-28: hint 1/5 is global (a mission start keeps wanted + seen pairs): after hint_s223 (page 6 shown)
    # it was still set and boarding set nothing. Before, that scenario's last warp was a checkpoint Retry that rolled the
    # global words back; now it is a mission start. Clear it here: 1/5 (wanted) first, then 2/5 (seen); the other
    # order leaves 1/5 without 2/5 for a frame and LP1's globalHints shows page 6 at once (it did, 11-28 LP2n).
    for kind in (1, 2):
        s.call("mission", "flag", str(kind), "5", "0")
    s.sleep(2.0)
    seq = s.event_seq()
    rows = board(s, (BAY_VS[0], BAY_VS[1] + 40, BAY_VS[2] - 170), 5.0)
    vs = [r for r in rows if "Vs" in str(r[1])]
    s.check("you are in the VS", bool(vs))
    if not vs:
        return
    t_req = next((r[0] for r in rows if r[2] in (2, 34) or "Vs" in str(r[1])), vs[0][0])
    ride = [r for r in vs if r[2] is not None and (r[2] & 0xFF) == 0x22]
    ride_s = (ride[-1][0] - t_req + 0.03) if ride else 0
    s.number("ride_in_s", round(ride_s, 2), " s (LP1 1.81)")
    s.check("ride-in ~1.8 s (LP1 0x0E02 1.81 s)", 1.5 <= ride_s <= 2.2, ride_s=ride_s)
    modes = sorted({r[3] for r in vs if r[3] is not None})
    s.check("no LP2 ride-in camera motion (camera mode 0x0E / 0x10): LP1 keeps the follow camera", 14 not in modes and 16 not in modes, modes=modes)
    behind = [r for r in vs if r[4] and r[4][2] < BAY_VS[2] - 50]
    s.check("the camera stays behind the VS (south of it; the VS faces north)", len(behind) >= 0.9 * len(vs), behind=len(behind), of=len(vs))
    trig = s.wait_event("lp1_log", since=seq, timeout=10, text="*uOm8318*triggered*")
    done = s.wait_event("lp1_log", since=seq, timeout=10, text="*vs board: the ride-in took*")
    s.check("uOm8318 sees the VS when the ride-in ends (LP1: 1.81 s after E), not at its start", trig.get("ok") and done.get("ok")
            and abs(trig["event"]["t"] - done["event"]["t"]) < 0.2, trig=trig.get("event"), done=done.get("event"))
    hint = s.wait_event("lp1_log", since=seq, timeout=10, text="*you got into uVs00: hint 1/5*")
    if hint.get("ok") and done.get("ok"):
        dt = hint["event"]["t"] - done["event"]["t"]
        s.number("vs_yours_to_hint_s", round(dt, 2), " s (LP1 1.26)")
        s.check("1/5 (PTX-140) as the VS stands ready, ~1.25 s after it is yours (LP1 1.26 s)", 0.9 <= dt <= 1.6, dt=dt)
    else:
        s.check("1/5 (PTX-140) after boarding", False, hint=hint.get("event"))

    # 2. s104's uVs05: boards and walks
    s.warp("lp1 104")
    skip_demos(s)
    s.sleep(2.0)
    us = s.call("units", "list", "--kind", "V", "--class", "uVs05").get("units", [])
    s.check("s104 has its uVs05", bool(us))
    if not us:
        return
    v = us[0]["pos"]
    q = s.call("read", "unit:%s.mQuat" % us[0]["ref"]).get("value") or [0, 0, 0, 1]
    yaw = 2 * math.atan2(q[1], q[3])
    rows = board(s, (v[0] - 170 * math.sin(yaw), v[1] + 40, v[2] - 170 * math.cos(yaw)), 5.0)
    last = rows[-1]
    s.check("s104 uVs05: boarded and its ride-in ended (act no longer 0x22xx)", "Vs05" in str(last[1]) and last[2] is not None and (last[2] & 0xFF) != 0x22,
            act=last[2], cls=last[1])
    p0 = s.pos()
    s.call("write", "dev.keys", 1)
    s.sleep(2.0)
    s.call("write", "dev.keys", 0)
    s.sleep(0.3)
    moved = math.dist(p0, s.pos())
    s.number("vs05_w2s_cm", round(moved), " cm (LP1 1250)")
    s.check("s104 uVs05 walks under W (was 2-4 cm)", moved > 300, moved=moved)
