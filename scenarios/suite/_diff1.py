r"""Diff1 2026-12-10 (P9, other difficulties): shared check for the four per-difficulty scenarios (helper, not a scenario).
LP1 at each level (real LP1 via lp1door, work\scratch\diff1\lp1_sets.json; LP1 code in notes\engine\ai-and-think.md
"Difficulty: what LP1 changes per level") vs ours with game.difficulty set:
- difficulty-masked objects (ObjSet userData[15], lp1_match.cpp): s104 uOm7003 3/3/3/4, uOm7100 2/2/2/0, uAk00 2/2/2/3,
  uAk09 5/5/6/6, uAk0E 8/8/8/10; s111 uOm7003 2/2/2/1, uOm7100 2/2/2/0, uVs04 2/2/1/0, uAk09 0/0/2/4 (Easy..Extreme)
- enemy senses x0.8 / 1 / 2 / 2, Extreme: enemies sense you outright (lp1_difficulty.cpp)
- enemy shell aim threshold 4 / 8 / 12 / 16 (LP1 tables by level; LP2 indexed them by its own value)
- your damage from the s104 mound uAk00 = LP1 / 10 per act x LP1's enemy damage by level (0x009A33C0: 0.8 / 1 / 1.2
  / 1.5; Diff2: real LP1 Extreme 450 / 1050 = 300 / 700 x 1.5)
- LP1 drain T-ENG: a hit on you costs LP1's damage x 0.01 T-ENG on Extreme only (Diff2, LP1 damageCore 0x007172CF)."""
LEVELS = ("Easy", "Normal", "Hard", "Extreme")
LP2_VALUE = {0: 3, 1: 0, 2: 1, 3: 2}   # LP1 level -> LP2 cInfoGame difficulty
SETS = {"s104": {"uOm7003": (3, 3, 3, 4), "uOm7100": (2, 2, 2, 0), "uAk00": (2, 2, 2, 3), "uAk09": (5, 5, 6, 6),
                 "uAk0E": (8, 8, 8, 10)},
        "s111": {"uOm7003": (2, 2, 2, 1), "uOm7100": (2, 2, 2, 0), "uVs04": (2, 2, 1, 0), "uAk09": (0, 0, 2, 4)}}
FACTOR = (0.8, 1.0, 2.0, 2.0)
AIM = (4, 8, 12, 16)
DMG = (0.8, 1.0, 1.2, 1.5)
MELEE = {(1, 0): 40.0, (1, 1): 40.0, (1, 2): 70.0, (1, 3): 70.0, (1, 0xA): 50.0, (1, 0xB): 50.0, (1, 0x10): 30.0}


def lost_ok(d, want, tol=0.6):
    """The life lost is `want`, or twice that when this hit's record has a critical chance (hit +0x42, %; both games roll
    it and double the damage)."""
    lost = d.get("drop", -1)
    return abs(lost - want) <= tol or ((d.get("crit") or 0) > 0 and abs(lost - 2 * want) <= 2 * tol)


def count(s, cls):
    r = s.units("--class", cls, "--kind", "all", "--limit", "0")
    r = r if isinstance(r, list) else r.get("units", [])
    return sum(1 for u in r if u.get("class") == cls)   # --class uAk09 also lists uAk40 (s111's boss)


def run_level(s, lv):
    s.cleanups.append(lambda: s.call("party", "on"))
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.cleanups.append(lambda: s.call("mission", "tough", "dmglog", "off"))
    s.cleanups.append(lambda: s.call("write", "player.mLife", "100", unsafe=True))
    s.cleanups.append(lambda: s.call("write", "player.mLifeMax", "100", unsafe=True))
    s.write("game.difficulty", LP2_VALUE[lv])
    s.ini("Rules.ThermalEnergy", "LP1 drain")
    for st in ("s111", "s104"):   # s104 last: the senses / damage part runs there
        s.warp("lp1 " + st[1:], fresh=True)
        s.wait_frames(60)
        s.check("%s: LP1 level %d (%s) seen by our LP1 rules" % (st, lv, LEVELS[lv]), s.read("lp1.diffLevel") == lv,
                level=s.read("lp1.diffLevel"))
        got = {c: count(s, c) for c in SETS[st]}
        want = {c: v[lv] for c, v in SETS[st].items()}
        for c in got:
            s.number("%s_%s" % (st, c), got[c])
        s.check("%s: difficulty sets as LP1 on %s" % (st, LEVELS[lv]), got == want, got=got, want=want)
    s.check("aim tables are LP1's on an LP1 stage", s.read("lp1.diffAimLp1") == 1)
    aim = s.read("lp1.diffAimTable")
    s.number("aim_threshold", aim)
    s.check("enemy shell aim threshold = LP1's %d on %s" % (AIM[lv], LEVELS[lv]), aim == AIM[lv], aim=aim)
    f = s.read("lp1.diffSenseFactor")
    s.check("enemy sense factor = LP1's x%.1f" % FACTOR[lv], abs(f - FACTOR[lv]) < 1e-3, factor=f)
    # wake the mound group (41) and stand by it: senses run, and its hits on you are LP1 / 10 per act
    sc0, fo0 = s.read("lp1.diffSenseScaled"), s.read("lp1.diffSenseForced")
    st = s.call("mission", "tough")
    if not (st.get("melee_rules") or 0) >= 4:
        s.check("[Melee] uAk00 rules installed (python lp1-port/lp1_toughness.py)", False, melee_rules=st.get("melee_rules"))
        return
    s.ok("party", "off")
    s.ok("mission", "fire", "s7")
    s.ok("cheat", "god", "off")
    s.ok("cheat", "notarget", "off")
    s.wait_frames(30)
    s.teleport(-6168, -17900, 2125, settle=0.5)
    s.ok("write", "player.mLifeMax", "10000", unsafe=True)
    s.ok("write", "player.mLife", "10000", unsafe=True)
    nxt = s.call("mission", "tough", "dmglog", "on").get("next", 0)
    s.write("player.mEnergy", 9000, unsafe=True)
    hl0, hd0 = s.read("teng.hitLoss"), s.read("teng.hitDrains")
    for i in range(8):
        s.sleep(6.0)
        s.teleport(-6168 + (1200 if i % 2 == 0 else 0), -17900, 2125)
    scaled = s.read("lp1.diffSenseScaled") - sc0
    forced = s.read("lp1.diffSenseForced") - fo0
    s.number("senses_scaled", scaled)
    s.number("senses_forced", forced)
    if lv == 1:
        s.check("Normal: no sense scaled (LP1 x1)", scaled == 0, scaled=scaled)
    elif lv == 3:   # Extreme answers an enemy's test outright before the scalers run
        s.check("Extreme: enemy senses scaled or answered (LP1 x2 / outright)", scaled + forced > 0, scaled=scaled, forced=forced)
    else:
        s.check("%s: enemy senses scaled (LP1 x%.1f)" % (LEVELS[lv], FACTOR[lv]), scaled > 0, scaled=scaled)
    if lv == 3:
        s.check("Extreme: enemies sense you outright (LP1)", forced > 0, forced=forced)
    else:
        s.check("%s: no outright senses (Extreme only)" % LEVELS[lv], forced == 0, forced=forced)
    calls = [d for d in s.call("mission", "tough", "dmg", "since", nxt).get("calls", [])
             if d.get("class") == "you" and d.get("att") == "uAk00" and (d.get("in") or 0) > 0]
    s.number("uak00_hits", len(calls))
    bad = []
    for d in calls:
        a = int(d.get("att_act", -1))
        want = MELEE.get((a >> 8, a & 0xFF))
        want = None if want is None else want * DMG[lv]
        if want is None or not lost_ok(d, want):   # Vs9: the life really lost (LP2's own level scale runs after "out")
            bad.append((hex(a), d["in"], d["out"], d.get("drop"), want))
    s.check("uAk00 hits on you = LP1 / 10 per act x %.1f on %s (LP1's enemy damage by level)" % (DMG[lv], LEVELS[lv]), not bad,
            hits=[(hex(int(d.get("att_act", -1))), d["in"], d["out"], d.get("drop")) for d in calls][:12], bad=bad[:6])
    hl, hd = s.read("teng.hitLoss") - hl0, s.read("teng.hitDrains") - hd0
    dealt = sum(d.get("drop", 0) for d in calls)
    s.number("teng_hit_loss", round(hl, 2))
    if lv == 3:
        s.check("Extreme: each hit on you cost LP1's damage x 0.01 T-ENG (LP1 drain)", hd == len(calls) and abs(hl - dealt * 0.1) < 0.05,
                drains=hd, hits=len(calls), loss=hl, want=dealt * 0.1)
    else:
        s.check("%s: hits cost no T-ENG (Extreme only)" % LEVELS[lv], hd == 0, drains=hd, loss=hl)
