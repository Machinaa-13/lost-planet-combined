"""Audit (2026-11-06, notes/lp1-missions-gaps.md): s104's warehouse skylight. Zone s10 wakes group 42 = uAk00 variant 5
on the roof; its entrance (LP2 0x00A03B00 = LP1 uAk00::state10) must now also play LP1's SE (EF_AK00_TOJO), the dust
and glass effects (s10425 / s10415 / s10422), and copy LP2's mission [5] bits into ours, so cScr104's rule swaps the
roof to tenzyou_koware (13/0) and the roof pieces drop (13/1). Needs lp1_audit.py's files in the copy."""
NAME = "s104: roof Akrid entrance (SE, glass, roof swap)"
TAGS = ("lp1", "mission", "s104")
XFAIL = None

INSIDE = (-14093, -17170, -10440)   # Chris's spot under the skylight (2026-11-06 19:12)


def run(s):
    s.call("cheat", "god", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.warp("lp1 104")
    seq = s.event_seq()
    s.teleport(*INSIDE, settle=1.0)
    s.call("mission", "fire", "s10")   # the warehouse zone (s10 = h6's area): wakes group 42
    w = s.wait_event("lp1_log", since=seq, timeout=10, text="*group 42 woken*")
    s.check("zone s10 wakes group 42", w.get("ok"))
    st = s.wait_event("lp1_log", since=seq, timeout=20, text="*roof entrance step 0 -> 1*")
    s.check("entrance started (LP2's act 0x10 on the roof uAk00)", st.get("ok"))
    glass = s.wait_event("lp1_log", since=seq, timeout=20, text="*LP1 effect s10415 spawned*")
    s.check("glass effect s10415 spawned", glass.get("ok"))
    se = s.wait_event("lp1_log", since=seq, timeout=5, text="*audit: SE EF_AK00_TOJO request 6 played*")
    s.check("SE EF_AK00_TOJO 6 (glass) played", se.get("ok"))
    roof = s.wait_event("lp1_log", since=seq, timeout=10, text="*flag kind 13 no 0 set*")
    s.check("mission [5] 0x80000000 (13/0) in our bank -> roof swap", roof.get("ok"))
    pieces = s.wait_event("lp1_log", since=seq, timeout=5, text="*flag kind 13 no 1 set*")
    s.check("mission [5] 0x40000000 (13/1): roof pieces", pieces.get("ok"))
    land = s.wait_event("lp1_log", since=seq, timeout=15, text="*roof entrance step 6 -> 7*")
    s.check("the Akrid falls (step 7)", land.get("ok"))
    if glass.get("ok") and st.get("ok"):
        s.number("start_to_glass", glass["event"]["t"] - st["event"]["t"], " s")
    s.shot()
