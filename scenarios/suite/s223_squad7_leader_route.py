r"""Squad7 2026-12-08 (parity s223-TI02, s223-SQ24): the s223 leader's route walk at h3 and his snow.
Real LP1 (Leader's game\LP1p trace, work\scratch\leader\ltour_start_lp1.json; 26 missiondiff refs): at 13/3 his script
0x00C71888 sets reg 1 = 0x40000 and calls 0x00C716E8, whose cond 6 takes the route walk: he runs (0x7800) the same
frame, turns (0x1100) and kneels (2, 1) 1.90 s after h3; 14/0 comes 5.06-5.08 s after h3. Ours read cond 6 as the fight
loops' "enemy within reg b": the 20-frame stand (ELSE) every time, kneel 2.6 s, 14/0 5.7 s after h3.
LP1 kicks up hm__50 at the leader's plants too (Fx5's lp1_tour223.jsonl: 123 plants, 119 snow calls); ours chained the
foot contact of uHm41 (the members) only. On LP1 raw material 3 (variant 3: hm__50 has no instance) LP1 still creates
the set (nothing shows) and MissionDiff's LP1 census counts it; ours counts those creates without spawning.
[LP1Test] LeaderRouteMasks / SnowLeaderSteps / SnowCountEmpty switch the three changes."""
NAME = "s223 Squad7: leader takes LP1's route walk at h3 (kneel 1.9 s, 14/0 5.06 s) and kicks up snow"
NEEDS = None
TAGS = ("squad7", "squad7d", "squad7e", "s223", "routemarks")
XFAIL = None

import os
import sys
import time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _squad3 as Q  # noqa: E402


def logs(s, seq, text):
    r = s.call("events", "since", seq, "--kind", "lp1_log", "--match", "text=*%s*" % text, "--limit", "4000")
    return [e for e in r.get("events", []) if text in e.get("text", "")]


def wait_log(s, seq, text, timeout):
    t0 = time.time()
    while time.time() - t0 < timeout:
        if logs(s, seq, text):
            return time.time() - t0
        s.sleep(0.05)
    return None


def leader(s):
    for m in s.call("mission", "squad").get("members", []):
        if m.get("leader") and not m.get("vs"):
            return m
    return {}


def run(s):
    s.call("cheat", "notarget", "on")
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    Q.start(s)
    s.sleep(5.0)
    lead = leader(s)
    unit = (lead.get("unit") or "").upper()
    s.check("the leader is up (mission squad, unit pointer)", bool(unit), leader=lead)
    snow0 = (s.call("snowfeel", "status").get("squad_units") or {}).get(unit, 0)
    seq2 = s.event_seq()
    t2 = time.time()
    s.teleport(17855, 90, -49192, settle=0)      # h2: grapple, his walk to the spot above the lock
    legs = None
    t = time.time()
    while time.time() - t < 40:
        if logs(s, seq2, "walk in legs done"):
            legs = time.time() - t
            break
        s.sleep(0.2)
    s.sleep(max(1.5, 12.0 - (time.time() - t2)))
    s.check("h2: the leader reached his spot above the lock (walk legs done)", legs is not None, after=legs)
    st1 = s.call("snowfeel", "status")
    snow1 = (st1.get("squad_units") or {}).get(unit, 0)
    s.number("leader_snow_steps_h2", snow1 - snow0)
    s.check("his walk from the grapple foot kicked up snow (LP1: every plant, 119 of 123 in the tour)", snow1 - snow0 >= 4,
            steps=snow1 - snow0, unit=unit)
    # the walk crosses LP1 raw material 3 (variant 3, no instance in hm__50): LP1 creates the set there (nothing shows) and
    # its census counts it; ours counts it too without spawning (SnowCountEmpty)
    s.check("steps on raw-3 floor counted as LP1's empty creates (2 each), nothing spawned",
            (st1.get("squad_empty_steps") or 0) >= 1 and (st1.get("empty_creates") or 0) >= 2 * (st1.get("squad_empty_steps") or 0),
            empty_steps=st1.get("squad_empty_steps"), empty_creates=st1.get("empty_creates"), pairs=st1.get("step_mat_pairs"))
    seq = s.event_seq()
    t0 = time.time()
    s.teleport(17064, 1473, -50021)              # h3: 13/3
    route = wait_log(s, seq, "route walk 0x40000 taken", 3)
    s.check("13/3: cond 6 takes the route walk (no 20-frame stand)", route is not None, after=route)
    t21 = wait_log(s, seq, "leader gesture (2, 1): the body runs it", 8)
    t21 = None if t21 is None else time.time() - t0   # since the teleport
    s.number("h3_to_kneel_s", t21 if t21 is not None else -1, " s")
    s.check("(2, 1) kneel 1.4-2.4 s after h3 (LP1 1.90 s; before 2.6)", t21 is not None and 1.4 <= t21 <= 2.4, took=t21)
    f = s.wait_event("lp1_flag", since=seq, timeout=10, fkind=14, no=0, value=1)
    took = time.time() - t0
    s.number("h3_to_14_0_s", took, " s")
    s.check("14/0 4.6-5.5 s after h3 (LP1 5.06-5.08; before 5.7)", f.get("ok") and 4.6 <= took <= 5.5, took=took)

    # Squad7 2026-12-23 (routemarks): his hatch leg (0x00C71A30 -> 0x00C716E8 with 0x80000). LP1's cond 6 = a route node
    # with that mark exists (s223 has it: 17441 1537 -53571), so LP1 runs at once; ours stood the ELSE's 0.67 s first.
    # LP1 tour (Leader's trace): (2, 3) over 18.71 s -> (2, 2) 29.27 s = 10.56 s; ours before 11.19 s.
    end23 = start22 = None
    t = time.time()
    while time.time() - t < 25 and start22 is None:   # game time of the log events (gt), from the h3 teleport on
        e23 = logs(s, seq, "leader gesture (2, 3): busy off") or logs(s, seq, "leader gesture (2, 3) ended")
        e22 = logs(s, seq, "leader gesture (2, 2): the body runs it")
        if e23:
            end23 = e23[0].get("gt")
        if e23 and e22:
            start22 = e22[-1].get("gt")
        s.sleep(0.2)
    t22 = start22 - end23 if end23 is not None and start22 is not None else None
    hatch = logs(s, seq, "route walk 0x80000 taken")
    s.check("hatch leg: cond 6 takes the route walk for 0x80000 (the node exists)", bool(hatch))
    s.number("lock_to_hatch_kneel_s", t22 if t22 is not None else -1, " s")
    s.check("(2, 3) over -> (2, 2) at the hatch 9.9-11.0 s (LP1 10.56; before 11.19)", t22 is not None and 9.9 <= t22 <= 11.0, took=t22)
