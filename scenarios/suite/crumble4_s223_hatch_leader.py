r"""Crumble4 2026-11-28 (Chris: "that man hatch explodes randomly without any reason"): his run (game\LP2 11:57) went
through h5 / h4 while the leader was still on his (2, 2) run to the glass hatch; ours ran (2, 3) / (2, 4) 4.5 m short of
it and 14/2 burst the hatch with nobody at it. LP1's script waits while the act is busy: (2, 2) = the run + the kneel.
Checks: a quick player through h5 / h4 right after the lock: the leader still kneels at the hatch first, then 14/2."""
NAME = "s223 glass hatch: bursts only after the leader has reached it and knelt (quick player)"
NEEDS = None
TAGS = ("lp1", "s223", "leader", "hatch", "crumble4")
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
    s.warp("lp1 223", fresh=True)
    for _ in range(40):
        d = s.call("mission", "demo")
        if d.get("state") == "playing":
            s.call("mission", "demo", "skip")
        elif d.get("state") in (None, "idle"):
            break
        s.sleep(0.5)
    s.sleep(7.0)
    s.teleport(17855, 90, -49192, settle=12.0)   # h2
    seq = s.event_seq()
    s.teleport(17064, 1473, -50021)              # h3: the lock
    f = s.wait_event("lp1_flag", since=seq, timeout=14, fkind=14, no=0, value=1)
    s.check("14/0 (the lock opened)", bool(f.get("ok")))
    # Chris's run (11-28): you go on at once; h5 / h4 fire while the leader is still on his run to the hatch
    run0 = wait_log(s, seq, "leader act (2, 2): runs to", 10)
    s.check("the leader starts his run to the hatch", run0 is not None)
    seq2 = s.event_seq()
    for x, y, z in ((17590, 1518, -50455), (17475, 1518, -50850), (17448, 1518, -52000)):
        s.teleport(x, y, z, settle=0.6)
    s.teleport(17448, 1518, -52500)
    s.wait_event("lp1_flag", since=seq2, timeout=6, fkind=13, no=4, value=1)
    t13 = time.time()
    m13 = leader(s)
    f = s.wait_event("lp1_flag", since=seq2, timeout=30, fkind=14, no=2, value=1)
    took = time.time() - t13
    m = leader(s)
    d = math.hypot(m["pos"][0] - 17444, m["pos"][2] + 53600)
    s.number("13_4_to_14_2_s", took, " s")
    s.number("leader_from_hatch_cm", round(d))
    s.check("14/2 comes (the hatch bursts)", bool(f.get("ok")), took=took)
    s.check("the leader knelt at the hatch first ((2, 2) gesture before 14/2)",
            bool(logs(s, seq2, "leader gesture (2, 2): the body runs it")))
    s.check("at the burst he stands at the hatch (within 6 m of 17444 -53600; LP1: backs off 3.5 m from it)", d < 600,
            dist=round(d), at=m.get("pos"), at_13_4=m13.get("pos"))
