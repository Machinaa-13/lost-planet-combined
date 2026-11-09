"""Hatch / Hive / lead (2026-11-02..03, notes/lp1-missions.md "LP1 doors"); Final 2026-11-08: the hive door uOm8300 opens at the boss wake, was: open from the
stage load (uAk40's set-up sets mission [5] 0x2000000), zone s0 wakes the boss group 6, and uAk40 down = mission
[7] bit 0x1 = MISSION 1 COMPLETE. Driven by door commands and the event ring (no polling of mission status)."""
NAME = "s111: door closed, boss woken -> door open, uAk40 down -> mission clear"
# Final 2026-11-08: name and docstring: the door now opens at the boss wake (LP1, game\LP1j)
TAGS = ("lp1", "mission", "quick")


def run(s):
    seq = s.event_seq()
    s.warp("lp1 111")
    # Final 2026-11-08: LP1 (game\LP1j) sets 13/6 at the boss wake, not at the load: the iris is closed (walk-through) until s0
    doors = s.ok("mission", "doors").get("doors", [])
    s.check("mission doors: door 1 closed at the load (LP1)", bool(doors) and doors[0].get("state") == "closed",
            state=doors[0].get("state") if doors else None)
    seq = s.event_seq()
    s.ok("mission", "fire", "s0")
    w = s.wait_event("lp1_log", since=seq, timeout=5, text="*group 6 woken*")
    s.check("zone s0 wakes group 6", w.get("ok"))
    ev = s.wait_event("lp1_log", since=seq, timeout=5, text="*door 1 open*")
    s.check("hive door opens at the boss wake (13/6)", ev.get("ok"), text=ev.get("event", {}).get("text"))
    s.cleanups.append(lambda: s.call("mission", "close"))
    s.ok("mission", "kill", "boss")
    k = s.wait_event("unit_killed", since=seq, timeout=10, **{"class": "uAk40"})
    s.check("unit_killed uAk40", k.get("ok"), ref=k.get("event", {}).get("ref"))
    c = s.wait_event("lp1_clear", since=seq, timeout=15)
    s.check("lp1_clear (mission [7] bit 0x1)", c.get("ok"))
    if c.get("ok") and k.get("ok"):
        s.number("kill_to_clear", c["event"]["t"] - k["event"]["t"], " s")
