"""LP1 cut-scene effect sets -> LP2 effect lists for the demo records (Cine2, 2026-11-08). Python 3 stdlib only.

    python lp1_demo_fx.py [--out LP2r] [d22x00 d11x00 ...]      (default: the six Mission 0/1 demos; no --out = game\\LP2)

Order (fresh): lp1_demo.py build (writes fx_sets.txt) -> lp1_demo_fx.py -> lp1_demo.py build (writes the effect records).

lp1_demo.py writes, per demo, lpc\\demo\\<demo>\\fx_sets.txt (the LP1 sets its uEffectEdit / uEffectGenerator records and
its actors' mEffectEmitter groups use: effect\\sl_DEMO\\sl_<demo>\\<set>, a few elsewhere). This converts each one with
Flake's / Flake4's lp1_effects.py machinery (Converter.element: LP1 sprite / trail elements -> LP2 elements, EFA -> EAN,
textures) into lpc\\fx\\demo\\<demo>\\<set>.efl, elements relative to the emitter (posMode 0 "follow the unit": the
demo records give the position, parent and joint), no blanket near-camera fade (close-ups), and writes
lpc\\fx\\demo\\<demo>\\fx.txt (`res <class> <path>` lines: lp1_demo.py puts them in the demo's preload, textures and
anims before the lists). Then `lp1_demo.py build <demo> --out <copy>` writes the effect records (they are only written
for sets whose .efl exists). Report: lpc\\fx\\demo\\<demo>\\fx_report.json (elements kept / skipped and why).
"""
import json, os, struct, sys
import mtlib
import lp1_demo as D
import lp1_effects as X
import lp2_efl as L

B = chr(92)


def convert_demo(demo, game, log=print):
    lpc = os.path.join(game, "lpc")
    sets_txt = os.path.join(lpc, "demo", demo, "fx_sets.txt")
    if not os.path.exists(sets_txt):
        log("%s: no fx_sets.txt (run lp1_demo.py build first)" % demo)
        return None
    sets = [l.strip() for l in open(sets_txt, encoding="latin1") if l.strip()]
    cv = X.Converter("s223", lpc, log)
    cv.arcs = [mtlib.Arc(p) for p in D.demo_arcs(demo)]
    cv.light_group = D.lp2_light_group   # Puff 2026-11-24: LP1 type-15 lights light the demo's (shifted) groups
    # Puff 2026-11-24: per-element joints (ESL instance +0x0C -> element common +0x3C) only for the sets of actor
    # mEffectEmitter groups (lp1_demo.py fx_emitter_sets.txt: d22x02's VS thruster jets sat inside the body without them);
    # records (uEffectEdit) get Cine2's per-joint copies instead (+0x3C there lost d22x01's joint-50 breath).
    # LP1FX_ELEMENT_JOINTS=1 all sets, 0 none, emitters (default)
    ej_mode = os.environ.get("LP1FX_ELEMENT_JOINTS", "emitters")
    em_txt = os.path.join(lpc, "demo", demo, "fx_emitter_sets.txt")
    em_sets = {l.strip().lower() for l in open(em_txt, encoding="latin1") if l.strip()} if os.path.exists(em_txt) else set()
    core = os.path.join(X.SRC1, "core.arc")
    if os.path.exists(core):
        cv.arcs.append(mtlib.Arc(core))
    rep = dict(demo=demo, sets={}, missing=[])
    groups = {}
    for esl in sets:
        d = cv.find(X.T_ESL, esl)
        if d is None:
            rep["missing"].append(esl)
            continue
        s = X.Lp1Set(esl, d)
        # sets on a joint (instance +0x0C >= 0: lamps, arm lights, muzzle flashes) keep no near-camera fade (close-ups);
        # world sets (no joint: snow, fog, sky, dust) get LP1's near fade as on the stages, else the camera's own
        # snowflakes fill the screen as big blobs (d22x06)
        joints = [struct.unpack_from("<i", d, 0x20 + 0x40 * k + 0x0C)[0] for k in range(len(s.instances))]
        cv.unit_sets = any(j >= 0 for j in joints)
        cv.element_joints = ej_mode == "1" or (ej_mode == "emitters" and esl.lower() in em_sets)   # Puff 2026-11-24
        els, why = [], {}
        by_joint = {}                    # Cine2 2026-11-24: kept elements per joint group (see groups.json below)
        for k_inst, inst in enumerate(s.instances):
            try:
                el2, w = cv.element(inst, s.elements[inst["elem"]], world_pos=False)
            except Exception as ex:      # noqa: BLE001 - one odd element must not stop the set
                el2, w = None, "error: %s" % ex
            if el2:
                blk = bytearray(el2.blocks[0]); L.setf(blk, 0, "I", 0xFFFFFFFF); el2.blocks[0] = bytes(blk)
                els.append(el2)
                by_joint.setdefault(max(joints[k_inst], 0), []).append(el2)
            else:
                why[w] = why.get(w, 0) + 1
        base = esl.split(B)[-1]
        if els:
            cv.write(X.PREFIX + "demo" + B + demo + B + base + ".efl", L.build(X.draw_order(els)))
        # Cine2 2026-11-24 (LP1 0x00509210): LP1 puts each ESL instance on its own joint (instance +0x0C; -1 = the
        # unit's joint = the record's mJntNo, default 0). An LP2 unit has one parent joint, so a set whose instances
        # name several joints is also written once per joint (<set>_j<joint>.efl); lp1_demo.py gives a record that
        # uses it one effect unit per joint (groups.json). d22x01_02_a: the eye glows on joint 52, the rest on 0.
        if len(by_joint) > 1:
            for jg, sub in sorted(by_joint.items()):
                cv.write(X.PREFIX + "demo" + B + demo + B + base + "_j%d.efl" % jg, L.build(X.draw_order(sub)))
        groups[base] = sorted(by_joint)
        rep["sets"][base] = dict(instances=len(s.instances), kept=len(els), skipped=why, joints=sorted(by_joint))
    res = []
    for r in cv.resources:
        if r not in res:
            res.append(r)
    cv.write(X.PREFIX + "demo" + B + demo + B + "fx.txt", ("".join("res %s %s\n" % r for r in res)).encode("latin1"))
    cv.write(X.PREFIX + "demo" + B + demo + B + "groups.json", json.dumps(groups, indent=1).encode("utf-8"))
    cv.write(X.PREFIX + "demo" + B + demo + B + "fx_report.json", json.dumps(rep, indent=1).encode("utf-8"))
    kept = sum(1 for v in rep["sets"].values() if v["kept"])
    log("%s: %d / %d sets with elements (%d elements kept, %d skipped), %d missing, %d textures / anims" % (
        demo, kept, len(sets), sum(v["kept"] for v in rep["sets"].values()),
        sum(sum(v["skipped"].values()) for v in rep["sets"].values()), len(rep["missing"]), len(res)))
    return rep


def main(argv):
    if argv and argv[0] in ("-h", "--help"):
        print(__doc__); return 0
    if "--out" in argv:       # a test copy (game\LP2x); without --out: game\LP2 (the lead, Chris's game closed)
        k = argv.index("--out")
        copy = argv[k + 1]
        assert copy != "LP2" and copy.startswith("LP2"), "--out takes a test copy (LP2b..LP2z)"
        argv = argv[:k] + argv[k + 2:]
    else:
        copy = "LP2"
    game = os.path.join(mtlib.ROOT, "game", copy, "nativePC")
    demos = argv or ["d22x06", "d22x00", "d22x01", "d22x02", "d70000", "d11x00"]
    for d in demos:
        convert_demo(d, game)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
