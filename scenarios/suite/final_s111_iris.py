"""Final 2026-11-08 (notes/lp1-m01-final-audit.md row 6): s111's hive iris uOm8300 the LP1 way, measured in real LP1
(game\\LP1j): at arrival 13/6 is clear and the iris is drawn closed; LP1 lets you walk through it closed; walking in, h2 and
s0 fire, the boss group 6 wakes, uAk40's set-up sets 13/6 and the iris opens; it stays open after the boss dies.
Ours: lp1_final.cpp (13/6 at group 6's wake) + lp1_doors.py walk=1 (needs the regenerated lpc\\s111\\doors.txt)."""
import math
import time

NAME = "s111: iris closed at arrival, walk-through, opens at the boss wake (LP1)"
TAGS = ("lp1", "mission", "s111")
XFAIL = None

OUTSIDE = (763, 1220, -30923)      # Chris's spot in front of the iris (2026-11-02), LP1's walk start in game\LP1j
INSIDE = (650, 1568, -32033)       # where LP1's walk ended up in the hall (through the closed iris)


def walk(s, target, seconds):
    """W + steering toward target (compare.py's way for our build)"""
    def pos():
        return s.call("read", "player").get("pos")

    def err_to(p):
        c = s.call("read", "camera")
        cy = math.degrees(math.atan2(c["target"][0] - c["pos"][0], c["target"][2] - c["pos"][2]))
        e = math.degrees(math.atan2(target[0] - p[0], target[2] - p[2])) - cy
        return (e + 180) % 360 - 180
    t0 = time.time()
    while time.time() - t0 < 6 and abs(err_to(pos())) > 6:
        s.call("write", "dev.turn", max(-240, min(240, -err_to(pos()) * 4.0)))
        time.sleep(0.1)
    s.call("write", "dev.turn", 0)
    best, p, trail = 1e9, pos(), []
    s.call("write", "dev.keys", 1)
    try:
        t0 = time.time()
        while time.time() - t0 < seconds:
            p = pos()
            trail.append([round(v) for v in p])
            best = min(best, math.hypot(target[0] - p[0], target[2] - p[2]))
            if best < 110:
                break
            s.call("write", "dev.turn", max(-180, min(180, -err_to(p) * 3.0)))
            time.sleep(0.1)
    finally:
        s.call("write", "dev.keys", 0)
        s.call("write", "dev.turn", 0)
    return best, p, trail


def run(s):
    s.call("cheat", "god", "on")
    s.call("cheat", "notarget", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    seq = s.event_seq()
    s.warp("lp1 111")
    doors = s.ok("mission", "doors").get("doors", [])
    d0 = doors[0] if doors else {}
    s.check("arrival: iris drawn closed", d0.get("state") == "closed", state=d0.get("state"), flag=d0.get("flag"))
    s.check("arrival: 13/6 clear (LP1: set only at the boss wake)", "13:6 = 0" in str(d0.get("flag")), flag=d0.get("flag"))
    early = s.wait_event("lp1_log", since=seq, timeout=1, text="*sets it at stage load*")
    s.check("no 13/6 at the stage load", not early.get("ok"))
    seq = s.event_seq()
    s.teleport(*OUTSIDE, settle=1.5)
    best, end, trail = walk(s, INSIDE, 14)
    s.number("walk_closest_cm", best, " cm")
    pushed = s.wait_event("lp1_log", since=seq, timeout=0.5, text="*door 1 keeps*")
    s.check("not pushed back by the closed iris (LP1: walk-through)", not pushed.get("ok"))
    s.check("walked into the hall (y > 1450, z < -31600)", end[1] > 1450 and end[2] < -31600, end=end, trail=trail[::5])
    w = s.wait_event("lp1_log", since=seq, timeout=5, text="*group 6 woken*")
    s.check("zone s0 wakes group 6 (walking)", w.get("ok"))
    f = s.wait_event("lp1_log", since=seq, timeout=5, text="*flag kind 13 no 6 set*")
    s.check("13/6 set at the wake (LP1 uAk40 set-up)", f.get("ok"), text=f.get("event", {}).get("text"))
    o = s.wait_event("lp1_log", since=seq, timeout=5, text="*door 1 open*")
    s.check("iris opens after 13/6", o.get("ok"))
    if w.get("ok") and o.get("ok"):
        s.number("wake_to_open", o["event"]["t"] - w["event"]["t"], " s")
    seq = s.event_seq()
    s.ok("mission", "kill", "boss")
    k = s.wait_event("unit_killed", since=seq, timeout=10, **{"class": "uAk40"})
    s.check("uAk40 down", k.get("ok"))
    time.sleep(1.0)
    doors = s.ok("mission", "doors").get("doors", [])
    s.check("iris stays open after the boss", bool(doors) and doors[0].get("state") == "open",
            state=doors[0].get("state") if doors else None)
    s.cleanups.append(lambda: s.call("mission", "close"))
    s.shot()
