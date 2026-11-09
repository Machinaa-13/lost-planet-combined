"""Final 2026-11-08 (notes/lp1-m01-final-audit.md row 4): s104 group 42's 4 uOm8601 roof pieces. LP1 makes them at the
wake (zone s10) and they appear when the roof breaks (13/1). LP2 makes them at the load: none may be drawn before that
(LP2's uOm8601 hides userData[2] pieces itself; lp1_final.cpp hides any still drawn). Then: s10 -> roof entrance ->
13/1 -> drawn and dropping."""
import time

NAME = "s104: roof pieces (group 42) not drawn before the roof breaks"
TAGS = ("lp1", "mission", "s104")
XFAIL = None


ROOF = [(-13438.5, -15180, -10862.2), (-14430, -15100, -11110.4), (-13850.6, -15100, -10595), (-14290.6, -15100, -11521)]


def pieces(s):
    """group 42's 4 uOm8601 (LP1 Om records at the skylight): (ref, Draw flag) by position (the door's units list has
    no group filter)"""
    out = []
    for u in s.ok("units", "--kind", "O", "--limit", 0)["units"]:
        if u.get("class") != "uOm8601" or min(abs(u["pos"][0] - r[0]) + abs(u["pos"][1] - r[1]) + abs(u["pos"][2] - r[2]) for r in ROOF) > 60:
            continue
        addr = int(s.ok("read", "unit:%s" % u["ref"])["addr"], 16)
        fl = s.ok("read", "@0x%X:u32" % (addr + 4))["value"]   # cUnit +4: 0x800 = Draw
        out.append((u["ref"], bool(fl & 0x800)))
    return out


def run(s):
    s.call("cheat", "god", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    seq = s.event_seq()
    s.warp("lp1 104")
    time.sleep(1.5)
    scan = s.wait_event("lp1_log", since=seq, timeout=4, text="*s104 group 42 (roof pieces)*")
    s.check("scan logged", scan.get("ok"), text=scan.get("event", {}).get("text"))
    ps = pieces(s)
    drawn = [p for p in ps if p[1]]
    s.number("pieces", len(ps), "")
    s.check("the 4 roof pieces are there (LP2 made them at the load)", len(ps) == 4, pieces=ps)
    s.check("no roof piece drawn before the wake", not drawn, pieces=ps)
    seq = s.event_seq()
    s.teleport(-14093, -17170, -10440, settle=1.0)
    s.call("mission", "fire", "s10")
    w = s.wait_event("lp1_log", since=seq, timeout=10, text="*group 42 woken*")
    s.check("s10 wakes group 42", w.get("ok"))
    f = s.wait_event("lp1_log", since=seq, timeout=25, text="*flag kind 13 no 1 set*")
    s.check("roof breaks (13/1)", f.get("ok"))
    ps = pieces(s)
    s.check("pieces drawn once the roof broke", bool(ps) and all(p[1] for p in ps), pieces=ps)
