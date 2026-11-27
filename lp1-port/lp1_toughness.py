r"""LP1 enemy toughness table for lp1_tough.cpp (Akfix, 2026-11-24). LP1 stages only (the DLL reads it only while an LP1
stage's mission runs; LP2 chapters keep Capcom's class values).
  python lp1_toughness.py [--out <game>\nativePC\lpc] [--dry]   -> lpc\lp1_toughness.ini ([Life] <class>=<factor>)

The factor makes ours' hits-to-kill equal LP1's: factor = (LP1 life / LP1 damage per hit) x ours damage per hit / ours
class life. Measured with the machine gun, body hits (weak points apart), 2026-11-24:
  LP1 (game\LP1m, rig build-akfix: `mouse btn 0 1` held, work\scratch\akfix\lp1_ttk.py): 100 per hit on uAk09 (48 of
      49 hits; one 500 = its weak spot), uAk0E 100, uAk0B two hits (180 life).
  ours (game\LP2c, dev.fire, work\scratch\akfix\ours_ttk.py): 10 per body hit on uAk09 (60 on its weak spot).
So both games' MG: LP2 = LP1 / 10, the same as your life (LP1 1000 = ours 100): factor = (LP1 life / 10) / ours life.
LP1 lives: Parity's LP1 tour snapshots (work\scratch\parity\run1\*\lp1.json). Classes whose hits-to-kill already match
(uAk01: one hit in both, uAk40: 30000 / 10 = 3000 = ours) are left out (1.0). The Green Eye (uAk20 host, only weak
points take damage) and the weak-point multipliers (LP1 x5, LP2 x6 on uAk09) are not in this table yet; nor the
shotgun / grenades / VS gatling (not measured: their LP1 / LP2 ratio may differ from the MG's)."""
import argparse, os, sys
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mtlib  # noqa: E402

# class: (LP1 life, ours class life)
LIVES = {
    "uAk09": (7500, 2000),    # Dongo
    "uAk00": (18000, 5400),   # Chryatis (mound / roof)
    "uAk0D": (1500, 240),     # nest
    "uAk0E": (1500, 300),     # nest
    "uAk0B": (180, 24),       # Sepia
    "uAk20": (29800, 480),    # Green Eye (s223's uAk10 runs on a uAk20 host; Tough4): LP1 life 29800 (LP1h unit read)
}
LP2_PER_LP1 = 0.1   # MG damage per body hit: ours 10 / LP1 100


# Weak points (Tough, 2026-11-24): class -> (LP1 weak multiplier, ours weak multiplier, ours weak shape numbers).
# Measured with the machine gun: LP1 rig hitlog (damage core 0x00716950) / ours `mission tough hits` + the slot-174
# watch (shape number = the virtual's 2nd argument). uAk09: LP1 500 / 100 = x5 (data +0x3C 5.0), ours 60 / 10 = x6 on
# shape 0 (its back sac). lp1_tough.cpp scales a hit on those shapes by LP1 / ours before LP2's own multiplier.
WEAK = {
    "uAk09": (5.0, 6.0, (0,)),
}
# Blasts (Tough2, 2026-11-25): <shell class>@<LP2 damage> -> LP1 damage / 10, flat (LP2's weak multiplier taken out).
# LP1 hand grenade (G): 1300 in each of 6 blast hits on a pinned Dongo (LP1h rig hitlog, data 0x514) = 6 to kill 7500.
# Ours uWp15 (dev.fire 2): uShellA3 owned by you, 120 in every blast hit (x6 = 600 on the Dongo's back shape 0).
BLAST = {
    "uShellA3@120": 1300 * 0.1,   # LP2 hand grenade blast -> LP1's 130: 6 to kill a 750 Dongo, as LP1
}
# Akrid attacks on humans (you, partners) on LP1 stages: <attacker class>=<factor> (attacker = the shell / unit that
# hit, or its owner). factor = (LP1 damage / 10) / ours damage per attack, measured (see MELEE_EVIDENCE).
# Measured 2026-11-25 (Tough2): LP1 = LP1h rig hitlog on you (work\scratch	ough2\lp1_melee2.py, s104), ours = LP2x
# `mission tough dmglog` on you (ours_melee2.py, s104), damage per attack:
#   uAk09 Dongo   LP1 400 (x5) / 500 (x1)   ours 60 / 75 (acts 0x0102 / 0x0107)   -> 40/60 = 50/75 = 0.6667
#   uAk0B Sepia   LP1 120 (Akfix, 7 bites)  ours 45                               -> 12/45 = 0.2667
#   uAk01 Trilid  LP1 80 (x2)               ours 32 (x4)                          -> 8/32 = 0.25
# Not measured (factor 1 = LP2's): uAk00 Chryatis, uAk40 boss; the Green Eye's lunge is lethal in both (Akfix).
MELEE = {
    "uAk09": 40.0 / 60.0,
    "uAk0B": 12.0 / 45.0,
    "uAk01": 8.0 / 32.0,
    # Tough4 2026-11-26: uAk00 (s104 group 41) per act, LP1h rig hitlog on you (lp1_melee4.py, 4 runs, ~8 min) vs LP2x
    # dmglog with the attacker's act (ours_melee4.py). Both games run the same think script (same act numbers / lengths).
    #   act (1,0) / (1,1): LP1 400 at +2.8 s    ours 60   -> 40/60
    #   act (1,2) / (1,3): LP1 700 at +1.9 s    ours 90   -> 70/90   (or a 0-damage knock wave: both games)
    #   act (1,0xA) / (1,0xB) (mirror pair, 2.7 s in both): LP1 500 at +0.9 s, ours 75 at +0.8 s -> 50/75
    #   act (1,0x10):      LP1 300 at +1.95 s   ours 45   -> 30/45   (after up to 3 knock waves: both games)
    #   act (1,9) circling at ~4 m: LP1 never hits (minutes beside it); ours hit 80 at 3.6 m -> -1 = the hit is dropped
    # Timing / reach match (same acts, lengths, hit moments: (1,1) +2.8 s both; hits 5.7-9.9 m from its root in both).
    "uAk00": 40.0 / 60.0,
    "uAk00@1.2": 70.0 / 90.0,
    "uAk00@1.3": 70.0 / 90.0,
    "uAk00@1.9": -1,
    # uAk40 (s111 boss): LP1 800 (acts (1,6) / (1,0x40) / (1,0x42)) and touch 50 = ours 80 / 5 already (factor 1);
    # ours' (1,2) / (1,4) hit 60, LP1's not seen to hit in 2 runs (6 min): left at LP2's value.
}


# Green Eye weak points (Tough4, 2026-11-26): LP1 uAk10::damageFilter 0x00774390 sends a hit on shape 0x30..0x37 to
# part 0..7 and 0x38..0x3B to parts 11..8 (damage capped by the part's life; a broken part takes nothing), 0x3C / 0x3D
# take the whole damage, every other shape none. Part lives read from LP1h (uAk10 +0x1124 -> +0x38, s223 group 10 and
# 100): 2200 2000 1800 1600 2200 2000 1800 1600 1400 1400 1400 1400. LP1 MG on a weak point: 100 per hit (94-103 at
# 15 m, x1 = a Dongo body hit), so a weak point breaks after 14-22 MG hits; the 12 parts hold 20800 < its 29800 life.
# Ours' hit shapes are LP1's (lp1_ak10.py converts ak10's HIT 1:1), lp1_tough.cpp applies this per hit (LP2 scale /10).
PARTS = {
    "uAk20": ([2200, 2000, 1800, 1600, 2200, 2000, 1800, 1600, 1400, 1400, 1400, 1400],
              {0x30 + i: i for i in range(8)} | {0x38: 11, 0x39: 10, 0x3A: 9, 0x3B: 8, 0x3C: -1, 0x3D: -1}),
}


def table():
    return {c: round(l1 * LP2_PER_LP1 / l2, 4) for c, (l1, l2) in LIVES.items()}


def weak_table():
    # a hair above LP1 / ours: LP2 truncates the scaled damage (10 x 0.833333 x 6 = 49.99 -> 49, LP1 500 / 10 = 50)
    # third field: LP2's own multiplier (lp1_tough.cpp takes it back out of a blast hit)
    return {c: "%.5f:%s:%g" % (l1 / l2 + 5e-5, ",".join(str(x) for x in sh), l2) for c, (l1, l2, sh) in WEAK.items()}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default=os.path.join(mtlib.ROOT, "game", "LP2", "nativePC", "lpc"))
    ap.add_argument("--dry", action="store_true")
    a = ap.parse_args()
    t = table()
    lines = ["; LP1 enemy toughness (work\\lp1-port\\lp1_toughness.py, Akfix). Generated; LP1 stages only.",
             "; factor x LP2 class life = LP1 hits-to-kill with the machine gun (body hits)", "[Life]"]
    lines += ["%s=%g" % (c, f) for c, f in sorted(t.items())]
    lines += ["", "; LP1 weak-point multiplier / ours, on ours' weak shapes: <class>=<scale>:<shape>[,<shape>...] (Tough)", "[Weak]"]
    lines += ["%s=%s" % (c, v) for c, v in sorted(weak_table().items())]
    lines += ["", "; LP1 blast damage / 10, flat, on LP1-stage enemies: <shell>@<LP2 damage>=<damage> (Tough2)", "[Blast]"]
    lines += ["%s=%g" % (k, v) for k, v in sorted(BLAST.items())]
    lines += ["", "; LP1 part lives / 10 (weak points capped per part) and hit shape -> part (-1 = whole damage), others 0 (Tough4)", "[Parts]"]
    lines += ["%s=%s" % (c, ",".join("%g" % (v * LP2_PER_LP1) for v in lv)) for c, (lv, sh) in sorted(PARTS.items())]
    lines += ["[PartShapes]"]
    lines += ["%s=%s" % (c, ",".join("%d:%d" % kv for kv in sorted(sh.items()))) for c, (lv, sh) in sorted(PARTS.items())]
    lines += ["", "; Akrid attacks on humans on LP1 stages: <attacker class>[@<mode>.<step>]=<factor> (Tough2, Tough4)", "[Melee]"]
    lines += ["%s=%.5f" % (k, v) if v >= 0 else "%s=-1" % k for k, v in sorted(MELEE.items())]
    text = "\r\n".join(lines) + "\r\n"
    print(text)
    if not a.dry:
        p = os.path.join(a.out, "lp1_toughness.ini")
        tmp = p + ".tmp"
        with open(tmp, "w", newline="") as f:
            f.write(text)
        os.replace(tmp, p)   # a new file (never writes through a hard link)
        print("written", p)


if __name__ == "__main__":
    main()
