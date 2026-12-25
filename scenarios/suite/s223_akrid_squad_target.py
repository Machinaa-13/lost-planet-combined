r"""Squad7 2026-11-28 (parity s223-SQ04 / SQ14): the squad fires at LP1's gun cycle, and the tutorial Akrid that outlives
its hold goes for a squad member, not for you.
Real LP1 (Squad3's LP1i, work\scratch\squad3\lp1_akrid1.json): first damage 5.9 s after the wake, dead 11.6 s (59 rounds
in ~6.3 s, ~9.4 / s; LP1's cmd 0x60000021 fires only off the MG's 0.109 s cycle); its target is you through the hold at
the north spot and switches to a squad uHm41 (29 m, you 24 m) 10.0 s after the wake as the act leaves (1, 0x10) for
(1, 6); Retour's LP1 runs a / b: it then dies among the squad at (16514, 68, -53038) / (16545, 64, -52969).
Ours before: rounds on every frame of the fire window (Squad6: 59 rounds in ~2.2 s), and the Akrid that left its spot ran
for you. Now: SquadFireCycle 0.109 s per member; ak09run's LP1 re-pick (member 0.7 x distance vs you)."""
NAME = "s223 tutorial Akrid: squad fire at LP1's gun cycle; after its hold it goes for a squad member (LP1's re-pick)"
NEEDS = None
TAGS = ("lp1", "s223", "squad7", "akridtarget")
XFAIL = None

import os
import sys
import time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _squad3 as Q  # noqa: E402


def run(s):
    Q.start(s)
    seq = s.event_seq()
    fl = Q.Flags(s)
    Q.walk(s, Q.TO_S1, fl)
    walked = time.time() - fl.t0
    wake = fl.wait(13, 16)   # Squad7 2026-12-24: wait for the event (it can come a moment after the walk's last 0 s step)
    first = None
    life0 = None
    for _ in range(100):
        fl.pull()
        if fl.killed("uAk09") is not None:
            break
        if first is None and wake is not None:
            ak = s.units("--class", "uAk09", "--raw")
            if ak:
                life = ak[0].get("life")
                life0 = life0 or life
                if life is not None and life0 and life < life0:
                    first = round(time.time() - fl.t0 - wake, 1)
        s.sleep(0.25)
    dead = fl.killed("uAk09")
    sq = Q.squad(s)
    s.check("s1 woke the tutorial Akrid (13/16)", wake is not None)
    s.number("wake_event_after_walk", round(wake - walked, 2) if wake is not None else -1, " s")
    s.check("the squad killed it", dead is not None)
    if wake is None or dead is None:
        return
    shots = sum(m.get("shots", 0) for m in sq.get("members", []))
    skips = sum(m.get("fireSkips", 0) for m in sq.get("members", []))
    s.number("first_damage_after_wake", first if first is not None else -1, " s")
    s.number("dead_after_wake", round(dead - wake, 1), " s")
    s.number("squad_shots", shots)
    s.number("fire_calls_held_by_the_gun_cycle", skips)
    s.check("squad fire is held to LP1's 0.109 s gun cycle (fire calls held back > 0)", sq.get("fireCycle", 0) > 0.1 and skips > 0,
            fireCycle=sq.get("fireCycle"), skips=skips)
    s.check("first damage 4..8 s after the wake (LP1 5.9 s)", first is not None and 4.0 <= first <= 8.0, first=first)
    s.check("killed 8..20 s after the wake (LP1 9.8-19.0 s, 7 runs; Squad10 2026-11-29)", 8.0 <= dead - wake <= 20.0, dead=round(dead - wake, 1))
    ev = s.call("events", "since", str(seq), "--match", "text=*left its hold*", "--limit", "4000").get("events", [])
    picks = [e.get("text", "") for e in ev]
    if picks:   # it outlived its hold (LP1i 10.0 s): LP1's re-pick
        s.check("after its hold it goes for a squad member, not you (LP1i: a uHm41)", "a squad member" in picks[0], line=picks[0][:200])
    else:
        s.check("killed during its hold (no re-pick needed)", dead - wake < 12.0, dead=round(dead - wake, 1))
