"""Hint 2026-11-24 (parity s223-HU13): LP1's "Fire Anchor" prompt (global 0/5) in s223. LP1: zone h19 (2 m high) sets
0/5, h18 around it (6 m high) clears it; LP1's sAreaHit runs both every frame while you are inside, index order, so on
the ground the prompt is on and above 2 m it goes. LP1's cMissionBase::start (0x009CF8F0 -> 0x0067FC40) clears global[0]
at every mission start, so a new run always shows it again (both LP1 tours: 0/5=1 at 17100 100 -48950). Ours: 0/5
stayed set from an earlier run in the same session (no new "set"), and the h18 / h19 re-run flickered the flag every
frame (clear + set)."""
NAME = "s223: Fire Anchor prompt 0/5: cleared at the mission start, set once at h19, gone above 2 m, no flicker"
NEEDS = None
TAGS = ("lp1", "hint", "s223", "prompt")
XFAIL = None

import time


def run(s):
    s.call("cheat", "god", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    if s.call("mission", "status").get("stage") != "s223":
        s.warp("lp1 223")
    s.ok("mission", "flag", 0, 5, 1)                      # as an earlier run would leave it
    s.warp("lp1 104")                                     # another mission, then a new run of Mission 0
    s.warp("lp1 223")                                     # (s223 again from s223 counts as a checkpoint retry)
    w = s.call("mission", "flags").get("global", ["0x?"])[0]
    s.check("mission start clears global[0] (LP1 0x0067FC40)", w == "0x00000000", global0=w)
    t0 = time.time()
    while s.call("mission", "demo", "status").get("state") not in (None, "idle", "off") and time.time() - t0 < 40:
        s.call("mission", "demo", "skip")
        time.sleep(0.5)
    s.sleep(1.0)
    seq = s.event_seq()
    s.teleport(17100, 100, -48950, settle=2.5)            # the LP1 tour's step 5: inside h18 and h19
    w = s.call("mission", "flags").get("global", ["0x?"])[0]
    s.check("on the ground in h19: 0/5 set (Fire Anchor)", (int(w, 16) & 0x04000000) != 0, global0=w)
    def changed(t):   # "... (word 0x00000000 -> 0x04000000)": a real change (mission.cpp logs no-op clears too)
        w = t[t.rfind("(word ") + 6:].rstrip(")").split(" -> ")
        return len(w) == 2 and w[0] != w[1]
    logs = [e for e in s.events(seq, "lp1_log") if "kind 0 no 5" in e.get("text", "") and changed(e["text"])]
    sets = [e for e in logs if " set" in e["text"]]
    clears = [e for e in logs if " clear" in e["text"]]
    s.number("flag_0_5_sets", len(sets))
    s.number("flag_0_5_clears", len(clears))
    s.check("set once, no flicker (2.5 s inside both zones)", len(sets) == 1 and len(clears) == 0, sets=len(sets), clears=len(clears))
    s.ok("fly", "on")
    s.cleanups.append(lambda: s.call("fly", "off"))
    s.teleport(17100, 450, -48950, settle=1.0)            # above h19's 2 m, inside h18's 6 m
    w = s.call("mission", "flags").get("global", ["0x?"])[0]
    s.check("4.5 m up (inside h18 only): 0/5 cleared", (int(w, 16) & 0x04000000) == 0, global0=w)
