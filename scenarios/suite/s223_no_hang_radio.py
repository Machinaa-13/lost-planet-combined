r"""Hang 2026-11-25: Mission 0 froze at the end of d22x01, right after "Wayne! Over here!" (Ear's views tour, game\LP2u
crash\20261125-142844-hang; Play 2 of 2 runs on LP2s). Cause: when d22x01 ends, uAk10's think command 0xF starts
BGM00007 and our LP1 music cross-fades the other LP1 voices over 1 s (lp1_voice.cpp StartFade). d22x01's own
soundtrack tail was one of them and ended by itself under the fade; LP2 freed its stream request, and the fade's
level / stop calls queued the freed request: addRef (0x0049E450) DebugBreak()s on refcount < 1 inside the sSound
queue + sResource locks, our __except swallowed it and both locks stayed held by the game thread. The next sound job
on a worker (uSoundSequenceSe -> queueSe) blocked on the queue lock while the game thread waited for the workers.
Fix: the fade only touches voices that still hold their request, and guarded LP2 sound calls give back the locks a
fault leaves held (src\lp2_locks.cpp; door locks.*).

This drives Mission 0 by teleports in LP1's zone order (s223_ending.py's legs), WATCHES d22x01 to its end (no skip:
the freeze needs the soundtrack tail), then checks the game keeps running through "Wayne! Over here!" and the BGM 7
cross-fade, no lock was left held, the rest of the route to radio line 10 ("Get in the VS. Moving to intercept!")
and boarding the bay VS. Repeat: `--only s223_no_hang_radio` (run.py) several times."""
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import s223_ending as e  # noqa: E402  (zone legs, skip_demos, wait_flag, BAY_VS)

NAME = "s223 no freeze at d22x01's end: 'Wayne! Over here!', BGM 7 cross-fade, on to radio 10 and the VS"
NEEDS = None
TAGS = ("hang", "s223")
XFAIL = None
OPT_IN = True   # ~4 min (d22x01 is watched, 33 s)


def close_hint(s):
    try:
        if s.read("lp1.hintState", 0) == 2:
            s.call("write", "lp1.hintClose", "1")
    except Exception:
        pass


def teleport(s, x, y, z, settle=0.0, skip=True):
    """teleport; while a cut-scene / hint page has the player (no player now) skip / close it and try again"""
    for _ in range(40):
        r = s.call("teleport", "%.1f" % x, "%.1f" % y, "%.1f" % z)
        if r.get("ok"):
            break
        close_hint(s)
        if skip:
            e.skip_demos(s, 2)
        s.sleep(0.5)
    else:
        s.ok("teleport", "%.1f" % x, "%.1f" % y, "%.1f" % z)
    if settle:
        s.sleep(settle)


def tour(s, legs):
    for name, x, y, z, wait in legs:
        teleport(s, x, y, z, settle=wait)
        close_hint(s)
        e.skip_demos(s, 6)
        close_hint(s)


def frames_move(s, seconds=2.0):
    a = s.read("time.frames")
    s.sleep(seconds)
    b = s.read("time.frames")
    return b - a


def run(s):
    s.call("cheat", "god", "on")
    s.call("cheat", "notarget", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    hangs0 = s.read("input.hangReports", 0)
    healed0 = s.read("locks.healed", 0)
    s.warp("lp1 104")   # a fresh Mission 0 (its flags survive a warp to the same mission)
    s.warp("lp1 223")
    e.skip_demos(s)
    s.sleep(3.0)
    seq0 = s.event_seq()
    tour(s, e.FIRST)
    if not e.wait_flag(s, seq0, 13, 15, 12).get("ok"):
        s.call("mission", "flag", "13", "15", "1")
    tour(s, e.MIDDLE)
    teleport(s, 11900, 69, -53750, settle=2.0)           # h0: 13/12 -> quake -> 13/1
    close_hint(s)
    s.check("h0 -> 13/1 (quake)", e.wait_flag(s, seq0, 13, 1, 15).get("ok"))

    # s0: group 10 Green Eye -> 13/13 -> d22x01, watched to its end (no skip)
    seq1 = s.event_seq()
    teleport(s, 13402, 60, -54006, settle=1.0, skip=False)
    d, t0 = {}, time.time()
    while time.time() - t0 < 25:
        d = s.call("mission", "demo")
        if d.get("state") == "playing" and "d22x01" in str(d):
            break
        close_hint(s)
        s.sleep(0.3)
    s.check("d22x01 starts", d.get("state") == "playing" and "d22x01" in str(d), demo=str(d)[:160])
    t0, last = time.time(), d
    while time.time() - t0 < 60:   # watch it (33 s); never skip
        d = s.call("mission", "demo")
        if d.get("state") != "playing":
            break
        last = d
        s.sleep(0.5)
    s.number("d22x01_watched_s", round(time.time() - t0, 1), " s")
    s.check("d22x01 played to its end (not skipped)", d.get("state") != "playing" and time.time() - t0 > 20,
            last=str(last)[:160])
    wayne = s.wait_event("lp1_log", since=seq1, timeout=10, text="*radio 2:8*")
    s.check("radio 8 'Wayne! Over here!' after d22x01", wayne.get("ok"))
    bgm7 = s.wait_event("lp1_audio", since=seq1, timeout=10, text="*BGM00007*")
    s.check("BGM00007 requested (uAk10 cmd 0xF: the 1 s cross-fade)", bgm7.get("ok"))
    s.sleep(3.0)   # the fade ends 1 s after BGM 7; the freeze came the frame after
    moved = frames_move(s, 2.0)
    s.number("frames_in_2s_after_fade", moved)
    s.check("the game keeps running after the BGM 7 cross-fade (frames advance)", moved > 30, frames=moved)
    gone = [x for x in s.events(seq1, "lp1_audio") if "ended by itself under the fade" in str(x.get("text", ""))]
    s.number("fade_voices_dropped", len(gone))
    s.number("locks_healed", s.read("locks.healed", 0) - healed0)
    s.check("no LP2 lock held between frames (locks.heldIdle 0)", s.read("locks.heldIdle", 0) == 0)

    # the rest of the route: radio 10 and the VS
    e.skip_demos(s, 4)
    tour(s, e.SECOND)
    r10 = s.wait_event("lp1_log", since=seq1, timeout=10, text="*radio 2:10*")
    s.check("radio 10 'Get in the VS. Moving to intercept!' on the route", r10.get("ok"))
    s.check("h31: 13/23 (VS bay, checkpoint)", e.wait_flag(s, seq0, 13, 23, 5).get("ok"))
    teleport(s, e.BAY_VS[0], e.BAY_VS[1] + 40, e.BAY_VS[2] - 170, settle=1.5)
    close_hint(s)
    s.call("write", "dev.keys", 128)
    vs, t0 = False, time.time()
    try:
        while time.time() - t0 < 6 and not vs:
            vs = "Vs" in str(s.call("read", "player").get("class", ""))
            time.sleep(0.2)
    finally:
        s.call("write", "dev.keys", 0)
    s.check("boarded the bay VS", vs, player=s.call("read", "player").get("class"))
    s.sleep(2.0)
    close_hint(s)   # LP1's VS hint page (1/5 -> page 6) holds the game until closed
    s.sleep(1.0)
    moved = frames_move(s, 2.0)
    s.check("still running after boarding", moved > 30, frames=moved)
    s.check("no hang report during the run", s.read("input.hangReports", 0) == hangs0)
    s.shot()
