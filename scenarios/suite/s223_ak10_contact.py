r"""Akfix 2026-11-24 (s223-EN12, s223-OB10): Green Eye's body contact as LP1.
LP1 uAk10 on s223 (setup 0x0077D990 sets +0x2BE2) re-arms its hit shapes 63..67 every 15 frames with attack data
entry 10 (1500, flags 0x10000020 = the whole life). Measured in LP1m: the lunge's head kills you at its end (20 m ahead
of the start spot: dead ~0.78 s in), not 20 m beside the path; the group-100 Green Eye's charge / walk kills the squad
soldiers it runs over (Parity: 2, 12.8 / 21.5 s after its wake) and breaks NEVEC structures (doors 8 / 9 / 10).
Ours: lp1_ak10.cpp BodyContact() spawns the 5 shapes as LP2 attack volumes every 15 LP1 frames while the root moves.
Checks: ahead 20 m: dead; beside 20 m: alive; group 100 within 40 s: >= 1 squad soldier killed by it, doors 8 / 9 / 10
broken."""
# Akfix 2026-11-24
NAME = "Green Eye's body contact: lunge end kills, 20 m beside doesn't, group 100 kills soldiers / breaks structures"
NEEDS = None
TAGS = ("lp1", "mission", "s223", "ak10", "akfix", "reach")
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


def fresh(s):
    s.warp("lp1 104")
    s.warp("lp1 223")
    skip_demos(s)
    for _ in range(20):
        if (s.read("@player+0xD04:f32") or 0) <= 0:
            break
        s.sleep(0.5)


def lunge_at(s, x, z, secs=4.0):
    fresh(s)
    s.call("cheat", "god", "off")
    s.call("cheat", "notarget", "off")
    seq = s.event_seq()
    s.teleport(x, 120, z)
    s.sleep(0.5)
    s.ok("mission", "flag", "13", "1", "1")
    s.call("mission", "fire", "s0")
    t = 0.0
    while t < secs:
        if s.call("mission", "demo").get("state") == "playing":
            s.call("mission", "demo", "skip")
        s.sleep(0.2)
        t += 0.2
    texts = [e.get("text", "") for e in s.events(seq, "lp1_log")]
    return any("you died" in t for t in texts)


def run(s):
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.check("20 m ahead of the lunge's start: killed by the head at its end (LP1 ~0.78 s)", lunge_at(s, 14446, -56500))
    s.sleep(8.0)
    s.check("20 m beside the path: alive (LP1: not hit)", not lunge_at(s, 16446, -58300))
    s.sleep(8.0)
    fresh(s)
    s.call("cheat", "god", "on")
    s.call("cheat", "notarget", "off")
    s.party(True)
    s.teleport(6515, 2400, -60050, settle=1.0)
    seq = s.event_seq()
    s.ok("mission", "flag", "13", "10", "1")
    s.call("mission", "fire", "s5")
    t = 0.0
    while t < 40.0:
        if s.call("mission", "demo").get("state") == "playing":
            s.call("mission", "demo", "skip")
        s.sleep(0.5)
        t += 0.5
    texts = [e.get("text", "") for e in s.events(seq, "lp1_log")]
    soldiers = [x for x in texts if "odds: uHm41" in x and "killed by uAk20" in x]
    broken = {n for n in (8, 9, 10) if any(("door %d (uOm8604) BROKEN" % n) in x for x in texts)}
    others = sorted({int(x.split("door ")[1].split(" ")[0]) for x in texts if "(uOm8604) BROKEN" in x} - {5, 8, 9, 10, 14})
    s.number("soldiers_killed", len(soldiers))
    s.number("other_structures_broken", len(others))
    s.check("group 100 kills >= 1 squad soldier by contact (LP1: 2)", len(soldiers) >= 1, n=len(soldiers))
    s.check("doors 8 / 9 / 10 broken (LP1's three)", broken == {8, 9, 10}, broken=sorted(broken), others=others)
    # Tough3 2026-11-25 (s223-EN14): LP1 kills only soldiers on the ground floor; with the shapes' whole radius ours
    # killed one on the catwalk 35 m away / 12.6 m up (y 1331) in this same run
    import re
    ys = [float(m.group(1)) for x in soldiers for m in [re.search(r"\(group 100\) at \S+ (\S+) \S+ killed", x)] if m]
    s.check("no squad soldier killed on the catwalks (y > 500; LP1: ground floor only)", all(y < 500 for y in ys), y=ys)
