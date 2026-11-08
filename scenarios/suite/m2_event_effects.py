r"""Stage2 2026-11-07 (Mirror's Mission 2 gap #10): s124's real-time events 1:1..1:4 (zones h7..h10) and s105's
1:6 / 1:10 (h8 / h9) run in lp1_events.cpp; their op 0x18 "effect n" (LP1 uRealEventCtrl::opEffect 0x006A8F30) now
plays LP1's SE WP_COMMON_00 (request 0, type 3: 26) through lp1_stage2.cpp. Needs lpc\lp1_event_fx.json
(lp1_event_fx.py) and lpc\voice\WP_COMMON_00.spc/.srq (lp1_voice.py cues)."""
NAME = "s124: event 1:1 (h7) runs and its effect ops play LP1's SE"
NEEDS = None
TAGS = ("lp1", "mission", "s124", "events", "stage2")
XFAIL = None


def run(s):
    s.call("cheat", "god", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.warp("lp1 104")   # another mission first: mission flags and kind-1 one-shot events start fresh
    s.warp("lp1 124")
    seq = s.event_seq()
    s.ok("mission", "fire", "h7")
    a = s.wait_event("lp1_log", since=seq, timeout=10, text="*event 1:1*started*")
    s.check("event 1:1 starts", a.get("ok"))
    b = s.wait_event("lp1_log", since=seq, timeout=10, text="*effect 5: LP1 shot hit*played*")
    s.check("its last effect op (5) plays WP_COMMON_00", b.get("ok"))
    c = s.wait_event("lp1_log", since=seq, timeout=10, text="*event 1:1*end*")
    s.check("event 1:1 ends", c.get("ok"))
