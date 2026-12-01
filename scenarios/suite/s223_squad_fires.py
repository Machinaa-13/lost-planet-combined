"""Squad3 2026-11-24 (WP-C, parity s223-SQ04 / s223-FL06 / s223-FL16): Wayne's squad fights s223's tutorial Akrid as
in real LP1. Real LP1 (game\\LP1i, work\\scratch\\squad3\\lp1_akrid1.json; same steps): group 20 wakes with 13/16 at s1,
the squad lands from h22's ledge, targets the uAk09, first round 5.8 s after the wake, it dies at 11.6 s (Mirror's run
11.9 s); 13/15 (+ 1/1, 2/1) in the frame of its death, never on the first hits; the leader's 14/1 4 s later (5.2 s with LP1's hint page 2 closed at once).
Before: 13/15 fired 2 s after the wake with nobody shooting (a life-0 read of another group-20 unit), our squad never
fired (LP2's brain held the target and idled), so "Finish it off." (2:4 at h11) could not show.
Ours: LP1's fight commands (lp1_events.cpp) carried out by lp1_squad.cpp (target, aim, fire slot 0, advance, turn)."""
NAME = "s223 squad fires: the tutorial Akrid dies under the squad's fire on LP1's timing, 13/15 at its death"
NEEDS = None
TAGS = ("lp1", "s223", "squad")
XFAIL = None

import os
import sys
import time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _squad3 as Q  # noqa: E402


def run(s):
    Q.start(s)
    fl = Q.Flags(s)
    Q.walk(s, Q.TO_S1, fl)
    t_wake = fl.when(13, 16)
    s.check("s1 woke the tutorial Akrid (13/16)", t_wake is not None)
    if t_wake is None:
        return
    first_shot = None
    t_end = time.time() + 30
    while time.time() < t_end:
        fl.pull()
        if first_shot is None:
            shots = sum(m.get("shots", 0) for m in Q.squad(s).get("members", []) if not m.get("vs"))
            if shots:
                first_shot = time.time() - fl.t0 - t_wake
        if fl.when(14, 1) is not None:
            break
        s.sleep(0.25)
    fl.pull()
    t_dead = fl.killed("uAk09")
    t_15 = fl.when(13, 15)
    t_141 = fl.when(14, 1)
    sq = Q.squad(s)
    shooters = [m["id"] for m in sq.get("members", []) if not m.get("vs") and m.get("shots", 0) > 0]
    s.number("first_round_after_wake", first_shot if first_shot is not None else -1, " s")
    s.number("dead_after_wake", (t_dead - t_wake) if t_dead else -1, " s")
    s.number("members_that_fired", len(shooters))
    s.check("the squad fires at it (LP1: first round 5.8 s after the wake)", first_shot is not None and 2.0 <= first_shot <= 9.0,
            first=first_shot, want="2..9 s")
    s.check("at least 4 members fired (LP1: 6)", len(shooters) >= 4, members=shooters)
    s.check("the squad kills it (LP1: 9.8-19.0 s after the wake in 7 runs; Squad10 2026-11-29)", t_dead is not None and 8.0 <= t_dead - t_wake <= 20.0,
            dead=(t_dead - t_wake) if t_dead else None, want="8..20 s")
    s.check("13/15 comes with its death, not before (LP1 cThinkEmAk09 reaction in the death frame)",
            t_15 is not None and t_dead is not None and abs(t_15 - t_dead) < 1.0, t15=t_15, dead=t_dead)
    s.check("the leader's 14/1 after 13/15 (LP1 4 s of script + its hint page: 5.2 s with the page closed at once)",
            t_141 is not None and t_15 is not None and 2.5 <= t_141 - t_15 <= 9.0,
            gap=(t_141 - t_15) if (t_141 and t_15) else None)
