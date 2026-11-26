r"""Crumble 2026-11-24 (WP-Q, s223-WC04): the group-50 NEVEC structures uOm8604 collapse as in LP1. Real LP1 (game\LP1o):
0.1 s after the Green Eye appears (group 10 wake with 13/1) both break, 90 of their 157 Havok link pieces fall and scatter
over 4.3 s, the units stop drawing at 4.42 s; effect om860401 / om860402 by the player's side. Ours: 45-frame flipbook
(10 fps) of the recorded pieces on each structure's uScr, hidden at 4.42 s; no push-out while it plays; LP1's effect.
Crumble2 2026-11-24: with [LP1Test] CrumbleLive=1 (default) LP1's variant-4 break runs live in LP2's Havok
(lp1_crumble_live.cpp): 90 bodies per structure (60 odd bones pushed x 120.53, 30 more x 90.53), LP1's timer 225."""
import os
import sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _crumble as C  # noqa: E402
NAME = "LP1 break sequence: s223 NEVEC structures collapse over 4.4 s (recorded Havok pieces)"
NEEDS = "lp1 223"
TAGS = ("lp1", "mission", "objects", "crumble")
XFAIL = None


def run(s):
    s.ok("cheat", "god", "on"); s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    C.skip_demos(s)
    if C.live_ready(s, "uOm8604"):
        return run_live(s)
    g50 = [o for o in C.objects(s) if o["cls"] == "uOm8604" and o.get("group") == 50]
    have = {q["n"] for q in C.crumble(s).get("sequences", []) if q["cls"] == "uOm8604"}
    s.check("both group-50 structures have LP1's collapse", len(g50) == 2 and all(o["n"] in have for o in g50),
            g50=[o["n"] for o in g50], seqs=sorted(have))
    if not g50:
        return
    for o in g50:
        s.call("mission", "break", o["n"], "reset")
    s.wait_frames(5)
    s.ok("mission", "flag", 13, 1, 1)
    s.cleanups.append(lambda: s.call("mission", "flag", 13, 1, 0))
    n = g50[0]["n"]
    w = C.watch(s, n, 3.0, every=0.2)
    frames = [f for _, f, _, _ in w if f is not None]
    s.check("13/1: the collapse plays (frames advance at 10 fps)", bool(frames) and max(frames) >= 20, frames=frames)
    s.check("no push-out while it collapses", all(not bl for _, f, dr, bl in w if f is not None))
    evs = " | ".join(C.crumble(s).get("events", [])[-10:])
    s.check("LP1's om860401 / om860402 spawned", ("om860401" in evs or "om860402" in evs) and "FAILED" not in evs, events=evs[-300:])
    s.sleep(2.0)
    s.check("both gone after LP1's 4.42 s", all(not C.door(s, o["n"]).get("drawn") for o in g50))
    for o in g50:
        s.call("mission", "break", o["n"], "reset")


def run_live(s):
    g50 = [o for o in C.objects(s) if o["cls"] == "uOm8604" and o.get("group") == 50]
    s.check("both group-50 structures are there", len(g50) == 2, g50=[o["n"] for o in g50])
    if not g50:
        return
    for o in g50:
        s.call("mission", "break", o["n"], "reset")
    s.call("mission", "flag", 13, 1, 0)
    s.wait_frames(5)
    s.ok("mission", "flag", 13, 1, 1)
    s.cleanups.append(lambda: s.call("mission", "flag", 13, 1, 0))
    s.sleep(1.0)
    hs = [C.live_host(s, o["n"]) for o in g50]
    s.check("13/1: both collapse live, 90 Havok pieces each (LP1o: 90 of 157 joints move)",
            all(h and h["bodies"] == 90 and h["failed"] == 0 for h in hs), hosts=[h and (h["n"], h["bodies"], h["failed"]) for h in hs])
    s.check("the pieces scatter (LP1o at 1 s: median 3.9 m, max 14.7 m; > 3 m here)", all(h and h["spread_cm"] > 300 for h in hs),
            spread=[h and round(h["spread_cm"]) for h in hs])
    s.check("no push-out from the stand-ins", all(not C.door(s, o["n"]).get("blocking") for o in g50))
    evs = " | ".join(C.crumble(s).get("events", [])[-12:])
    s.check("LP1's om860401 / om860402 spawned", ("om860401" in evs or "om860402" in evs) and "FAILED" not in evs, events=evs[-300:])
    for o in g50:
        s.call("mission", "break", o["n"], "reset")
