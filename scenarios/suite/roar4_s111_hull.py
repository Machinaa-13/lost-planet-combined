"""Roar4 2026-12-22: s111's dome hull (ataris111_e3, ScrList slot 5) follows LP1's rule across loads. LP1:
cScr111::vfunc_05 0x009C4E20 registers it and switches it off at once; uOm8300::updateDoor 0x008839A0 switches it on
when 13/6 is set (uAk40's set-up at group 6's wake). Solid from the load, it closed the hive's entrance (main
266e73b3, final_s111_iris). Ours: lp1_final.cpp makes slot 5 follow 13/6 (data: lp1_doors.py registers the row off).
  - off at the load; on in the wake's own frame (before the boss's first crawl step)
  - partners walking in behind you are inside (or caught up) once it is on
  - you get about the hall with it on; partners walking in behind you end up in the hall
  - Retry from the checkpoint during the fight: reload at h2 (inside), registered off, on again at the re-wake
  - a second warp to s111, and a warp away with it on and back: off at each load"""
import math
import time

NAME = "s111: the dome hull is off at each load and on from the boss wake (LP1's rule; entrance, retry, warps)"
TAGS = ("lp1", "s111", "boss", "roar4", "lp1_doors")

OUTSIDE = (763, 1220, -30923)      # in front of the iris (final_s111_iris)
INSIDE = (650, 1568, -32033)       # in the hall, past zones h2 / s0
CENTRE = (-280, 1500, -33600)      # the hall's middle (the rock rain's centre)
HALL = lambda p: p[1] > 1450 and p[2] < -31600   # noqa: E731   (the entrance end of the hall, past h2 / s0)
IRIS, IN = (525, 1191, -31531), (-113, -1110)     # the iris and the way into the hall (x, z)
_N = math.hypot(*IN)


def corridor(p):
    """in the hive corridor outside the shut entrance: behind the iris (<= 30 m) and <= 6 m off the way in"""
    a = ((p[0] - IRIS[0]) * IN[0] + (p[2] - IRIS[2]) * IN[1]) / _N
    lat = abs((p[0] - IRIS[0]) * IN[1] - (p[2] - IRIS[2]) * IN[0]) / _N
    return -3000 <= a < 0 and lat <= 600


HALLSIDE = lambda p: not corridor(p)   # noqa: E731


def walk_in(s, seconds=14):
    """W toward INSIDE from OUTSIDE, steering by the camera (final_s111_iris's way)"""
    def pos():
        return s.call("read", "player").get("pos")

    def err(p):
        c = s.call("read", "camera")
        cy = math.degrees(math.atan2(c["target"][0] - c["pos"][0], c["target"][2] - c["pos"][2]))
        e = math.degrees(math.atan2(INSIDE[0] - p[0], INSIDE[2] - p[2])) - cy
        return (e + 180) % 360 - 180
    t0 = time.time()
    while time.time() - t0 < 6 and abs(err(pos())) > 6:
        s.call("write", "dev.turn", max(-240, min(240, -err(pos()) * 4.0)))
        time.sleep(0.1)
    s.call("write", "dev.turn", 0)
    p = pos()
    s.call("write", "dev.keys", 1)
    try:
        t0 = time.time()
        while time.time() - t0 < seconds:
            p = pos()
            if math.hypot(INSIDE[0] - p[0], INSIDE[2] - p[2]) < 110:
                break
            s.call("write", "dev.turn", max(-180, min(180, -err(p) * 3.0)))
            time.sleep(0.1)
    finally:
        s.call("write", "dev.keys", 0)
        s.call("write", "dev.turn", 0)
    return p


def hull(s, since, state, timeout):
    pat = ") ON: 13/6 is set" if state == "ON" else ") OFF: 13/6 clear"
    return s.wait_event("lp1_log", since=since, timeout=timeout, text="*dome hull ataris111_e3*%s*" % pat)


def stroll(s, target, seconds):
    """W toward target for `seconds` (inside the hall during the fight): cm covered"""
    p0 = s.call("read", "player").get("pos")
    s.call("write", "dev.keys", 1)
    try:
        t0 = time.time()
        while time.time() - t0 < seconds:
            p = s.call("read", "player").get("pos")
            c = s.call("read", "camera")
            cy = math.degrees(math.atan2(c["target"][0] - c["pos"][0], c["target"][2] - c["pos"][2]))
            e = (math.degrees(math.atan2(target[0] - p[0], target[2] - p[2])) - cy + 180) % 360 - 180
            s.call("write", "dev.turn", max(-180, min(180, -e * 3.0)))
            time.sleep(0.1)
    finally:
        s.call("write", "dev.keys", 0)
        s.call("write", "dev.turn", 0)
    p = s.call("read", "player").get("pos")
    return math.dist(p0, p), p


def run(s):
    s.call("cheat", "god", "on")
    s.call("cheat", "notarget", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.ini("LP1Test.Lp1Continue", 1)
    s.party(True)   # partners on: they walk in behind you
    # ---- 1. load: off; walk in; on in the wake's frame; partners
    seq = s.event_seq()
    s.warp("lp1 111")
    off = hull(s, seq, "OFF", 10)
    s.check("load: hull OFF (13/6 clear)", off.get("ok"), text=off.get("event", {}).get("text"))
    s.teleport(*OUTSIDE, settle=1.5)
    seq = s.event_seq()
    end = walk_in(s)
    s.check("walked into the hall", HALL(end), end=[round(v) for v in end])
    w = s.wait_event("lp1_log", since=seq, timeout=5, text="*group 6 woken*")
    on = hull(s, seq, "ON", 5)
    s.check("wake: hull ON", on.get("ok"), text=on.get("event", {}).get("text"))
    if w.get("ok") and on.get("ok"):
        dt = on["event"]["t"] - w["event"]["t"]
        s.number("wake_to_hull_on", dt, " s")
        s.check("hull ON in the wake's frame (< 20 ms after group 6 woke)", 0 <= dt < 0.02, dt=dt)
    # getting around in the hall with the hull on (the fight): to the hall's middle and back
    d1, p1 = stroll(s, CENTRE, 5)
    d2, p2 = stroll(s, INSIDE, 5)
    s.number("hall_walk_cm", d1 + d2, " cm")
    s.check("hull on: you walk about the hall (>= 15 m in 10 s)", d1 + d2 >= 1500, out=[round(v) for v in p1],
            back=[round(v) for v in p2])
    # partners that walked in behind you (they are players to LP2: party on): none left outside the shut entrance
    t0, ps = time.time(), []
    while time.time() - t0 < 10:
        ps = [u.get("pos") for u in s.call("units", "--class", "uHm27", "--limit", "4").get("units", [])]
        if ps and all(p and HALLSIDE(p) for p in ps):
            break
        time.sleep(1.0)
    inside = [p for p in ps if p and HALLSIDE(p)]
    s.number("partners_in_hall", len(inside), " of %d" % len(ps))
    s.check("no partner left in the corridor outside the shut entrance", len(ps) > 0 and len(inside) == len(ps),
            partners=[[round(v) for v in p] for p in ps if p])
    # ---- 2. Retry from the checkpoint during the fight: off again, on again at the next wake
    seq = s.event_seq()
    s.write("cheat.god", 0)
    s.ok("mission", "die")
    r2 = s.wait("ui.lp1continue", "==", 2, timeout=15)
    s.check("death: MISSION FAILED screen", r2.get("ok"))
    s.ok("write", "ui.lp1continue", 1)   # Retry
    r3 = s.wait("ui.lp1continue", "==", 0, timeout=45)
    s.check("retry: back in play", r3.get("ok"))
    s.write("cheat.god", 1)
    time.sleep(1.5)
    # LP1: Retry reloads at checkpoint h2 (inside the hall) with h2's flags (13/6 clear); zone s0 fires at once and the
    # boss wakes again -> 13/6 -> the hull on again (the reload registers it off: ScrList mPara3 1)
    me = s.call("read", "player").get("pos")
    s.check("retry: back at h2, inside the hall", HALL(me), pos=[round(v) for v in me])
    rs = s.wait_event("lp1_log", since=seq, timeout=5, text="*restart from checkpoint h2*flags restored*")
    s.check("retry: h2's flags restored (13/6 undone)", rs.get("ok"))
    w2 = s.wait_event("lp1_log", since=seq, timeout=8, text="*group 6 woken*")
    on2 = hull(s, seq, "ON", 8)
    s.check("retry: the boss wakes again and the hull is ON", w2.get("ok") and on2.get("ok"))
    if w2.get("ok") and on2.get("ok"):
        s.check("retry: hull ON within 20 ms of the wake", 0 <= on2["event"]["t"] - w2["event"]["t"] < 0.02,
                dt=on2["event"]["t"] - w2["event"]["t"])
    d3, p3 = stroll(s, CENTRE, 5)
    s.check("retry: you walk about the hall (>= 7 m in 5 s)", d3 >= 700, to=[round(v) for v in p3])
    # ---- 3. warp away with the hull on, then a second warp to s111: off at the load
    seq = s.event_seq()
    s.warp("lp1 104")
    stray = s.wait_event("lp1_log", since=seq, timeout=2, text="*dome hull*")
    s.check("s104: nothing of s111's hull switched there", not stray.get("ok"))
    seq = s.event_seq()
    s.warp("lp1 111")
    off3 = hull(s, seq, "OFF", 10)
    s.check("second warp to s111: hull OFF at the load", off3.get("ok"))
    s.teleport(*OUTSIDE, settle=1.5)
    end = walk_in(s)
    s.check("second warp: walked into the hall", HALL(end), end=[round(v) for v in end])
    s.shot()
