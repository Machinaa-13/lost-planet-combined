"""Squad7 round 3 2026-12-08 (parity s223-SQ24 / s223-SQ14): the split-up legs and LP1's patrol gaits.
Real LP1 (Squad6's game\\LP1x tour, 0.25 s samples; seven MissionDiff references):
- every leg of the split-up (C73080) starts with the 0x1100 turn act (0.5-1.0 s), also when the member already faces
  its target; ours answered cThinkNpc cond 9 "facing within 0x71" true for 18 of 29 asks and skipped the turn: the
  split-up flags 14/10..14/16 came 11.6 s after 14/1 on average (6 tours), LP1 12.6 s (7 references).
- after its flag a member patrols: act (2, 5) walk 1.34 m/s, (2, 6) run 5.19 m/s. Ours walked 1.67-1.73 and ran 3.6-3.8
  m/s (LP2's motions), with fewer snow steps per second (walk 0.92 / s, LP1 1.50 / s).
Now: [LP1Test] NpcLegTurnAlways=1, SquadPatrolWalkSpeed=0.8 / SquadPatrolRunSpeed=1.37 (mBaseMotSpd +0xD4C, written
every frame of the patrol move: LP2 sets it back to 1 itself), SquadFootWait=16 (LP2's foot wait capped at 16 ticks)."""
NAME = "s223 split-up: a turn act before every leg, LP1's patrol walk / run speeds"
NEEDS = None
TAGS = ("s223", "squad", "squad7b")
XFAIL = None

import math
import os
import re
import sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _squad3 as Q  # noqa: E402


def run(s):
    Q.start(s)
    sq0 = Q.squad(s)
    units = {m["h"]: int(m["unit"], 16) for m in sq0.get("members", []) if m.get("group") in (50, 90) and not m.get("leader")}
    s.check("six members (groups 50 / 90)", len(units) == 6, n=len(units))
    seq = s.event_seq()
    fl = Q.Flags(s)
    spd = {}   # mBaseMotSpd values seen while a member patrols
    live = []

    def peek():   # the members' motion speed (door "mission squad" members[].motSpd = what MotFrame last wrote)
        try:
            ms = Q.squad(s).get("members", [])
        except Exception:  # noqa
            return
        for m in ms:
            v = m.get("motSpd")
            if m.get("h") in units and isinstance(v, (int, float)) and abs(v - 1.0) > 0.01:
                spd.setdefault(round(v, 2), set()).add(m["h"])
                try:   # and the body still has it (LP2 does not write mBaseMotSpd back)
                    live.append(round(s.call("read", "@0x%X:f32" % (int(m["unit"], 16) + 0xD4C)).get("value"), 2))
                except Exception:  # noqa
                    pass
    Q.walk(s, Q.TO_S1 + Q.AFTER, fl, every=peek)
    for _ in range(30):   # the split-up flags (LP1: <= 17.8 s after 14/1), then some patrol
        fl.pull()
        peek()
        if all(fl.when(14, n) is not None for n in range(10, 17)):
            break
        s.sleep(0.5)
    for _ in range(40):   # ~20 s of patrol (LP1: (2, 5) walks of 5 s / (2, 6) runs of 2 s, picked at random)
        peek()
        s.sleep(0.3)
    t141 = fl.when(14, 1)
    late = {n: (round(fl.when(14, n) - t141, 1) if fl.when(14, n) is not None and t141 is not None else None) for n in range(10, 17)}
    got = [v for v in late.values() if v is not None]
    s.check("14/1 and the split-up flags 14/10..14/16", t141 is not None and len(got) == 7, flags=late)
    if got:
        s.number("split_up_mean_after_14_1", round(sum(got) / len(got), 2), " s")
        s.check("the last inside LP1's window (<= 18.5 s of 14/1; LP1 14.1..18.9)", max(got) <= 18.5, flags=late)
    sq = Q.squad(s)
    turns, legs, pwalks, pruns = sq.get("turnActs", -1), 0, 0, 0
    for e in s.events(seq, "lp1_log"):
        m = str(e.get("msg") or e.get("text") or "")
        if re.search(r"npc hm41 r[1-6] g(50|90) m\d: run to", m):
            legs += 1
        if re.search(r"npc hm41 r[1-6] g(50|90) m\d: patrol walk to", m):
            pwalks += 1
        if re.search(r"npc hm41 r[1-6] g(50|90) m\d: patrol run to", m):
            pruns += 1
    s.number("member_turn_acts", turns)
    s.number("member_run_legs", legs)
    s.check("a turn act before (nearly) every member leg (LP1: 25 of 25)", legs > 0 and turns >= legs - 2, turns=turns, legs=legs)
    s.number("patrol_walks", pwalks)
    s.number("patrol_runs", pruns)
    s.check("a patrol run plays at LP1's speed (mBaseMotSpd 1.37 seen; none = no run was rolled)",
            pruns == 0 or any(abs(k - 1.37) < 0.02 for k in spd), seen={str(k): sorted(v) for k, v in spd.items()}, runs=pruns)
    s.check("a patrol walk plays at LP1's speed (mBaseMotSpd 0.8 seen on a member; none = no walk was rolled)",
            pwalks == 0 or any(abs(k - 0.8) < 0.02 for k in spd), seen={str(k): sorted(v) for k, v in spd.items()}, walks=pwalks)
    s.check("the body keeps it (unit +0xD4C read back 0.8 / 1.37)", pwalks + pruns == 0 or 0.8 in live or 1.37 in live, live=live[:20])
    walk = [0.0, 0.0]
    for m in sq.get("members", []):
        if m.get("h") in units:
            g = (m.get("gait") or {}).get("0x0100")
            if g:
                walk[0] += g[0]
                walk[1] += g[1]
    if walk[0] > 3:
        v = walk[1] / walk[0] / 100.0
        s.number("member_walk_mps", round(v, 2), " m/s")
        s.check("members walk at LP1's patrol speed (1.34 m/s; LP2's walk 1.67-1.73)", 1.1 <= v <= 1.55, mps=round(v, 2), s=walk[0])
