r"""Tough2 2026-11-25 (m01 Akrid damage to you, notes\lp1-missions.md "Hits-to-kill, grenades, Akrid melee (Tough2)"):
on LP1 stages an Akrid's attack takes LP1's damage / 10 (your life LP1 1000 = ours 100). lp1_tough.cpp [Melee]
<attacker class>=<factor> scales the hit (attacker from the slot-151 wrapper; a shell counts as its owner).
Measured LP1 (LP1h rig hitlog) vs ours (dmglog): Dongo 400 / 500 vs 60 / 75, Sepia 120 vs 45, Trilid 80 vs 32.
Check (fresh s104, group 4 woken by its zone, you stand at the nest 30 s with god off): every Trilid hit on you is
8 (LP1 80 / 10), and at least one came. Ends with god / notarget off, party on (Tough3)."""
# Tough2 2026-11-25
NAME = "Akrid melee on you on LP1 stages = LP1 / 10 (Trilid bite 8)"
NEEDS = None
TAGS = ("lp1", "mission", "s104", "tough", "damage")
XFAIL = None


def run(s):
    # Tough3 2026-11-26: end with god / notarget off and the party back (was god ON for the next scenario)
    s.cleanups.append(lambda: s.call("party", "on"))
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.cleanups.append(lambda: s.call("mission", "tough", "dmglog", "off"))
    s.warp("lp1 104")
    if not (s.call("mission", "tough").get("melee_rules") or 0):
        s.check("[Melee] rules installed (python lp1-port/lp1_toughness.py)", False)
        return
    s.ok("party", "off")
    s.ok("teleport", -3836.2, -9800, -28571.4)   # zone s3: wakes group 4 (nests + Trilids)
    s.sleep(4.0)
    s.ok("cheat", "god", "off")
    s.ok("cheat", "notarget", "off")
    s.ok("teleport", -600, -10100, -28400)
    nxt = s.call("mission", "tough", "dmglog", "on").get("next", 0)
    s.sleep(30.0)
    calls = [d for d in s.call("mission", "tough", "dmg", "since", nxt).get("calls", [])
             if d.get("class") == "you" and (d.get("in") or 0) > 0 and str(d.get("att", "")).startswith("uAk01")]
    s.ok("cheat", "god", "on")
    s.number("trilid_hits", len(calls))
    s.check("Trilids attacked you", len(calls) > 0, n=len(calls))
    if calls:
        s.check("every Trilid hit = 8 (LP1 80 / 10; LP2's 32 x 0.25)", all(abs(d["out"] - 8.0) < 0.05 for d in calls),
                hits=[(d["in"], d["out"]) for d in calls][:10])
