r"""Crumble 2026-11-24 (WP-Q, s223-WC02): the s223 glass hatch uOm863f bursts as in LP1. Real LP1 (game\LP1o, the LP1
door's rec): on 14/2 the 5 glass pieces fly (Havok), sh0100 + s22302 (steam) go off, the hatch is removed 8.67 s later.
Ours: lp1_crumble plays the recorded pieces as a 261-frame flipbook on the hatch's uScr, spawns LP1's two sets, hides
it at 8.67 s. The leader's wait before 14/2 (acts (2, 3) / (2, 4), 1.58 + 1.19 s) is in lp1_events.cpp."""
import os
import sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _crumble as C  # noqa: E402
NAME = "LP1 break sequence: s223 glass hatch bursts (recorded pieces, sh0100 + steam, removed after 8.67 s)"
NEEDS = "lp1 223"
TAGS = ("lp1", "mission", "objects", "crumble")
XFAIL = None


def run(s):
    s.ok("cheat", "god", "on"); s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    C.skip_demos(s)
    seq = next((q for q in C.crumble(s).get("sequences", []) if q["cls"] == "uOm863f"), None)
    s.check("s223: the hatch has LP1's break sequence (lpc\\s223\\crumble.txt)", seq is not None and seq["frames"] == 261, seq=seq)
    if not seq:
        return
    n = seq["n"]
    s.call("mission", "break", n, "reset")
    s.wait_frames(5)
    s.ok("mission", "flag", 14, 2, 1)
    s.cleanups.append(lambda: s.call("mission", "flag", 14, 2, 0))
    w = C.watch(s, n, 3.0)
    frames = [f for _, f, _, _ in w if f is not None]
    s.number("hatch_frames_seen_in_3s", len(set(frames)))
    s.check("14/2 starts the flipbook at once and it advances (30 fps)", bool(frames) and frames[0] <= 8 and max(frames) >= 60,
            frames=frames[:6] + frames[-3:])
    s.check("while it plays the hatch is drawn and doesn't block", all(dr and not bl for _, f, dr, bl in w if f is not None), sample=w[:3])
    evs = " | ".join(C.crumble(s).get("events", [])[-6:])
    s.check("LP1's sh0100 and s22302 (steam) spawned", "sh0100" in evs and "s22302" in evs and "FAILED" not in evs, events=evs[-300:])
    s.sleep(6.5)
    d = C.door(s, n)
    s.check("the hatch is gone 8.67 s after 14/2 (LP1's removal)", not d.get("drawn") and not d.get("blocking"), door=d.get("state"))
    s.call("mission", "break", n, "reset")
