r"""Akfix 2026-11-24 (s223-EN03): Green Eye's group-10 lunge reaches you as in LP1.
Real LP1 (game\LP1m, work\scratch\akfix\lp1_lunge_reach*.jsonl / lp1_lunge_shell.py, frame by frame): the lunge's attack
volume appears 16 updates (8 LP1 60-fps frames) after the act starts, Green Eye's root at z ~ -59760, and kills you at
15 m beside the lunge path (x 15946) but not at 17.5 / 20 / 30 m (x 16196 / 16446 / 17446). Before the fix ours
spawned it 10 m later and with the data radius (45 m): everyone within 45 m died (Ak10Lethal).
Per trial a fresh s223 (lp1 104 -> lp1 223: a plain reload keeps group 10 awake at its checkpoint), party off, god
and notarget off, 13/1, you at the spot, s0 fired; the verdict from the mission log ("you died", the lunge line).
Checks: the volume's root z within 2.5 m of LP1's (Hive4 2026-12-02: free-running LP1h -58620, not the stepped -59760);
15 m beside: dead; 20 m beside: alive."""
# Akfix 2026-11-24
NAME = "Green Eye's lunge: LP1's frame and reach (killed at 15 m beside the path, not at 20 m)"
NEEDS = None
TAGS = ("lp1", "mission", "s223", "ak10", "akfix")
XFAIL = None

import re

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



def trial(s, x, z):
    s.warp("lp1 104")
    s.warp("lp1 223")
    skip_demos(s)
    s.call("cheat", "god", "off")
    s.call("cheat", "notarget", "off")
    for _ in range(20):   # the arrival's no-damage time
        if (s.read("@player+0xD04:f32") or 0) <= 0:
            break
        s.sleep(0.5)
    seq = s.event_seq()
    s.teleport(x, 120, z)
    s.sleep(0.5)
    # 13/1 also starts the event that plays d22x01 (~1.3 s later, after its load) and then deletes group 10: wake
    # group 10 at once (zone s0 fires by itself when you stand in it, else the door fires it) so the lunge (its volume
    # 0.27 s in) runs before the demo, as in LP1's gameplay
    s.ok("mission", "flag", "13", "1", "1")
    s.call("mission", "fire", "s0")
    lunged, zmax = False, -1e9
    for _ in range(40):   # 4 s: group 10's act (1, 0x18) and how far it got (the ak10 log lines wait for a live you)
        if s.call("mission", "demo").get("state") == "playing":   # 13/1's event may start d22x01 (it freezes the units)
            s.call("mission", "demo", "skip")
        for u in s.call("mission", "ak10").get("units", []):
            if u.get("record") == 3:
                lunged = lunged or u.get("act", "").startswith("(1, 0x18)")
                zmax = max(zmax, (u.get("pos") or [0, 0, -1e9])[2])
        s.sleep(0.1)
    texts = [e.get("text", "") for e in s.events(seq, "lp1_log")]
    died = any("you died" in t for t in texts)
    return lunged and zmax > -58500, died, seq


def volume_root(s, seq):
    for e in s.events(seq, "lp1_log"):
        m = re.search(r"attack lunge \(joint 9\).*unit at \(([-\d]+), ([-\d]+), ([-\d]+)\)", e.get("text", ""))
        if m:
            return float(m.group(3))
    return None


def run(s):
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    seen, died15, seq15 = trial(s, 15946, -58300)
    s.check("the lunge came (15 m beside)", seen)
    s.check("15 m beside the path: killed (LP1: killed)", died15)
    s.sleep(8.0)   # respawn
    seen, died20, seq20 = trial(s, 16446, -58300)
    s.check("the lunge came (20 m beside)", seen)
    s.check("20 m beside the path: alive (LP1: not hit)", seen and not died20)
    s.sleep(1.0)
    root = volume_root(s, seq15)   # the ak10 log lines are written once you are alive again
    if root is None:   # Hive4 2026-12-02: the 15 m trial's lines can leave the door's event ring; the 20 m trial's lunge is the same
        root = volume_root(s, seq20)
    if root is not None:
        s.number("volume_root_z", root, " cm")
    # Hive4 2026-12-02: free-running LP1h (work\scratch\hive4\reach\free.jsonl, lp1\trace2.jsonl): the volume comes 8 motion
    # frames in, root z -58723..-58515; Akfix's -59760 came from frame-stepped trials. 15 m beside: LP1 17.5 m killed;
    # 20 m beside: LP1 staggered, alive.
    s.check("volume at LP1's frame (root z -58620 +- 250, free-running LP1h)", root is not None and abs(root + 58620) <= 250,
            root_z=root)
