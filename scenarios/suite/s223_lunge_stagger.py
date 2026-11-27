r"""Tough4 2026-11-26 (s223-EN03 "everyone within ~55 m staggers at 0.31 s"; Chris: enemy hit reactions are a host rule,
default LP1). Real LP1 (LP1h rig hitlog, fresh s223, group 10, work\scratch\tough4\lp1_stagger_*.json): the lunge's
volume (0x00CA4288, radius 4500) kills within ~22.5 m at 8 LP1 frames and, beyond that, hits everyone up to 45 m from
joint 9 with 0 damage 0.38 s into the act: act (3, 0x0B) (stagger, 1.5-2.4 s). 30 m beside: staggered, alive.
Ours (lp1_ak10.cpp LungeStagger): a second volume at joint 9 (LP1's stomp data: no damage, not lethal), radius 4500,
23 LP1 frames into the act, only while [Rules] EnemyHitReactions is LP1 (default); LP2 = none.
Two trials, 30 m beside the path (x 17446): rule LP1 -> you go to a damage reaction (act mode 3) and stay alive, the
ak10 status counts one stagger; rule LP2 -> no reaction, no stagger counted. Ends with god / notarget off, party on."""
# Tough4 2026-11-26
NAME = "Green Eye's lunge staggers you 30 m beside it (host rule Enemy hit reactions: LP1 yes, LP2 no)"
NEEDS = None
TAGS = ("lp1", "mission", "s223", "ak10", "tough", "stagger")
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


def trial(s, x, z):
    """fresh s223, you at (x, z), group 10 woken (13/1 + s0): (lunged, reacted, died, staggers counted)"""
    s.warp("lp1 223", fresh=True)   # a mission start (Flow4): not a later checkpoint
    skip_demos(s)
    s.call("cheat", "god", "off")
    s.call("cheat", "notarget", "off")
    for _ in range(20):   # the arrival's no-damage time
        if (s.read("@player+0xD04:f32") or 0) <= 0:
            break
        s.sleep(0.5)
    st0 = s.call("mission", "ak10").get("lunge_staggers") or 0
    seq = s.event_seq()
    s.teleport(x, 120, z)
    s.sleep(0.5)
    s.ok("mission", "flag", "13", "1", "1")
    s.call("mission", "fire", "s0")
    lunged, reacted = False, False
    for _ in range(60):   # 3 s: the lunge act and your act
        if s.call("mission", "demo").get("state") == "playing":
            s.call("mission", "demo", "skip")
        for u in s.call("mission", "ak10").get("units", []):
            if u.get("record") == 3 and str(u.get("act", "")).startswith("(1, 0x18)"):
                lunged = True
        if lunged and (s.read("player.mActMode", 0) or 0) == 3:
            reacted = True
        s.sleep(0.05)
    texts = [e.get("text", "") for e in s.events(seq, "lp1_log")]
    died = any("you died" in t for t in texts)
    st1 = s.call("mission", "ak10").get("lunge_staggers") or 0
    return lunged, reacted, died, st1 - st0


def run(s):
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.ini("Rules.EnemyHitReactions", "LP1")
    lunged, reacted, died, n = trial(s, 17446, -58300)
    s.check("LP1 rule: the lunge came", lunged)
    s.check("LP1 rule: 30 m beside, you stagger (act mode 3) as in LP1", reacted, staggers=n)
    s.check("LP1 rule: 30 m beside, you live (LP1: not hit)", lunged and not died)
    s.check("LP1 rule: one stagger ring spawned", n == 1, staggers=n)
    s.ini("Rules.EnemyHitReactions", "LP2")
    lunged, reacted, died, n = trial(s, 17446, -58300)
    s.check("LP2 rule: the lunge came", lunged)
    s.check("LP2 rule: no stagger ring, no reaction 30 m beside", n == 0 and not reacted, staggers=n, reacted=reacted)
    s.check("LP2 rule: 30 m beside, you live", lunged and not died)
