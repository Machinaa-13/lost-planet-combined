r"""Vs9 2026-12-22: Akrid hits on you in a VS (s104 uVs05, the mound uAk00) as LP1, on Normal and Extreme.
LP1 damageCore 0x00716950: one attack record for humans and VSs (400 / 700 / 500 / 300 by act; ours = LP1 / 10), an
enemy's body hit x 0.8 / 1 / 1.2 / 1.5 by level (0x009A33C0), and at 0x007172CF each hit on the unit you control costs
damage x 0.01 T-ENG: in a VS on every level. LP2 kept that last rule with its own damage (a tenth); in LP1 drain mode
ours takes LP1's (lp1_teng.cpp hkAddEnergy, [LP1Test] TengHitLp1; the VS damage: lp1_tough.cpp, [LP1Test] VsHitLp1).
Checks, per level: every uAk00 hit on the VS = LP1 / 10 x the level's scale (x LP1's weak-spot 1.4); T-ENG lost to hits = LP1's damage x 0.01.
Life really lost is compared, so LP2's own level scale (x2 on Extreme) would show.
Real LP1 (uVs05): Normal 700 x4; Extreme 600 / 450 / 840 / 1470 with T-ENG -6.0 / -4.75 / -8.65 / -14.7
(work\scratch\vs9\lp1_vshit_1.json / _3.json)."""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _diff1 as D  # noqa: E402
import vs_exit_lp1 as X  # noqa: E402
import vsdetail as V  # noqa: E402

NAME = "Akrid hits on your VS = LP1's damage and T-ENG loss (Normal, Extreme)"
NEEDS = None
TAGS = ("lp1", "s104", "vs", "difficulty", "vs9")
XFAIL = None


def level(s, lv):
    s.write("game.difficulty", D.LP2_VALUE[lv])
    s.warp("lp1 111")
    s.warp("lp1 104", fresh=True)
    X.skip_demos(s)
    s.sleep(2.0)
    s.call("cheat", "god", "on")
    s.call("cheat", "notarget", "on")
    vb, hb = X.board(s, "uVs05", lambda u: True)
    s.check("%s: in uVs05" % D.LEVELS[lv], hb is not None)
    if not hb:
        return
    s.sleep(1.5)
    V.settle_player(s)
    for _ in range(40):   # a VS hint page can still come up here and hold the game (vsdetail.settle_player)
        if s.call("write", "player.mLifeMax", "10000", unsafe=True).get("ok"):
            break
        s.call("write", "lp1.hintClose", 1)
        s.sleep(0.25)
    s.ok("write", "player.mLife", "10000", unsafe=True)
    s.write("player.mEnergy", 5000, unsafe=True)
    s.ok("mission", "fire", "s7")   # group 41 (the mound uAk00)
    nxt = s.call("mission", "tough", "dmglog", "on").get("next", 0)
    s.call("cheat", "god", "off")
    s.call("cheat", "notarget", "off")
    hl0, hd0 = s.read("teng.hitLoss"), s.read("teng.hitDrains")
    calls = []
    for i in range(10):
        s.teleport(-6168 + (1200 if i % 2 else 0), -17900, 2125)
        s.sleep(6.0)
        r = s.call("mission", "tough", "dmg", "since", str(nxt))
        calls = [d for d in r.get("calls", []) if d.get("class") == "uVs05" and d.get("att") == "uAk00" and d.get("in", 0) > 0
                 and not (d.get("att_act") == 0x109 and d.get("drop") == 0)]   # (1, 9): LP1 never lands it (Tough4), 0 here too
        if len(calls) >= 4:
            break
    s.call("mission", "tough", "dmglog", "off")
    s.call("cheat", "god", "on")
    s.call("cheat", "notarget", "on")
    s.check("%s: the mound uAk00 hit your VS" % D.LEVELS[lv], len(calls) >= 2, hits=len(calls))
    rows, bad = [], []
    for d in calls:
        a = int(d.get("att_act", -1))
        want = D.MELEE.get((a >> 8, a & 0xFF))
        want = None if want is None else want * D.DMG[lv]
        weak = d.get("vs_weak") or 1.0   # LP1's weak-spot factor (uVs05 shapes 3, 14, 15): x1.4, whole points
        full = None if want is None else (int(want * weak + 0.01) if weak != 1.0 else want)
        rows.append((hex(a), d["in"], "shape %d" % d["shape"], "x%.1f" % weak, d.get("drop"), full))
        if full is None or (weak != 1.0) != (d["shape"] in (3, 14, 15)) or not D.lost_ok(d, full):
            bad.append(rows[-1])
    s.check("%s: hits on the VS = LP1 / 10 per act x %.1f" % (D.LEVELS[lv], D.DMG[lv]), not bad, hits=rows[:12], bad=bad[:6])
    hl, hd = s.read("teng.hitLoss") - hl0, s.read("teng.hitDrains") - hd0
    dealt = sum(d["drop"] for d in calls)
    s.number("vs_teng_hit_loss_%s" % D.LEVELS[lv].lower(), round(hl, 2))
    s.check("%s: each hit on the VS cost LP1's damage x 0.01 T-ENG" % D.LEVELS[lv], hd >= len(calls) and abs(hl - dealt * 0.1) < 0.1 + 0.01 * dealt,
            drains=hd, hits=len(calls), loss=round(hl, 2), want=round(dealt * 0.1, 2))


def run(s):
    s.cleanups.append(lambda: s.write("game.difficulty", 0))
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.cleanups.append(lambda: s.call("write", "dev.keys", 0))
    s.ini("Rules.ThermalEnergy", "LP1 drain")
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    level(s, 1)
    level(s, 3)
