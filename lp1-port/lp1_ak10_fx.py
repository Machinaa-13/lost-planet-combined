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
- Strip emitters (GreenEye2, 2026-11-29): nearly every Green Eye element emits from a line of LP1's rEffectStrip
  effect\\em_AK\\em_ak1000 (element +0x30 path, +0x70 line, +0x71 mode, +0x72 flags), not from its shape. LP1
  0x004EE1E0 picks a point of the line per particle (flags 0x20 random line, 1 / 2 sequential, else random point) and
  0x00498910 places it: flag 0x40 = on the owner (the Green Eye) - the point is a skinned vertex (x y z, 4 joint IDs,
  normal, 4 weights; joints 0..9 / 51 / 52 of ak10) moved by the owner's joints (0x0049B720) - else on the unit
  matrix. The old conversion ignored the strip: every such particle came out at the Green Eye's joint 0, i.e. inside
  the body (the orange halo fans of ak1020 = lines 35..42 at the sacs beside the head; the burst rays; the drips).
  Now: the element sits on the line's main joint (most weight; +0x3C), its emitter at the line's bind-pose centre in
  that joint's frame (ak10's bind rotations are identity) and a box over the line's extent (strip_place below).
  LP1H_STRIPS=0 = the old placement.
- Hold (GreenEye2): LP1's fade 'hold while the emitter runs' (+0xC) keeps a finite emitter's particles (ak1020's
  halo fans: loops 1, emit 1 tick) as long as the effect lives, which the keep mask decides. LP2's envelope hold
  flag only holds while the emitter emits; GreenEye's "loops 0 / wait 0xFFFF" did not hold them (LP2x: the fans died
  after their 45-tick fade, cycles 1). Now such elements get an envelope hold of 0xFFFF ticks (36 min) instead and the
  DLL ends the unit when the mask drops (LP1H_OLD=1 = GreenEye's rule).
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
# Hive4 2026-12-02: uAk10::setup 0x0077D990 spawns these at once with their keep masks (Ak10 had taken them for "16 SE loops")
STAGE0 = [(0x0500005B, 0x2), (0x0500005C, 0x40), (0x0500005D, 0x80), (0x0500005E, 0x100), (0x0500005F, 0x200),
          (0x05000060, 0x4), (0x05000061, 0x8), (0x05000062, 0x10), (0x05000063, 0x20), (0x0500006A, 0x4000),
          (0x05000069, 0x800000)]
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
        if 0x0500005B <= eid <= 0x05000063:   # Hive4 2026-12-02: the set-up's sac glows (same switch): id - 0x0500005B
            return eid - 0x0500005B
        if eid in (0x05000069, 0x0500006A):   # Hive4: ak1006 (same switch): id - 0x05000069
            return eid - 0x05000069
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


STRIP_T = None


def strip_lines(cv, path):
    """LP1 rEffectStrip ('EFS', 0x20060725): +0x10 line count, +0x20 line offsets (from +0x20); a line = u32 count,
    u32 (?), then count x 0x20-byte points: x y z f32, 4 joint IDs (u8), normal f32 x 3, 4 weights (u8)
    (0x00498910: position at point +0, normal at +0x10)."""
    global STRIP_T
    if STRIP_T is None:
        STRIP_T = mtlib.lp1_type_id("rEffectStrip")
    d = cv.find(STRIP_T, path) if path else None
    if not d or d[:4] != b"EFS\0":
        return None
    n = struct.unpack_from("<I", d, 0x10)[0]
    out = []
    for line in range(n):
        base = 0x20 + struct.unpack_from("<I", d, 0x20 + 4 * line)[0]
        cnt = struct.unpack_from("<I", d, base)[0]
        pts = []
        for i in range(cnt):
            r = d[base + 8 + 0x20 * i: base + 8 + 0x20 * i + 0x20]
            pts.append((struct.unpack_from("<3f", r, 0), list(r[12:16]), list(r[28:32])))
        out.append(pts)
    return out


def bind_positions():
    """ak10's joint ID -> bind-pose world position (LP1 model; rotations are identity in its bind pose)"""
    import lp1_char, lp1_ak10_model as A
    skin = lp1_char.Lp1Skin(A.lp1_res(A.MODEL, A.T_MOD1))
    for w in skin.wmat:
        if any(abs(w[k] - (1.0 if k in (0, 5, 10) else 0.0)) > 1e-3 for k in (0, 1, 2, 4, 5, 6, 8, 9, 10)):
            raise SystemExit("ak10 bind pose has a rotated joint: strip_place needs the full inverse")
    return {skin.ids[i]: tuple(skin.wmat[i][12:15]) for i in range(len(skin.ids))}


def strip_place(blk, lel, strips, bind):
    """Put a strip-emitting element (LP1 flags 0x40: on the owner) on its line: main joint, centre, box. Returns the
    line used, or None (no strip / not on the owner / unknown line)."""
    import lp2_efl as L2
    o, b = lel.o, lel.b
    path = b[o + 0x30:o + 0x70].split(b"\0")[0].decode("latin1").lower()
    if not path or not b[o + 0x72] & 0x40 or not strips.get(path):
        return None
    lines = strips[path]
    line = b[o + 0x70]
    if b[o + 0x72] & 0x20 or line >= len(lines) or not lines[line]:
        return None   # random line (not in the Green Eye's sets) / bad index: leave the shape emitter
    P = lines[line]
    w = {}
    for _, js, ws in P:
        for j, k in zip(js, ws):
            if k:
                w[j] = w.get(j, 0) + k
    joint = max(w, key=w.get) if w else 0
    if joint not in bind:
        return None
    c = [sum(p[0][k] for p in P) / len(P) for k in range(3)]
    ext = [max(p[0][k] for p in P) - min(p[0][k] for p in P) for k in range(3)]
    jp = bind[joint]
    L2.setf(blk, 0x030, "3f", c[0] - jp[0], c[1] - jp[1], c[2] - jp[2])
    L2.setf(blk, 0x03C, "i", joint & 0xFF)
    L2.setf(blk, 0x090, "6f", ext[0] / 2, 0.0, ext[1] / 2, 0.0, ext[2] / 2, 0.0)
    L2.setf(blk, 0x0C8, "B", 1 if any(e > 1.0 for e in ext) else 0)   # LP2 shapeKind 1 = box (SHAPE_MAP[0]); 0 = point
    return line


def efl_name(path, group):
    return "%s_g%s" % (path.split(B)[-1].lower(), "all" if group < 0 else group)


def convert(out, dry=False, log=print):
    import lp1_effects as X, lp2_efl as L2
    pe = mtlib.PE(mtlib.LP1_EXE)
    recs = plan(pe)
    cv = X.Converter(ARC, out, log)
    cv.unit_sets = True        # no blanket near fade (unit sets, as the foot puffs / hit effects)
    cv.element_joints = True   # element common +0x3C = the instance's joint (written below for -1 too)
    cv.type6_sprites = os.environ.get("LP1H_TYPE6", "1") != "0"        # GreenEye2: LP1 type 6 rays / streaks as stretched sprites
    cv.trail_mode2_sprites = os.environ.get("LP1H_TRAIL2", "1") != "0"  # GreenEye2: ak1040's build-mode-2 trail as sprites
    need = {}                  # (path, group) -> name

    keep = set()               # sets created with a keep mask (they live until the DLL ends them)
    strips = {}                # GreenEye2: rEffectStrip path -> lines (strip_place)
    bind = bind_positions() if os.environ.get("LP1H_STRIPS", "1") != "0" else None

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
             "# stage <0|1|2> <effect> <keep mask> (0 = no mask: the effect runs to its end); stage 0 = uAk10::setup (Hive4)",
             "# se break <AK_1000 request>"]
    for r in recs:
        lines.append("break %d 0x%02X %d %s %s 0x%08X" % (r["part"], r["shape"], r["wait"], want(r["now"]), want(r["later"], r["mask"]), r["mask"]))
    for st, lst in ((0, STAGE0), (1, STAGE1), (2, STAGE2)):   # Hive4: + stage 0 = the set-up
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
                # the keep mask holds. LP2's envelope hold flag only holds while the emitter emits (GreenEye2: LP2x,
                # the halo fans died after fade-in + fade-out with loops 0 / wait 0xFFFF), so the envelope holds
                # 0xFFFF ticks instead and the DLL ends the unit when the mask drops. LP1H_OLD=1: GreenEye's rule.
                if os.environ.get("LP1H_OLD") == "1":
                    L2.setf(blk, 0x0AC, "HH", 0, 0)
                    L2.setf(blk, 0x0B4, "HH", 0xFFFF, 0)
                elif el2.blocks[2] and len(el2.blocks[2]) >= 0x10:
                    env = bytearray(el2.blocks[2])
                    L2.setf(env, 0x004, "HH", 0xFFFF, 0)
                    env[0xE] &= 0xFE
                    el2.blocks[2] = bytes(env)
                rep.setdefault("held", 0)
                rep["held"] += 1
            L2.setf(blk, 0, "I", 0xFFFFFFFF)
            L2.setf(blk, 0x03C, "i", inst["joint"] & 0xFF)
            if bind is not None:   # GreenEye2: LP1's strip emitter (see the module doc)
                sp = lel.b[lel.o + 0x30:lel.o + 0x70].split(b"\0")[0].decode("latin1").lower()
                if sp and sp not in strips:
                    strips[sp] = strip_lines(cv, sp)
                if strip_place(blk, lel, strips, bind) is not None:
                    rep.setdefault("strip_placed", 0)
                    rep["strip_placed"] += 1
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


# ------------------------------------------------------------------ Hive4 2026-12-02: the Green Eye's moves (s223-EN04 / EN05)
# What LP1's uAk10 spawns while it moves (notes\engine\lp1.md "Green Eye beam, stomp / foot effects, turn (Hive4)"):
#   stomp   actStomp 0x00775BA0 event bit 0: kind-4 0x04000069 (0x0067ECE0, all groups) at the root, dir = the unit's forward
#   rear    actRear 0x00775D40 event bit 0: kind-4 0x04000103 at the root (same rule)
#   foot    FootEffectControl::update 0x0077D2D0 (20 per unit, uAk10 +0x2D60 + i x 0x50): kind-4 0x0400006A at the plant point,
#           dir up, + AK_1000 request FOOT_SE[mSeIndex] (0x00B7B9F4; 0x00B7BA1C while unit +0x1148 bit 26) at that point
#   muzzle  spawnBeam 0x00776320: kind-2 0x0200004A (0x0067BE40) on the unit (its instances sit on joint 50)
#   beam    uShellEffectA0 (0x00914AD0 / init 0x00914730) on joint 0x32 + (0, -340, 362): mode 4 (act 0x17) group 1,
#           mode 5 (acts 0x13 / 0x14) group 0 of effect\sl_AK\ak1010; ground hits (vfunc_40 0x00914E40) group 10
# The DLL side is work\dll\src\lp1\lp1_ak10fx.cpp; this writes lpc\fx\ak10\moves\*.efl + ak10_moves.txt.
KIND_TABLES = {2: (0x00C69E70, 0x7D), 4: (0x00C6A1B8, 0x17B)}   # 0x00679640
FOOT_SE = (0x00B7B9F4, 0x00B7BA1C)                              # 20 x u32 each (FootEffectControl mSeIndex -> request)
BEAM_JOINT, BEAM_OFS = 0x32, (0.0, -340.0, 362.0)               # spawnBeam 0x00776320
MOVES = [  # (name, effect id, group, attached: instances on their own joints (world_pos False) / at the spawn point)
    ("stomp", 0x04000069, -1, False),
    ("rear", 0x04000103, -1, False),
    ("foot", 0x0400006A, -1, False),
    ("muzzle", 0x0200004A, -1, True),
    # the beam's elements follow the effect unit (not a joint): the DLL parents the unit to joint 50 and turns it to the
    # aim every frame (LP1 sets the shell's direction +0x30 from the aim); joint-bound elements would ignore that turn
    ("beam4", None, 1, "unit"),    # effect\sl_AK\ak1010 group 1 (uShellEffectA0 mode 4)
    ("beam5", None, 0, "unit"),    # group 0 (mode 5)
    ("beamhit", None, 10, False),  # group 10 (the ground hit, 0x008FF7B0 ... 10)
]
BEAM_SET = "effect" + B + "sl_AK" + B + "ak1010"


def kind_path(pe, eid):
    k, i = eid >> 24, eid & 0xFFFFFF
    t, n = KIND_TABLES[k] if k in KIND_TABLES else PATH_TABLES[k]
    if i >= n:
        raise SystemExit("effect id 0x%08X past its table" % eid)
    return cstr(pe, struct.unpack("<I", pe.raw(t + 4 * i, 4))[0])


def convert_moves(out, dry=False, log=print):
    import lp1_effects as X, lp2_efl as L2
    pe = mtlib.PE(mtlib.LP1_EXE)
    cv = X.Converter(ARC, out, log)
    cv.unit_sets = True
    cv.element_joints = True
    cv.type6_sprites = True
    lines = ["# Green Eye moves (work" + B + "lp1-port" + B + "lp1_ak10_fx.py convert_moves, Hive4 2026-12-02). Generated from LP1's files.",
             "# fx <name> <effect list | -> <LP1 set> <group>   (stomp / rear / foot at a point; muzzle / beam4 / beam5 on the unit)",
             "# footse <20 AK_1000 requests by mSeIndex>  /  footse2 <the same while unit +0x1148 bit 26>",
             "# beam <joint id> <offset x y z>"]
    rep = {}
    files = {}
    for name, eid, group, attached in MOVES:
        path = kind_path(pe, eid) if eid else BEAM_SET
        d = cv.find(X.T_ESL, path)
        if d is None:
            raise SystemExit("%s not in %s.arc" % (path, ARC))
        s = X.Lp1Set(path, d)
        els, skipped = [], {}
        for inst in s.instances:
            if not (inst["group"] < 0 or group < 0 or inst["group"] == group):
                continue
            inst = dict(inst)
            if attached == "unit":   # follow the effect unit (posMode 0) and its rotation; no joint of the owner
                inst["joint"] = -1
                el2, why = cv.element(inst, s.elements[inst["elem"]], world_pos=False)
            elif attached:
                inst["joint"] = inst["joint"] if inst["joint"] >= 0 else 0
                el2, why = cv.element(inst, s.elements[inst["elem"]], world_pos=False)
            else:
                el2, why = cv.element(inst, s.elements[inst["elem"]])
            if el2 is None:
                skipped[why] = skipped.get(why, 0) + 1
                continue
            blk = bytearray(el2.blocks[0])
            L2.setf(blk, 0, "I", 0xFFFFFFFF)
            if attached is True:
                L2.setf(blk, 0x03C, "i", inst["joint"] & 0xFF)
            if attached == "unit" and s.elements[inst["elem"]].type != 15:
                # LP1's beam emits as long as the shell lives (the act's keep bit 1); the converter's finite emit cycles
                # (1..3 x (1 + 5 frames)) ended it within half a second: forever (0) here, the DLL ends the unit.
                # Its point lights (type 15) keep their cycles (forever lit the whole hall white)
                L2.setf(blk, 0x0AC, "HH", 0, 0)
            el2.blocks[0] = bytes(blk)
            els += X.split_big(el2)
        rel = B.join(("lpc", "fx", "ak10", "moves", name + ".efl"))
        if els:
            files[rel] = L2.build(X.draw_order(els))
        lines.append("fx %s %s %s %d" % (name, rel[:-4] if els else "-", path, group))
        rep[name] = dict(source=path, id="0x%08X" % eid if eid else None, group=group, elements=len(els), skipped=skipped)
        log("move %s (%s group %d): %d elements, skipped %s" % (name, path, group, len(els), skipped))
    for k, a in zip(("footse", "footse2"), FOOT_SE):
        lines.append(k + " " + " ".join(str(v) for v in struct.unpack("<20I", pe.raw(a, 80))))
    lines.append("beam %d %.1f %.1f %.1f" % ((BEAM_JOINT,) + BEAM_OFS))
    lines += ["res %s %s" % r for r in cv.resources]
    if dry:
        print("\n".join(lines))
        return rep
    for rel, data in files.items():
        cv.write(rel, data)
    cv.write(B.join(("lpc", "fx", "ak10", "ak10_moves.txt")), ("\r\n".join(lines) + "\r\n").encode())
    cv.write(B.join(("lpc", "fx", "ak10", "ak10_moves.json")), json.dumps(rep, indent=1).encode())
    return rep


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default=GAME_LPC)
    ap.add_argument("--dry", action="store_true")
    a = ap.parse_args()
    convert(a.out, a.dry)
    convert_moves(a.out, a.dry)   # Hive4 2026-12-02


if __name__ == "__main__":
    main()
