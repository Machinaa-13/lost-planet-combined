"""Leader 2026-11-26 (s223-SQ05): the Mission 0 squad leader plays LP1's own gestures (LP1 uHm04 act mode 2, hm04 bank-3
motions converted by lp1-port\\lp1_leadermot.py, played by src\\lp1\\lp1_leadermot.cpp) at LP1's moments.
Real LP1 (game\\LP1p, work\\scratch\\leader\\ltour_start_lp1.json, same player teleports as Gait's tour):
  start: (2, 0) waiting loop at the grapple foot
  h3 (13/3) -> 1.9 s -> (2, 1) kneel + lock work; busy 1.60 s (0x308), +1.5 s -> 14/0 + (2, 3) stand up (1.57 s)
  at the glass hatch: (2, 2) kneel + hatch work; 13/4 -> 1.49 s -> (2, 3) 1.57 s -> (2, 4) backs off 3.5 m, busy 1.17 s,
  +1.5 s -> 14/2 (5.69 s after 13/4)
Needs lpc\\motion\\lp1_hm04.lmt in the copy (python lp1-port\\lp1_leadermot.py --out <copy>\\nativePC\\lpc)."""
NAME = "s223 leader: LP1's gestures (wait loop, kneel + lock / hatch work, stand up, back off) at LP1's times"
NEEDS = None
TAGS = ("leader", "squad", "s223")
XFAIL = None

import math
import re
import time


def leader(s):
    for m in s.call("mission", "squad").get("members", []):
        if m.get("leader") and not m.get("vs"):
            m.setdefault("pos", [0.0, 0.0, 0.0])
            return m
    return {"pos": [0.0, 0.0, 0.0]}


def logs(s, seq, text):
    # filtered in the DLL: a stage load writes hundreds of lp1_log lines, an unfiltered read is cut at the default limit
    r = s.call("events", "since", seq, "--kind", "lp1_log", "--match", "text=*%s*" % text, "--limit", "4000")
    return [e for e in r.get("events", []) if text in e.get("text", "")]


def secs(s, seq, text):
    """game seconds from the first 'text ... after X s game time' line"""
    for e in logs(s, seq, text):
        m = re.search(r"after ([0-9.]+) s game time", e.get("text", ""))
        if m:
            return float(m.group(1))
    return None


def wait_log(s, seq, text, timeout):
    t0 = time.time()
    while time.time() - t0 < timeout:
        if logs(s, seq, text):
            return time.time() - t0
        s.sleep(0.1)
    return None


def run(s):
    s.call("cheat", "god", "on")
    s.call("cheat", "notarget", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    # a mission start: a plain warp to the stage you are on retries its checkpoint (a scenario before this one may leave
    # s223 past the split-up, the leader's script then never runs its start: train 20261126-1928 after s223_ge_look)
    import inspect
    if "fresh" in inspect.signature(s.warp).parameters:
        seq0 = s.event_seq()
        s.warp("lp1 223", fresh=True)
    else:
        s.warp("lp1 104")
        seq0 = s.event_seq()
        s.warp("lp1 223")
    for _ in range(40):
        d = s.call("mission", "demo")
        if d.get("state") == "playing":
            s.call("mission", "demo", "skip")
        elif d.get("state") in (None, "idle"):
            break
        s.sleep(0.5)
    s.sleep(7.0)
    s.check("motion list hung on the leader as bank 0xE", bool(logs(s, seq0, "LP1's hm04 motions on the leader")))
    m = leader(s)
    s.check("start: the leader waits at the grapple foot in act (2, 0) (LP1's 0x31D loop)",
            m.get("actNo") == "0x0002" and bool(logs(s, seq0, "leader gesture (2, 0): the body runs it")), act=m.get("actNo"), pos=m.get("pos"))
    seq2 = s.event_seq()
    t2 = time.time()
    s.teleport(17855, 90, -49192, settle=0)      # h2: grapple, walk to his spot above the lock
    # Squad10 2026-11-30: wait until he is at that spot (his walk legs done) before h3, as in LP1's tour. A fixed 12 s
    # wall-clock settle failed whenever the PC stalled (train 20261130-151623; LP2w: a 2.95 s CPU stall left him on
    # the walkway at h3, his run to the lock timed out after 10 s and h3 -> kneel read 11.9 s).
    legs = wait_log(s, seq2, "walk in legs done", 40)
    s.sleep(max(1.5, 12.0 - (time.time() - t2)))
    s.check("h2: the leader reached his spot above the lock (walk legs done)", legs is not None, after=legs)
    seq = s.event_seq()
    t0 = time.time()
    s.teleport(17064, 1473, -50021)              # h3
    t21 = wait_log(s, seq, "leader gesture (2, 1): the body runs it", 12)
    s.number("h3_to_kneel_s", t21 or -1, " s")
    s.check("h3: (2, 1) kneel + lock work starts 1-4 s after 13/3 (LP1 1.9 s)", t21 is not None and 1.0 <= t21 <= 4.0, took=t21)
    f = s.wait_event("lp1_flag", since=seq, timeout=12, fkind=14, no=0, value=1)
    took = time.time() - t0
    s.number("h3_to_14_0_s", took, " s")
    s.check("14/0 4-7 s after h3 (LP1 5.0 s)", f.get("ok") and 4.0 <= took <= 7.0, took=took)
    b1 = secs(s, seq, "leader gesture (2, 1): busy off")
    s.check("(2, 1) busy for 0x308's 48 frames (LP1 1.60 s)", b1 is not None and abs(b1 - 1.6) < 0.2, busy=b1)
    m = leader(s)
    s.check("he kneels at the lock (within 60 cm of 17250 1487 -50100)", math.hypot(m["pos"][0] - 17250, m["pos"][2] + 50100) < 60, pos=m.get("pos"))
    s.sleep(2.5)
    e3 = secs(s, seq, "leader gesture (2, 3) ended")
    s.check("(2, 3) stands up in 0x308 backwards (LP1 1.57 s), then ACT 0", e3 is not None and abs(e3 - 1.57) < 0.25, took=e3)
    # on to the glass hatch: (2, 2) there, then h5 clears 14/0 and sets 13/4
    for x, y, z, w in ((17590, 1518, -50455, 3), (17475, 1518, -50850, 6), (17448, 1518, -52000, 4)):
        s.teleport(x, y, z, settle=w)
    s.check("(2, 2) kneel + hatch work at the glass hatch", bool(logs(s, seq, "leader gesture (2, 2): the body runs it")))
    seq = s.event_seq()
    t0 = time.time()
    s.teleport(17448, 1518, -52500)
    s.wait_event("lp1_flag", since=seq, timeout=6, fkind=13, no=4, value=1)
    t13 = time.time()
    m0 = leader(s)
    f = s.wait_event("lp1_flag", since=seq, timeout=12, fkind=14, no=2, value=1)
    took = time.time() - t13
    s.number("13_4_to_14_2_s", took, " s")
    s.check("14/2 (the hatch bursts) 5.0-6.4 s after 13/4 (LP1 5.69 s)", f.get("ok") and 5.0 <= took <= 6.4, took=took)
    s.sleep(0.3)
    b4 = secs(s, seq, "leader gesture (2, 4): busy off")
    s.check("(2, 4) backs off for one backward walk cycle (LP1 1.17 s)", b4 is not None and abs(b4 - 1.17) < 0.2, busy=b4)
    m = leader(s)
    back = math.hypot(m["pos"][0] - m0["pos"][0], m["pos"][2] - m0["pos"][2])
    s.check("he backed off 2.5-5 m from the hatch (LP1 3.5 m)", 250 <= back <= 500, moved=back, at=m.get("pos"))
