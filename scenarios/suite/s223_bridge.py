r"""Props2 2026-11-08 (Chris: "the bridge in LP1 Mission 0 (s223) is already broken in our build - I think we go past it
and then it breaks"). LP1's two catwalk bridges uOm8637 (6515, 2535, -58477) / (3034, 2538, -55432) stand intact; they collapse on
mission [5] 0x80 (13/24), which only LP1's stage-start event script sets (0x00CBB4C0: if 13/23 is set, i.e. you reached
the VS bay's h31 before a restart, set 13/24; s8 then wakes the Green Eye group 110): on a checkpoint restart past the
bridges they are gone (LP1 game\LP1k: with 13/24 the units are gone within 1 s, only the scenery stubs stay). Ours had no bridge at all (the class was skipped). Now:
drawn intact (lp1_doors.py prop), walkable (their LP1 OBJA box as our walk collision, ScrList slot 2), and on 13/24
hidden + SE + walk slot off (lp1_break.cpp). Shots: work\scratch\props2\bridge\ (lp1_* / ours_*)."""
NAME = "s223 bridge: intact and walkable; gone after a restart past h31 (LP1 13/24)"
NEEDS = None
TAGS = ("lp1", "mission", "objects", "props2")
XFAIL = None


def bridges(s):
    return [o for o in s.ok("mission", "break").get("objects", []) if o["cls"] == "uOm8637"]


def run(s):
    s.ok("cheat", "god", "on"); s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.party(False); s.cleanups.append(lambda: s.party(True))
    s.warp("lp1 223")
    s.call("mission", "demo", "skip"); s.sleep(1.0); s.call("mission", "demo", "skip")
    s.wait_frames(30)
    b = bridges(s)
    s.check("2 bridges drawn, intact, with a walk slot", len(b) == 2 and all(o["drawn"] and not o.get("broken") and o.get("walkslot") == 2 for o in b),
            got=[(o["n"], o["drawn"], o.get("broken"), o.get("walkslot")) for o in b])
    ys = []
    for p in ((6515, 2450, -58477), (3034, 2450, -55432)):
        s.teleport(*p, settle=2.5)
        ys.append(round(s.pos()[1]))
    s.number("stand_y", ys)
    s.check("you stand on both bridges (deck ~2377-2380, not the floor ~100)", all(2300 < y < 2450 for y in ys), y=ys)
    s.ok("mission", "fire", "h31")   # the VS bay zone: 13/23 (LP1: the bridges stay; only a restart sets 13/24)
    s.sleep(1.0)
    b = bridges(s)
    s.check("h31 (13/23) leaves them intact (as LP1's first run)", all(o["drawn"] and not o.get("broken") for o in b))
    seq = s.event_seq()
    s.ok("mission", "restart")   # back to the checkpoint (13/23 kept): LP1's stage-start script then sets 13/24
    s.wait_event("lp1_log", since=seq, timeout=60, text="*teleported to*")
    s.sleep(4.0)
    b = bridges(s)
    s.check("after a restart past h31 both bridges are gone (13/24 at the stage start)", all(o.get("broken") and not o["drawn"] for o in b),
            got=[(o["n"], o.get("broken"), o["drawn"]) for o in b])
    ev = s.wait_event("lp1_log", since=seq, timeout=3, text="*13/24*quiet*")
    s.check("... quietly (no collapse sound at the load)", ev.get("ok"))
    ev = s.wait_event("lp1_log", since=seq, timeout=3, text="*walk collision slot 2*off*")
    s.check("the bridges' walk collision is off", ev.get("ok"))
    s.teleport(3034, 2450, -55432, settle=4.5)   # Props2 2026-11-08: the fall from the deck takes ~2.5 s
    y = round(s.pos()[1])
    s.number("y_after", y)
    s.check("nothing to stand on where the bridge was", y < 1000, y=y)
