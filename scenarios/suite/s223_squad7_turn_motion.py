r"""Squad7 2026-12-09 (parity s223-SQ24 / s223-SQ14): the squad's turn act plays LP1's turn motions, and the plants LP1
makes at the start of acts that don't travel.
- LP1's ACT 0x1100 = uHuman act (0, 0x11), 0x00830F20: motion 0xC / 0xD (90 deg, 17 frames) up to 112.5 deg, else
  0xE / 0xF (180 deg, 25 frames), the unit pulled toward the move target 1.4 deg a frame. Ours rotated the body on the
  spot (TurnToward). Now LP1's four motions are in lpc\motion\lp1_hm04.lmt (slots 0xC..0xF, root turn taken out) and
  play as act (2, 0x20) with the unit turned along LP1's root yaw curve ([LP1Test] SquadTurnMotion).
- LP1's squad plants in stops, turns, hand signals, falls and the leader's kneel / stand-up come at the act's start, at
  LP1 frames from Fx5's s223 trace ([LP1Test] SquadActPlants; lp1_squad.cpp kSqActRules); squad7c's IK rule is off
  (SquadIkFeet=0): its standing edges would double them (ik.would / ik.dup)."""
NAME = "s223 squad: LP1's turn motions on every turn act, LP1's act-start plants"
NEEDS = None
TAGS = ("s223", "squad", "squad7d", "squad7e")
XFAIL = None

import os
import re
import sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _squad3 as Q  # noqa: E402


def run(s):
    Q.start(s)
    seq = s.event_seq()
    fl = Q.Flags(s)
    Q.walk(s, Q.TO_S1 + Q.AFTER, fl)
    for _ in range(30):
        fl.pull()
        if all(fl.when(14, n) is not None for n in range(10, 17)):
            break
        s.sleep(0.5)
    for _ in range(30):   # some patrol (stops after (2, 5) / (2, 6))
        s.sleep(0.5)
    t141 = fl.when(14, 1)
    # Squad7 2026-12-10: in game time (the events' gt) when every flag has one: one run in 7 had 14/13 + 14/16 at 20.4 s
    # wall time while the PC was starved (frames of 0.5-2 s, LPC.log 'spike ... PC CPU 100% busy')
    g141 = fl.gwhen(14, 1)
    gl = [fl.gwhen(14, n) for n in range(10, 17)]
    if g141 is not None and all(v is not None for v in gl):
        late = [v - g141 for v in gl]
    else:
        late = [fl.when(14, n) - t141 for n in range(10, 17) if fl.when(14, n) is not None and t141 is not None]
    s.check("14/1 and the split-up flags 14/10..14/16", len(late) == 7, n=len(late))
    if late:
        s.number("split_up_mean_after_14_1", round(sum(late) / len(late), 2), " s")
        s.check("the last inside LP1's window (<= 18.5 s of 14/1; LP1 14.1..18.9)", max(late) <= 18.5, late=[round(v, 1) for v in late])
    sq = Q.squad(s)
    acts, mots, ends, lateN = sq.get("turnActs", 0), sq.get("turnMotions", 0), sq.get("turnMotionEnds", 0), sq.get("turnMotionLate", 0)
    s.number("turn_acts", acts)
    s.number("turn_motions", mots)
    small = sq.get("turnSmall", 0)
    s.check("LP1's turn motion on every turn act over 4 deg (LP1's cond 9: 0x2D of 4096)", acts > 5 and mots >= acts - small - 1,
            acts=acts, motions=mots, under4=small)
    cut = sq.get("turnMotionCut", 0)
    s.check("each turn act ends with its motion or the script's next act (not the 1 s timeout)", lateN <= 1, ends=ends, late=lateN, cut=cut)
    big = small = 0
    durs = []
    for e in s.events(seq, "lp1_log"):
        t = str(e.get("text") or e.get("msg") or "")
        m = re.search(r"squad turn act by .*: #\d+ (-?\d+) deg from .* \(LP1 motion 0x([CDEF])", t)
        if m:
            e_, mot = abs(int(m.group(1))), m.group(2)
            if (e_ > 113) != (mot in "EF"):
                s.check("motion picked by LP1's rule (> 112.5 deg: 0xE / 0xF)", False, line=t)
            big += mot in "EF"
            small += mot in "CD"
        m = re.search(r"squad turn act: #\d+ done after ([\d.]+) s", t)
        if m:
            durs.append(float(m.group(1)))
    s.number("turn_motions_90", small)
    s.number("turn_motions_180", big)
    if durs:
        s.number("turn_act_s_max", round(max(durs), 2), " s")
        s.check("turn acts last LP1's 0.57 / 0.83 s (+ a frame or two)", 0.45 <= min(durs) and sorted(durs)[-2 if len(durs) > 1 else -1] <= 1.1, durs=durs[:30])
    act = sq.get("act") or {}
    ik = sq.get("ik") or {}
    s.number("act_plants", act.get("plants", 0))
    s.number("act_plant_fail", act.get("fail", 0))
    s.number("ik_would", ik.get("would", 0))
    s.number("ik_dup", ik.get("dup", 0))
    s.check("act-start plants made (LP1 ~126 per tour in acts that don't travel)", act.get("plants", 0) >= 10, act=act)
    s.check("act plants found their ankles (fail <= 20 %)", act.get("fail", 0) <= 0.2 * max(1, act.get("plants", 0) + act.get("fail", 0)), act=act)
    s.check("the IK rule is off (no double plants)", not ik.get("on"), ik=ik)
