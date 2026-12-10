"""Forge4 (2026-12-09): Construct on Epitaph, the partners (notes/construct.md "Round 4"). Epitaph's start drops the AI
partners into the lift shaft (y -539) where LP2's follow has no path out; after the play-test bake's reload they used to
stay ~34 m away. Now: a deck of blocks with a ramp, play-test bakes, all partners start 2.5 m behind the spawn, and one
follows you up the ramp onto the deck.
Local only: Epitaph's converted data is private and only some copies have it. NIGHTLY_ONLY keeps it out of train
smokes (the 12-10 train picked it through its door commands and failed on LP2p / LP2q); a copy without Epitaph skips
with one passing line. The train proof of the gather is construct_partners.py (dev room)."""
import os
import sys

NAME = "construct: Epitaph - partners at the play-test start after the bake, one follows onto the deck"
NEEDS = None
TAGS = ("construct-epitaph",)
NIGHTLY_ONLY = True   # never in a train smoke (train.py), never through a tag (run.py)

WORK = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
ROOT = os.path.dirname(WORK)
sys.path.insert(0, os.path.join(WORK, "lp1ref"))
sys.path.insert(0, os.path.join(WORK, "scenarios", "suite"))
sys.path.insert(0, os.path.join(WORK, "door"))
TABLE = "redirect_custom_h3_epitaph.txt"
Y = -99
FORT = [("platform", -200, Y, -1300, 0), ("platform", 200, Y, -1300, 0), ("platform", -200, Y, -900, 0),
        ("platform", 200, Y, -900, 0), ("ramp", 0, Y, -1700, 0), ("wall", 0, 1, -1000, 0)]
SPAWN = (0, Y, -2250)


def partners(s):
    return [h for h in s.ok("construct", "humans")["humans"] if h["line"] == 13 and not h["me"]]


def run(s):
    from construct_blocks import walk
    import walk as W
    have = os.path.exists(os.path.join(ROOT, "game", s.copy, "nativePC", "lpc", TABLE))
    if not have:   # skip cleanly: Epitaph is private, train / pool copies usually don't have it
        s.check("skipped: Epitaph not installed in this copy (private converted data)", True, table=TABLE)
        return
    s.ok("construct", "enable")
    s.cleanups.append(lambda: s.call("construct", "off"))
    s.cleanups.append(lambda: s.call("construct", "new"))
    s.ok("warp", "table", TABLE)
    import door as D
    w = D.wait_load(timeout=90, instance=s.copy, agent=s.agent)
    s.check("Epitaph loaded", w.get("warp") == "done" and w.get("player"), warp=w.get("warp"))
    s.sleep(2.0)
    s.party(True)
    s.ok("construct", "bakescript", os.path.join(WORK, "lp1-port", "construct_bake.py"))
    s.cleanups.append(lambda: s.call("construct", "bakescript", "default"))
    s.ok("construct", "edit")
    s.ok("construct", "new")
    for p in FORT:
        s.ok("construct", "place", *p)
    sp = int(s.ok("construct", "place", "spawn", *SPAWN, 0)["new"].split()[0][1:])
    P0 = partners(s)
    s.log("partners before: %s" % [[round(v) for v in h["pos"]] for h in P0])
    t0 = s.gnow()
    s.ok("construct", "play", sp)
    st = None
    while s.gnow() - t0 < 150:
        s.sleep(0.5)
        st = s.call("construct", "status")
        if st.get("ok") and st.get("bake", {}).get("state") == "idle" and st.get("mode") == "play":
            break
    s.number("bake_s", round(s.gnow() - t0, 1), "s")
    bk = (st or {}).get("bake", {})
    s.check("play-test baked and played", st is not None and st.get("mode") == "play" and bool(bk.get("baked"))
            and not bk.get("error"), bake=bk, toast=(st or {}).get("toast"))
    P1 = partners(s)
    near = [h for h in P1 if abs(h["pos"][0] - SPAWN[0]) + abs(h["pos"][2] - SPAWN[2]) < 600]
    s.check("after the bake's reload every partner starts by the spawn", len(P1) >= 1 and len(near) == len(P1),
            gathered=(st or {}).get("gathered"), pos=[[round(v) for v in h["pos"]] for h in P1])
    side = W.Ours(s.copy, s.agent)
    s.cleanups.append(side.release)
    me = walk(s, side, (0, -1150), 7.0)
    s.check("you walked up the ramp onto the deck", abs(me[1] - 1) < 20 and me[2] > -1500, pos=me)
    best = None
    for _ in range(30):
        s.sleep(0.5)
        on = [h for h in partners(s) if h["pos"][1] > -30 and -1550 < h["pos"][2] < -650]
        if on:
            best = on
            break
    s.check("a partner followed you onto the deck", best is not None,
            partners=[[round(v) for v in h["pos"]] for h in partners(s)])
    s.ok("construct", "off")
