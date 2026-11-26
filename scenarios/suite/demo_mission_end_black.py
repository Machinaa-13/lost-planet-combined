r"""Cine5 2026-11-25 (parity s223-VI11, Play's run: "after d22x02 and d70000 the s223 bay is full of translucent shard
geometry"). The shards were the parked uVs00 in the bay (line 26, 714 2197 -55035) seen from inside: the player stands
in it after the closing demos and LP2 fades a VS that holds the camera. LP1 never shows that moment: after a mission's
closing demos it goes from black straight to its InterMission screen. Ours faded the stage back in (0.5 s, HUD and all)
and the screen faded in over it ~1 s later. Now lp1_demo holds the black ("hold black", not busy, so the flow goes on)
until the InterMission screen draws; the screen fades in from black ([LP1Test] DemoHoldBlack=0 = the old fade).
Checks: Mission 0's clear from the bay -> Action Report -> NEXT (Flow2's order) -> d22x02, d70000 skipped -> the demo state never goes "fade in" after the last
demo, it is "hold black" until the screen is up, then idle; the screen comes up."""
import os as _os, sys as _sys
import time
_sys.path.insert(0, _os.path.dirname(_os.path.abspath(__file__)))
from _flow import shotui

NAME = "Mission 0 end: black from the closing demos straight to the InterMission screen (no stage in between)"
NEEDS = "lp1 223"
TAGS = ("cine5", "demo", "flow")
XFAIL = None


def _leave_flow(s):
    # the clear leaves LP1's flow on the InterMission screen (the stage paused under it; ui.intermission 0 closes only
    # the door's test screen): START MISSION as a player would, so the next scenario's warp isn't held
    if s.read("lp1.flowbusy", 0):
        if s.read("ui.intermission", 0):
            s.call("write", "ui.intermissionstart", 1)
        s.wait("lp1.flowbusy", "==", 0, timeout=40)


def run(s):
    s.warp("lp1 223")
    s.cleanups.append(lambda: _leave_flow(s))
    for i in range(60):   # the stage's opening demos (fresh s223) first
        d = s.call("mission", "demo", "status")
        if d.get("state") == "idle":
            break
        if d.get("state") == "playing":
            s.call("mission", "demo", "skip")
        s.sleep(0.5)
    s.teleport(845, 2198, -55154, settle=1.0)   # Play's spot: next to the parked VS in the bay
    s.ok("mission", "clear")
    # Flow2 2026-11-25 (on main): Mission 0's clear opens our Action Report first; its NEXT plays d22x02, d70000
    w = s.wait("ui.report", "==", 1, timeout=10)
    s.check("Action Report up at the clear", w.get("met"), took=w.get("elapsed_s"))
    s.sleep(2.0)   # an LP1 report takes input after 1.5 s
    s.ok("write", "ui.reportaction", 1)
    seen, states = [], []
    t0 = time.time()
    while time.time() - t0 < 60:
        d = s.call("mission", "demo", "status")
        name, st = d.get("demo") or "", d.get("state")
        if st == "playing" and name and name not in seen:
            seen.append(name)
            s.sleep(0.5)
            s.call("mission", "demo", "skip")
            continue
        if seen == ["d22x02", "d70000"] and st != "playing":
            break
        s.sleep(0.05)
    s.check("closing demos d22x02, d70000 played", seen == ["d22x02", "d70000"], seen=seen)
    t1 = time.time()
    up = 0
    while time.time() - t1 < 8:
        st = s.call("mission", "demo", "status").get("state")
        up = s.read("ui.intermission", 0) or 0
        if not states or states[-1][0] != st:
            states.append((st, round(time.time() - t1, 2), up))
        if up and st == "idle":
            break
        s.sleep(0.03)
    names = [x[0] for x in states]
    s.check("no fade back into the stage after the last demo", "fade in" not in names, states=states)
    s.check("black held until the screen", "hold black" in names, states=states)
    s.check("InterMission screen up", up == 1, ui_intermission=up, states=states)
    shotui(s, "cine5_m0_end_black")
