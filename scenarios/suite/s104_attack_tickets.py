r"""AttackWin 2026-12-23: LP1's attack tickets on LP1 stages (lp1_attackwin.cpp, [LP1Test] AttackWindow; notes
engine\ai-and-think.md "Attack tickets"). The Akrid scripts ask think condition 0x40000008 before an attack. LP1 gives
at most 1 / 3 / 5 / 10 starts per FRAME (kind 1: 5 / 10 / 25 / 50) while its window is open; LP2 caps the units
attacking AT ONCE (x0.8 for one player), counts times at 30 fps and lets Sepias / Trilids always pass.
Here, A/B in one copy (god on, partners off, as Foes2's s104_akrid_lp1_ai): s104's Sepias by the group-5 nests, then
group 2's Dongos; each spot with lp1.attackWindow 0 (LP2's rule) and 1 (LP1's), Normal and Extreme. Numbers: asks /
granted / refused per 10 s (run 1, Normal: Dongos LP2 0.8 starts per 10 s with 2.5 refused,
LP1's rule 4.2 with none; Sepias never refused by LP2: models 0x0B / 0x01 always pass)."""
import time

NAME = "s104: Akrid attack tickets follow LP1's rule (starts per frame), not LP2's (attackers at once)"
NEEDS = None
TAGS = ("lp1", "s104", "akrid", "attackwin")
XFAIL = None

ROUTE = [(-5747, -17975, 2156), (-7469, -18057, 1564), (-10984, -18305, 536), (-14575, -17959, -1086),
         (-15761, -17239, -3067), (-17111, -17144, -5538), (-14437, -17140, -9693)]
LP2_VALUE = {1: 0, 3: 2}   # LP1 level -> LP2 cInfoGame difficulty (Normal, Extreme)
SECS = 12


def window(s, rule, secs=SECS):
    s.write("lp1.attackWindow", rule)
    s.sleep(1.0)
    F = ("lp1.attackAsks", "lp1.attackGranted", "lp1.attackDenied", "lp1.attackClosed")
    a0 = [s.read(f, 0) for f in F]
    s.sleep(secs)
    a1 = [s.read(f, 0) for f in F]
    d = [round((b - a) * 10.0 / secs, 1) for a, b in zip(a0, a1)]
    return {"asks": d[0], "granted": d[1], "refused": d[2], "in_pause": d[3]}


def spot(s, name, lv):
    out = {}
    for rule in (0, 1):
        r = window(s, rule)
        out[rule] = r
        tag = "%s %s %s" % (name, {1: "Normal", 3: "Extreme"}[lv], "LP1" if rule else "LP2")
        s.log("    %s rule: per 10 s %s" % (tag, r))
        s.number(tag.replace(" ", "_") + "_granted", r["granted"])
        s.number(tag.replace(" ", "_") + "_refused", r["refused"])
    return out


def run(s):
    s.call("cheat", "god", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    old = s.read("lp1.attackWindow", 1)
    s.cleanups.append(lambda: s.write("lp1.attackWindow", old, undo=False))
    res = {}
    for lv in (1, 3):
        s.write("game.difficulty", LP2_VALUE[lv])
        s.warp("lp1 104")
        s.teleport(-5746.6, -17934.7, 2156.0, settle=0)
        s.sleep(2)
        s.teleport(-9800.0, -18275.0, 400.0, settle=0)
        s.sleep(3)
        res[("sepia", lv)] = spot(s, "sepias", lv)
        for p in ROUTE:
            s.teleport(*p, settle=0)
            s.sleep(2)
        s.teleport(-12400, -17150, -14800, settle=0)
        s.sleep(4)
        res[("dongo", lv)] = spot(s, "dongos", lv)
    asks = sum(r[k]["asks"] for r in res.values() for k in (0, 1))
    s.check("s104's Akrid ask for attack tickets (condition 0x40000008) in ours", asks > 0, asks=asks)
    for (who, lv), r in res.items():
        lp1, lp2 = r[1], r[0]
        lvn = {1: "Normal", 3: "Extreme"}[lv]
        # LP1 0x009A4120 refuses only in the pause after a window (no start for a whole window) or past the per-frame max
        s.check("%s %s, LP1's rule: refusals only in the pause or past %d starts in one frame" % (who, lvn, {1: 3, 3: 10}[lv]),
                lp1["refused"] - lp1["in_pause"] <= 0.5, lp1=lp1)
    for lv in (1, 3):
        lp1, lp2 = res[("dongo", lv)][1], res[("dongo", lv)][0]
        s.check("Dongos %s: LP1's rule starts at least as many attacks as LP2's attackers-at-once cap"
                % {1: "Normal", 3: "Extreme"}[lv], lp1["granted"] >= lp2["granted"], lp1=lp1, lp2=lp2)
