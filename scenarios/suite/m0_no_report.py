"""Flow 2026-11-24 (Chris: "Mission 0, the prologue: no Action Report at its end, as in LP1"): real LP1 (game\\LP1s,
work\\scratch\\flow\\flow_m0.jsonl): the prologue's clear (row kind 7) shows no result screen; the flow goes
d22x02 -> d70000 -> InterMission01 -> Mission01 (s104 in play 1.4 s after "Start Mission").
Ours: the clear (End0: Green Eye's cmd 0x10 -> Lp1MissionRequestClear; here `mission clear`, the same EnterClear) ->
d22x02 -> d70000 (skipped here) -> our InterMission screen for Mission 1 -> START MISSION -> s104. The Action Report
never comes up."""
import time

NAME = "Mission 0 clear: closing demos, no Action Report, InterMission 01, START loads s104"
NEEDS = None
TAGS = ("lp1", "flow", "report", "ui")
import os as _os, sys as _sys
_sys.path.insert(0, _os.path.dirname(_os.path.abspath(__file__)))  # Flow 2026-11-24: the suite's _flow.py
from _flow import shotui, skip_demos


def run(s):
    s.warp("lp1 223")
    # a fresh s223 start plays LP1's opening (d22x06, d22x00) first: skip it, then clear
    t0 = time.time()
    while time.time() - t0 < 30:
        d = s.call("mission", "demo", "status")
        if d.get("state") == "playing":
            s.call("mission", "demo", "skip")
        elif d.get("state") in (None, "idle", "off") and time.time() - t0 > 3:
            break
        s.sleep(0.5)
    s.sleep(2.0)
    seq = s.event_seq()
    s.ok("mission", "clear")
    c = s.wait_event("lp1_clear", since=seq, timeout=10)
    s.check("Mission 0 cleared", c.get("ok"))
    demos = skip_demos(s, 60)
    s.check("the prologue's closing demos played (d22x02, d70000)", "d22x02" in demos, demos=demos)
    w = s.wait("ui.intermission", "==", 1, timeout=20)
    s.check("our InterMission screen for Mission 1 comes up", w.get("met"), took=w.get("elapsed_s"))
    s.check("no Action Report after the prologue", s.read("ui.report", 0) == 0)
    s.sleep(3.0)
    shotui(s, "m0_intermission01_3s")
    w = s.wait("ui.intermissiontyped", "==", 1, timeout=15)
    s.check("LP1's briefing text types out (LP1: done at ~8 s)", w.get("met"), since=s.read("ui.intermissionsince", -1))
    s.number("typed_s", s.read("ui.intermissionsince", -1), " s")
    shotui(s, "m0_intermission01_full")
    s.check("still no Action Report", s.read("ui.report", 0) == 0)
    seq = s.event_seq()
    t0 = time.time()
    s.ok("write", "ui.intermissionstart", 1)
    ev = s.wait_event("lp1_stage_loaded", since=seq, timeout=40)
    st = ev.get("event", {}).get("stage")
    s.check("START MISSION loads s104", ev.get("ok") and st == "s104", stage=st)
    s.number("start_to_s104_s", time.time() - t0, " s")
    w = s.wait("ui.intermission", "==", 0, timeout=15)
    s.check("the screen goes once s104 is in", w.get("met"))
    s.sleep(3.0)
    s.check("no Action Report in s104 afterwards", s.read("ui.report", 0) == 0)
    s.check("the flow is idle again", s.read("lp1.flowbusy", 1) == 0)
