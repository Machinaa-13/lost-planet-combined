r"""LP1 door lamps (Hive2, 2026-11-24): the warning lamps LP1's s223 doors light while they move, as LP2 effect lists.
Python 3 stdlib only.

    python lp1_doorlamps.py [--out <game copy>\nativePC\lpc]          (default: game\LP2\nativePC\lpc)

LP1 (LostPlanetDX10.exe): uOm8317::update 0x0087CF70 (LP2's uOm8317::vfunc_53 0x00D0CE60 is the same code, minus
LP1's SE and effect calls) spawns, while a door moves, effects through FUN_0067C1C0(id, 0, 0, door, joint 0xFF,
synchro bit, 0, 0x12): 0x5000161 / 0x5000162 = effect\sl_OM\om831700 group 0 / 1 (synchro bits 2 / 1),
0x5000163 / 0x5000164 = effect\sl_OM\om831701 group 0 / 1 (bits 8 / 4) (group = id - 0x5000161 / - 0x5000163 in
FUN_0067C1C0's switch). A synchro effect lives while its bit is set in the door's mSynchroFlag (set every frame of the
motion; LP2 still sets the same bits at uCharacter +0x1120, it only lost the spawn calls). Each set has two lamps
(the elements sit left / right of the door at about x +-185, y 80..160, z +-110..+260 in the door's frame): sprites
(type 0), 3D quads (type 2, here sprites: lp1_effects.py's approximation) and type 15 (not converted, logged).
Instances of group -1 belong to both groups.

Writes (new files only, lp1_effects.py's Converter: textures / anims under lpc\fx\effect\...):
  lpc\fx\unit\lamp_om831700_g0.efl, _g1, lamp_om831701_g0.efl, _g1   elements relative to the emitter
  lpc\fx\unit\lamps_fx.txt     res lines (textures / anims; src\lp1\lp1_doorlamps.cpp loads them first, flag 1)
  lpc\fx\unit\lamps_report.json
"""
import argparse, json, os, sys
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mtlib  # noqa: E402
import lp1_effects as X  # noqa: E402
import lp2_efl as L  # noqa: E402

B = chr(92)
SETS = [("om831700", 0), ("om831700", 1), ("om831701", 0), ("om831701", 1)]
ARC = "m00_s220"      # LP1 Mission 0's pack (s223's doors)
HOLD = os.environ.get("LP1FX_LAMP_HOLD", "1") != "0"   # Map223 2026-12-02: steady lamps, one effect per door state


def build(lpc, log=print):
    cv = X.Converter("s223", lpc, log)
    cv.arcs.insert(0, mtlib.Arc(os.path.join(X.SRC1, ARC + ".arc")))
    cv.unit_sets = True
    rep = dict(sets={})
    for name, group in SETS:
        if os.path.exists(X.os.path.join(mtlib.WORK, "STOP")):
            log("work\\STOP: stopping")
            break
        path = B.join(("effect", "sl_OM", name))
        d = cv.find(X.T_ESL, path)
        key = "lamp_%s_g%d" % (name, group)
        if d is None:
            rep["sets"][key] = "missing"
            continue
        s = X.Lp1Set(path, d)
        els, why = [], {}
        for inst in s.instances:
            if inst["group"] not in (group, -1):
                continue
            try:
                el2, w = cv.element(inst, s.elements[inst["elem"]], world_pos=False)
            except Exception as ex:      # noqa: BLE001 - one odd element must not stop the set
                el2, w = None, "error: %s" % ex
            if el2:
                blk = bytearray(el2.blocks[0])
                L.setf(blk, 0, "I", 0xFFFFFFFF)   # as lp1_demo_fx.py: the element runs for any group of the list
                if HOLD:
                    # Map223 2026-12-02 (MissionDiff: ~420 lamp sets per tour, LP1 3): LP1 makes a synchro effect once and
                    # it lives while the door's bit is set; ours ended every ~0.33 s (finite emit cycles) and was spawned
                    # again. Emit forever (cycles / pause 0) with Cine9's steady-lamp envelope (hold 0xFFFF ticks, hold
                    # flag off): one effect per door state; lp1_doorlamps.cpp still kills it when the bit clears.
                    L.setf(blk, 0xAC, "HH", 0, 0)
                    L.setf(blk, 0xB4, "HH", 0, 0)
                el2.blocks[0] = bytes(blk)
                if HOLD and el2.blocks[2] and len(el2.blocks[2]) >= 0x10 and el2.kinds[2] in (1, 2):
                    env2 = bytearray(el2.blocks[2])
                    L.setf(env2, 0x004, "HH", 0xFFFF, 0)
                    env2[0xE] &= 0xFE
                    el2.blocks[2] = bytes(env2)
                els.append(el2)
            else:
                why[w] = why.get(w, 0) + 1
        if els:
            cv.write(X.PREFIX + "unit" + B + key + ".efl", L.build(X.draw_order(els)))
        rep["sets"][key] = dict(kept=len(els), skipped=why)
        log("%s: %d element(s) kept, skipped %s" % (key, len(els), why))
    res = []
    for r in cv.resources:
        if r not in res:
            res.append(r)
    cv.write(X.PREFIX + "unit" + B + "lamps_fx.txt", ("".join("res %s %s\n" % r for r in res)).encode("latin1"))
    cv.write(X.PREFIX + "unit" + B + "lamps_report.json", json.dumps(rep, indent=1).encode("utf-8"))
    return rep


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default=X.GAME_LPC, help="a game copy's nativePC\\lpc (default game\\LP2\\nativePC\\lpc)")
    a = ap.parse_args()
    build(a.out)


if __name__ == "__main__":
    main()
