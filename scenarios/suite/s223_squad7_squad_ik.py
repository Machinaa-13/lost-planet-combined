"""Squad7 2026-12-09 (parity s223-SQ24): LP1's IK foot rule for the squad while it stands.
LP1 plants a foot on every IK down-bit edge (uCharacter::footContacts 0x00715A80), moving or not: ~126 of its ~713
squad plants per s223 tour come in stops, hand signals, turns and jumps (Fx5's live LP1 trace). LP2's human contact
is a timer that needs >= 1 cm a frame, so ours made ~5 there. Now (lp1_squad.cpp SqIkFrame, [LP1Test] SquadIkFeet=1):
the squad's slot 236 is chained, and a down edge while the member stands calls its foot contact (slot 332: LP1's snow,
LP1's footstep sound). Moving, LP2's own contacts plant (no double plants)."""
NAME = "s223 squad: snow steps while standing (LP1's IK foot rule)"
NEEDS = None
TAGS = ("s223", "squad", "squad7c", "squad7e")
XFAIL = None

import os
import sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _squad3 as Q  # noqa: E402


def run(s):
    # Squad7 2026-12-10: the rule is off by default since squad7d (LP1's act-start plant table, SquadActPlants); this
    # scenario turns it on for itself (ini + the stage load in Q.start: ReadLiveSettings) and off again at the end
    s.write("ini:LP1Test.SquadIkFeet", 1)
    try:
        body(s)
    finally:
        s.write("ini:LP1Test.SquadIkFeet", 0)


def body(s):
    Q.start(s)
    sq0 = Q.squad(s)
    ik0 = sq0.get("ik") or {}
    s.check("the rule is on ([LP1Test] SquadIkFeet=1)", ik0.get("on") is True, ik=ik0)
    fl = Q.Flags(s)
    Q.walk(s, Q.TO_S1 + Q.AFTER, fl)   # the start (hand signals), the tutorial fight, the split-up and its patrol
    for _ in range(30):
        fl.pull()
        s.sleep(0.5)
    sq = Q.squad(s)
    ik = sq.get("ik") or {}
    sn = s.call("snowfeel", "status")
    s.number("ik_edges", ik.get("edges", -1))
    s.number("ik_plants_standing", ik.get("plants", -1))
    s.number("ik_moving_skipped", ik.get("moving", -1))
    s.number("hm__50", (sn.get("sets") or {}).get("hm__50", -1))
    s.check("IK edges seen on the squad (slot 236 chained)", ik.get("edges", 0) >= 20, ik=ik)
    # Squad7 2026-12-10: since squad7d the turns play LP1's turn motions (both feet stay up, as LP1's) and LP1's act-start
    # table makes the standing plants (SquadActPlants); with the rule turned on here it still plants 3-9 in this part (LP2f, 12-22).
    # This bar only checks that the off-by-default rule still works; it is NOT a parity number: LP1 makes 132 squad plants
    # in acts that don't travel per s223 tour (Fx5's trace, 19 by 75 s, 73 by 120 s), ours ~44-60 (act table) in
    # s223_squad7_turn_motion's part: a gap, parity row s223-SQ24
    s.check("plants while standing (the rule still works: at least one in this part)", ik.get("plants", 0) >= 1, ik=ik)
    s.check("moving edges left to LP2's contacts (no double plants)", ik.get("moving", 0) >= 1, ik=ik)
    s.check("no failed foot calls", ik.get("fail", 1) == 0, ik=ik)
