"""Hatch / Hive / lead (2026-11-02..03, notes/lp1-missions.md "LP1 doors"); Final 2026-11-08; Hive2 2026-11-24: the hive
iris uOm8300 stands OPEN at the load and SHUTS at the boss wake (LP1 motion 0 backwards, game/LP1r), zone s0 wakes the
boss group 6, and uAk40's own LP1 death act ends in its actDie: mission [7] bit 0x1 = MISSION 1 COMPLETE (LP1: 23 s
after the kill). Driven by door commands and the event ring (no polling of mission status)."""
NAME = "s111: iris open, boss woken -> iris shuts, uAk40 down -> its death act -> mission clear"
# Final 2026-11-08: name and docstring: the door now opens at the boss wake (LP1, game\LP1j)
TAGS = ("lp1", "mission", "quick")


def run(s):
    seq = s.event_seq()
    s.warp("lp1 104")   # Hive2 2026-11-24: a warp to s111 from s111 is a checkpoint retry at h2 (inside zone s0): come in fresh
    s.warp("lp1 111")
    # Hive2 2026-11-24: LP1 (game/LP1r) holds the iris open until 13/6 (the boss wake), then shuts it
    doors = s.ok("mission", "doors").get("doors", [])
    iris = [d for d in doors if d.get("cls") == "uOm8300" and d.get("kind") == "flag"]
    s.check("mission doors: the iris open at the load (LP1)", bool(iris) and iris[0].get("state") == "open",
            state=iris[0].get("state") if iris else None)
    seq = s.event_seq()
    s.ok("mission", "fire", "s0")
    w = s.wait_event("lp1_log", since=seq, timeout=5, text="*group 6 woken*")
    s.check("zone s0 wakes group 6", w.get("ok"))
    ev = s.wait_event("lp1_log", since=seq, timeout=5, text="*door * closed again*")
    s.check("hive iris shuts at the boss wake (13/6)", ev.get("ok"), text=ev.get("event", {}).get("text"))
    s.cleanups.append(lambda: s.call("mission", "close"))
    s.ok("mission", "kill", "boss")
    k = s.wait_event("unit_killed", since=seq, timeout=10, **{"class": "uAk40"})
    s.check("unit_killed uAk40", k.get("ok"), ref=k.get("event", {}).get("ref"))
    c = s.wait_event("lp1_clear", since=seq, timeout=50)   # Hive2: LP1's death act first (LP1 23 s)
    s.check("lp1_clear (mission [7] bit 0x1)", c.get("ok"))
    if c.get("ok") and k.get("ok"):
        s.number("kill_to_clear", c["event"]["t"] - k["event"]["t"], " s")
