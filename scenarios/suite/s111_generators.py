"""Audit (2026-11-06, notes/lp1-missions-gaps.md; Chris: "we're missing enemies in the hive"): s111's Akrid generators
uAk0D (group 5 woken at the arrival by zone s1, group 7 by s3) make uAk01. LP2's spawnAk refused every uAk01 in area
1-08 (its own 1-08 rule, local member slot 0), so the cave stayed empty. lp1_audit.cpp lifts that gate on LP1 stages."""
NAME = "s111: Akrid generators make their uAk01"
TAGS = ("lp1", "mission", "s111")
XFAIL = None


def count(s, cls):
    r = s.units("--class", cls, "--limit", "0")
    return len(r) if isinstance(r, list) else len(r.get("units", []))


def run(s):
    s.call("cheat", "god", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    seq = s.event_seq()
    s.warp("lp1 111")
    g = s.wait_event("lp1_log", since=seq, timeout=10, text="*uAk01 spawn gate*lifted*")
    s.check("LP2's 1-08 uAk01 gate lifted on the LP1 stage", g.get("ok"))
    w = s.wait_event("lp1_log", since=seq, timeout=10, text="*group 5 woken*")
    s.check("group 5 (generators) woken by s1", w.get("ok"))
    s.wait_frames(120)
    n0 = count(s, "uAk01")
    s.number("uAk01_after_wake", n0)
    s.check("generators made uAk01 at the wake", n0 > 0, n=n0)
    s.teleport(1100, 380, -19300, settle=2.0)   # next to the two visible nests (946 372 -20140), (2308 291 -19878)
    s.wait_frames(240)
    n1 = count(s, "uAk01")
    s.number("uAk01_near_nests", n1)
    s.check("uAk01 near the nests", n1 > 0, n=n1)
    s.shot()
