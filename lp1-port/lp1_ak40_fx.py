r"""LP1's uAk40 (s111 boss) code-driven death effect -> an LP2 effect list for the DLL (Foes2, 2026-12-03; parity
s111-EN04). Python 3 stdlib only. Reads LP1's files only (source-files\LP1\LostPlanetDX10.exe for the id table,
m10_s110.arc for the set, core.arc for textures; read-only). Writes NEW generated files (not in git) under
<out>\fx\ak40\: ak15e1_g1.efl + ak40_fx.txt (the moment + the res lines to load first).

    python lp1_ak40_fx.py [--out <game>\nativePC\lpc] [--dry]

What LP1 does (uAk40 death act (4, '@') 0x007A19E0 = LP2 uAk40::actDropFromCeiling 0x00A721C0):
- the dying call (slot 326 0x0079E730) asks kind-7 0x07000017 (effect\sl_AK\ak15e0; 0x09000009 ak15c0 when +0xBEC bit
  6), the dead call (slot 327 0x0079E7A0) kind-8 0x08000028 / 29 (ak15f0) or kind-A 0x0A000010 / 11 (ak15d0), and the
  death act's step 3 kind-7 0x07000030 (ak15e1, group 1: 0x0067D2A0's switch, id - 0x0700002F). The id -> file table
  is 0x00679640's (kind 7: 0x00C6A6xx). LP1 creates an effect only when its set is loaded (0x0046A280 / 0x00469C20 on
  the resource): s111's pack m10_s110 holds ak15e1 and ak15f1 but not ak15e0 / f0 / c0 / d0, so of the code effects
  only ak15e1 group 1 ever appears in LP1's s111 (CODE; LP1 Frida references have no boss kill).
- 0x0067B260 makes it a unit effect parented to the boss (flags 0x20000000, line 0x12); its instances sit on their own
  joints (ESL instance +0x0C), as the Green Eye's (lp1_ak10_fx.py).
The DLL side is work\dll\src\lp1\lp1_ak40.cpp (spawned at the death act's step 3, the moment LP1 asks it).
"""
import argparse
import json
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mtlib  # noqa: E402

B = chr(92)
ARC = "m10_s110"                      # LP1's Mission 1 pack (s104 / s111)
GAME_LPC = os.path.join(mtlib.ROOT, "game", "LP2", "nativePC", "lpc")
SETS = [("death3", "effect" + B + "sl_AK" + B + "ak15e1", 1)]   # (moment, LP1 set, instance group)


def convert(out, dry=False, log=print):
    import lp1_effects as X
    import lp2_efl as L2
    cv = X.Converter(ARC, out, log)
    cv.unit_sets = True
    cv.element_joints = True
    lines = ["# uAk40 death effects (work\\lp1-port\\lp1_ak40_fx.py, Foes2 2026-12-03). Generated from LP1's files.",
             "# <moment> <effect list>"]
    files, rep = {}, {}
    for moment, path, group in SETS:
        d = cv.find(X.T_ESL, path)
        if d is None:
            raise SystemExit("%s not in %s.arc" % (path, ARC))
        s = X.Lp1Set(path, d)
        els, skipped = [], {}
        for inst in s.instances:
            if not (inst["group"] < 0 or group < 0 or inst["group"] == group):
                continue
            inst = dict(inst)
            inst["joint"] = inst["joint"] if inst["joint"] >= 0 else 0
            el2, why = cv.element(inst, s.elements[inst["elem"]], world_pos=False)
            if el2 is None:
                skipped[why] = skipped.get(why, 0) + 1
                continue
            blk = bytearray(el2.blocks[0])
            L2.setf(blk, 0, "I", 0xFFFFFFFF)
            L2.setf(blk, 0x03C, "i", inst["joint"] & 0xFF)
            el2.blocks[0] = bytes(blk)
            els += X.split_big(el2)
        name = "%s_g%d" % (path.split(B)[-1], group)
        rel = B.join(("lpc", "fx", "ak40", name + ".efl"))
        if els:
            files[rel] = L2.build(X.draw_order(els))
            lines.append("%s %s" % (moment, rel[:-4]))   # lp1_fx.cpp adds the .efl
        rep[name] = dict(source=path, group=group, elements=len(els), skipped=skipped)
        log("%s (%s group %d): %d elements, skipped %s" % (name, path, group, len(els), skipped))
    lines += ["res %s %s" % r for r in cv.resources]
    if dry:
        print("\n".join(lines))
        return rep
    for rel, data in files.items():
        cv.write(rel, data)
    cv.write(B.join(("lpc", "fx", "ak40", "ak40_fx.txt")), ("\r\n".join(lines) + "\r\n").encode())
    cv.write(B.join(("lpc", "fx", "ak40", "ak40_fx.json")), json.dumps(rep, indent=1).encode())
    log("wrote %d effect list(s) + ak40_fx.txt into %s" % (len(files), os.path.join(out, "fx", "ak40")))
    return rep


def main():
    ap = argparse.ArgumentParser(description="LP1 uAk40 death effect -> lpc\\fx\\ak40")
    ap.add_argument("--out", default=GAME_LPC, help="the game's nativePC\\lpc folder")
    ap.add_argument("--dry", action="store_true")
    a = ap.parse_args()
    out = a.out
    if os.path.basename(os.path.normpath(out)).lower() == "nativepc":
        out = os.path.join(out, "lpc")
    convert(out, a.dry)


if __name__ == "__main__":
    main()
