"""Drops 2026-11-26 (parity s223-OB13; VsModel 2026-11-25 wrote the LP1 half): what a dead squad soldier leaves, by the
host rule [Rules] SquadDrops (lp1_squaddrop.cpp; Chris 2026-11-26: a modifier, default On).
- LP1 (LP1's rule; game\\LP1i: body + uWp01 / uWp08 / uWp00 removed together 2.27 s after the death, no pickup): his
  weapons are removed at 2.27 s with the body, nothing lies at his place.
- On (default): when he dies his MG (uWp30) and grenades (uWp08, swapped for LP2's uWp15) are dropped with LP2's
  dropWeapon: pickups on the WEAPON line (0x26 = 38) by the body, no owner; the body is gone at ~2.3 s; the pickups
  are still there 6 s later, and LP2 offers the grenade pickup (mpBtnActWep) once you have thrown one of yours.
Kills two group-50 walkway members (life 0), the first with LP1, the next with On, and watches 6 s each."""
NAME = "s223 squad body drops: On = MG + grenade pickups by the body; LP1 = gone at 2.27 s"
NEEDS = None
TAGS = ("lp1", "s223", "squad", "vsmodel", "squaddrops")
XFAIL = None

import math
import os
import sys
import time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _squad3 as Q  # noqa: E402

GRENADES = ("uWp08", "uWp15", "uWp16", "uWp17", "uWp18", "uWp19")


def kill_and_watch(s, u, secs=6.0):
    P = u["pos"]
    seq = s.event_seq()
    s.ok("write", "unit:%s.mLife" % u["ref"], 0, unsafe=True)
    s.sleep(secs)
    ev = s.events(seq, "unit_killed,unit_removed,unit_spawned,lp1_log")
    killed = [e for e in ev if e.get("kind") == "unit_killed" and e.get("class") == "uHm41"
              and math.dist(e.get("pos") or P, P) < 600]
    tk = killed[0]["t"] if killed else None

    def near(e, r=600):   # other units come and go at the stage start too (anchors, a restart's members); a carried
        q = e.get("pos") or (0, 0, 0)   # weapon has no position of its own (0, 0, 0)
        return (q == [0, 0, 0] or tuple(q) == (0, 0, 0) or math.dist(q, P) < r) and (tk is None or e.get("t", 0) >= tk)
    lines = [e.get("text") for e in ev if "squaddrop:" in (e.get("text") or "")]
    if os.environ.get("VSMODEL_DEBUG"):
        for e in ev:
            if e.get("kind") != "lp1_log" or "squaddrop" in (e.get("text") or ""):
                print("   ev", e.get("t"), e.get("kind"), e.get("class"), e.get("pos"), (e.get("text") or "")[:80])
    return P, ev, tk, near, lines


def body_gone(s, tag, ev, tk, near):
    body = [e for e in ev if e.get("kind") == "unit_removed" and e.get("class") == "uHm41" and near(e)]
    s.check("%s: the body is gone" % tag, bool(body), body=[(e.get("t"), e.get("class")) for e in body])
    if tk is not None and body:
        dt = body[0]["t"] - tk
        s.number("%s_body_gone_s" % tag, dt, " s")
        s.check("%s: body gone at ~2.27 s (+-0.4)" % tag, abs(dt - 2.27) < 0.4, dt=round(dt, 2))


def pick(s, avoid=None):
    hm = [u for u in s.units("--class", "uHm41", "--fields", "mAreaGroup") if u["pos"][1] > 1000 and u.get("life", 0) > 0
          and (avoid is None or u["ref"] != avoid)]
    g50 = [u for u in hm if (u.get("fields") or {}).get("mAreaGroup") == 50]   # awake from the start
    return sorted(g50 or hm, key=lambda u: -u["pos"][0])


def rule(s, value, want):
    s.ini("Rules.SquadDrops", value)
    s.sleep(0.8)   # the rule is polled every 0.5 s
    try:
        got = s.read("lp1.squaddrops")
        s.check("lp1.squaddrops reads %d (%s)" % (want, value), got == want, got=got)
    except Exception as e:  # noqa
        s.check("lp1.squaddrops reads", False, error=str(e))


def run(s):
    Q.start(s)
    hm = pick(s)
    s.check("two squad members on the walkway", len(hm) >= 2, count=len(hm))
    if len(hm) < 2:
        return

    # ---- LP1 (LP1's rule): weapons gone with the body at 2.27 s, no pickup (first, so it leaves nothing for On)
    rule(s, "LP1", 0)
    u = hm[0]
    P, ev, tk, near, lines = kill_and_watch(s, u)
    gone = [e for e in ev if e.get("kind") == "unit_removed" and (e.get("class") or "").startswith("uWp") and near(e)]
    s.check("LP1: its weapons were removed", len(gone) >= 2, removed=[e.get("class") for e in gone], log=lines)
    if tk is not None and gone:
        dt = gone[0]["t"] - tk
        s.number("weapons_gone_s", dt, " s")
        s.check("LP1: at LP1's 2.27 s (+-0.4)", abs(dt - 2.27) < 0.4, dt=round(dt, 2))
    body_gone(s, "LP1", ev, tk, near)
    spawned = [e for e in ev if e.get("kind") == "unit_spawned" and (e.get("class") or "").startswith("uWp")
               and math.dist(e.get("pos") or (0, 0, 0), P) < 1500]
    s.check("LP1: no weapon pickup appeared near the body", not spawned, spawned=[e.get("class") for e in spawned])
    left = [w for w in s.units("--class", "uWp*") if math.dist(w["pos"], P) < 300 and w["pos"][1] < P[1] + 60]
    s.check("LP1: nothing lies at the body's place", not left, left=[(w["class"], w["pos"]) for w in left])

    # ---- On (the default): his MG + grenades as pickups by the body
    rule(s, "On", 1)
    live = pick(s, avoid=u["ref"])
    if not live:
        s.check("On: another walkway member to kill", False)
        return
    u2 = max(live, key=lambda x: x["pos"][2])   # the north one: you can walk up to where his weapons fall
    P2, ev2, tk2, near2, lines2 = kill_and_watch(s, u2)
    s.check("On: the drop was logged", any("dropped as pickups" in (t or "") for t in lines2), log=lines2)
    picks = [w for w in s.units("--class", "uWp*", "--fields", "mpParent")
             if w.get("line") == 38 and not (w.get("fields") or {}).get("mpParent") and math.dist(w["pos"], P2) < 300]
    cls = sorted(w["class"] for w in picks)
    s.check("On: an MG pickup (uWp30) lies by the body", "uWp30" in cls, pickups=[(w["class"], w["pos"]) for w in picks])
    s.check("On: a grenade pickup lies by the body", any(c in GRENADES for c in cls), pickups=cls)
    s.check("On: the pickups were not removed with the body", not [e for e in ev2 if e.get("kind") == "unit_removed"
                                                                   and e.get("ref") in [w["ref"] for w in picks]])
    body_gone(s, "On", ev2, tk2, near2)
    # LP2 offers the grenade pickup (uFighter mpBtnActWep +0x1FA8 = it) once you have thrown one of yours, from where
    # you can stand next to it (the walkway's south edge, where the members stand, is not walkable for you). The MG:
    # LP2 never offers an MG pickup on LP1 stages while you carry one (aArea_1_08's rule, 0x00C7ACC0); not checked.
    g = [w for w in picks if w["class"] in GRENADES]
    if g:
        s.call("cheat", "god", "on")
        s.cleanups.append(lambda: s.call("cheat", "god", "off"))
        s.teleport(P2[0], P2[1] + 5, P2[2] + 700, settle=1.0)
        s.write("dev.fire", 2)
        s.sleep(1.5)
        s.write("dev.fire", 0)
        s.sleep(2.5)
        addr = {w["ref"]: w.get("addr") for w in s.call("units", "--class", g[0]["class"], "--raw").get("units", [])}
        want = int(addr.get(g[0]["ref"]) or "0", 16)
        x, y, z = g[0]["pos"]
        tgt, stood = [], []
        for dx, dz in ((60, 0), (0, 60), (-60, 0), (40, 40), (-40, 40), (0, 0)):
            s.teleport(x + dx, P2[1] + 5, z + dz, settle=1.0)
            q = s.pos()
            stood.append((round(q[0]), round(q[2]), round(math.dist(q, g[0]["pos"]))))
            tgt += [s.read("@player+0x1FA8:u32") for _ in range(2)]
            if want and want in tgt:
                break
        s.check("On: LP2 offers the %s pickup (after a throw)" % g[0]["class"], want != 0 and want in tgt,
                target=sorted(set(hex(t or 0) for t in tgt)), pickup=hex(want), stood=stood)
