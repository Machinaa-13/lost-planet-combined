"""Flow 2026-11-24 (Chris: "After the real missions, show our Action Report ... at the moment LP1 shows its result",
then LP1's InterMission briefing in our style). Real LP1 (game\\LP1s, work\\scratch\\flow\\flow_m1.jsonl): the s111
clear shows "Mission 01 Results" at once (0.2 s, over the stage), A -> "Save successful." -> d11x00 -> InterMission02
-> Mission02 (s102).
Ours: the boss dies -> clear -> the Action Report within ~1 s (no demo before it) -> NEXT LEVEL -> d11x00 (skipped here)
-> our InterMission screen for Mission 2 -> START MISSION -> s102. Also the door test screen (ui.intermission N)."""
import time

import os as _os, sys as _sys
_sys.path.insert(0, _os.path.dirname(_os.path.abspath(__file__)))  # Flow 2026-11-24: the suite's _flow.py
from _flow import shotui, skip_demos

NAME = "Mission 1 clear: report at LP1's result moment, then d11x00, InterMission 02, START loads s102"
NEEDS = None
TAGS = ("lp1", "flow", "report", "ui")


def run(s):
    s.warp("lp1 111")
    seq = s.event_seq()
    s.cleanups.append(lambda: s.call("write", "ui.intermission", 0))
    s.ok("mission", "fire", "s0")
    s.wait_event("lp1_log", since=seq, timeout=5, text="*group 6 woken*")
    s.ok("mission", "kill", "boss")
    # Flow3 2026-11-25: the clear comes ~21 s after the kill since Hive2 (uAk40's LP1 death act plays first, as in LP1),
    # so wait up to 40 s; the < 2 s report check below is timed from the clear, not from the kill.
    t_kill = time.time()
    c = s.wait_event("lp1_clear", since=seq, timeout=40)
    kc = time.time() - t_kill
    s.number("kill_to_clear_s", kc, " s")
    s.check("Mission 1 cleared (the boss died)", c.get("ok"))
    # Regress1 2026-12-08 (s111-FL06): with the kill right at the wake the clear came 49 s after it (uAk40's death
    # step 5 waited for a floor contact; lp1_boss.cpp BossFlightTimer). LP1 23.3-23.6 s; ours 23.5 s (18.5 s later kills).
    s.check("the clear comes within 30 s of the kill (LP1 23.3-23.6 s; was 49 s)", c.get("ok") and kc <= 30.0, s=round(kc, 1))
    t0 = time.time()
    w = s.wait("ui.report", "==", 1, timeout=10)
    took = time.time() - t0
    s.check("the Action Report comes up at LP1's result moment (< 2 s after the clear)", w.get("met") and took < 2.0, took=round(took, 2))
    d = s.call("mission", "demo", "status")
    s.check("no closing demo before the report (LP1: result screen first)", d.get("state") in (None, "idle", "off") or not d.get("demo"),
            demo=d.get("demo"), state=d.get("state"))
    s.sleep(2.0)
    shotui(s, "m1_report")
    s.ok("write", "ui.reportaction", 1)
    demos = skip_demos(s, 40)
    s.check("NEXT LEVEL: Mission 1's closing demo d11x00 plays", "d11x00" in demos, demos=demos)
    w = s.wait("ui.intermission", "==", 2, timeout=20)
    s.check("our InterMission screen for Mission 2 comes up", w.get("met"), took=w.get("elapsed_s"))
    s.check("the report is gone", s.read("ui.report", 0) == 0)
    s.ok("write", "ui.intermissiontyped", 1)   # the first press: all of the text
    s.sleep(1.0)
    shotui(s, "m1_intermission02")
    seq = s.event_seq()
    t0 = time.time()
    s.ok("write", "ui.intermissionstart", 1)
    ev = s.wait_event("lp1_stage_loaded", since=seq, timeout=40)
    st = ev.get("event", {}).get("stage")
    s.check("START MISSION loads s102 (Mission 2)", ev.get("ok") and st == "s102", stage=st)
    s.number("start_to_s102_s", time.time() - t0, " s")
    w = s.wait("ui.intermission", "==", 0, timeout=15)
    s.check("the screen goes once s102 is in", w.get("met"))
    s.sleep(4.0)
    s.check("no stale report afterwards", s.read("ui.report", 0) == 0)
    s.check("the flow is idle again", s.read("lp1.flowbusy", 1) == 0)
    # door test screen (any mission's briefing, nothing behind it)
    s.ok("write", "ui.intermission", 5)
    w = s.wait("ui.intermission", "==", 5, timeout=3)
    s.check("test screen: mission 5's briefing up", w.get("met"))
    s.ok("write", "ui.intermissiontyped", 1)
    s.sleep(0.8)
    shotui(s, "test_intermission05")
    s.ok("write", "ui.intermission", 0)
    w = s.wait("ui.intermission", "==", 0, timeout=3)
    s.check("test screen closes", w.get("met"))
