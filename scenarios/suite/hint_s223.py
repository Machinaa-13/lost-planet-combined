"""Hint 2026-11-24 (parity s223-FL05 / m01-HU01): LP1's hint screens in Mission 0 (s223), as real LP1 shows them
(game\\LP1g, work\\scratch\\hint\\lp1_hints.jsonl): the tutorial Akrid's hit sets 1/1 -> 2/1 at once -> page 2 "Thermal
Energy (T-ENG) and the Harmonizer" 3.0 s later, the game paused until A / Enter; a data post capture 1/0 -> page 1 at
once; boarding the PTX-140 (uVs00) 1/5 -> page 6. Seen once (2/n), never in a cut-scene, our LP1 scripting held while
it is up, LP2's pause on, the game goes on 0.33 s after the close."""
NAME = "s223: LP1 hint pages 2 / 1 / 6 drawn, paused, closed, seen once, not in a cut-scene"
NEEDS = None
TAGS = ("lp1", "hint", "s223")
XFAIL = None

import os
import time


def shot(s, name):
    """screenshot with our UI (LPC.shotui) into work\\scratch\\hint\\<name>.png when that helper is there"""
    try:
        import sys
        sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "work", "scratch", "hint"))
        import uishot
        return uishot.shot(s.copy, name)[1]
    except Exception as e:  # noqa: BLE001  (evidence only)
        return "no shot: %s" % e


def up(s, timeout):
    return s.wait("lp1.hintState", "==", 2, timeout=timeout)


def close_and_check(s, page, tag):
    t0 = time.time()
    s.ok("write", "lp1.hintClose", 1)
    s.wait("lp1.hintState", "==", 0, timeout=3)
    took = time.time() - t0
    s.number("page%d_close_to_idle_s" % page, round(took, 2), " s")
    s.check("page %d: closed, back to idle in about 0.33 s (LP1 0.36..0.41 s)" % page, 0.2 < took < 1.5, took=took)
    s.sleep(0.3)
    s.check("page %d: game resumed (%s)" % (page, tag), s.read("ui.paused") == 0)


def no_demo(s, timeout=40):
    """skip the opening demos a fresh s223 plays (d22x06, d22x00) until none plays"""
    t0 = time.time()
    while time.time() - t0 < timeout:
        st = s.call("mission", "demo", "status").get("state")
        if st in (None, "idle", "off"):
            return True
        if st == "playing":
            s.call("mission", "demo", "skip")
        time.sleep(0.5)
    return False


def run(s):
    s.call("cheat", "god", "on")
    s.call("cheat", "notarget", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    if s.call("mission", "status").get("stage") == "s223":   # s223 -> s223 is a checkpoint retry: a fresh run first
        s.warp("lp1 104")
    s.warp("lp1 223")
    s.check("no demo playing", no_demo(s))
    s.sleep(1.0)
    if s.read("lp1.hintState") != 0:
        s.write("lp1.hintClose", 1, undo=False)
    for n in range(9):   # a fresh run: no hint wanted / shown yet
        s.ok("mission", "flag", 1, n, 0)
        s.ok("mission", "flag", 2, n, 0)
    # 1. a cut-scene: a hint wanted meanwhile waits (LP1: the exposition waits while SYS_EVENT_NOW is set)
    s.ok("mission", "demo", "play", "d22x01")
    s.sleep(1.5)
    s.ok("mission", "flag", 1, 0, 1)                     # as a data post capture would
    s.sleep(1.5)
    s.check("hint wanted in a cut-scene: queued, not shown", s.read("lp1.hintState") in (0, 1) and s.read("lp1.hintQueued") >= 1,
            state=s.read("lp1.hintState"), queued=s.read("lp1.hintQueued"))
    s.ok("mission", "demo", "skip")
    s.check("after the cut-scene: page 1 (Data Post Functionality) up", up(s, 8).get("ok"), page=s.read("lp1.hint"))
    s.check("page 1 shown", s.read("lp1.hint") == 1)
    s.sleep(0.6)
    s.check("page 1: LP2's pause on", s.read("ui.paused") == 1)
    s.log("    shot: " + shot(s, "ours_page1"))
    close_and_check(s, 1, "data post")
    # 2. the tutorial Akrid: hit -> 13/15 + 1/1 -> 2/1 -> page 2 after LP1's 3 s
    seq = s.event_seq()
    s.ok("mission", "flag", 14, 2, 1)
    s.ok("mission", "fire", "s1")                       # wakes group 20 (the tutorial uAk09)
    s.wait_event("lp1_log", since=seq, timeout=5, text="*tutorial Akrid (group 20) up*")
    s.ok("mission", "kill", 20)
    f21 = s.wait_event("lp1_log", since=seq, timeout=8, text="*flag kind 2 no 1 set*")
    s.check("global 2/1 (globalHints)", f21.get("ok"))
    t0 = time.time()
    d = s.wait_event("lp1_log", since=seq, timeout=4, text="*hint page 2 in 3.0 s*")
    s.check("page 2 waits LP1's 3.0 s", d.get("ok"))
    s.teleport(16842, -27, -55753, settle=0.5)          # h7 (needs 13/15) -> 13/5, during LP1's 3 s
    f5 = s.wait_event("lp1_log", since=seq, timeout=3, text="*flag kind 13 no 5 set*")
    s.check("h7: 13/5 before the page", f5.get("ok"))
    s.check("page 2 up", up(s, 6).get("ok"))
    s.number("page2_delay_s", round(time.time() - t0, 2), " s (LP1 3.01 s)")
    s.check("page 2 shown", s.read("lp1.hint") == 2)
    s.sleep(0.6)
    s.check("page 2: LP2's pause on", s.read("ui.paused") == 1)
    # our LP1 scripting is held: a zone still fires (LP1's sAreaHit runs), cScr223's reaction waits for the close
    seq2 = s.event_seq()
    s.ok("mission", "fire", "h0")                       # h0 (LP2's pause: no teleport): 13/12 -> cScr223 quake -> 13/1 (held)
    z = s.wait_event("lp1_log", since=seq2, timeout=4, text="*flag kind 13 no 12 set*")
    s.check("h0 still fires while the hint is up (13/12)", z.get("ok"))
    q = s.wait_event("lp1_log", since=seq2, timeout=2, text="*flag kind 13 no 1 set*")
    s.check("cScr223's 13/1 waits while the hint is up", not q.get("ok"))
    s.log("    shot: " + shot(s, "ours_page2"))
    close_and_check(s, 2, "T-ENG")
    q = s.wait_event("lp1_log", since=seq2, timeout=6, text="*flag kind 13 no 1 set*")
    s.check("after the close: cScr223 quake -> 13/1 (LP1: within 1.4 s)", q.get("ok"))
    # 3. seen once: 1/1 again shows nothing
    s.ok("mission", "flag", 1, 1, 1)
    s.sleep(4.0)
    s.check("seen once: 1/1 with 2/1 set shows nothing", s.read("lp1.hintState") == 0 and s.read("lp1.hint") == -1)
    # 4. the PTX-140 page: getting into a uVs00 sets 1/5 (LP1 0x006ACFD0; End0 measured 1/5 at s223's boarding)
    import sys
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    import hint_m01
    seq = s.event_seq()
    vs = [u for u in s.call("units", "--class", "uVs00").get("units", [])]
    if vs:   # the stage's own PTX-140 in the VS bay (the one LP1's player boards)
        x, y, z = vs[0]["pos"]
        s.teleport(x - 160, y + 20, z, settle=1.5)
        s.write("dev.keys", 128, undo=False)
        s.sleep(1.2)
        s.write("dev.keys", 0, undo=False)
    else:
        hint_m01.board(s, "uVs00")
    e = s.wait_event("lp1_log", since=seq, timeout=6, text="*you got into uVs00: hint 1/5*")
    s.check("riding the uVs00 sets 1/5", e.get("ok"))
    s.sleep(1.0)
    st = s.call("mission", "demo", "status").get("state")
    if st not in (None, "idle", "off"):
        # main's vsgate still clears Mission 0 at boarding (End0's branch moves the clear to Green Eye): the clear
        # cut-scene plays and the page waits behind it, as LP1's would; back to s223 and show it from the flag
        s.check("page 6 waits behind the clear cut-scene", s.read("lp1.hintState") == 0 and s.read("lp1.hintQueued") >= 1)
        no_demo(s)
        s.warp("lp1 104")
        s.warp("lp1 223")
        no_demo(s)
        s.sleep(1.0)
        s.ok("mission", "flag", 2, 5, 0)
        s.ok("mission", "flag", 1, 5, 1)
    s.check("1/5 -> page 6 (PTX-140) at once", up(s, 3).get("ok"))
    s.check("page 6 shown", s.read("lp1.hint") == 6)
    s.sleep(0.6)
    s.log("    shot: " + shot(s, "ours_page6"))
    close_and_check(s, 6, "PTX-140")
    s.check("shown 3 pages", s.read("lp1.hintShown") >= 3)
    s.warp("lp1 223")   # out of the VS
