"""Results 2026-11-06: the Action Report on an LP1 mission clear still works after the LP2 results-flow change
(ui_report.cpp: the LP2 drive is LP2-only; LP1 = Forge's mission runtime, NEXT LEVEL = Lp1MissionNextNow).
s111 (Mission 1's end): `mission kill boss` -> uAk40 down -> lp1_clear -> the report opens [UI] ReportDelay (10) s
later -> no LP2 rank on it -> NEXT LEVEL -> the next mission's stage (s102, Mission02) loads -> the report closes.
(s223's `mission clear` isn't used: its closing cut-scene holds the report.)"""
import time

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
    c = s.wait_event("lp1_clear", since=seq, timeout=15)
    s.check("lp1_clear event", c.get("ok"))
    # Mission 1's closing cut-scene (d11x00, ~87 s) plays first and the report waits for it (Cine): skip it
    t0 = time.time()
    while time.time() - t0 < 10:
        d = s.call("mission", "demo", "status")
        if d.get("state") == "playing" or (d.get("state") not in (None, "idle", "off") and d.get("demo")):
            s.sleep(1.0)
            s.ok("mission", "demo", "skip")
            s.number("demo_skipped", 1)
            break
        s.sleep(0.25)
    w = s.wait("ui.report", "==", 1, timeout=25)
    s.check("the report came up", w.get("met"), took=w.get("elapsed_s"))
    s.check("no LP2 rank on an LP1 report", s.read("ui.rank", -1) == -1, rank=s.read("ui.rank", -1))
    s.sleep(2.0)  # an LP1 report takes input after 1.5 s (the door action doesn't need it; keep it realistic)
    seq = s.event_seq()
    s.ok("write", "ui.reportaction", 1)
    t0 = time.time()
    ev = s.wait_event("lp1_stage_loaded", since=seq, timeout=40)
    st = ev.get("event", {}).get("stage")
    s.check("NEXT LEVEL loads the next mission's stage (s102)", ev.get("ok") and st == "s102", stage=st)
    if ev.get("ok"):
        s.number("next_s", time.time() - t0, " s")
    w = s.wait("ui.report", "==", 0, timeout=10)
    s.check("the report closed", w.get("met"))
    s.sleep(3.0)
    s.check("no stale LP1 report afterwards", s.read("ui.report", 0) == 0)
