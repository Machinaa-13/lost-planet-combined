r"""Squad7 2026-11-28: no squad fallback teleports under an LP1 cut-scene. lp1_demo.cpp freezes the gameplay lines under a
demo (LP1 stops the world under its demos too), so a member on a scripted run made no progress, counted as stuck, and
the out-of-view fallback put it at its goal: 3-5 FALLBACK lines per run during d22x01 (Squad6 / Retour, on main too);
LP1 moves nobody that way. Now the squad driver waits while a demo plays ([LP1Test] SquadDemoWait=1). Here: the squad
leader and members get a long run, d22x01 plays over it (door 'mission demo play'), then the runs go on."""
NAME = "s223 squad: no fallback teleports while an LP1 cut-scene (d22x01) plays over their runs"
NEEDS = None
TAGS = ("lp1", "s223", "squad7", "demowait")
XFAIL = None

import math
import os
import sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _squad3 as Q  # noqa: E402


def run(s):
    Q.start(s)
    s.ok("mission", "squad", "mode", "all", "hold")
    sq = Q.squad(s)
    fb0 = sq.get("fallbacks", 0)
    s.ok("mission", "squad", "move", "#0", "11500", "71", "-54939")   # the leader's 13/1 run goal (npc_move[0x20]), far away
    s.sleep(0.5)
    p0 = [m for m in Q.squad(s)["members"] if m["id"] == 0][0]["pos"]
    r = s.call("mission", "demo", "play", "d22x01")
    s.check("d22x01 started", r.get("ok", False), r=str(r)[:200])
    played = 0
    for _ in range(120):
        d = s.call("mission", "demo")
        if d.get("state") in ("playing", "fade out", "fade in", "ending"):
            played += 1
        elif played and d.get("state") in (None, "idle"):
            break
        s.sleep(0.5)
    sq = Q.squad(s)
    lead = [m for m in sq["members"] if m["id"] == 0][0]
    s.number("fallbacks_during_demo", sq.get("fallbacks", 0) - fb0)
    s.check("no fallback teleports while the demo played (LP1: none)", sq.get("fallbacks", 0) == fb0, fallbacks=sq.get("fallbacks"))
    s.check("the squad driver waited (cut-scene over line)", any("cut-scene over" in e for e in sq.get("events", [])),
            events=sq.get("events", [])[-4:])
    s.check("the leader didn't jump to his goal under the demo", math.dist(lead["pos"], (11500, 71, -54939)) > 1000, pos=lead["pos"], before=p0)
    s.sleep(3.0)
    lead2 = [m for m in Q.squad(s)["members"] if m["id"] == 0][0]
    s.check("after the demo the leader's run goes on (moved > 3 m in 3 s)", math.dist(lead2["pos"], lead["pos"]) > 300, a=lead["pos"], b=lead2["pos"])
