r"""LP1's data post glow (Map223, 2026-12-02): the effect LP1's idle data post shows, as an LP2 effect list.
Python 3 stdlib only.

    python lp1_postfx.py [--out <game copy>\nativePC\lpc]          (default: game\LP2\nativePC\lpc)

LP1 (LostPlanetDX10.exe): uOm7100::captureUpdate 0x00877DA0, offline branch: a post that isn't captured spawns
FUN_0067C1C0(0x50000EA, ..., post, synchro bit 2) = group 1 of its sl_OM set (FUN_0067C1C0's switch: 0x50000EA -> group
1, 0x50000EB -> 0, 0x50000EC -> 2): a big glow sprite on joint 6 (+102 cm) and an upward trail (+112 cm): the lit
orange cap and the beam above it (review pairs work\scratch\map223\review\pairs\r21 / r23 / r24). The set is om710002
(the neutral post; om710003 / 10..13 are the versus team colours with the same layout). LP2's post shows its own blue
lamps instead (act_om7100_ikd_Dataposts, resident).
The joint offsets are added from LP2's own post model (aPowerOn's model\om\om7100\om7100: LP1's skeleton, bind pose:
joint 6 at y 42.5), so the elements sit relative to the post's origin; src\lp1\lp1_datapost.cpp spawns the list at each
uOm7100 on LP1 stages. Steady (emit forever, held envelope) as lp1_doorlamps.py's lamps.

Writes (new files only, lp1_effects.py's Converter: textures / anims under lpc\fx\effect\...):
  lpc\fx\unit\post_idle.efl      elements relative to the post
  lpc\fx\unit\post_fx.txt        res lines (textures / anims; loaded first, flag 1)
  lpc\fx\unit\post_report.json
"""
import argparse, json, os, sys
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mtlib  # noqa: E402
import lp1_char  # noqa: E402
import lp1_effects as X  # noqa: E402
import lp2_efl as L  # noqa: E402

B = chr(92)
ARC = "m00_s220"
SET, GROUP = "om710002", 1
MODEL = B.join(("model", "om", "om7100", "om7100"))
T_MOD2 = 0x58A15856


def joint_offsets():
    """LP2 post model bone id -> bind-pose world position (cm), from aPowerOn.arc (read only)."""
    f = os.path.join(mtlib.ROOT, "game", "LP2", "nativePC", "arcXmlTmpPC", "aPowerOn.arc")
    for e in mtlib.Arc(f).entries:
        if e.type == T_MOD2 and e.name.lower() == MODEL.lower():
            s = lp1_char.Lp2Skin(e.data)
            return {s.bones.info[i][0]: tuple(s.world(i)[12 + k] for k in range(3)) for i in range(s.nbone)}
    return {}


def build(lpc, log=print):
    cv = X.Converter("s223", lpc, log)
    cv.arcs.insert(0, mtlib.Arc(os.path.join(X.SRC1, ARC + ".arc")))
    cv.unit_sets = True
    joints = joint_offsets()
    path = B.join(("effect", "sl_OM", SET))
    d = cv.find(X.T_ESL, path)
    if d is None:
        raise SystemExit("LP1 effect set missing: " + path)
    s = X.Lp1Set(path, d)
    els, why = [], {}
    for inst in s.instances:
        if inst["group"] not in (GROUP, -1):
            continue
        j = joints.get(inst["joint"], (0.0, 0.0, 0.0)) if inst["joint"] is not None and inst["joint"] >= 0 else (0.0, 0.0, 0.0)
        i2 = dict(inst, pos=tuple(inst["pos"][k] + j[k] for k in range(3)), joint=-1)
        try:
            el2, w = cv.element(i2, s.elements[inst["elem"]], world_pos=False)
        except Exception as ex:      # noqa: BLE001
            el2, w = None, "error: %s" % ex
        if not el2:
            why[w] = why.get(w, 0) + 1
            continue
        blk = bytearray(el2.blocks[0])
        L.setf(blk, 0, "I", 0xFFFFFFFF)          # any group of the list
        L.setf(blk, 0xAC, "HH", 0, 0)            # emit forever (steady, as the door lamps)
        L.setf(blk, 0xB4, "HH", 0, 0)
        el2.blocks[0] = bytes(blk)
        if el2.blocks[2] and len(el2.blocks[2]) >= 0x10 and el2.kinds[2] in (1, 2):
            env2 = bytearray(el2.blocks[2])
            L.setf(env2, 0x004, "HH", 0xFFFF, 0)
            env2[0xE] &= 0xFE
            el2.blocks[2] = bytes(env2)
        els.append(el2)
    if els:
        cv.write(X.PREFIX + "unit" + B + "post_idle.efl", L.build(X.draw_order(els)))
    res = []
    for r in cv.resources:
        if r not in res:
            res.append(r)
    cv.write(X.PREFIX + "unit" + B + "post_fx.txt", ("".join("res %s %s\n" % r for r in res)).encode("latin1"))
    rep = dict(set=SET, group=GROUP, kept=len(els), skipped=why, joints={str(k): [round(x, 1) for x in v] for k, v in joints.items()})
    cv.write(X.PREFIX + "unit" + B + "post_report.json", json.dumps(rep, indent=1).encode("utf-8"))
    log("post_idle: %d element(s) kept, skipped %s" % (len(els), why))
    return rep


def main():
    ap = argparse.ArgumentParser(description="LP1's idle data post glow (lpc\\fx\\unit\\post_idle.efl)")
    ap.add_argument("--out", default=X.GAME_LPC, help="a game copy's nativePC\\lpc (default game\\LP2\\nativePC\\lpc)")
    a = ap.parse_args()
    build(a.out)


if __name__ == "__main__":
    main()
