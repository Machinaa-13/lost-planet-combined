"""Final 2026-11-08 (notes/lp1-m01-final-audit.md rows 3 and 9): s223's tutorial Akrid and what follows, as real LP1 does
it (game\\LP1j, with LP1's T-ENG hint screen closed): the Akrid's damage sets 13/15 + global 1/1 (cThinkEmAk09
0x006E5C20), LP1's globalHints sets 2/1 (exposition page 2), h7 then sets 13/5; h0 sets 13/12, the cScr223 event
quakes and sets 13/1, cScr223 sets 14/16, and zone s0 wakes Green Eye's group 10 (13/1 set, 13/10 clear).
Mirror's LP1 run missed 13/1 / 14/16 / group 10 only because LP1 sat paused under that hint screen."""
NAME = "s223: tutorial Akrid -> hint flags 1/1 2/1, h7 13/5, h0 quake 13/1, s0 wakes group 10"
TAGS = ("lp1", "mission", "s223")
XFAIL = None


def run(s):
    s.call("cheat", "god", "on")
    s.call("cheat", "notarget", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    # Flow4 2026-11-26: a mission start (a plain same-stage warp goes back to whatever checkpoint an earlier scenario
    # left, e.g. h29 with 13/1 set: h0 then never fires), and its opening demos skipped (the hint page waits under them)
    s.warp("lp1 223", fresh=True)
    for _ in range(40):
        d = s.call("mission", "demo")
        if d.get("state") in ("playing", "fade out"):
            s.call("mission", "demo", "skip")
            s.sleep(1.0)
            continue
        if d.get("state") in (None, "idle"):
            break
        s.sleep(0.5)
    s.sleep(1.0)
    s.ok("mission", "flag", 1, 1, 0)          # Hint 2026-11-24: global hint flags last the session (LP1: the profile)
    s.ok("mission", "flag", 2, 1, 0)
    seq = s.event_seq()
    s.ok("mission", "flag", 14, 2, 1)          # the leader's step before s1 (zone s1 needs 14/2)
    s.ok("mission", "fire", "s1")              # wakes group 20 (the tutorial uAk09), sets 13/16
    w = s.wait_event("lp1_log", since=seq, timeout=5, text="*group 20 woken*")
    s.check("s1 wakes group 20", w.get("ok"))
    s.wait_event("lp1_log", since=seq, timeout=5, text="*tutorial Akrid (group 20) up*")
    s.ok("mission", "kill", 20)
    f15 = s.wait_event("lp1_log", since=seq, timeout=8, text="*flag kind 13 no 15 set*")
    s.check("Akrid down: 13/15", f15.get("ok"))
    f11 = s.wait_event("lp1_log", since=seq, timeout=3, text="*flag kind 1 no 1 set*")
    s.check("global 1/1 (LP1 damageReaction)", f11.get("ok"))
    f21 = s.wait_event("lp1_log", since=seq, timeout=3, text="*flag kind 2 no 1 set*")
    s.check("global 2/1 (LP1 globalHints: exposition page 2)", f21.get("ok"))
    pg = s.wait_event("lp1_log", since=seq, timeout=3, text="*exposition page 2*")
    s.check("hint page 2 logged", pg.get("ok"))
    s.teleport(16842, -27, -55753, settle=1.5)  # h7: needs 13/15 -> 13/5
    f5 = s.wait_event("lp1_log", since=seq, timeout=4, text="*flag kind 13 no 5 set*")
    s.check("h7: 13/5", f5.get("ok"))
    # Hint 2026-11-24: page 2 now shows (3 s after 2/1) and holds the game until closed, as LP1's does (Enter there)
    # Turbo3 2026-12-23: its 3 s are game time (a slow frame counts at most 0.1 s), so up to 20 s on the wall. Train
    # 20261222-161257 had it queued and never up; not reproduced since (12 runs, also in that order), so what would hold a
    # page back (lp1_hints.cpp MayShow) goes into the report
    up = s.wait("lp1.hintState", "==", 2, timeout=20)
    why = {} if up.get("ok") else {k: s.call("read", k).get("value") for k in (
        "lp1.hintState", "lp1.hintQueued", "lp1.flowbusy", "ui.capturing", "ui.intermission", "lp1.humans")}
    if why:
        why["demo"] = s.call("mission", "demo").get("state")
    s.check("hint page 2 up and holding the game", up.get("ok") and s.read("lp1.hint") == 2, **why)
    if s.read("lp1.hintState") == 2:   # Squad3 2026-11-24: close it the way Hint.md says (only a page that is up can be closed;
        s.ok("write", "lp1.hintClose", 1)   # without lpc\lp1_hints.json in the copy no page shows: python lp1-port\lp1_hints.py --copy LP2<x>)
    s.wait("lp1.hintState", "==", 0, timeout=3)
    seq = s.event_seq()
    s.teleport(11900, 69, -53750, settle=0.5)  # h0: 13/12 -> quake -> 13/1 -> s0 (we stand inside it) wakes group 10
    q = s.wait_event("lp1_log", since=seq, timeout=6, text="*flag kind 13 no 1 set*")
    s.check("h0 -> quake -> 13/1", q.get("ok"))
    g = s.wait_event("lp1_log", since=seq, timeout=6, text="*group 10 woken*")
    s.check("s0 wakes group 10 after 13/1 (LP1 does too once its hint screen is closed)", g.get("ok"))
    f16 = s.wait_event("lp1_log", since=seq, timeout=4, text="*flag kind 14 no 16 set*")
    s.check("cScr223: 14/16", f16.get("ok"))
