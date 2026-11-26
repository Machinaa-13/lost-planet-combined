"""VsModel 2026-11-25 (parity s223-OB13): a dead squad soldier leaves nothing behind, like LP1.
LP1 (game\\LP1i, lp1door kill on two group-50 uHm41): body + uWp01 / uWp08 / uWp00 removed together 2.27 s after the
death, no pickup. Ours (lp1_squaddrop.cpp, [LP1Test] SquadBodyDrops=0): at 2.27 s the member's weapons are removed and
its body goes; LP2's uWp30 / uWp15 pickups never appear. The test kills one walkway member (life 0) and watches 6 s."""
NAME = "s223 squad body drops: body and weapons gone at 2.27 s, no pickups (LP1)"
NEEDS = None
TAGS = ("lp1", "s223", "squad", "vsmodel")
XFAIL = None

import math
import os
import sys
import time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _squad3 as Q  # noqa: E402


def run(s):
    Q.start(s)
    hm = [u for u in s.units("--class", "uHm41") if u["pos"][1] > 1000]
    s.check("a squad member on the walkway", bool(hm), count=len(hm))
    if not hm:
        return
    u = hm[0]
    P = u["pos"]
    seq = s.event_seq()
    s.ok("write", "unit:%s.mLife" % u["ref"], 0, unsafe=True)
    t0 = time.time()
    s.sleep(6.0)
    ev = s.events(seq, "unit_killed,unit_removed,unit_spawned,lp1_log")
    killed = [e for e in ev if e.get("kind") == "unit_killed" and e.get("class") == "uHm41"
              and math.dist(e.get("pos") or P, P) < 600]
    tk = killed[0]["t"] if killed else None
    def near(e, r=600):   # other units come and go at the stage start too (anchors, a restart's members); a carried
        q = e.get("pos") or (0, 0, 0)   # weapon has no position of its own (0, 0, 0)
        return (q == [0, 0, 0] or tuple(q) == (0, 0, 0) or math.dist(q, P) < r) and (tk is None or e.get("t", 0) >= tk)
    gone = [e for e in ev if e.get("kind") == "unit_removed" and (e.get("class") or "").startswith("uWp") and near(e)]
    body = [e for e in ev if e.get("kind") == "unit_removed" and e.get("class") == "uHm41" and near(e)]
    spawned = [e for e in ev if e.get("kind") == "unit_spawned" and (e.get("class") or "").startswith("uWp")
               and math.dist(e.get("pos") or (0, 0, 0), P) < 1500]
    lines = [e.get("text") for e in ev if "squaddrop:" in (e.get("text") or "")]
    if os.environ.get("VSMODEL_DEBUG"):
        for e in ev:
            if e.get("kind") != "lp1_log" or "squaddrop" in (e.get("text") or ""):
                print("   ev", e.get("t"), e.get("kind"), e.get("class"), e.get("pos"), (e.get("text") or "")[:60])
    s.check("its weapons were removed", len(gone) >= 2, removed=[e.get("class") for e in gone], log=lines)
    if tk is not None and gone:
        dt = gone[0]["t"] - tk
        s.number("weapons_gone_s", dt, " s")
        s.check("at LP1's 2.27 s (+-0.4)", abs(dt - 2.27) < 0.4, dt=round(dt, 2))
    s.check("the body is gone too", bool(body), body=[(e.get("t"), e.get("class")) for e in body])
    s.check("no weapon pickup appeared near the body", not spawned, spawned=[e.get("class") for e in spawned])
    left = [w for w in s.units("--class", "uWp*") if math.dist(w["pos"], P) < 300 and w["pos"][1] < P[1] + 60]
    s.check("nothing lies at the body's place", not left, left=[(w["class"], w["pos"]) for w in left])
