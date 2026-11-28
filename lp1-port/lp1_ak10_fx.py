"""LP1 Green Eye (uAk10) weak-point effects -> LP2 effect lists for the DLL (GreenEye, 2026-11-28).

python lp1_ak10_fx.py [--out <game>\\nativePC\\lpc] [--dry]

Reads LP1's files only (source-files\\LP1\\LostPlanetDX10.exe for the tables, m00_s220.arc for the effect sets,
core.arc for their textures; read-only). Writes NEW generated files (not in git) under <out>\\fx\\ak10\\:
  <set>_g<group>.efl (one LP2 effect list per LP1 set + instance group the Green Eye asks for)
  ak10_fx.txt        (the moments the DLL fires them at + the res lines: textures / anims / models to load first)
The DLL side is work\\dll\\src\\lp1\\lp1_greeneye.cpp.

What LP1 does (notes\\engine\\lp1.md "Green Eye break effects, sound, glow, shapes (GreenEye)"):
- A part's break (uAk10::vfunc_151 0x00783B00 -> 0x00781460 with the record 0x00CA6C00 + part x 0x20: part, shape,
  wait, group off, group on, keep mask, effect now, effect later): SE 0x35 from the unit's SE slot 0 at the shape
  (0x0068D550), effect `now` (0x0067DFB0: no keep mask) at once, and `wait` LP1 frames later (DmgPartsBreakControl,
  0x00774660) the mesh swap and effect `later` with the record's keep mask.
- Stage 1 (all 8 outer parts broken; uAk10::vfunc_53 0x0077EB10): 0x05000065..68 (0x0067C1C0) with keep masks
  0x400 / 0x800 / 0x1000 / 0x2000 (the inner sacs' glow while each inner part is whole).
- Stage 2 (the 4 inner parts broken): 0x05000064 keep mask 0x1000000 (the core) and 0x89 (no mask).
- Effect id -> file: 0x00679640 (kind = id >> 24, index = id & 0xFFFFFF: kind 0 table 0x00C69820, kind 5 0x00C6A7B0);
  the instance group (ESL instance +4) by id: 0x0067DFB0's switch (case byte table 0x0067E3F0: cases 0x13..0x18 =
  id - 0x81 / 0x83 / 0x85 / 0x87 / 0x8A / 0x8E, others -1 = every group) and 0x0067C1C0's (0x05000064..68 = id -
  0x0500005A: groups 10..14). LP1's uEffectEdit keeps the instances whose group is -1 or the asked one (0x004D7EB0).
- Keep masks: an effect created with mask m lives while m & unit +0x1140 != 0 (uPlanetEffectEdit::vfunc_20
  0x00900E30); vfunc_53 rebuilds +0x1140 every frame from the parts (the DLL does the same and ends them).
- Instances sit on their own joint (ESL instance +0x0C, joint ID through the model's ID table; -1 = the effect's
  joint 0): element common +0x3C here (LP2 uEffect::parentJointMatrix 0x005B8CD0 -> uModel::vfunc_16 0x004ECBF0, the
  same ID table), the unit parented to the Green Eye.
"""
import argparse, json, os, struct, sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mtlib  # noqa: E402

B = chr(92)
GAME_LPC = os.path.join(mtlib.ROOT, "game", "LP2", "nativePC", "lpc")
ARC = "m00_s220"                     # LP1's Mission 0 pack (the Green Eye's sets; m60_s220 has the same)
BREAKS = 0x00CA6C00                  # 12 records x 0x20
PATH_TABLES = {0: (0x00C69820, 0x14D), 5: (0x00C6A7B0, 0x1B7)}   # 0x00679640 (kind -> table, count)
CASE_BYTES = 0x0067E3F0              # 0x0067DFB0: case = byte[id - 1]
CASE_BASE = {0x13: 0x81, 0x14: 0x83, 0x15: 0x85, 0x16: 0x87, 0x17: 0x8A, 0x18: 0x8E, 0x2E: None}   # group = id - base
STAGE1 = [(0x05000065, 0x400), (0x05000066, 0x800), (0x05000067, 0x1000), (0x05000068, 0x2000)]
STAGE2 = [(0x05000064, 0x1000000), (0x89, 0)]
SE_BREAK = 0x35                      # SE slot 0 (AK_1000) request, 0x00781460


def cstr(pe, va):
    b = pe.raw(va, 96)
    return b.split(b"\0")[0].decode("latin1")


def effect_path(pe, eid):
    k, i = eid >> 24, eid & 0xFFFFFF
    t, n = PATH_TABLES[k]
    if i >= n:
        raise SystemExit("effect id 0x%08X past its table" % eid)
    return cstr(pe, struct.unpack("<I", pe.raw(t + 4 * i, 4))[0])


def effect_group(pe, eid):
    if eid >> 24 == 5:                  # 0x0067C1C0: 0x05000064..68 -> id - 0x0500005A
        if not 0x05000064 <= eid <= 0x05000068:
            raise SystemExit("kind-5 effect 0x%08X: group rule not read" % eid)
        return eid - 0x0500005A
    case = pe.raw(CASE_BYTES + eid - 1, 1)[0]
    if case not in CASE_BASE:
        raise SystemExit("effect 0x%X: switch case 0x%X not read" % (eid, case))
    base = CASE_BASE[case]
    return -1 if base is None else eid - base


def plan(pe):
    """the Green Eye's effect moments, read from LP1's program"""
    recs = []
    for i in range(12):
        part, shape, wait, off, on, mask, now, later = struct.unpack("<8i", pe.raw(BREAKS + 0x20 * i, 0x20))
        if part != i or not 0x30 <= shape <= 0x3B:
            raise SystemExit("break record %d unexpected" % i)
        recs.append(dict(part=part, shape=shape, wait=wait, mask=mask & 0xFFFFFFFF, now=now, later=later))
    return recs


def glow_lines():
    """The glow colour per material id (word 0 bits 14..21 = the Akrid glow table index): LP1's uCharacter::vfunc_19
    0x0070A900 hands the shader vfunc_216(material id) x the material's own colour (material +0x60..+0x68, the file's
    floats 20..22: the sacs' (0, 0.7, 0.28)); LP2's uCharacter::vfunc_24 0x009AF090 writes vfunc_77's value INTO that
    +0x60 slot (the colour itself), so the DLL gives LP2 the product."""
    import lp1_char, lp1_ak10_model as A
    skin = lp1_char.Lp1Skin(A.lp1_res(A.MODEL, A.T_MOD1))
    out, seen = [], set()
    for w in skin.mats:
        mid = (w[0] >> 14) & 0xFF
        if mid >= 16 or mid in seen:
            continue
        seen.add(mid)
        c = [struct.unpack("<f", struct.pack("<I", w[k]))[0] for k in (20, 21, 22)]
        out.append("glow %d %.4f %.4f %.4f" % (mid, c[0], c[1], c[2]))
    return ["# glow <material id> <LP1 file glow colour r g b> (x LP1's glow table scale = what LP2 is given)"] + out


def efl_name(path, group):
    return "%s_g%s" % (path.split(B)[-1].lower(), "all" if group < 0 else group)


def convert(out, dry=False, log=print):
    import lp1_effects as X, lp2_efl as L2
    pe = mtlib.PE(mtlib.LP1_EXE)
    recs = plan(pe)
    cv = X.Converter(ARC, out, log)
    cv.unit_sets = True        # no blanket near fade (unit sets, as the foot puffs / hit effects)
    cv.element_joints = True   # element common +0x3C = the instance's joint (written below for -1 too)
    need = {}                  # (path, group) -> name

    keep = set()               # sets created with a keep mask (they live until the DLL ends them)

    def want(eid, mask=0):
        if not eid:
            return "-"
        p, g = effect_path(pe, eid), effect_group(pe, eid)
        need[(p, g)] = efl_name(p, g)
        if mask:
            keep.add((p, g))
        return B.join(("lpc", "fx", "ak10", need[(p, g)]))

    lines = ["# Green Eye weak-point effects (work\\lp1-port\\lp1_ak10_fx.py, GreenEye 2026-11-28). Generated from LP1's files.",
             "# break <part> <shape> <wait LP1 frames> <effect now> <effect later> <keep mask of later>",
             "# stage <1|2> <effect> <keep mask> (0 = no mask: the effect runs to its end)",
             "# se break <AK_1000 request>"]
    for r in recs:
        lines.append("break %d 0x%02X %d %s %s 0x%08X" % (r["part"], r["shape"], r["wait"], want(r["now"]), want(r["later"], r["mask"]), r["mask"]))
    for st, lst in ((1, STAGE1), (2, STAGE2)):
        for eid, m in lst:
            lines.append("stage %d %s 0x%08X" % (st, want(eid, m), m))
    lines.append("se break %d" % SE_BREAK)
    lines += glow_lines()
    rep = dict(sets={}, skipped={})
    files = {}
    for (path, group), name in sorted(need.items()):
        d = cv.find(X.T_ESL, path)
        if d is None:
            raise SystemExit("%s not in %s.arc" % (path, ARC))
        s = X.Lp1Set(path, d)
        els, skipped = [], {}
        for inst in s.instances:
            if not (inst["group"] < 0 or group < 0 or inst["group"] == group):
                continue
            inst = dict(inst)
            inst["joint"] = inst["joint"] if inst["joint"] >= 0 else 0   # -1: on the effect's joint 0 (LP1 unit +0xC1)
            el2, why = cv.element(inst, s.elements[inst["elem"]], world_pos=False)
            if el2 is None:
                skipped[why] = skipped.get(why, 0) + 1
                continue
            blk = bytearray(el2.blocks[0])
            lel = s.elements[inst["elem"]]
            if (path, group) in keep and lel.fade is not None and lel.b[lel.fade + 0xC] and struct.unpack_from("<H", blk, 0x0AC)[0]:
                # LP1 fade 'hold while the emitter runs' (fade +0xC): LP1's uEffectEdit keeps such a particle as long as
                # the keep mask holds; LP2 ends a unit after its emit cycles (and with it the hold). One cycle, then an
                # endless wait: the emitter never finishes, the held particle stays until the DLL ends the unit.
                L2.setf(blk, 0x0AC, "HH", 0, 0)
                L2.setf(blk, 0x0B4, "HH", 0xFFFF, 0)
                rep.setdefault("held", 0)
                rep["held"] += 1
            L2.setf(blk, 0, "I", 0xFFFFFFFF)
            L2.setf(blk, 0x03C, "i", inst["joint"] & 0xFF)
            el2.blocks[0] = bytes(blk)
            els += X.split_big(el2)
        rel = B.join(("lpc", "fx", "ak10", name + ".efl"))
        if els:
            files[rel] = L2.build(X.draw_order(els))
        rep["sets"][name] = dict(source=path, group=group, elements=len(els), skipped=skipped)
        log("%s (%s group %s): %d elements, skipped %s" % (name, path, group, len(els), skipped))
    empty = [n for n, v in rep["sets"].items() if not v["elements"]]
    for n in empty:   # a set with nothing LP2 can draw: the moment stays, without an effect
        lines = [" ".join("-" if w == B.join(("lpc", "fx", "ak10", n)) else w for w in l.split(" ")) for l in lines]
    lines += ["res %s %s" % r for r in cv.resources]
    if dry:
        print("\n".join(lines))
        return rep
    for rel, data in files.items():
        cv.write(rel, data)
    cv.write(B.join(("lpc", "fx", "ak10", "ak10_fx.txt")), ("\r\n".join(lines) + "\r\n").encode())
    cv.write(B.join(("lpc", "fx", "ak10", "ak10_fx.json")), json.dumps(rep, indent=1).encode())
    log("wrote %d effect lists + ak10_fx.txt into %s" % (len(files), os.path.join(out, "fx", "ak10")))
    return rep


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default=GAME_LPC)
    ap.add_argument("--dry", action="store_true")
    a = ap.parse_args()
    convert(a.out, a.dry)


if __name__ == "__main__":
    main()
