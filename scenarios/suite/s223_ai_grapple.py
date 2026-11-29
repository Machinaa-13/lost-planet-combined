"""Squad2 2026-11-08 (Chris: "the AI has to figure out how to grapple in Mission 0 (s223)"): in s223 your AI partners
follow you up the tutorial's grapple spot (the walkway 8.7 m above the start floor) with LP2's own grapple, through
the anchor links lp1_grapple.py adds to the nav mesh, and come back down after you; the squad leader's LP1 run to the
walkway goes through the same spot (foot -> wire to the rim -> on the ledge -> on to his goal). No teleports.

Needs the grapple nav mesh in the copy (python work\\lp1-port\\lp1_grapple.py s223 --root game\\<copy>) and a build with
src\\lp1\\lp1_grapple.cpp. Door reads: `read party`, `mission grapple` (LP2's aims, partner wire events),
`mission squad` (members, events).

Squad3 2026-11-24: LP2's AI partners are off on LP1 stages by default now (Flow's rule, [Rules] Lp1Partners), so
parts 2-4 use the squad instead: members #1..#3 (group 50) in Follow mode go up the same grapple spot after you
(lp1_squad.cpp: spot foot -> LP2's anchor -> rim) and back down. LP2's own partner aim count is only recorded."""
import math
import time

NAME = "s223: partners and the squad grapple up where you do"
NEEDS = "lp1 223"
TAGS = ("lp1", "ai", "grapple")
XFAIL = None

FLOOR = (16760.0, 75.0, -48960.0)      # the start floor, 3.4 m out from spot 14 / 15's foot
WALKWAY = (16300.0, 960.0, -48900.0)   # on the walkway above (spots 14 / 15 land at x 16358)
BACK = (17600.0, 10.0, -49300.0)       # back on the start floor, 12 m on
H2 = (17855.0, 60.0, -49192.0)         # zone h2: LP1's leader script runs him to the walkway (16240, 963, -48377)


FOLLOWERS = (1, 2, 3)   # Squad3 2026-11-24: squad members (group 50) stand in for the partners


def partners(s):
    return [m for m in s.ok("mission", "squad").get("members", []) if m.get("id") in FOLLOWERS and m.get("present")]


def track(s, seconds, done, every=0.25):
    """Sample the partners until done(rows) or the time is up. Returns (seconds taken or None, max jump per sample)."""
    t0 = time.time()
    last, jump = None, 0.0
    while time.time() - t0 < seconds:
        rows = partners(s)
        if last and len(last) == len(rows):
            for a, b in zip(last, rows):
                jump = max(jump, math.dist(a["pos"], b["pos"]))
        last = rows
        if done(rows):
            return time.time() - t0, jump, rows
        s.sleep(every)
    return None, jump, last


def skip_demos(s):
    for _ in range(3):
        d = s.call("mission", "demo")
        if d.get("state") != "playing":
            break
        s.call("mission", "demo", "skip")
        s.sleep(2.0)


def run(s):
    skip_demos(s)
    g0 = s.ok("mission", "grapple")
    s.check("grapple nav mesh loaded (spots)", len(g0.get("spots", [])) >= 2, spots=len(g0.get("spots", [])))
    aims0, ups0 = g0.get("aims", 0), g0.get("partnerUps", 0)

    # 1. the squad leader: LP1's script runs him to the walkway when you enter h2
    sq = s.ok("mission", "squad")
    lead = next((m for m in sq.get("members", []) if m.get("id") == 0), None)
    s.check("squad leader on the start floor (fresh stage)", bool(lead) and lead["pos"][1] < 300, leader=lead and lead.get("pos"))
    s.teleport(*H2, settle=0.2)
    t0 = time.time()
    up = None
    ev = []
    while time.time() - t0 < 20:
        sq = s.ok("mission", "squad")
        lead = next(m for m in sq.get("members", []) if m.get("id") == 0)
        ev += [e for e in sq.get("events", []) if e not in ev]
        if lead["pos"][1] > 850:   # Gait 2026-11-08: on the walkway (he walks on from there, LP1's act 0x7800)
            up = time.time() - t0
            break
        s.sleep(0.25)
    s.sleep(1.0)
    ev += [e for e in s.ok("mission", "squad").get("events", []) if e not in ev]
    s.number("leader_up_s", up if up is not None else -1, " s")
    s.check("leader reached the walkway", up is not None, pos=lead.get("pos"))
    # Squad8 2026-11-28: LP1 fires the wire from where the leader stands (his (2, 0) spot), not from a generated spot
    s.check("leader fired LP1's wire (from where he stands, or via a grapple spot)",
            any("fires the wire from where it stands" in e or "at grapple spot" in e for e in ev))
    s.check("leader grappled (no teleport fallback)", any("grappled up" in e for e in ev) and
            not any("instead" in e or "stuck" in e for e in ev), last=ev[-4:])
    # Gait 2026-11-08: real LP1 (game\LP1s) walks him on after the climb, down the walkway and up the ramp to his
    # spot above the door lock (16707 1226 -50115), where h3 finds him; ours does that now (lp1_events.cpp)
    t1 = time.time()
    while time.time() - t1 < 15:
        lead = next(m for m in s.ok("mission", "squad").get("members", []) if m.get("id") == 0)
        if math.dist(lead["pos"], (16707, 1226, -50115)) < 250:
            break
        s.sleep(0.5)
    s.check("leader walked on to his LP1 spot above the lock", math.dist(lead["pos"], (16707, 1226, -50115)) < 250, pos=lead["pos"])

    # 2. partners gather on the start floor (Squad3 2026-11-24: the squad members, put there, then following you)
    s.teleport(*FLOOR, settle=1.0)
    for k, i in enumerate(FOLLOWERS):
        s.ok("mission", "squad", "tp", "#%d" % i, "%.0f" % (FLOOR[0] + 150 * (k - 1)), "%.0f" % FLOOR[1], "%.0f" % (FLOOR[2] - 300), "0")
    for i in FOLLOWERS:
        s.ok("mission", "squad", "mode", "#%d" % i, "follow")
    s.cleanups.append(lambda: [s.call("mission", "squad", "mode", "#%d" % i, "hold") for i in FOLLOWERS])
    ev0 = list(s.ok("mission", "squad").get("events", []))
    t, _, rows = track(s, 15, lambda r: r and all(m["pos"][1] < 300 and math.dist(m["pos"], FLOOR) < 1200 for m in r))
    s.check("partners with you on the start floor", t is not None, partners=len(rows or []))

    # 3. you go up (as if you had grappled): they follow up the wire
    s.teleport(*WALKWAY, settle=0.2)
    t_up, jump_up, rows = track(s, 20, lambda r: r and all(m["pos"][1] > 920 for m in r))   # walkway y 941
    s.number("partners_up_s", t_up if t_up is not None else -1, " s")
    s.check("all partners up on the walkway", t_up is not None, heights=[round(m["pos"][1]) for m in rows or []])
    # Squad3 2026-11-24: the squad's wire reels a member up 8.7 m in ~0.5 s (largest step per sample ~8 m): the events
    # below say whether anything was put somewhere; the step is recorded
    s.number("largest_step_up", jump_up, " cm")
    s.sleep(3.0)
    g1 = s.ok("mission", "grapple")
    s.number("lp2_partner_aims", g1.get("aims", 0) - aims0)   # Squad3: LP2 partners are off on LP1 stages now
    ev1 = [e for e in s.ok("mission", "squad").get("events", []) if e not in ev0]
    ups = [e for e in ev1 if "grappled up" in e and any(("#%d " % i) in e for i in FOLLOWERS)]
    s.check("partners came up on the wire (squad members' own grapples)", len(ups) >= len(rows or []),
            ups=len(ups), partners=len(rows or []), last=ev1[-3:])
    s.check("no fallback teleport on the way up", not any("FALLBACK" in e or "catch-up" in e for e in ev1), last=ev1[-3:])
    rows = partners(s)
    s.check("none stuck on a hand-rail top (y 1070)", all(abs(m["pos"][1] - 1070) > 40 for m in rows),
            heights=[round(m["pos"][1]) for m in rows])

    # 4. you go back down: they follow (one-way drop joins / the link walked down)
    s.teleport(*BACK, settle=0.2)
    t_dn, jump_dn, rows = track(s, 25, lambda r: r and all(m["pos"][1] < 300 for m in r))
    s.number("partners_down_s", t_dn if t_dn is not None else -1, " s")
    s.check("all partners back down", t_dn is not None, heights=[round(m["pos"][1]) for m in rows or []])
