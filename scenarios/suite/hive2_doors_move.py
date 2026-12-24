"""Hive2 2026-11-24 (parity s223-OB01 / OB02, WP-K): s223's doors as LP1 (lp1-missions.md "Doors and the hive, as LP1
(Hive2)"): the uOm8317 doors light LP1's lamp effects while LP2's port sets their synchro bits (om831700 / om831701,
src/lp1/lp1_doorlamps.cpp), and the end gate uOm8318 rises instead of vanishing (Doors1 2026-12-23: a lit unit that moves;
with [LP1Test] DoorLit=0 Hive2's flipbook, lp1_iris.py frames).
The gate's flow (boarding, 13/8, the clear) is End0's; this only fires it with the door command."""
NAME = "s223: LP1 door lamps on the uOm8317 doors, the end gate rises"
TAGS = ("lp1", "mission", "s223")
XFAIL = None


def run(s):
    s.call("cheat", "god", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    seq = s.event_seq()
    s.warp("lp1 223")
    for _ in range(3):
        s.call("mission", "demo", "skip")
        s.sleep(1.0)
    lamps = s.wait_event("lp1_log", since=seq, timeout=8, text="*lamp lamp_om8317*on*")
    s.check("an LP1 door lamp is lit (uOm8317 synchro bit)", lamps.get("ok"), text=lamps.get("event", {}).get("text"))
    seq = s.event_seq()   # the lists load once per game run; the walkway door (mode 0) shows LP1's open set on 14/0
    s.ok("mission", "flag", "14", "0", "1")
    s.cleanups.append(lambda: s.call("mission", "flag", "14", "0", "0"))
    op = s.wait_event("lp1_log", since=seq, timeout=4, text="*lamp lamp_om831700_g1 on (synchro bit 1)*")
    s.check("walkway door: the lock panel's open set (om831700 group 1) on 14/0", op.get("ok"))
    cl = s.wait_event("lp1_log", since=seq, timeout=4, text="*lamp lamp_om831700_g0 off*")
    s.check("walkway door: the closed set (group 0) off", cl.get("ok"))
    doors = s.ok("mission", "doors").get("doors", [])
    gate = [d for d in doors if d.get("cls") == "uOm8318"]
    s.check("the gate is a door", bool(gate))
    if not gate:
        return
    n = gate[0]["n"]
    seq = s.event_seq()
    s.ok("mission", "door", str(n), "fire")
    o = s.wait_event("lp1_log", since=seq, timeout=4, text="*door %d open*" % n)
    s.check("gate opens 1.5 s after the trigger (LP1)", o.get("ok"))
    top = s.wait_event("lp1_log", since=seq, timeout=4,
                       text=("*door %d (uOm8318) is all the way open*" if gate[0].get("lit") else "*door %d (uOm8318) shows frame 17 of 18 (open)*") % n)
    s.check("gate reaches the top (rises 5 m)", top.get("ok"), lit=gate[0].get("lit"))
    if o.get("ok") and top.get("ok"):
        s.number("rise_s", top["event"]["t"] - o["event"]["t"], " s (LP1 0.55)")
    d1 = [d for d in s.ok("mission", "doors").get("doors", []) if d.get("n") == n]
    s.check("gate still drawn when open (not hidden)", bool(d1) and d1[0].get("drawn"), door=d1[0] if d1 else None)
    s.cleanups.append(lambda: s.call("mission", "close"))
