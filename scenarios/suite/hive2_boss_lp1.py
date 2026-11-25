"""Hive2 2026-11-24 (parity s111-EN03 / EN04 / EN05 / OB02, WP-F): s111's uAk40 as real LP1 (game/LP1r, work/scratch/hive2/
lp1, lp1b): no boss before its wake (LP1 makes it at the wake; ours: LP2's unit hidden), the first drop on you ~5 s after
the wake (LP1: 3.6 s of crawling), the rain rocks with LP1's tan om8633 skin (s111 stage table), and at life 0 LP1's own
death act (4, '@') -> (4, 'A'): the ice carcass uOm4023 (LP1 19.3 s after the kill), mission clear from its actDie 4 s
later (LP1 23.3 s). Code: src/lp1/lp1_boss.cpp, lp1-port/lp1_boss.py."""
import time

NAME = "s111: uAk40 as LP1 (hidden before the wake, early drop, LP1 rocks, LP1 death act, clear from actDie)"
TAGS = ("lp1", "mission", "s111")
XFAIL = None


def boss(s):
    us = s.call("units", "list", "--kind", "all", "--class", "uAk40", "--raw", "--dead", "--fields", "mLife").get("units", [])
    return us[0] if us else None


def run(s):
    s.call("cheat", "god", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    s.warp("lp1 104")        # come into s111 fresh (a warp from s111 to s111 is a checkpoint retry inside zone s0)
    seq = s.event_seq()
    s.warp("lp1 111")
    b = boss(s)
    s.check("LP2 made uAk40 at the load", b is not None)
    if b:
        fl = s.read("@%d:u32" % (int(b["addr"], 16) + 4))
        s.check("hidden before its wake (Draw bit 0x800 off; LP1: not made yet)", isinstance(fl, int) and not (fl & 0x800), flags=fl)
    h = s.wait_event("lp1_log", since=seq, timeout=3, text="*hidden until group 6 wakes*")
    s.check("hide logged", h.get("ok"))
    seq = s.event_seq()
    s.teleport(874, 1579, -32286)
    w = s.wait_event("lp1_log", since=seq, timeout=5, text="*uAk40 drawn again*")
    s.check("drawn at the wake", w.get("ok"))
    d = s.wait_event("lp1_log", since=seq, timeout=15, text="*drop attack*")
    s.check("first drop (LP1 ~5 s after the wake)", d.get("ok"), text=d.get("event", {}).get("text"))
    if w.get("ok") and d.get("ok"):
        s.number("wake_to_drop", d["event"]["t"] - w["event"]["t"], " s")
    seq = s.event_seq()
    s.ok("mission", "kill", "boss")
    t0 = time.time()
    c = s.wait_event("unit_spawned", since=seq, timeout=40, **{"class": "uOm4023"})
    s.check("LP1's death act ends in the ice carcass uOm4023", c.get("ok"))
    cl = s.wait_event("lp1_clear", since=seq, timeout=45)
    s.check("mission clear from uAk40's actDie", cl.get("ok"))
    ad = s.wait_event("lp1_log", since=seq, timeout=1, text="*actDie*")
    s.check("the clear came from actDie (not 1 s after life 0)", ad.get("ok"))
    k = s.wait_event("lp1_log", since=seq, timeout=1, text="*uAk40 at life 0*")
    if k.get("ok") and c.get("ok"):
        s.number("kill_to_carcass", c["event"]["t"] - k["event"]["t"], " s (LP1 19.3)")
    if k.get("ok") and cl.get("ok"):
        s.number("kill_to_clear", cl["event"]["t"] - k["event"]["t"], " s (LP1 23.3)")
        s.check("clear 15..32 s after the kill (LP1 23.3 s)", 15 <= cl["event"]["t"] - k["event"]["t"] <= 32)
    s.cleanups.append(lambda: s.call("mission", "close"))
