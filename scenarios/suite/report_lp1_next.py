"""Results 2026-11-06: the Action Report on an LP1 mission clear still works after the LP2 results-flow change
(ui_report.cpp: the LP2 drive is LP2-only; LP1 = Forge's mission runtime, NEXT LEVEL = Lp1MissionNextNow).
s111 (Mission 1's end): `mission kill boss` -> uAk40 down -> lp1_clear -> the report opens (Flow 2026-11-24: at LP1's
result moment, [UI] Lp1ResultDelay) -> no LP2 rank on it -> NEXT LEVEL -> d11x00 -> InterMission 02 -> START -> the
next mission's stage (s102, Mission02) loads -> the report closes.
(s223's `mission clear` isn't used: its closing cut-scene holds the report.)"""
import time

import os as _os, sys as _sys
_sys.path.insert(0, _os.path.dirname(_os.path.abspath(__file__)))  # Flow 2026-11-24: the suite's _flow.py
from _flow import skip_demos   # Flow 2026-11-24

NAME = "LP1 clear: Action Report opens, no LP2 rank, NEXT LEVEL loads the next mission"
NEEDS = None
TAGS = ("ui", "report", "lp1")


def run(s):
    s.warp("lp1 111")
    seq = s.event_seq()
    s.cleanups.append(lambda: s.call("mission", "close"))
    s.ok("mission", "fire", "s0")  # wake the boss group first (as s111_chain.py does)
    s.wait_event("lp1_log", since=seq, timeout=5, text="*group 6 woken*")
    s.ok("mission", "kill", "boss")
    # EndFlow 2026-11-30: since Hive2 (77ee8ad) uAk40 plays LP1's death act first (carcass, then actDie's request):
    # the clear comes ~22 s after the kill (LP1 23 s), so 15 s timed out before it. Same fix as Flow3's intermission.py.
    t_kill = time.time()
    c = s.wait_event("lp1_clear", since=seq, timeout=50)
    s.check("lp1_clear event", c.get("ok"))
    if c.get("ok"):
        s.number("kill_to_clear_s", time.time() - t_kill, " s")
    # Flow 2026-11-24: LP1's flow: the report comes at the clear (LP1's result screen moment); Mission 1's closing
    # cut-scene (d11x00) and the InterMission screen follow NEXT LEVEL (scenario intermission.py checks them in detail)
    w = s.wait("ui.report", "==", 1, timeout=25)
    s.check("the report came up", w.get("met"), took=w.get("elapsed_s"))
    s.check("no LP2 rank on an LP1 report", s.read("ui.rank", -1) == -1, rank=s.read("ui.rank", -1))
    s.sleep(2.0)  # an LP1 report takes input after 1.5 s (the door action doesn't need it; keep it realistic)
    seq = s.event_seq()
    s.ok("write", "ui.reportaction", 1)
    t0 = time.time()
    skip_demos(s, 40)   # Flow 2026-11-24: d11x00, then the InterMission screen: START MISSION
    if s.wait("ui.intermission", "==", 2, timeout=20).get("met"):
        s.ok("write", "ui.intermissionstart", 1)
    ev = s.wait_event("lp1_stage_loaded", since=seq, timeout=40)
    st = ev.get("event", {}).get("stage")
    s.check("NEXT LEVEL loads the next mission's stage (s102)", ev.get("ok") and st == "s102", stage=st)
    if ev.get("ok"):
        s.number("next_s", time.time() - t0, " s")
    w = s.wait("ui.report", "==", 0, timeout=10)
    s.check("the report closed", w.get("met"))
    s.sleep(3.0)
    s.check("no stale LP1 report afterwards", s.read("ui.report", 0) == 0)
