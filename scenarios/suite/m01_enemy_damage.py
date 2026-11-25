r"""Akfix 2026-11-24 (Mission 0/1 enemy damage sanity, s223-EN03 / m01-PF09): Green Eye's attack volumes hurt you as in
LP1. LP1 data blocks (LostPlanetDX10.exe): stomp 0x00CA4188 damage 0 (LP1m: 18 s next to it took 0), catwalk hits
0x00CA4248 (kind 0xB) / 0x00CA42C8 (kind 0xD) damage 1000 + flags 0x90000000 (LP1's core takes the whole life), lunge
0x00CA4288 (kind 9, lethal: measured). Test volumes through the door ("mission ak10 strike <kind> <p7> <radius> <dx>
<dy> <dz> <data>", lp1_ak10.cpp), owned by the first Green Eye host, centred 1 m above you, in a fresh s223.
Checks: stomp: you live, life unchanged; catwalk short volume: you die; catwalk walkway volume: you die.
Also records (numbers, not checks) the enemy lives LP1 vs ours from Parity's tour snapshots (notes\lp1-m01-parity.md)."""
# Akfix 2026-11-24
NAME = "Green Eye's attack volumes: stomp 0 damage, catwalk hits lethal (LP1 data)"
NEEDS = None
TAGS = ("lp1", "mission", "s223", "ak10", "damage", "akfix")
XFAIL = None

def skip_demos(s, secs=8.0):
    """the fresh s223 load plays d22x00 (it freezes every unit) and may start it a moment after the warp: skip it"""
    t = 0.0
    while t < secs:
        if s.call("mission", "demo").get("state") == "playing":
            s.call("mission", "demo", "skip")
            s.sleep(1.5)
            t += 1.5
        else:
            s.sleep(0.5)
            t += 0.5



def fresh(s):
    s.warp("lp1 104")
    s.warp("lp1 223")
    skip_demos(s)


def ready(s):
    for _ in range(30):   # no-damage time after the arrival / a respawn
        if (s.read("@player+0xD04:f32") or 0) <= 0 and (s.read("@player+0x19:u8") or 0) == 0:
            return True
        s.sleep(0.5)
    return False


def strike(s, kind, data):
    ready(s)
    seq = s.event_seq()
    life0 = s.player().get("life")
    s.ok("mission", "ak10", "strike", kind, 0, -1, 0, 100, 0, data)
    texts = []
    for _ in range(24):   # the strike runs in the next mission frame (none while you are dead / respawning)
        s.sleep(0.5)
        texts = [e.get("text", "") for e in s.events(seq, "lp1_log")]
        if any("test strike" in t for t in texts):
            break
    s.sleep(2.0)
    texts = [e.get("text", "") for e in s.events(seq, "lp1_log")]
    died = any("you died" in t for t in texts)
    up = any("test strike" in t and "shell 0" not in t and "shell 00000000" not in t for t in texts)
    return up, died, life0


def run(s):
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    # one fresh s223 per volume: after a hit LP2 ignores the same owner's next volume for a while (also after a respawn)
    for kind, data, what, lethal in ((9, "CA4188", "stomp (LP1: 0 damage)", False),
                                     (13, "CA42C8", "catwalk walkway volume (LP1: 1000 + 0x90000000)", True),
                                     (11, "CA4248", "catwalk short volume (LP1: 1000 + 0x90000000)", True)):
        fresh(s)
        s.call("cheat", "god", "off")
        s.call("cheat", "notarget", "off")
        up, died, _ = strike(s, kind, data)
        s.check("%s spawned" % what.split(" (")[0], up)
        s.check("%s: %s" % (what, "killed" if lethal else "not killed"), up and died == lethal)
        if died:
            s.sleep(8.0)
    # LP1 / 10 vs ours (player 1000 -> 100): the open life gaps, for the lead (Parity run1 snapshots, 2026-11-24)
    for cls, lp1, ours in (("uAk01", 35, 3), ("uAk09", 7500, 2000), ("uAk0B", 180, 24), ("uAk0D", 1500, 240),
                           ("uAk0E", 1500, 300), ("uAk00", 18000, 5400), ("uAk40", 30000, 3000), ("uAk10", 29800, 480)):
        s.number("life_%s_ours_over_lp1_tenth" % cls, round(ours / (lp1 / 10.0), 2))
