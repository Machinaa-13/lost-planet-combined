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
import argparse, os, struct, sys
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
    "uVs05": (5000, 600),     # s104's Vital Suit (LP1 record 0x00CACDC8; Tank): suits that aren't the enemy's get it without the co-op factor
    "uHm43": (500, 120),      # pirate (Guns 2026-12-24): MG 5 hits, rifle 2; real LP1 675 on Extreme (x1.35, lp1_enemylife.cpp)
    "uAk20": (29800, 480),    # Green Eye (s223's uAk10 runs on a uAk20 host; Tough4): LP1 life 29800 (LP1h unit read)
}
LP2_PER_LP1 = 0.1   # MG damage per body hit: ours 10 / LP1 100


# Weak points (Tough, 2026-11-24): class -> (LP1 weak multiplier, ours weak multiplier, ours weak shape numbers).
# Measured with the machine gun: LP1 rig hitlog (damage core 0x00716950) / ours `mission tough hits` + the slot-174
# watch (shape number = the virtual's 2nd argument). lp1_tough.cpp scales a hit on those shapes by LP1 / ours before
# LP2's own multiplier. uAk09, shape 0 (its back sac): x6 in both games. Guns1 2026-12-23: LP1's record says x6
# (CoreDamageRatio) and LP1b's machine gun did 600 on 13 of 13 back hits from 3.6-9 m; Tough's "x5" was one hit of 500
# from ~11 m, where the distance falloff already takes 1 / 6. The entry stays (scale 1) for its third field: LP2's x6
# is taken back out of a grenade blast.
WEAK = {
    "uAk09": (6.0, 6.0, (0,)),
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
    # uAk40 (s111 boss): LP1 800 (acts (1,6) / (1,0x40) / (1,0x42)) and touch 50 = ours 80 / 5 already (factor 1).
    # Tough5 2026-11-26: acts (1,2) / (1,4) do hit in LP1 too, for 600 (= ours 60, factor 1): uAk15's mode-1 acts 0..5
    # (0x00759F10) play motions 0x32..0x35 / 0x45 / 0x46, and each motion's group-0 events switch hit shapes on with an
    # attack record (uCharacter::vfunc_208 0x00700F60: bits 8..15 -> id = shape << 8 | record, table unit +0x1128 =
    # 0x00CA2B18 for uAk40: records 0 / 1 = 600, 2 / 3 = 800, 4 = touch 50). ak15.lmt motion 0x34 (act 2): shape 0x1B
    # with record 1 (600) frames 30..40; 0x45 (act 4): shapes 0x1C / 0x1B with records 0 / 1 (600) frames 38..48. LP2's
    # ak15.lmt has the same events and ours hits 60 in both acts (Tough4): already LP1 / 10. LP1's runs only never had
    # you in reach of those shapes. (Checked the method on uAk09: act (1,2) -> record 1 = 400, as LP1h measured.)
    # uAk00 act (1,3) (Tough5): motion 0x34 (0x00B70920; LP2's uAk00::vfunc_93 table 0x01420CE8 too) with record 1 =
    # 700 on frames 86..91, the same record as (1,2) (motion 0x35): LP1 700, ours 90 in both -> 70/90 is right.
}


# Distance falloff (Tough5, 2026-11-26). Both damage cores scale a human's / VS's shot beyond 10 m by
# max(0, 1 - k x d x 0.001) (d cm, shell start -> hit point). LP1's k = its shot table 0x00CB5018 (0x40 per shot type,
# +0x24; uWp01 MG type 0, uWp05 shotgun pellet 7, uWp41 VS gatling 10; uShellEffect00 +0x128 -> entry), read here from
# LostPlanetDX10.exe. LP2's k (shell +0xD54 data +0x2C) measured on LP2x (work\scratch\tough5\ours_falloff_*.json):
# MG uShell00@10 0.12, shotgun pellet uShell00@8 0.15, gatling uShell00@13 0.05, grenade blast uShellA3@120 0 (LP1's
# uShellEffectA3 blast: 0, LP1h rig). Key = <what hit>@<LP2 damage> (the [Blast] form) -> LP1's k; equal k = no change.
# LP1 measured (LP1h rig hitlog, MG on a Dongo, damage per hit at 5 / 10 / 15 / 20 / 30 m): 100 100 80 75 58.
FALLOFF = {   # key -> (LP1 shot type in 0x00CB5018, or a fixed k)
    "uShell00@10": 0,    # MG (LP2 0.12 -> LP1 0.15)
    "uShell00@8": 7,     # shotgun pellet (0.15 both)
    "uShell00@13": 10,   # VS gatling (0.05 both)
    "uShellA3@120": 0.0,   # hand grenade blast (0 both: flat)
}
LP1_SHOT_TABLE = 0x00CB5018


def falloff_table():
    pe = mtlib.PE(mtlib.LP1_EXE)
    out = {}
    for k, v in FALLOFF.items():
        if isinstance(v, float):
            out[k] = v
            continue
        raw = pe.raw(LP1_SHOT_TABLE + v * 0x40 + 0x24, 4)
        if raw is None:
            raise SystemExit("LP1 shot table not readable in %s" % mtlib.LP1_EXE)
        out[k] = round(struct.unpack("<f", raw)[0], 4)
    return out


# Green Eye weak points (Tough4, 2026-11-26): LP1 uAk10::damageFilter 0x00774390 sends a hit on shape 0x30..0x37 to
# part 0..7 and 0x38..0x3B to parts 11..8 (damage capped by the part's life; a broken part takes nothing), 0x3C / 0x3D
# take the whole damage, every other shape none. Part lives read from LP1h (uAk10 +0x1124 -> +0x38, s223 group 10 and
# 100): 2200 2000 1800 1600 2200 2000 1800 1600 1400 1400 1400 1400. LP1 MG on a weak point: 130 near, 94-103 at
# 14-18 m (Guns1 2026-12-23: x1.3 = its CoreDamageRatio on every weak shape 0x30..0x3D, then the distance falloff: 102 and
# 103 can't come from a 100 shot), so a weak point breaks after 11-17 near MG hits; the 12 parts hold 20800 < its 29800 life.
# Ours' hit shapes are LP1's (lp1_ak10.py converts ak10's HIT 1:1), lp1_tough.cpp applies this per hit (LP2 scale /10).
PARTS = {
    "uAk20": ([2200, 2000, 1800, 1600, 2200, 2000, 1800, 1600, 1400, 1400, 1400, 1400],
              {0x30 + i: i for i in range(8)} | {0x38: 11, 0x39: 10, 0x3A: 9, 0x3B: 8, 0x3C: -1, 0x3D: -1}),
}


PART_WEAK = {"uAk20": 1.3}   # LP1 uAk10's CoreDamageRatio 130 % (0x007022C0), on every weak shape (0x00774370)


# Green Eye look and weak-shape stages (Tough5, 2026-11-26), read from LostPlanetDX10.exe:
# - break records 0x00CA6C00 (0x20 each: part, hit shape, wait in LP1 frames, mesh group hidden, mesh group shown,
#   joint bits, effect, effect; uAk10::vfunc_151 0x00783B00 -> 0x00781460), 12 used;
# - the setup's draw bits: uAk10::setup 0x0077D990 `AND [ESI+0x12C], imm` at 0x0077DA9A / `AND [ESI+0x130], imm` at
#   0x0077DAA4 (0x0403FFFF / 0xFFFFFC00). LP1h checked: group 10 / 100 units read 0x0403FFFF / 0xFFFFFC00, part 0's
#   break -> 0x0443BFFF 0.41-0.60 s later. lp1_tough.cpp runs the stages (shell opening, inner sacs, core) itself.
GE_BREAKS = 0x00CA6C00
GE_MASK_INSNS = ((0x0077DA9A, bytes.fromhex("81a62c010000")), (0x0077DAA4, bytes.fromhex("81a630010000")))


def green_eye_tables():
    pe = mtlib.PE(mtlib.LP1_EXE)
    recs = []
    for i in range(12):
        part, shape, wait, off, on, joints, efa, efb = struct.unpack("<8i", pe.raw(GE_BREAKS + i * 0x20, 0x20))
        if part != i or not 0x30 <= shape <= 0x3B:
            raise SystemExit("Green Eye break record %d unexpected in %s" % (i, mtlib.LP1_EXE))
        recs.append("%d:0x%02X:%d:%d:%d" % (part, shape, wait, off, on))
    mask = []
    for va, op in GE_MASK_INSNS:
        b = pe.raw(va, 10)
        if b[:6] != op:
            raise SystemExit("uAk10 setup mask instruction at 0x%08X unexpected" % va)
        mask.append("0x%08X" % struct.unpack_from("<I", b, 6)[0])
    return {"uAk20": ",".join(recs)}, {"uAk20": ",".join(mask)}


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
    lines += ["; LP1's weak-spot factor on those shapes, before the distance falloff (Guns1)", "[PartWeak]"]
    lines += ["%s=%g" % kv for kv in sorted(PART_WEAK.items())]
    brk, msk = green_eye_tables()
    lines += ["", "; Green Eye part breaks (LP1 0x00CA6C00): <part>:<shape>:<wait LP1 frames>:<group off>:<group on>, and the setup's group draw bits (Tough5)", "[PartBreak]"]
    lines += ["%s=%s" % kv for kv in sorted(brk.items())]
    lines += ["[PartMask]"]
    lines += ["%s=%s" % kv for kv in sorted(msk.items())]
    lines += ["", "; LP1's distance falloff k (1 - k x m beyond 10 m) per shot: <what hit>@<LP2 damage>=<LP1 k> (Tough5)", "[Falloff]"]
    lines += ["%s=%g" % (k, v) for k, v in sorted(falloff_table().items())]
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
