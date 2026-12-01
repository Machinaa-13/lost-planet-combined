"""LP1 scripted-entrance assets for Missions 0/1 (Audit, 2026-11-06). Python 3 stdlib + the project's converters.

  python lp1_audit.py [--out <game>\\nativePC\\lpc] [--dry]

What it writes (new files only; Flake's / Chime's converters do the work, this only picks the LP1 pieces):
  * s104's roof Akrid (uAk00 variant 5, group 42) entrance, LP1 uAk00::state10 0x00734C90:
      - LP1 effect lists the state requests by id through FUN_0067C1C0 (= sPlanetEffect::create by id, table
        FUN_00679640 kind 5): 0x5000112 = effect\\sl_SCR\\sl_s104\\s10425 (roof dust, 3 thumps), 0x5000110 = s10415 and
        0x5000111 = s10422 (glass bursting); world-placed sets (their instances sit at the warehouse skylight,
        -13843 -15xxx -11204), so they are converted like scenery sets and spawned at the origin:
        lpc\\fx\\event\\s104\\<set>.efl + lpc\\fx\\event\\s104\\fx.txt ("res" lines: textures / anims to load first).
      - LP1's SE bank EF\\EF_AK00_TOJO (s104.arc, requests 0/2/4/6/8/10) as a 2D LP2 bank lpc\\voice\\EF_AK00_TOJO
        (Chime's lp1_voice.build_se_bank; the DLL plays it through Lp1AudioCue("se EF_AK00_TOJO <req>")).
LP2 kept the rest of the state (uAk00 0x00A03B00: timers, shakes, motions, mission [5] flags) but dropped these calls.
Run time: work\\dll\\src\\lp1\\lp1_audit.cpp.
"""
import argparse, json, os, sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mtlib  # noqa: E402

B = chr(92)
GAME_LPC = os.path.join(mtlib.ROOT, "game", "LP2", "nativePC", "lpc")

EVENT_SETS = {   # stage -> LP1 effect sets spawned by unit code at their own world positions
    "s104": ["s10425", "s10415", "s10422"],
}
# Lumen9 2026-11-29: sets LP1 keeps after the entrance ("set <efl> keep": lp1_audit.cpp doesn't end them after 12 s).
# Real LP1 (LP1r, s104 z_roof_in after the roof Akrid's entrance): the snow falling through the broken skylight is
# the uPlanetEffectEdit units FUN_0067C1C0 made at the entrance (hidden alone: the column is gone; core weather 0
# there, the skylight's light shaft is a scenery set). s10415's four elements have LP1 loop count 0 (+0x84 = emit
# forever: the haze, the floor quad, the GPU flakes); s10422 (loops 1..30, the glass burst) and s10425 (loops 2, the
# roof thumps' dust) end by themselves, as their converted LP2 blocks (+0xAC loops) do.
EVENT_KEEP = {"s104": {"s10415"}}
SE_BANKS = [("s104", B.join(("EF", "EF_AK00_TOJO", "EF_AK00_TOJO")), "EF_AK00_TOJO"),
            # Akfix 2026-11-24: s223's tutorial Akrid entrance (LP1 uAk09::vfunc_52 0x00754930; lp1_akfix.cpp plays request 0)
            ("s223", B.join(("EF", "EF_AK09_TOJO", "EF_AK09_TOJO")), "EF_AK09_TOJO")]


def convert_event_sets(stage, out, dry=False):
    import lp1_effects as F, lp2_efl as L
    cv = F.Converter(stage, out, print)
    rep = {}
    lines = ["# lp1_audit event effects for %s (lp1_audit.py, Audit). Generated; do not edit." % stage,
             "# res <class> <path>   load (flag 1) before spawning; set <efl>"]
    body = []
    for short in EVENT_SETS.get(stage, []):
        name = B.join(("effect", "sl_SCR", "sl_" + stage, short))
        d = cv.find(F.T_ESL, name)
        if d is None:
            rep[short] = "missing in %s.arc" % stage
            continue
        s = F.Lp1Set(name, d)
        els, skipped = [], {}
        for inst in s.instances:
            el = s.elements[inst["elem"]]
            if el.type == 7:
                made, why = cv.flare(inst, el), None
            else:
                el2, why = cv.element(inst, el)
                made = [el2] if el2 else []
            if not made:
                skipped[why] = skipped.get(why, 0) + 1
                continue
            for el2 in made:
                blk = bytearray(el2.blocks[0]); L.setf(blk, 0, "I", 0xFFFFFFFF); el2.blocks[0] = bytes(blk)
                els += F.split_big(el2)
        rel = "lpc" + B + "fx" + B + "event" + B + stage + B + short
        if els and not dry:
            cv.write(rel + ".efl", L.build(F.draw_order(els)))
        if els:
            body.append("set " + rel + (" keep" if short in EVENT_KEEP.get(stage, ()) else ""))   # Lumen9 2026-11-29
        rep[short] = dict(instances=len(s.instances), elements=len(els), skipped=skipped)
        print("%s %s: instances %d -> elements %d, skipped %s" % (stage, short, len(s.instances), len(els), skipped or "-"))
    lines += ["res %s %s" % r for r in cv.resources] + body
    if not dry:
        cv.write("lpc" + B + "fx" + B + "event" + B + stage + B + "fx.txt", ("\n".join(lines) + "\n").encode())
    return rep


def convert_se(out, dry=False):
    import lp1_voice as V
    V.OUT = os.path.join(out, "voice")   # write next to --out's lpc (a game copy), not always game\LP2
    man = {"banks": {}}
    rep = {}
    for arc, path, name in SE_BANKS:
        if dry:
            rep[name] = "dry"
            continue
        V.build_se_bank(arc, path, name, man)
        rep[name] = man["banks"].get(name, {}).get("requests", "MISSING %s" % man.get("missing"))
        print("SE %s from %s.arc: %s" % (name, arc, rep[name]))
    return rep


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default=GAME_LPC)
    ap.add_argument("--dry", action="store_true")
    a = ap.parse_args()
    rep = {"fx": {}, "se": {}}
    for st in EVENT_SETS:
        if os.path.exists(os.path.join(mtlib.WORK, "STOP")):
            print("work\\STOP: stopping")
            return
        rep["fx"][st] = convert_event_sets(st, a.out, a.dry)
    rep["se"] = convert_se(a.out, a.dry)
    if not a.dry:
        p = os.path.join(a.out, "fx", "event", "audit_report.json")
        os.makedirs(os.path.dirname(p), exist_ok=True)
        with open(p, "w") as f:
            json.dump(rep, f, indent=1, default=str)
    print(json.dumps(rep, default=str)[:2000])


if __name__ == "__main__":
    main()
