"""Squad3 2026-11-24 (WP-M, parity s223-SQ08 / s223-SQ14): the squad's scripted moves walk, run and jump; our code
never puts a member somewhere (LP1 only warps where its own scripts say so: hm41 cmd 0x80 / npc cmd 0, kept).
Real LP1 (game\\LP1i run 1 / Parity's run 1): after the leader's 14/1 the six members reach their split-up points and
set 14/10..15 7.6..15.3 s (Parity: 11.2..14.1 s) after 14/1, in a random order (their scripts roll REGRND waits);
they jump up the 1.3 m step out of the pit (LP1 act 0x0400) on the way.
Ours before: straight lines, 2.5 s blocked -> teleport (7 of 7 after 14/1 in LP2w 16:47), members 27 / 34 s late.
Now: walk paths on the stage's nav mesh (lpc\\s223\\squad\\nav.txt, lp1_squadnav.py) with jump steps, LP1's jumps,
SquadStuckTeleport=1 = only a last resort: stuck > 4 s and out of your view (each one logged)."""
NAME = "s223 squad moves: no teleports of ours, split-up flags 14/10..15 on LP1's timing"
NEEDS = None
TAGS = ("lp1", "s223", "squad", "squad5")   # squad5: this one alone (Mend: queued with team/vsmodel)
XFAIL = None

import os
import sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _squad3 as Q  # noqa: E402


def run(s):
    Q.start(s)
    sq0 = Q.squad(s)
    s.check("walk paths loaded (lpc\\s223\\squad\\nav.txt)", "triangles" in str(sq0.get("nav", "")), nav=sq0.get("nav"))
    s.check("stuck teleport only as the out-of-view last resort (mode 1, lead 2026-11-24)", sq0.get("stuckTeleport") == 1,
            value=sq0.get("stuckTeleport"))
    fl = Q.Flags(s)
    Q.walk(s, Q.TO_S1 + Q.AFTER, fl)
    for _ in range(40):   # wait for the split-up flags (LP1: <= 15.3 s after 14/1)
        fl.pull()
        if all(fl.when(14, n) is not None for n in range(10, 16)):
            break
        s.sleep(0.5)
    t141 = fl.when(14, 1)
    sq = Q.squad(s)
    late = {}
    for n in range(10, 16):
        t = fl.when(14, n)
        late[n] = round(t - t141, 1) if (t is not None and t141 is not None) else None
    worst = max([v for v in late.values() if v is not None] or [999])
    s.number("split_up_after_14_1_worst", worst, " s")
    s.number("teleports_ours", sq.get("teleportsOurs", -1))
    s.number("jumps", sq.get("jumps", -1))
    s.number("paths", sq.get("paths", -1))
    s.check("14/1 came", t141 is not None)
    s.check("all six split-up flags 14/10..15", all(v is not None for v in late.values()), flags=late)
    s.check("the last within 25 s of 14/1 (LP1 7.6..15.3 s; before: 34 s)", worst <= 25.0, worst=worst, flags=late)
    s.number("fallbacks", sq.get("fallbacks", -1))
    # Squad5 2026-11-25: LP1's window (game\LP1i 7.6..15.3 s) and no fallback at all (the glass hatch box stopped
    # every member at z -52691 before; LP2w x3: worst 14.8 / 13.6 / 14.4 s, 0 fallbacks)
    # Squad9 2026-11-29: LP1's window from all seven LP1 runs we have (relative to 14/1): first flag 7.6..11.2 s, last
    # 14.1..17.8 s (LP1i 7.6-15.3, Parity run 1 11.2-14.1, Squad6's LP1x 9.5-17.8, Retour a-d 8.3-15.2 / 9.5-14.7 /
    # 9.9-15.9 / 8.3-17.4). Ours before team/squad9 (20 runs): first 6.4..7.1, last 12.5..20.1 (a script jump out of the
    # pit that fell back in, then the walk path's jump stuck at the pit wall). Each leg now starts with LP1's act 0x1100
    # turn and the jump lasts LP1's 1.58 s (NpcLegTurn / NpcJumpSeconds).
    first = min([v for v in late.values() if v is not None] or [0])
    s.number("split_up_after_14_1_first", first, " s")
    s.check("the last inside LP1's window (<= 18.5 s of 14/1; LP1 14.1..17.8)", worst <= 18.5, worst=worst, flags=late)
    # (the first is a number only: when all six roll LP1's 0-1 s wait (1 in 64) ours gives 6.8-7.0 s; LP1's seven runs
    # never had that)
    s.check("no fallback teleports (lead: drive them to zero)", sq.get("fallbacks", 1) == 0, fallbacks=sq.get("fallbacks"))
    s.check("no teleport of ours except the logged out-of-view fallbacks", sq.get("teleportsOurs", 1) == sq.get("fallbacks", 0),
            teleports=sq.get("teleportsOurs"), fallbacks=sq.get("fallbacks"))
    s.check("members jumped (LP1 act 0x0400) on their way", sq.get("jumps", 0) >= 1, n=sq.get("jumps"))
