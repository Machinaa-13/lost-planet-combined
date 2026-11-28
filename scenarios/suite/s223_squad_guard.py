r"""Tough4 2026-11-26 (Retour item 3: Green Eye's first lunge killed 3-5 squad soldiers and the leader in ours, LP1 none).
LP1 uHm41's damage filter (slot 146, 0x0082ABB0): a squad uHm41 (team 2) takes 0 damage while 13/10 is clear (13/10 =
mission [5] 0x200000, set when group 100 wakes; after it LP1's group 100 kills 2 soldiers). LP1h with the squad
pinned where ours' soldiers died (work\scratch\tough4\lp1_squad_lunge_a.json): the 3 uHm41 got the contact hits with
damage 0; the leader uHm04 (uHuman's filter) died there, but in LP1's own flow he stands ~4 m farther away
(lp1 tour snaps, cmp_lunge) - squad positioning, not damage.
Ours (lp1_tough.cpp SquadGuarded, lp1_odds skips its lethal hit then): fresh s223, a squad uHm41 pinned at
(15190, 56, -56359), group 10's lunge (13/1 + s0), you far away with god: before 13/10 every hit on it takes 0; with
13/10 set the guard is off (no guarded hit). Each trial is a fresh s223 (warp fresh=True: Flow4's mission start)."""
# Tough4 2026-11-26
NAME = "Squad soldiers can't be hurt before 13/10 (LP1 uHm41 rule): the first lunge spares them"
NEEDS = None
TAGS = ("lp1", "mission", "s223", "ak10", "tough", "squadguard")
XFAIL = None

SPOT = (15190, 56, -56359)


def skip_demos(s, secs=8.0):
    t = 0.0
    while t < secs:
        if s.call("mission", "demo").get("state") == "playing":
            s.call("mission", "demo", "skip")
            s.sleep(1.5)
            t += 1.5
        else:
            s.sleep(0.5)
            t += 0.5


def trial(s, set1310):
    s.warp("lp1 223", fresh=True)   # a mission start: an earlier scenario may leave s223 at a late checkpoint (13/10 set)
    skip_demos(s)
    s.ok("cheat", "god", "on")
    s.ok("cheat", "notarget", "off")
    sold = None
    for _ in range(20):
        us = [u for u in s.call("units", "--class", "uHm41", "--raw").get("units", []) if (u.get("life") or 0) > 0]
        if us:
            sold = us[0]
            break
        s.sleep(0.5)
    if not sold:
        return None, None, 0
    if set1310:
        s.ok("mission", "flag", "13", "10", "1")
    s.ok("mission", "tough", "pin", sold["addr"], *SPOT)
    g0 = s.call("mission", "tough").get("squad_guarded") or 0
    nxt = s.call("mission", "tough", "dmglog", "on").get("next", 0)
    s.ok("teleport", 19497, 4, -49331)
    s.sleep(0.5)
    s.ok("mission", "flag", "13", "1", "1")
    s.call("mission", "fire", "s0")
    # 3 s: group 10's lunge and its contact (its d22x01 is left to play: skipping it at once ends the event, sets
    # 13/10 and wakes group 100 on the same spot, whose contact may then kill the pinned soldier, as LP1 allows)
    s.sleep(3.0)
    hits = [d for d in s.call("mission", "tough", "dmg", "since", nxt).get("calls", [])
            if d.get("unit", "").lower() == sold["addr"].lower() and "uAk20" in str(d.get("att", ""))]
    guarded = [d for d in hits if str(d.get("rule", "")).startswith("squad guard")]
    s.number("guarded_hits_%d" % int(set1310), len(guarded))
    s.number("guarded_hits_lost_%d" % int(set1310), round(sum(max(0.0, d.get("drop") or 0) for d in guarded), 2))
    life = [u.get("life") for u in s.call("units", "--class", "uHm41", "--raw", "--dead").get("units", []) if u["addr"] == sold["addr"]]
    g1 = s.call("mission", "tough").get("squad_guarded") or 0
    s.call("mission", "tough", "pin", "off")
    s.call("mission", "tough", "dmglog", "off")
    skip_demos(s, 4.0)
    return len(hits), (life[0] if life else 0), guarded


def run(s):
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.cleanups.append(lambda: s.call("mission", "tough", "pin", "off"))
    s.cleanups.append(lambda: s.call("mission", "tough", "dmglog", "off"))
    if not s.call("mission", "tough").get("squad_guard"):
        s.check("[LP1Test] SquadGuard on", False)
        return
    n, life, g = trial(s, False)
    s.check("a squad soldier is there", n is not None)
    # (a copy with [LP1Test] Demos=0 skips d22x01 at once: 13/10 then comes ~1 s after 13/1 and group 100, woken on the
    # same spot, may kill the soldier afterwards, as LP1 allows after 13/10; so the verdict is per hit)
    s.check("before 13/10: Green Eye's lunge hits the soldier (guarded)", len(g or []) > 0, hits=n, guarded=len(g or []))
    s.check("before 13/10: every hit takes 0 life (LP1: damage 0)", g is not None and all((d.get("out") or 0) == 0 and (d.get("drop") or 0) <= 0.01 for d in g),
            hits=[(d.get("in"), d.get("out"), d.get("drop")) for d in (g or [])][:8], life_after_3s=life)
    n, life, g = trial(s, True)
    # whether a single contact hit then kills depends on LP2's hit (in a smoke copy with d22x01 playing one hit left the
    # soldier at 999): the check is that the guard is off, i.e. LP1's rule ends at 13/10
    s.number("life_after_1310", life)
    s.check("after 13/10: the lunge hits the soldier and nothing is guarded (LP1's rule is off then)",
            (n or 0) > 0 and g is not None and len(g) == 0, hits=n, guarded=len(g or []), life=life)
