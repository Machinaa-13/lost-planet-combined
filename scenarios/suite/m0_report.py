r"""Flow2 2026-11-25 (Chris: "I still want an after action report after every mission, even LP1"; replaces Flow's
2026-11-24 "no Action Report after the prologue"). Mission 0 now follows the order Flow built for Mission 1:
the clear (End0: Green Eye's cmd 0x10 -> Lp1MissionRequestClear; here `mission clear`, the same EnterClear) ->
our Action Report at LP1's result moment ([UI] Lp1ResultDelay, 0.2 s) over the stage, no cut-scene before it ->
NEXT LEVEL -> d22x02 -> d70000 -> our InterMission screen for Mission 1 -> START MISSION -> s104.
Real LP1 (game\LP1s, work\scratch\flow\flow_m0.jsonl) has no result screen after the prologue; the report is ours
by Chris's rule; the rest of the order (d22x02, d70000, InterMission01, s104 1.4 s after Start Mission) is LP1's.
`[UI] Lp1Flow=0` keeps the old way (demos at the clear, report after them)."""
import time

NAME = "Mission 0 clear: Action Report at the clear, NEXT -> d22x02, d70000 -> InterMission 01 -> START loads s104"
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
    t_clear = time.time()
    c = s.wait_event("lp1_clear", since=seq, timeout=10)
    s.check("Mission 0 cleared", c.get("ok"))
    w = s.wait("ui.report", "==", 1, timeout=10)
    s.check("our Action Report comes up at the clear (LP1's result moment)", w.get("met"), took=w.get("elapsed_s"))
    s.number("clear_to_report_s", time.time() - t_clear, " s")
    d = s.call("mission", "demo", "status")
    s.check("no cut-scene before the report (d22x02 waits for NEXT)", d.get("state") != "playing", demo=d.get("demo"))
    s.check("no InterMission screen under the report", s.read("ui.intermission", 0) == 0)
    s.sleep(2.0)   # an LP1 report takes input after 1.5 s
    shotui(s, "m0_report")
    seq = s.event_seq()
    s.ok("write", "ui.reportaction", 1)
    demos = skip_demos(s, 60)
    s.check("NEXT plays the prologue's closing demos: d22x02 then d70000", demos[:2] == ["d22x02", "d70000"], demos=demos)
    w = s.wait("ui.intermission", "==", 1, timeout=20)
    s.check("our InterMission screen for Mission 1 comes up after them", w.get("met"), took=w.get("elapsed_s"))
    s.check("the report is gone", s.read("ui.report", 0) == 0)
    w = s.wait("ui.intermissiontyped", "==", 1, timeout=15)
    s.check("LP1's briefing text types out (LP1: done at ~8 s)", w.get("met"), since=s.read("ui.intermissionsince", -1))
    shotui(s, "m0_report_intermission01")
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
    s.check("no second Action Report in s104 afterwards", s.read("ui.report", 0) == 0)
    s.check("the flow is idle again", s.read("lp1.flowbusy", 1) == 0)
