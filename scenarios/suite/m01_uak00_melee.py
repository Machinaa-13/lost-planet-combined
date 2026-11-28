r"""Tough4 2026-11-26 (s104-EN06 / s223-EN11: uAk00 melee as LP1). Real LP1 (LP1h rig hitlog on you, s104 group 41,
4 runs, work\scratch\tough4\lp1_melee4_uak00_*.json) vs ours (dmglog with the attacker's act): both games run the same
think script (same acts and act lengths); LP1's damage per act / 10 = ours x [Melee] uAk00@<mode>.<step>:
  (1,0) / (1,1) LP1 400 -> 40 (LP2 60)   (1,2) / (1,3) LP1 700 -> 70 (LP2 90)
  (1,0xA) / (1,0xB) LP1 500 -> 50 (LP2 75)   (1,0x10) LP1 300 -> 30 (LP2 45)
  (1,9) circling: LP1 never hits -> the hit is dropped (LP2 hit 80)
Check (fresh s104, s7 woken, you beside the mound with life 10000, god / notarget off, hopping 12 m every 6 s for
70 s): at least one uAk00 hit; every uAk00 body hit = LP1 / 10 for its act; no hit landed in act (1, 9).
Ends with your life 100 / 100, god / notarget off, party on."""
# Tough4 2026-11-26
NAME = "uAk00 melee on you on LP1 stages = LP1 / 10 per attack (none while it circles)"
NEEDS = None
TAGS = ("lp1", "mission", "s104", "tough", "melee")
XFAIL = None

LP1 = {(1, 0): 40.0, (1, 1): 40.0, (1, 2): 70.0, (1, 3): 70.0, (1, 0xA): 50.0, (1, 0xB): 50.0, (1, 0x10): 30.0}   # (1,0xA) = (1,0xB)'s mirror (2.7 s both)


def run(s):
    s.cleanups.append(lambda: s.call("party", "on"))
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.cleanups.append(lambda: s.call("mission", "tough", "dmglog", "off"))
    s.cleanups.append(lambda: s.call("write", "player.mLife", "100", unsafe=True))
    s.cleanups.append(lambda: s.call("write", "player.mLifeMax", "100", unsafe=True))
    s.warp("lp1 104", fresh=True)   # a mission start (Flow4): group 41 asleep, s7 not yet fired
    st = s.call("mission", "tough")
    if not (st.get("melee_rules") or 0) >= 4:
        s.check("[Melee] uAk00 rules installed (python lp1-port/lp1_toughness.py)", False, melee_rules=st.get("melee_rules"))
        return
    s.ok("party", "off")
    s.ok("mission", "fire", "s7")   # wakes group 41 (the mound uAk00)
    s.ok("cheat", "god", "off")
    s.ok("cheat", "notarget", "off")
    s.ok("teleport", -6168, -17900, 2125)
    s.ok("write", "player.mLifeMax", "10000", unsafe=True)
    s.ok("write", "player.mLife", "10000", unsafe=True)
    blocked0 = st.get("melee_blocked") or 0
    nxt = s.call("mission", "tough", "dmglog", "on").get("next", 0)
    for i in range(12):
        s.sleep(6.0)
        s.ok("teleport", -6168 + (1200 if i % 2 == 0 else 0), -17900, 2125)
    calls = [d for d in s.call("mission", "tough", "dmg", "since", nxt).get("calls", [])
             if d.get("class") == "you" and d.get("att") == "uAk00" and (d.get("in") or 0) > 0]
    blocked = (s.call("mission", "tough").get("melee_blocked") or 0) - blocked0
    s.number("uak00_hits", len(calls))
    s.number("uak00_blocked", blocked)
    s.check("the uAk00 hit you", len(calls) > 0, n=len(calls))
    bad = []
    for d in calls:
        a = int(d.get("att_act", -1))
        want = LP1.get((a >> 8, a & 0xFF))
        if want is None or abs(d["out"] - want) > 0.05:
            bad.append((hex(a), d["in"], d["out"], want))
    s.check("every uAk00 hit = LP1 / 10 for its act (none in act (1, 9))", not bad,
            hits=[(hex(int(d.get("att_act", -1))), d["in"], d["out"]) for d in calls][:12], bad=bad[:6])
