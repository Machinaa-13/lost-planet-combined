r"""Crumble2 2026-11-26 (s223-WC05 / OB10 / OB03): what the group-100 Green Eye does to the NEVEC structures, as LP1.
Real LP1 (game\LP1o, Retour's tour then 100 s parked, hitlog: work\scratch\crumble2b\ge_tour1*): a uOm8604 takes damage
only from uAk10 hits whose attack entry's target word has bit 31 = the foot shapes 0x27 / 0x29 / 0x3E that
uAk10::footEffects (0x007813C0) arms during each motion's attack window (kind 4 -> entry 8, 2500; kind 1 -> entry 6,
3500); the body contact (entry 10), lunge, stomp and catwalk volumes give it 0. Times after the wake: door 9 +19.45
(turn), doors 10 + 8 +30.35 (charge), 7 +38.46, 3 +39.43 (shape 0x27), 6 +41.30, 13 + 12 +62.7, 11 + 4 +93.8.
Ours: lp1_ak10.cpp FootShapes -> lp1_break.cpp Lp1BreakShape; the Green Eye's LP2 volumes no longer touch structures.
Checks (wake with 13/10 at the tour's point): doors 9 / 10 / 8 break by the foot shapes inside LP1's windows (+-1.5 s),
no Green Eye volume damages a structure, every break is a unit_killed uOm8604 event (the tour logger's)."""
NAME = "Green Eye vs the NEVEC structures: LP1's foot shapes break doors 9 / 10 / 8 at LP1's times"
NEEDS = None
TAGS = ("lp1", "mission", "s223", "crumble2", "nevec")
XFAIL = None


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


def run(s):
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.warp("lp1 223", fresh=True)
    skip_demos(s, 10.0)
    s.call("cheat", "god", "on")
    s.call("cheat", "notarget", "off")
    s.teleport(6515, 2400, -60050, settle=1.0)
    seq = s.event_seq()
    s.ok("mission", "flag", "13", "10", "1")
    s.call("mission", "fire", "s5")
    t = 0.0
    while t < 36.0:
        if s.call("mission", "demo").get("state") == "playing":
            s.call("mission", "demo", "skip")
        s.sleep(0.5)
        t += 0.5
    ev = s.events(seq)
    texts = [e.get("text", "") for e in ev if e.get("kind") == "lp1_log"]
    wake = [e["t"] for e in ev if e.get("kind") == "lp1_log" and "ak10 #2: script 5" in e.get("text", "")]
    s.check("the group-100 Green Eye woke", bool(wake))
    w = wake[0] if wake else 0.0
    kills = {}
    for e in ev:
        if e.get("kind") == "unit_killed" and e.get("class") == "uOm8604" and e.get("standin"):
            kills[e.get("ref")] = round(e["t"] - w, 2)
    s.number("door9_s", kills.get("door9", -1))
    s.number("door10_s", kills.get("door10", -1))
    s.number("door8_s", kills.get("door8", -1))
    want = {"door9": 19.45, "door10": 30.35, "door8": 30.35}
    for ref, at in want.items():
        got = kills.get(ref)
        s.check("%s breaks %.2f s after the wake (LP1 %.2f +- 1.5)" % (ref, got if got is not None else -1, at),
                got is not None and abs(got - at) <= 1.5, got=got)
    foot = [x for x in texts if "hit by the Green Eye" in x and "LP1 hit shape 0x" in x]
    s.check("the breaks come from LP1's foot shapes (0x27 / 0x29 / 0x3E)", len(foot) >= 3, n=len(foot), first=foot[:2])
    vol = [x for x in texts if "(uOm8604) hit by an explosion" in x]
    s.check("no Green Eye LP2 volume damages a structure (LP1: 0 from them)", not vol, hits=vol[:3])
    st = s.call("mission", "break")
    s.check("the Green Eye's own volumes were seen and ignored", (st.get("ak10_volumes_ignored") or 0) > 0,
            ignored=st.get("ak10_volumes_ignored"), foot_hits=st.get("ak10_foot_hits"))
