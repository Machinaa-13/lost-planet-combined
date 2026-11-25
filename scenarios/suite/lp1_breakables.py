r"""Props2 2026-11-08 (Mirror's final audit #5): the "LP1 breakable" (src\lp1\lp1_break.cpp) and the LP1-only objects of
Missions 0 / 1 (work\lp1-port\lp1_doors.py PROPS / BREAK, lpc\<stage>\doors.txt).
s104: 5 uOm8200 canisters + 2 uOm8653 warehouse panels drawn; the panels take real machine-gun fire (shell units on
move line 0x2A crossing their box) and break at LP1's life 500 (SE OM_8653 + effect, hidden, no collision); LP1's
cliff rocks uOm862e fall on mission [4] bit 1 (12/1, the mirror into LP2's word) and break into uOm8634 pieces.
s223: 12 uOm8604 structures, 2 uOm8637 bridge pieces, the uOm863f hatch drawn; flag 13/24 collapses the bridges, 14/2
shatters the hatch, LP1's checkBreak zone breaks structure Om[3], a structure takes 100 life."""
import math
NAME = "LP1 breakables: s104 warehouse panels / rocks, s223 structures / bridges / hatch"
NEEDS = None
TAGS = ("lp1", "mission", "objects", "props2")
XFAIL = None


def objects(s):
    return s.ok("mission", "break").get("objects", [])


def obj(s, n):
    return next((o for o in objects(s) if o["n"] == n), {})


def aim(s, tgt, tries=60):
    """turn the camera (dev.turn / dev.turnY) until it looks at tgt; returns the yaw / pitch error in degrees"""
    e = ep = 99.0
    for _ in range(tries):
        c = s.ok("read", "camera")
        p, t = c["pos"], c["target"]
        e = (math.degrees(math.atan2(tgt[0] - p[0], tgt[2] - p[2])) - math.degrees(math.atan2(t[0] - p[0], t[2] - p[2])) + 180) % 360 - 180
        ep = math.degrees(math.atan2(tgt[1] - p[1], math.hypot(tgt[0] - p[0], tgt[2] - p[2]))) - \
            math.degrees(math.atan2(t[1] - p[1], math.hypot(t[0] - p[0], t[2] - p[2])))
        if abs(e) < 1.0 and abs(ep) < 1.5:
            break
        s.call("write", "dev.turn", max(-300, min(300, -e * 4.0)))
        s.call("write", "dev.turnY", max(-200, min(200, -ep * 4.0)))
        s.sleep(0.08)
    s.call("write", "dev.turn", 0)
    s.call("write", "dev.turnY", 0)
    return e, ep


def run(s):
    s.ok("cheat", "god", "on"); s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.ok("cheat", "notarget", "on"); s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.party(False); s.cleanups.append(lambda: s.party(True))
    s.cleanups.append(lambda: s.call("write", "dev.fire", 0))

    # ---------------------------------------------------------------- s104
    s.warp("lp1 104")
    s.wait_frames(30)
    os_ = objects(s)
    cans = [o for o in os_ if o["cls"] == "uOm8200" and o["drawn"]]
    panels = [o for o in os_ if o["cls"] == "uOm8653" and o.get("breakable") and o["drawn"]]
    s.check("s104: 5 uOm8200 canisters drawn (LP1-only, props)", len(cans) == 5, n=len(cans))
    s.check("s104: 2 uOm8653 panels drawn and breakable, LP1 life 500", len(panels) == 2 and all(o["life"] == 500 for o in panels),
            n=len(panels), life=[o.get("life") for o in panels])
    if panels:
        n = panels[0]["n"]
        d = next(x for x in s.ok("mission", "doors")["doors"] if x["n"] == n)
        m, pos = d["matrix"], d["pos"]
        tgt = [pos[0] + m[0] * -200 + m[4] * 300, pos[1] + m[5] * 300, pos[2] + m[2] * -200 + m[6] * 300]
        stand = [tgt[0] + m[8] * 900, pos[1] + 20, tgt[2] + m[10] * 900]
        s.teleport(*stand, settle=1.5)
        s.ok("give", "uWp30")
        s.sleep(1.0)
        err = aim(s, tgt)
        s.number("aim_error_deg", round(max(abs(err[0]), abs(err[1])), 2))
        s.ok("write", "dev.fire", 1)
        s.sleep(2.0)
        s.ok("write", "dev.fire", 0)
        s.sleep(0.5)
        o = obj(s, n)
        s.number("mg_bullets_on_panel", o.get("bullets", 0))
        s.check("s104: machine-gun bullets hit the panel (shells crossing its box)", o.get("bullets", 0) >= 5,
                bullets=o.get("bullets"), life=o.get("life"))
        seq = s.event_seq()
        s.ok("mission", "break", n, "hit", 500)
        ev = s.wait_event("lp1_log", since=seq, timeout=5, text="*door %d (uOm8653) BROKEN*" % n)
        s.check("s104: panel breaks at life 0 (SE + effect)", ev.get("ok") and "played" in ev.get("event", {}).get("text", ""),
                text=ev.get("event", {}).get("text", "")[:200])
        s.wait_frames(10)
        d = next(x for x in s.ok("mission", "doors")["doors"] if x["n"] == n)
        # Crumble 2026-11-24: with LP1's break sequence (lp1_crumble) the panel falls and lies ~7 s before it goes
        falling = any(p["n"] == n for p in s.ok("mission", "crumble").get("playing", []))
        s.check("s104: broken panel hidden or falling (lp1_crumble), no collision (doorway free)", (not d["drawn"] or falling) and not d["blocking"], state=d["state"], falling=falling)
        s.ok("mission", "break", n, "reset")
        s.wait_frames(10)
        d = next(x for x in s.ok("mission", "doors")["doors"] if x["n"] == n)
        s.check("s104: reset puts the panel back", d["drawn"] and d["blocking"])
    rocks0 = len([u for u in s.units("--class", "uOm862e", "--limit", "0") if u["class"] == "uOm862e"])
    s.ok("mission", "flag", 12, 1, 1)
    s.sleep(4.0)
    us = s.units("--class", "uOm862e", "--limit", "0")
    rocks1 = len([u for u in us if u["class"] == "uOm862e"])
    pieces = len([u for u in us if u["class"] == "uOm8634"])
    s.number("s104_rocks_before_after", "%d -> %d" % (rocks0, rocks1))
    s.number("s104_rock_pieces", pieces)
    s.check("s104: LP1 12/1 drops the 7 cliff rocks uOm862e into uOm8634 pieces (LP2's own break)", rocks0 - rocks1 == 7 and pieces > 0,
            before=rocks0, after=rocks1, pieces=pieces)

    # ---------------------------------------------------------------- s223
    s.warp("lp1 223")
    s.call("mission", "demo", "skip")
    s.sleep(1.0)
    s.call("mission", "demo", "skip")
    s.wait_frames(30)
    os_ = objects(s)
    cnt = lambda c: len([o for o in os_ if o["cls"] == c and o["drawn"] and o.get("breakable")])
    s.check("s223: 12 uOm8604 structures, 2 uOm8637 bridges, 1 uOm863f hatch drawn as LP1 breakables",
            (cnt("uOm8604"), cnt("uOm8637"), cnt("uOm863f")) == (12, 2, 1),
            got=(cnt("uOm8604"), cnt("uOm8637"), cnt("uOm863f")))
    s.ok("mission", "flag", 13, 1, 1)
    s.wait_frames(10)
    g50 = [o for o in objects(s) if o["cls"] == "uOm8604" and o.get("group") == 50]
    s.check("s223: 13/1 (Green Eye's arrival) collapses the 2 group-50 structures (as in LP1's run)",
            len(g50) == 2 and all(o.get("broken") for o in g50), got=[(o["n"], o.get("broken")) for o in g50])
    seq = s.event_seq()
    s.ok("mission", "flag", 13, 24, 1)
    s.ok("mission", "flag", 14, 2, 1)
    s.wait_frames(10)
    os_ = objects(s)
    br = lambda c: [o for o in os_ if o["cls"] == c and o.get("broken")]
    s.check("s223: [5] 0x80 (13/24) collapses both uOm8637 bridges", len(br("uOm8637")) == 2, n=len(br("uOm8637")))
    s.check("s223: [6] 0x20000000 (14/2) shatters the uOm863f hatch", len(br("uOm863f")) == 1)
    s.teleport(11450, 80, -59900, settle=1.0)
    z = next((o for o in objects(s) if o["cls"] == "uOm8604" and o.get("breakzone")), {})
    s.check("s223: LP1's checkBreak zone (x 11300..11600, z -60000..-59800) breaks structure Om[3]", z.get("broken") is True, n=z.get("n"))
    other = next((o for o in objects(s) if o["cls"] == "uOm8604" and not o.get("broken")), None)
    if other:
        s.ok("mission", "break", other["n"], "hit", 100)
        s.wait_frames(5)
        s.check("s223: a structure breaks at LP1's life 100", obj(s, other["n"]).get("broken") is True, n=other["n"])
