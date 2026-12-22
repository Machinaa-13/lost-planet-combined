r"""Diff3 2026-12-22 (parity s223-FL10): capturing a data post in Mission 0 sets 13/27, LP1's other way to 13/1.
LP1 uOm7100::captureUpdate 0x00877DA0: the local player captures a post (in mission 0 not the userData[3] 2 one) ->
hint 1/0, and in mission 0 setMissionFlag(0x10, 5) = mission [5] 0x10 = 13/27. s223's real-time event kind 0 no 8
(0x00CBB4C0, started by cScr223's load) waits for 13/12 (zone h0) or 13/27, then quake, vibration, shake, 1 s, 13/1.
Ours never set 13/27 (lp1_hints.cpp WatchPosts now does, hints on or off).
Real LP1 (Diff3, LP1b, New Game, post u321 at (13200, 72, -55138) held E): mission word 5 went 0 -> 0x80010 in one
0.1 s sample = 13/27 AND 13/12 together; the hint page (1/0) paused the game; 13/1 came 2.94 s after it closed
(`work\scratch\diff3\fl10_lp1.json`).
Checks: fresh s223, 13/12 / 13/27 / 13/1 clear; capture a userData[3] 0 post (ui.posttest) -> 13/27 set, 13/12 with it
(within 1 s), page 1 closed, then 13/1 within 2-5 s (LP1 2.94 s)."""
import time

NAME = "s223: a data post capture sets 13/27 and the event then sets 13/1 (LP1's data-post way, no zone h0)"
NEEDS = "lp1 223"
TAGS = ("lp1", "mission", "s223", "diff3")
XFAIL = None


def _bit(s, kind, no):
    w = s.call("mission", "flags").get("mission", ["0x0"] * 16)[kind - 8]
    return (int(w, 16) >> (31 - no)) & 1


def _posts(s):
    out = []
    n = s.read("@gm+0x52E0:i32")
    for i in range(min(n, 16)):
        p = s.read("@gm+0x%X:u32" % (0x52A0 + 4 * i))
        out.append((i, s.read("@0x%X:u32" % (p + 0xB94)), s.read("@0x%X:i32" % (p + 0x20AC))))
    return out


def run(s):
    for i in range(80):
        st = s.call("mission", "demo", "status").get("state")
        if st in (None, "idle", "off"):
            break
        if st == "playing":
            s.call("mission", "demo", "skip")
        s.sleep(0.5)
    s.sleep(1.0)
    before = (_bit(s, 13, 12), _bit(s, 13, 27), _bit(s, 13, 1))
    s.check("fresh s223: 13/12, 13/27, 13/1 clear", before == (0, 0, 0), flags=before)
    ps = _posts(s)
    s.log("    posts (index, userData[3], group): %s" % ps)
    cand = [i for i, ud3, g in ps if ud3 != 2 and g < 0]
    s.check("an uncaptured post with userData[3] != 2", bool(cand), posts=ps)
    if not cand:
        return
    s.write("ui.posttest", cand[0], undo=False)
    t0 = time.time()
    t27 = t12 = None
    while time.time() - t0 < 30 and (t27 is None or t12 is None):
        if t27 is None and _bit(s, 13, 27):
            t27 = time.time() - t0
        if t12 is None and _bit(s, 13, 12):
            t12 = time.time() - t0
        if t27 is not None and time.time() - t0 > t27 + 3:
            break
        s.sleep(0.1)
    s.number("t_13_27", t27)
    s.check("post %d captured -> 13/27 set" % cand[0], t27 is not None)
    s.check("... 13/12 with it (LP1: the same 0.1 s sample)", t12 is not None and t27 is not None and abs(t12 - t27) < 1.0,
            t27=t27, t12=t12)
    # page 1/0 "Data Post Functionality" (once per profile) comes after LP1's delay and holds the game, as LP1's: close
    # it when it is up; 13/1 then follows the event's own waits (13/27 -> 13/12, 1 s, quake, 1.5 s, 13/1)
    if t27 is None:
        return
    t1 = tclose = None
    paged = False
    while time.time() - t0 < t27 + 20:
        hs = s.read("lp1.hintState", 0)
        if hs == 2 and tclose is None:
            paged = True
            s.ok("write", "lp1.hintClose", 1)
            tclose = time.time() - t0
        if _bit(s, 13, 1):
            t1 = time.time() - t0
            break
        s.sleep(0.05)
    s.log("    hint page %s; 13/1 at %s s (13/27 at %.2f s)" % ("closed at %.2f s" % tclose if paged else "not shown", t1, t27))
    ref = tclose if paged else t27
    s.number("t_13_1_after", None if t1 is None else round(t1 - ref, 2))
    s.check("... then 13/1 2-5 s after %s (LP1 2.94 s after the page; the event waits 2.5 s)"
            % ("the page closed" if paged else "13/27"), t1 is not None and 2.0 <= t1 - ref <= 5.0, t1=t1, ref=ref)
