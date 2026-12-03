r"""Squad8 2026-11-28: Chris's Mission 0 notes (11-28), s223's start.
1. The squad holds only its MG: LP2 drew the squad's LP1 grenade uWp08 in the left hand next to it ("holding the gun but
   also another object"); idle members aimed wherever LP2's soldier brain swept ("looking in random directions").
2. / 4. The leader grapples from where LP1's does: his (2, 0) spot npc_move[1], the wire through the walkway rail's
   broken gap (z -48707 .. -48357), not a run to a generated spot 4.9 m south-west (z -48732, over a rail post).
5. The leader stands at that spot when gameplay starts (LP1: t = 0 at 17133 70 -48420, act (2, 0)); ours ran 13 m
   toward you from his ObjSet spot with a nav jump step on the way ("jumps randomly when you start").
2b. Your AI partners (Lp1Partners On) all get up the walkway after you: a partner whose pull stalls under the slab
   climbs over (LP2w: one partner fell back up to 4 times).
"""
NAME = "s223 squad: MG only in hand, idle aim ahead, leader at his grapple foot, LP1's grapple point, partners up"
NEEDS = None
TAGS = ("lp1", "s223", "squad8")
XFAIL = None

import math
import os
import sys
import time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _squad3 as Q  # noqa: E402

FOOT = (17148.0, 71.0, -48424.0)     # npc_move[1]: LP1's leader at t = 0 (17133 70 -48420)
H2 = (17855.0, 40.0, -49192.0)       # zone h2: his cue to grapple
WALKWAY = (16300.0, 960.0, -48900.0)
START_FLOOR = (16900.0, 75.0, -48960.0)


def logged(s, seq, text):
    """lp1_log lines since seq containing text (filtered in the DLL: a stage load writes hundreds of lines)"""
    r = s.call("events", "since", seq, "--kind", "lp1_log", "--match", "text=*%s*" % text, "--limit", "4000")
    return [e.get("text", "") for e in r.get("events", [])]


def member(s, i):
    return [m for m in Q.squad(s)["members"] if m["id"] == i][0]


def run(s):
    seq0 = s.event_seq()
    Q.start(s)
    # 5: the leader at his (2, 0) spot when gameplay starts, no jump on the way
    lead = member(s, 0)
    s.number("leader_from_foot_cm", math.dist(lead["pos"], FOOT))
    s.check("the leader stands at his grapple foot at the start (LP1: npc_move[1])", math.dist(lead["pos"], FOOT) < 150,
            pos=lead["pos"])
    s.check("he was put there at his wake (LeaderStartAtFoot)", bool(logged(s, seq0, "warp to 17148 71 -48424")))
    sq = Q.squad(s)
    s.check("no squad jump at the start", sq.get("jumps", 0) == 0, jumps=sq.get("jumps"))
    # 1: grenades not drawn; idle members aim ahead of their body (one aim point each over 4 s)
    s.check("the squad's uWp08 grenades aren't drawn in the hand", bool(logged(s, seq0, "grenade(s) not drawn")))
    s.sleep(2.0)
    ahead, total = 0, 0
    for _ in range(8):
        for m in Q.squad(s)["members"]:
            # Squad12 2026-12-02: members 1 / 2 stand in LP1's (2, 0x10) idle motion now (brain paused, no aim layer):
            # the idle-aim rule is for members whose brain runs (act mode != 2)
            if m["id"] in (1, 2, 3) and m.get("unit") and not str(m.get("actNo", "")).endswith("02"):
                v = s.read("@0x%s+0x1600:vec3" % m["unit"]) or [0, 0, 0]
                y = math.radians(m["yaw"])
                want = (m["pos"][0] + 1000 * math.sin(y), m["pos"][2] + 1000 * math.cos(y))
                total += 1
                ahead += math.hypot(v[0] - want[0], v[2] - want[1]) < 150
        s.sleep(0.5)
    s.number("idle_aim_ahead_share", round(ahead / max(total, 1), 2))
    s.check("idle members aim ahead of their body (LP2's brain swept 20-30 deg each way)", total and ahead >= total - 1,
            ahead=ahead, total=total)
    # 2 / 4: LP1's grapple point
    seq = s.event_seq()
    s.ok("teleport", *[str(int(v)) for v in H2])
    zs, top, t0 = [], -1e9, time.time()
    while time.time() - t0 < 12:
        p = member(s, 0)["pos"]
        if p[1] > 300:
            zs.append(p[2])
        top = max(top, p[1])
        if abs(p[1] - 941) < 15 and len(zs) > 3 and not member(s, 0).get("anchoring"):
            break
        s.sleep(0.2)
    s.check("the leader fires the wire from where he stands (LP1 ACT 0x2500)", bool(logged(s, seq, "fires the wire from here")))
    s.check("he goes up through the rail's gap (z -48707 .. -48357)", zs and all(-48707 < z < -48357 for z in zs),
            zs=[int(z) for z in zs][:8])
    p = member(s, 0)["pos"]
    s.check("he stands on the walkway (y ~941)", abs(p[1] - 941) < 20, pos=p)
    # 2b: partners (only with [Rules] Lp1Partners On: the smoke copies have none)
    s.party(True)
    s.sleep(1.0)
    pr = s.call("read", "party").get("party", [])
    partners = [x for x in pr if not x.get("you")]
    if not partners:
        s.number("partners", 0)   # no AI partners in this copy ([Rules] Lp1Partners Off): partner part skipped
        return
    ups = 0
    for rnd in range(2):
        s.ok("teleport", *[str(int(v)) for v in START_FLOOR])
        s.sleep(9.0)
        s.ok("teleport", *[str(int(v)) for v in WALKWAY])
        t0 = time.time()
        while time.time() - t0 < 25:
            pr = [x for x in s.call("read", "party").get("party", []) if not x.get("you")]
            if pr and all(x["pos"][1] > 900 for x in pr):
                ups += 1
                break
            s.sleep(0.5)
    s.number("partner_rounds_all_up", ups)
    s.check("all partners up the walkway after you, both rounds", ups == 2, ups=ups)
