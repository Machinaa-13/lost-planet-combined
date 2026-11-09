"""Final 2026-11-08 (notes/lp1-m01-final-audit.md row 6): s104 -> s111 flags as in LP1. LP1's roof Akrid (s104 group 42,
uAk00 variant 5) sets mission [5] 0x20000000 (13/2) in its dtor (0x00728F90), which runs when s104's units go: so
arriving in s111 after the roof Akrid woke, 13/2 is set; 13/6 is NOT set (it comes with the boss wake)."""
NAME = "s104 -> s111: 13/2 at the arrival after the roof Akrid woke, 13/6 clear"
TAGS = ("lp1", "mission", "s104", "s111")
XFAIL = None


def run(s):
    s.call("cheat", "god", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.warp("lp1 104")
    seq = s.event_seq()
    s.teleport(-14093, -17170, -10440, settle=1.0)
    s.ok("mission", "fire", "s10")
    w = s.wait_event("lp1_log", since=seq, timeout=10, text="*group 42 woken*")
    s.check("s10 wakes the roof Akrid (group 42)", w.get("ok"))
    seq = s.event_seq()
    s.ok("mission", "fire", "h0")              # s104's jump zone to s111 (LP1's area jump)
    a = s.wait_event("lp1_log", since=seq, timeout=40, text="*stage s111 loaded*")
    s.check("on to s111 through h0's jump", a.get("ok"))
    f = s.wait_event("lp1_log", since=seq, timeout=10, text="*flag kind 13 no 2 set*")
    s.check("13/2 set as s104 goes (LP1 uAk00 v5 dtor)", f.get("ok"), text=f.get("event", {}).get("text"))
    s.sleep(2.0)
    doors = s.ok("mission", "doors").get("doors", [])
    d0 = doors[0] if doors else {}
    s.check("s111 arrival: 13/6 clear, iris closed", d0.get("state") == "closed" and "13:6 = 0" in str(d0.get("flag")),
            state=d0.get("state"), flag=d0.get("flag"))
