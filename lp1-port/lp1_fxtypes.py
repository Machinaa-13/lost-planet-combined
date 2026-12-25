"""LP1 effect element types the sprite converter didn't handle -> LP2 element kinds (Puff, 2026-11-24).
Python 3 stdlib only. Called from lp1_effects.Converter.element (marked "Puff 2026-11-24"); not a command-line tool
except for the self-check:   python lp1_fxtypes.py check

Decoded from both programs (notes\\engine\\effects.md "LP1 element types 5 / 10 / 15 and trail mode 1 (Puff)"):

  LP1 type 5  = model particle (rModel mesh per particle; init 0x004E09D0, draw 0x004F3E80 / 0x004F48D0)
             -> LP2 kind 5 (init 0x005C4BC0, draw 0x005FF760): the same design. LP1's mesh "motion number" (+0x11C base,
                +0x11D rand) is a mesh GROUP id; both games search the model's mesh list for the first mesh of that group
                (LP1 mesh record +0 u16, LP2 mesh record +4 low 12 bits) and draw that mesh with the particle matrix.
  LP1 type 15 = point light (init 0x004E2B40 creates a uPointLight unit per particle via 0x004E65C0; post-move
                0x004F0F10 writes position, colour * alpha * brightness / 65025, mStart, mEnd every frame)
             -> LP2 kind 10 (init 0x005C7B70, post-move 0x005F14C0 -> 0x005F6920 creates uSynchroPointLight, 0x210
                bytes; draw byte 0x45 low nibble 1 = uSynchroSpotLight). Same colour formula (1/65025).
  LP1 type 1 trail build mode 1 (0x004E3730: the element's points as a fixed polyline, rotated by the emitter)
             -> LP2 kind 1 history mode 1 (0x005CD6E0 + 0x005D0F60): the points live in the DRAW block at +0x220
                (vec4 each, count = draw byte 0x171) after a 0x70-byte parameter block at +0x1B0 (scale / scale speed /
                rotation / rotation speed pairs, flags +0x210). Flake4's crash (0x005CD771): the 0x1C0-byte block had
                neither, so LP2 read the points past the element.
  LP1 type 10 = parametric 3D mesh (rings x segments, 4 draw modes at +0x16C) -> LP2 kind 6 (draw switch on +0x170):
                decoded only in part, not converted (see notes).
"""
import math, os, struct, sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mtlib, lp2_efl as L, lp1_esl as E   # noqa: E402

B = chr(92)
T_MOD1 = mtlib.lp1_type_id("rModel")
T_MOD2 = mtlib.type_id("rModel")
T_EFL2 = mtlib.type_id("rEffectList")
SRC2 = os.path.join(mtlib.ROOT, "source-files", "LP2")

# switches (environment, for A/B tests): LP1FX_PUFF=0 = the old behaviour (types 5 / 15 and trail mode 1 skipped)
ON = os.environ.get("LP1FX_PUFF", "1") != "0"
MODELS = ON and os.environ.get("LP1FX_MODELS", "1") != "0"
LIGHTS = ON and os.environ.get("LP1FX_LIGHTS", "1") != "0"
TRAIL1 = ON and os.environ.get("LP1FX_TRAIL1", "1") != "0"
# Lumen10 2026-12-02: trail build mode 2 is switched by lp1_effects.TRAIL2 (LP1FX_TRAIL2 demo | all | 0, Cine9's flag);
# static mode-2 elements with element point 0 != 0 go through trail_mode2_fixed below.
MESHES = ON and os.environ.get("LP1FX_MESHES", "1") != "0"
TYPES = tuple(t for t, on in ((5, MODELS), (15, LIGHTS), (10, MESHES)) if on)
LIGHT_SCALE = float(os.environ.get("LP1FX_LIGHT_SCALE", "1.0"))   # brightness multiplier for converted lights (A/B)
LIGHT_LP1_RANGE = os.environ.get("LP1FX_LIGHT_LP1RANGE", "1") == "1"   # Cine3 2026-11-24: start > end as LP1 (light_block)
# LP1 renderFlags 0x400 on a sprite / quad = technique bit 1 (0x004D89A0): the picture behind is bent through a
# normal-map cell (heat haze under the VS thrusters: d22x02_v04 / v05 / v06 60A0 / 62C0, lp4000 seq 17, alpha 81 x 2.0;
# d22x00 3, d22x02 7 elements). LP2 has no such technique for our elements: drawn as colour they were the big white
# blobs under d22x02's thrusters (f200, work\scratch\puff\shots\thruster_iso2.png); LP1 shows only a faint shimmer.
# Skipped (LP1FX_REFRACT_SPRITES=1 draws them as before). Trails keep Flake4's white-texture treatment.
REFRACT_SPRITES_SKIP = os.environ.get("LP1FX_REFRACT_SPRITES", "0") != "1"

# LP2's own elements of the same kinds in the borrowed area (source-files\LP2\arcXmlTmpPC\aArea_1_08.arc), used as
# templates for the fields we don't map (read at conversion time; nothing of them is stored in our files' source).
TPL_SRC = {"model": ("d000_walk00", 0, 5),           # efm_CORE\efm_0001 smoke ball of LP2's own opening demo
           "light": ("rt_a901_b_01b_01", 5, 10),     # a point light (0x80 block)
           "trail1": ("d000_vs_lamp", 8, 1),         # a VS lamp beam: history mode 1 with a 2-point polyline
           "mesh": ("d000_vs_lamp", 0, 6),           # a VS lamp cone: kind 6 mesh, mode 1
           "efm_mat": ("efm_8000", None, None)}      # an LP2 effect model (its material words +0x30.. as template)
_tpl = {}


def templates():
    if _tpl:
        return _tpl
    a = mtlib.Arc(os.path.join(SRC2, "arcXmlTmpPC", "aArea_1_08.arc"))
    for key, (short, k, kind) in TPL_SRC.items():
        for e in a.entries:
            if e.name.split(B)[-1] != short:
                continue
            if key == "efm_mat" and e.type == T_MOD2:
                import lp1_mod
                _tpl[key] = list(lp1_mod.Lp2Model(e.data).materials[0])
            elif e.type == T_EFL2:
                _, els = L.parse(e.data)
                assert els[k].kinds[1] == kind, (short, k, els[k].kinds)
                _tpl[key] = bytes(els[k].blocks[1])
    missing = [k for k in TPL_SRC if k not in _tpl]
    if missing:
        raise RuntimeError("LP2 templates not found in aArea_1_08.arc: %s" % missing)
    return _tpl


def _X():
    import lp1_effects as X   # the converter's helpers (pair, ang_pair, rgba, blend_index); imported late (circular)
    return X


# ------------------------------------------------------------------ dispatch from Converter.element
def finish(cv, inst, el, c, d, env, m, ek, lk, warn):
    """Common / envelope / motion blocks are the converter's (built as for a sprite); replace the draw block."""
    if el.type == 5:
        d5, why = model_block(cv, el)
        if d5 is None:
            return None, why
        return L.Element([2, 5, ek, lk], [bytes(c), d5, bytes(env) if ek else None, bytes(m)]), warn
    if el.type == 15:
        return L.Element([2, 10, ek, lk], [bytes(c), light_block(cv, el), bytes(env) if ek else None, bytes(m)]), warn
    if el.type == 10:
        return L.Element([2, 6, ek, lk], [bytes(c), mesh_block(cv, el, d), bytes(env) if ek else None, bytes(m)]), warn
    return None, "type %d" % el.type


# ------------------------------------------------------------------ type 5: model particles
def model_block(cv, el):
    """LP1 type 5 element -> LP2 kind 5 draw block (0x120).
    LP1 type-5 block (init 0x004E09D0): +0xB8 brightness (base, +-r), +0xC0 uniform scale (base, +-r) -> particle
    +0x90, +0xC8 its speed per tick, +0xD0 / +0xE0 / +0xF0 scale x / y / z, +0xD8 / +0xE8 / +0xF8 their speeds, +0x100
    3 x (s16 base, s16 +-r) angles + axis byte +0x10C / order +0x10D (motion-header layout, 0x004E50E0 builds the
    matrix), +0x110 3 x spin pairs per tick, +0x11C mesh group (base, rand: rnd % (rand + 1) + base), +0x120 rModel path.
    LP2 kind 5 (init 0x005C4BC0): +0x18 brightness, +0x20 scale (base, rand), +0x28 its speed, +0x40 colour mode,
    +0x48 / +0x4C colours, +0x50 rModel path, +0x90 / +0x98 / +0xA0 scale x / y / z, +0xA8 / +0xB0 / +0xB8 their
    speeds, +0xC0 / +0xC8 / +0xD0 angles (radians), +0xD8 / +0xE0 / +0xE8 angle speeds (used when +0xFC bit 24),
    +0xF0 bits 12-21 mesh group base, bits 22-31 group rand (same formula), +0xF4 group clamp."""
    X = _X()
    b, o = el.b, el.o
    path = efm_model(cv, E.cstr(b[o + 0x120:o + 0x160]))
    if not path:
        return None, "type 5 model %s not converted" % E.cstr(b[o + 0x120:o + 0x160])
    d = bytearray(templates()["model"])
    d[0x12] = (d[0x12] & 0xF0) | X.blend_index(b[o + 0xAC], b[o + 0xAD], b[o + 0xAE])
    L.setf(d, 0x00C, "i", el.f(0x74, "h"))                       # LP1 depth offset (as the sprites)
    if getattr(cv, "efm_light_group", None):
        # Doors1 2026-12-24 (d22x06: the men's prints and the VS's crater were near black): a model effect has its own light
        # group: LP1 +0xAA (0x004F3F00 -> sumShLights), LP2 +0x08 (0x005F73D0 -> bindLitModel 0x00731DE0). The template's
        # 0x100 matches no cut-scene light, so the models got none of them.
        L.setf(d, 0x008, "I", cv.efm_light_group(el.f(0xAA, "H")))
    L.setf(d, 0x018, "ff", *X.pair(b, o + 0xB8))                 # brightness
    L.setf(d, 0x020, "ff", *X.pair(b, o + 0xC0))                 # uniform scale
    L.setf(d, 0x028, "ff", *X.pair(b, o + 0xC8))
    sc = el.curve(6) if X.curves_on(cv) else None
    if sc:
        # Cine6 2026-11-26: LP1 key curve 6 = the uniform scale over the particle's life (0x004E09D0 reads table +0x18
        # instead of +0xC0). d22x01_03_s's freeze-road ice shards grow 1 -> 6 in 3 ticks; we drew them at +0xC0's
        # 0.6, a tenth of LP1's size, hidden in the road (LP1 f440 / f476: a wall of ice). LP2 gets the curve's
        # final value (the grow-in is 0.1 s).
        v, r = sc[-1][1], abs(sc[-1][2])
        L.setf(d, 0x020, "ff", v - r, 2.0 * r)
        L.setf(d, 0x028, "ff", 0.0, 0.0)
    L.setf(d, 0x030, "II", 0, 0)                                 # no curves
    L.setf(d, 0x038, "I", b[o + 0xAF] if X.SOFT_PARTICLES else 0)
    L.setf(d, 0x03C, "f", 1.0)
    mask = b[o + 0xA8]
    L.setf(d, 0x040, "I", (0x10 if mask & 0x10 else 0) | (0xF if mask & 0xF else 0))
    L.setf(d, 0x044, "I", 0)
    L.setf(d, 0x048, "I", X.rgba(el.f(0xA4, "4B")))             # colour0 = LP1 colour B (as the sprites)
    L.setf(d, 0x04C, "I", X.rgba(el.f(0xA0, "4B")))
    L.setf(d, 0x050, "s64", path)
    for k in range(3):
        L.setf(d, 0x090 + 8 * k, "ff", *X.pair(b, o + 0xD0 + 0x10 * k))
        L.setf(d, 0x0A8 + 8 * k, "ff", *X.pair(b, o + 0xD8 + 0x10 * k))
        L.setf(d, 0x0C0 + 8 * k, "ff", *X.ang_pair(b, o + 0x100 + 4 * k))
        L.setf(d, 0x0D8 + 8 * k, "ff", *X.ang_pair(b, o + 0x110 + 4 * k))
    spin = any(el.f(0x110 + 4 * k, "2h") != (0, 0) for k in range(3))
    base, rnd = b[o + 0x11C], b[o + 0x11D]
    f0 = struct.unpack_from("<I", d, 0xF0)[0] & 0xFFF             # template's order / basis nibbles
    L.setf(d, 0x0F0, "I", f0 | (base & 0x3FF) << 12 | (rnd & 0x3FF) << 22)
    L.setf(d, 0x0F4, "f", float(base + rnd))
    fc = struct.unpack_from("<I", d, 0xFC)[0] & ~0x03000000
    L.setf(d, 0x0FC, "I", fc | (0x01000000 if spin else 0))
    L.setf(d, 0x10C, "III", 0, 0, 0)                             # curve offsets (0x10C extra, 0x110 rot, 0x114 scale)
    return bytes(d), None


# LP2 draws an effect model's _TM map (material slot 5) as glow, coloured by material floats 20-22 (1, 1, 1 in LP2's own
# efm_0001): our converted LP1 smoke balls (d22x01_15_s, colour (67, 68, 67)) came out as white chunks; with the glow
# colour 0 the element colour tints them (tested in LP2j 2026-11-24: smoke15 vs smoke15_g0, and colour red -> red chunks).
# LP1's own smoke is dark grey there (d22x01 f712). LP1FX_EFM_GLOW=1 keeps LP2's glow colour.
EFM_GLOW = os.environ.get("LP1FX_EFM_GLOW", "0") != "0"
# Doors1 2026-12-24 (d22x06): the snow prints and the VS's crater keep it: LP1 adds the _TM map x the material's own scale (1, 1, 1)
# to the light (0x00459110), that is their pale relief. By model name, because every scene shares one converted file: efm_0001 (smoke,
# debris) also belongs to d22x00 and the Green Eye fight and stays without. "" = none.
GLOW_MODELS = set(filter(None, os.environ.get("LP1FX_GLOW_MODELS", "efm_8000,efm_8002_1").lower().split(",")))
VF_LIT = 0xD8297021      # P f32x3, N u8x4, T u8x4, uv f16x2 (stride 24): LP2's lit effect models (efm_CORE)
EFM_MASK = 0xFFFF        # LP2 efm_CORE meshes' pass mask


def efm_model(cv, lp1_path):
    """LP1 effect model (static MOD v0x99) -> lpc\\fx\\<path>.mod (LP2 MOD v0xC5) + its textures, once per path.
    Mesh order, group ids and materials kept; LP2 effect-model material words from TPL_SRC efm_mat, LP1's render flags
    (bit 0x10000000 dropped: LP2's models have 0x80000043 / 0x80000103 where LP1 has 0x90000043 / 0x90000103) and
    feature bits (0x44C0 / 0x4480 / 0x0480: the same values LP2's efm models use). Returns our resource path or None."""
    if not lp1_path:
        return None
    key = "model|" + lp1_path
    done = cv.__dict__.setdefault("puff_models", {})
    if key in done:
        return done[key]
    done[key] = None
    import lp1_geo, lp1_mod, lp1_tex
    X = _X()
    data = cv.find(T_MOD1, lp1_path)
    if data is None:
        cv.report["warnings"].append("type 5: model not found: " + lp1_path)
        return None
    m = lp1_geo.Lp1Model(data)
    if m.bones:
        cv.report["warnings"].append("type 5: skinned model not converted: " + lp1_path)
        return None
    mats1 = lp1_mod.lp1_materials(m)
    out = lp1_mod.Lp2Model()
    tex_index = {}
    tex_res = []

    def tex(p1):
        if p1 not in tex_index:
            p2 = X.PREFIX + p1
            src = cv.find(X.T_TEX, p1)
            if src is None:
                cv.report["warnings"].append("type 5: model texture not found: " + p1)
                return 0
            tdata, _ = lp1_tex.convert(src, p1)
            cv.write(p2 + ".tex", tdata)
            tex_res.append(("rTexture", p2))
            out.textures.append(p2)
            tex_index[p1] = len(out.textures)
        return tex_index[p1]

    tpl = templates()["efm_mat"]
    for lm in mats1:
        names = lp1_mod.fix_slots([m.textures[k - 1] if k else None for k in lm["slots"]])   # efm_5001: _MM in slot 1
        w = list(tpl)
        w[0] = lm["flags"] & ~0x10000000
        w[1] = lm["bits"]
        if not EFM_GLOW and lp1_path.split("\\")[-1].lower() not in GLOW_MODELS:
            w[20:23] = [0, 0, 0]   # material floats 20-22 = LP2's _TM glow colour (see EFM_GLOW)
        for s in range(9):
            w[3 + s] = tex(names[s]) if s < len(names) and names[s] else 0
        out.materials.append(w)
    for gid, sph in lp1_mod.lp1_groups(m):
        out.groups.append(struct.pack("<IIII4f", gid, 0, 0xCDCDCDCD, 0xCDCDCDCD, *sph))
    vb = bytearray()
    allp = []
    for n, me in enumerate(m.meshes):
        if me["stride"] != 32 or me["prim"] != 6:
            cv.report["warnings"].append("type 5: %s mesh %d stride %d prim %d not handled" % (lp1_path, n, me["stride"], me["prim"]))
            continue
        tris = m.triangles(me)
        if not tris:
            continue
        vbase = (m.o_vb + struct.unpack_from("<I", m.d, m.o_mesh + 0x34 * n + 0x14)[0]
                 + 32 * struct.unpack_from("<I", m.d, m.o_mesh + 0x34 * n + 0x24)[0])
        used = sorted({k for t in tris for k in t})
        first = len(vb) // 24
        remap = {}
        pts = []
        for k in used:
            v = m.d[vbase + 32 * k:vbase + 32 * k + 32]
            remap[k] = len(vb) // 24
            vb += v[0:12] + v[12:16] + lp1_mod._fix_tangent(v[12:16], v[16:20]) + v[20:24]
            pts.append(struct.unpack_from("<3f", v, 0))
        idx = [remap[k] for t in tris for k in t]
        out.meshes.append(dict(mask=EFM_MASK, vcount=len(used), packed=(me["group"] & 0xFFF) | (me["material"] << 12) | (0xFF << 24),
                               b8=1, order=0, stride=24, prim=3, vstart=first, voff=0, vfmt=VF_LIT,
                               istart=len(out.indices), icount=len(idx), ibase=0, nbox=1, batch=len(out.meshes) + 1,
                               imin=first, imax=first + len(used) - 1, ptr=0))
        out.indices += idx
        out.boxes.append(lp1_mod.bounds_record(pts))
        allp += pts
    if not out.meshes:
        return None
    out.vb = bytes(vb)
    mn, mx, sph = lp1_mod.model_bounds(allp)
    out.bmin, out.bmax, out.sphere = mn + (0.0,), mx + (0.0,), sph
    out.lod = (1000, 3000, 1, 0)
    p2 = X.PREFIX + lp1_path
    cv.write(p2 + ".mod", out.encode())
    # LP2 models ask for their textures cache-only: textures first, then the model (lp1_fx / lp1_demo load in order)
    for r in tex_res + [("rModel", p2)]:
        if r not in cv.resources:
            cv.resources.append(r)
    cv.report.setdefault("models", []).append(dict(lp1=lp1_path, meshes=len(out.meshes), vertices=len(vb) // 24,
                                                     triangles=len(out.indices) // 3, textures=len(out.textures)))
    done[key] = p2
    return p2


# ------------------------------------------------------------------ type 10: 3D ring / cone / sphere meshes
def mesh_block(cv, el, d):
    """LP1 type 10 -> LP2 kind 6 draw block (0x260). d = the converter's sprite prefix (blend, colours, envelope colour
    mode, depth bias, soft byte); the type-10 fields go in here.
    LP1 (lp1_esl TYPE10, init 0x004E1C90, builder 0x00504CF0, 4 drawers by +0x16C) and LP2 (init 0x005C5810, drawer
    0x00601120 by draw +0x170 & 0xF, builder 0x00631860) share the mesh part: +0x180..+0x18F segment / ring counts and
    ranges are the same words in both (except the ring count, LP2 = LP1 + 1); the shape values come in the same order: LP1 +0x190 / +0x198 / +0x1A0 / +0x1A8 /
    +0x1B0 / +0x1B8 (P0, P1, P0 speed, P1 speed, P2, P3) -> LP2 +0x1F0 / +0x1F8 / +0x200 / +0x208 / +0x210 / +0x218
    (+0x220 / +0x228 = P2 / P3 speeds, which LP1 doesn't have). Draw mode LP1 +0x16C -> LP2 +0x170 low nibble, ring axis
    +0x16D -> bits 4-7. Size x / y / z LP1 +0xD0 / +0xE0 / +0xF0 (+ speeds +0xD8..) -> LP2 +0x190 / +0x198 / +0x1A0
    (+0x1A8..), angles +0x100 (s16) / spin +0x110 -> +0x1C0 / +0x1D8 (radians, +0x174 bit 20 = spin on), uniform scale
    +0xC0 / +0xC8 -> +0x20 / +0x28, anim +0x11C seq / +0x11E start / +0x168 flags / +0x120 .efa -> the prefix's anim
    fields, tail colours +0x170 / +0x174 (+0x178 on) -> +0x178 / +0x17C (+0x172). +0x230..+0x23F stay LP2's (0, pi, 1, 1
    in every LP2 block)."""
    X = _X()
    b, o = el.b, el.o
    tpl = templates()["mesh"]
    t = bytearray(d[:0x170]) + bytearray(tpl[0x170:0x260])
    L.setf(t, 0x020, "ff", *X.pair(b, o + 0xC0))
    L.setf(t, 0x028, "ff", *X.pair(b, o + 0xC8))
    L.setf(t, 0x03C, "f", 1.0)
    # anim / texture (the sprite path read type 0's offsets)
    efa_path = E.cstr(b[o + 0x120:o + 0x160])
    efa = cv.efa(efa_path) if efa_path else None
    seq, seqr, st, str_ = b[o + 0x11C], b[o + 0x11D], b[o + 0x11E], b[o + 0x11F]
    sf, rm = b[o + 0x168], b[o + 0x169]
    anim = 0
    if sf & 0x80:
        anim |= 1 | (8 if (efa and efa.oneshot(seq)) else 2)
    if sf & 0x01: anim |= 4
    if sf & 0x04: anim |= 0x100
    if sf & 0x08: anim |= 0x200
    if rm & 0x04: anim |= 0x400
    if rm & 0x08: anim |= 0x800
    L.setf(t, 0x050, "H", anim)
    L.setf(t, 0x052, "BB", seq, seqr)
    if efa:
        u = efa.uniform_ticks(seq) or 1
        L.setf(t, 0x054, "HH", efa.expanded_index(seq, st), str_ * u)
    else:
        L.setf(t, 0x054, "HH", st, str_)
    L.setf(t, 0x058, "ff", 1.0, 0.0)
    L.setf(t, 0x070, "s64", cv.texture(el.textures[0]) if el.textures else "")
    L.setf(t, 0x0B0, "s64", ""); L.setf(t, 0x0F0, "s64", "")
    L.setf(t, 0x130, "s64", (X.PREFIX + efa_path) if efa else "")
    L.setf(t, 0x030, "II", 0, 0)
    L.setf(t, 0x042, "HH", 0, 0)
    # mesh
    f170 = struct.unpack_from("<I", t, 0x170)[0]
    L.setf(t, 0x170, "I", (f170 & ~0xFF) | (b[o + 0x16C] & 0xF) | (b[o + 0x16D] & 0xF) << 4)
    t[0x172] = 1 if b[o + 0x178] else 0
    spin = any(struct.unpack_from("<6h", b, o + 0x110))
    f174 = struct.unpack_from("<I", t, 0x174)[0] & ~0x00300000
    L.setf(t, 0x174, "I", f174 | (0x00100000 if spin else 0))
    L.setf(t, 0x178, "I", X.rgba(el.f(0x174, "4B")))
    L.setf(t, 0x17C, "I", X.rgba(el.f(0x170, "4B")))
    t[0x180:0x190] = b[o + 0x180:o + 0x190]
    # ring count: LP1 builds +0x188 + 1 rings (builder 0x00504CF0: (u16 +0x188) + 1), LP2 builds +0x188 rings (0x00631860:
    # 1 / (float)+0x188). LP1's visor / lamp rings store 0 -> LP2 drew nothing (1/0).
    L.setf(t, 0x188, "H", (struct.unpack_from("<H", b, o + 0x188)[0] + 1) & 0xFFFF)
    for k in range(3):
        L.setf(t, 0x190 + 8 * k, "ff", *X.pair(b, o + 0xD0 + 0x10 * k))
        L.setf(t, 0x1A8 + 8 * k, "ff", *X.pair(b, o + 0xD8 + 0x10 * k))
        L.setf(t, 0x1C0 + 8 * k, "ff", *X.ang_pair(b, o + 0x100 + 4 * k))
        L.setf(t, 0x1D8 + 8 * k, "ff", *X.ang_pair(b, o + 0x110 + 4 * k))
    for k in range(6):
        L.setf(t, 0x1F0 + 8 * k, "ff", *X.pair(b, o + 0x190 + 8 * k))
    L.setf(t, 0x220, "ffff", 0.0, 0.0, 0.0, 0.0)
    t[0x240:0x260] = bytes(0x20)
    return bytes(t)


# ------------------------------------------------------------------ motion kinds 7 / 10: along a path from the emitter
MOTION7 = ON and os.environ.get("LP1FX_MOTION7", "1") != "0"
M7_POSMODE = int(os.environ.get("LP1FX_M7_POSMODE", "0"))   # attach posMode for owner-direction (axis 6) path instances
# (0 = follow the effect unit: LP1 draws a path particle at the emitter's CURRENT position, so d22x01 breath4 sinks
# under the floor with its record offset (y -1327 -> -2300, f515-629) and f560 stays clear; 2 = LP2 keeps them above
# the floor: a white-out over the f540-600 'Retreat!' shot that LP1 doesn't have, though f424 is a bit denser)


# Cine14 2026-12-24: LP2's motion kind 4 IS LP1's kind 7 (one chain of points per element, moved with the emitter and stepped
# every tick; a particle sits at the emitter's CURRENT place + the chain point at its distance). Motion kind 1 leaves each particle
# where it was born: d22x01's attacking breath (08_a) hung in a 29 m column under the diving head (f392) instead of a
# cloud at its mouth.
M7_KIND = os.environ.get("LP1FX_M7_KIND", "demo")   # demo = kind 4 for cut-scene sets | 4 = everywhere (ak10_fx too: not checked in play) | 1
M7_SIZE = 0x120   # kind-4 motion block: motion 0x80 + chain 0x80 + its curve offsets (+0x104..0x10C)


def chain_block(t, c, b, q, points, k=1.0):
    """Cine14 2026-12-24: LP1 path parameters (motion 7 at motion +0x30, type 6 at element +0x150; read by 0x004E4340) -> LP2 chain
    parameters (chainInit 0x005D2210) at t[c]. LP2: +0 flags (1 / 2 = the first / second direction does not turn with the emitter),
    +4 axis, order << 4, second axis << 8, second order << 12, steps before the first frame << 16; pairs (base, random part) +8
    length, +0x10 length per tick, +0x18 weight of the second direction, +0x20 push, +0x28 damping, +0x30 spring, +0x38 / +0x40 /
    +0x48 angles, +0x50 / +0x58 / +0x60 second angles; +0x84 u16 length curve. Axis and order numbers are the same in both games.
    LP1 runs as many steps as points on a bent path and none on a straight one; LP2 needs one (its length is 0 on frame 1)."""
    X = _X()
    bent = b[q + 0x38] != 0
    ax = b[q + 0x2C] & 0xF | (b[q + 0x2D] & 0xF) << 4 | (points if bent else 1) << 16
    fl = 0 if b[q + 0x2F] else 1
    if bent:
        ax |= (b[q + 0x4C] & 0xF) << 8 | (b[q + 0x4D] & 0xF) << 12
        fl |= 0 if b[q + 0x4F] else 2
        L.setf(t, c + 0x18, "ff", *X.pair(b, q + 0x30))
        L.setf(t, c + 0x50, "6f", *X.ang_pair(b, q + 0x40), *X.ang_pair(b, q + 0x44), *X.ang_pair(b, q + 0x48))
    L.setf(t, c + 0x00, "II", fl, ax)
    ln = X.pair(b, q + 0x00)
    L.setf(t, c + 0x08, "ff", ln[0] * k, ln[1] * k)
    L.setf(t, c + 0x20, "ff", *X.pair(b, q + 0x18))
    L.setf(t, c + 0x28, "ff", *X.pair(b, q + 0x08))
    L.setf(t, c + 0x30, "ff", *X.pair(b, q + 0x10))
    L.setf(t, c + 0x38, "6f", *X.ang_pair(b, q + 0x20), *X.ang_pair(b, q + 0x24), *X.ang_pair(b, q + 0x28))


def type6_chain(el, d):
    """Cine14 2026-12-24: LP1 type 6 (a ribbon along a straight or bent path that hangs from the emitter: drool, blood strings; init
    0x004E3FF0) -> LP2 type 1 with history mode 3 (0x005CE0F0). d = trail_block's 0x1C0 bytes; chain at +0x1B0, LP1's length curve
    (key curve 16) behind it."""
    t = bytearray(d[:0x1B0]) + bytearray(0x90)
    t[0x170] = 3
    chain_block(t, 0x1B0, el.b, el.o + 0x150, t[0x171])
    cv = el.size_curve_lp2(0.0, 16)
    if cv:
        L.setf(t, 0x1B0 + 0x84, "H", len(t))
        t += cv[0]
        t += bytes(-len(t) % 16)
    return bytes(t)


def motion7_path(el):
    """LP1 motion kind 7 -> LP2 motion kind 4 (init 0x005BD900, move 0x005EBA30, place 0x005BF620; chain 0x005D2120 /
    0x005E8790 = LP1 0x004E42C0 / 0x004EA150). LP2 block: +0x28 speed, +0x40 byte what happens after the ticks at +0x44
    (0 stays on the path for ever, 1 last step, 2 flies on, 3 stops), +0x48 speed per tick, +0x68 scale, +0x70 start
    distance, +0x78 points; the chain at +0x80 (chain_block)."""
    X = _X()
    b, mo = el.b, el.motion
    m = bytearray(M7_SIZE)
    L.setf(m, 0x00, "I", 4)
    L.setf(m, 0x28, "ff", *X.pair(b, mo + 0x00))
    L.setf(m, 0x40, "I", {0: 2, 1: 1}.get(b[mo + 0x1C], 3))
    L.setf(m, 0x44, "HH", *struct.unpack_from("<HH", b, mo + 0x18))
    L.setf(m, 0x48, "ff", *X.pair(b, mo + 0x08))
    L.setf(m, 0x68, "ff", 1.0, 0.0)
    L.setf(m, 0x70, "ff", *X.pair(b, mo + 0x10))
    L.setf(m, 0x78, "I", max(2, b[mo + 0x1D]))
    chain_block(m, 0x80, b, mo + 0x30, max(2, b[mo + 0x1D]), 1.0 / math.sqrt(3.0))   # LP2: length x |scale vector| = sqrt(3) at scale 1
    warn = "motion kind 7 (path) -> LP2 motion kind 4"
    return m, 4, warn


def motion7(cv, el, tpl_motion1):
    """LP1 motion kinds 7 / 10 (10 = 7 + collision sub-block at +0x80) -> LP2 motion kind 1 (kind 7 in cut-scenes: motion7_path).
    LP1 (init 0x004DD050, path 0x004E42C0 / 0x004E4340, position 0x004DDAE0, tick 0x004EC0D0): the element builds one
    path when it starts (buffer at element instance +0xB8, +0x1D points): a line of +0x30 (base, +-r) cm split into
    n - 1 segments, from the emitter along the base axis of the angle header at +0x50 (angles +0x50 / +0x54 / +0x58 s16
    pairs, axis +0x5C, order +0x5D, owner matrix when +0x5F; +0x68 != 0 bends it with the angles at +0x70). A particle's
    position = the emitter's CURRENT position + the path point at its distance + its spawn offset; the distance grows by
    the speed +0x00 (base, +-r) cm/tick, which grows by +0x08 per tick; +0x10 = start distance, +0x18 / +0x1A ticks on
    the path, +0x1C at the end: 0 fly on (velocity = last direction x speed), 1 last displacement, 2 stay; +0x20 / +0x28
    gravity / wind after the release. In M0/M1 (d22x01_07_a / 08_a / 08b_a, the Green Eye's breath) every path is a
    straight line (angles 0, axis +Z) of 20-100 m, longer than any particle lives, so this is LP2's motion 1: direction =
    the path axis, speed and acceleration as LP1, no gravity. Their instances have base axis 6 (ESL +0x11: the emitter
    takes the record's mDir, 0x00509210; G_eye_breath2 (0.19, -0.06, 0.98) ~ world +Z), so the converter sets their attach
    posMode from M7_POSMODE (LP1FX_M7_POSMODE, default 0 = follow the effect unit). Tested in LP2j (d22x01, both
    modes: work\\scratch\\puff\\shots\\cmp_m7_posmode.png): f397 alike, f424 the breath reaches and whites out the
    squad in both (posMode 2 denser, nearer LP1), f560 posMode 2 whites out the 'Retreat!' close-up (LP1 clear: its
    particles follow the emitter, which the record sinks under the floor), posMode 0 clear as LP1."""
    X = _X()
    if not MOTION7:
        return None
    if el.mk == 7 and not getattr(cv, "m7_plain", False) and (
            M7_KIND == "4" or (M7_KIND == "demo" and getattr(cv, "demo_sets", False))):   # Cine14 2026-12-24
        return motion7_path(el)
    b, mo = el.b, el.motion
    m = bytearray(tpl_motion1)
    ax, order = b[mo + 0x5C], b[mo + 0x5D]
    L.setf(m, 0x00, "I", (struct.unpack_from("<I", m, 0)[0] & ~0x13) | (1 if el.mk == 10 else 0))
    L.setf(m, 0x04, "I", (ax & 0xF) << 8 | (order & 0xF) << 12)
    L.setf(m, 0x08, "ff", 0.0, 0.0)
    L.setf(m, 0x10, "6f", *X.ang_pair(b, mo + 0x50), *X.ang_pair(b, mo + 0x54), *X.ang_pair(b, mo + 0x58))
    L.setf(m, 0x28, "ff", *X.pair(b, mo + 0x00))
    L.setf(m, 0x30, "ff", 0.0, 0.0)
    L.setf(m, 0x38, "HH", 0, 0)
    L.setf(m, 0x40, "ff", *X.pair(b, mo + 0x08))
    L.setf(m, 0x48, "HH", 0, 0)
    notes = []
    if b[mo + 0x68]:
        if any(struct.unpack_from("<6h", b, mo + 0x70)):
            notes.append("bent path (+0x68) drawn straight")
    if struct.unpack_from("<f", b, mo + 0x10)[0]:
        notes.append("start distance ignored")
    return m, 1, ("motion kind %d (path) -> motion 1 along the path axis" % el.mk) + ("; " + ", ".join(notes) if notes else "")


# ------------------------------------------------------------------ type 15: point lights
def light_block(cv, el):
    """LP1 type 15 -> LP2 kind 10 draw block (0x80, a point light).
    LP1 type-15 block (init 0x004E2B40, light update 0x004F0F10): +0xA0 / +0xA4 colours with mask +0xA8, +0xAA u16 ->
    light mGroup, +0xB8 brightness (base, +-r), +0xC0 low byte -> light mAttr (| 0x40), +0xD0 start (base, +-r) and
    +0xD8 its speed per tick, +0xE0 end and +0xE8 its speed, +0xF0 scale (mStart = start * scale, mEnd = end * scale)
    and +0xF8 its speed; light colour = RGB * A * brightness / 65025.
    LP2 kind 10 (init 0x005C7B70, light 0x005F14C0): +0x08 mGroup, +0x18 brightness, +0x20 scale, +0x28 its speed,
    +0x40 low byte mAttr, +0x44 colour mode (+0x45 low nibble 1 = spot light), +0x48 / +0x4C colours, +0x50 start,
    +0x58 its speed, +0x60 end, +0x68 its speed (uPointLight mStart +0x1D0 / mEnd +0x1D4 = start / end * scale)."""
    X = _X()
    b, o = el.b, el.o
    d = bytearray(templates()["light"])
    grp = el.f(0xAA, "H")
    gm = getattr(cv, "light_group", None)
    L.setf(d, 0x008, "I", gm(grp) if gm else 0x7FFFFFFF)
    lo, r = X.pair(b, o + 0xB8)
    L.setf(d, 0x018, "ff", lo * LIGHT_SCALE, r * LIGHT_SCALE)
    L.setf(d, 0x020, "ff", *X.pair(b, o + 0xF0))
    L.setf(d, 0x028, "ff", *X.pair(b, o + 0xF8))
    L.setf(d, 0x030, "II", 0, 0)
    L.setf(d, 0x03C, "f", 1.0)
    L.setf(d, 0x040, "I", b[o + 0xC0])
    mask = b[o + 0xA8]
    L.setf(d, 0x044, "I", (0x10 if mask & 0x10 else 0) | (0xF if mask & 0xF else 0))
    L.setf(d, 0x048, "I", X.rgba(el.f(0xA4, "4B")))
    L.setf(d, 0x04C, "I", X.rgba(el.f(0xA0, "4B")))
    st, en = X.pair(b, o + 0xD0), X.pair(b, o + 0xE0)
    if LIGHT_LP1_RANGE and st[0] > en[0]:
        # Cine3 2026-11-24: LP1 uPointLight::vfunc_13 (0x005B4060): no light past mEnd, full light closer than mStart,
        # linear between. A start past the end (d22x02_182: 119 / 29, 10 / 1: the cockpit gun flashes) = full light
        # within mEnd and none beyond; LP2 read it as a light growing with distance and blew the cockpit out white
        # (f2277 / f2282). Start = the end then (x 0.99: LP2 divides by end - start).
        st = (en[0] * 0.99, 0.0)
    L.setf(d, 0x050, "ff", *st)
    L.setf(d, 0x058, "ff", *X.pair(b, o + 0xD8))
    L.setf(d, 0x060, "ff", *en)
    L.setf(d, 0x068, "ff", *X.pair(b, o + 0xE8))
    return bytes(d)


# ------------------------------------------------------------------ type 1, build mode 1: fixed polylines
TRAIL1_PARAMS = 0x1B0   # LP2 mode-1 parameter block (0x70 bytes), points after it
TRAIL1_POINTS = 0x220


def trail_mode1(cv, inst, el, d, c):
    """LP1 trail with build mode 1 -> LP2 history mode 1. d = the converted 0x1C0 trail block (Flake4's trail_block),
    c = the common block. LP1 0x004E3730 / 0x004E3B90: history point k = emitter matrix x element point k (the points
    relative to the emitter, not to point 0), so the emitter goes back to the instance position (the converter puts
    point 0 there for sprites) and the points go into the LP2 block unchanged. Parameter block from TPL_SRC trail1:
    scale (1, 1, 1), no scale / rotation change, flags 0x0642 (LP2's own lamp beams on a VS)."""
    X = _X()
    pts = list(el.points)
    if len(pts) < 2:
        return None, None, "type 1 trail mode 1 with %d points" % len(pts)
    t = bytearray(d[:TRAIL1_PARAMS]) + bytearray(templates()["trail1"][TRAIL1_PARAMS:TRAIL1_POINTS])
    t[0x170] = 1
    t[0x171] = len(pts)
    L.setf(t, TRAIL1_PARAMS + 0x68, "II", 0, 0)        # no position / rotation curves
    for p in pts:
        t += struct.pack("<4f", p[0], p[1], p[2], 0.0)
    c = bytearray(c)
    b, o = el.b, el.o
    shape = b[o + 0x28]
    p6 = list(el.f(0x10, "6f"))
    centre = (p6[0], p6[2], p6[4]) if shape in (0, 5, 6) else (0.0, 0.0, 0.0)
    off = X.rot_y(centre, inst["rot"][1])
    ip = inst["pos"]
    L.setf(c, 0x030, "3f", ip[0] + off[0], ip[1] + off[1], ip[2] + off[2])
    return bytes(t), bytes(c), None


def trail_mode2_fixed(cv, inst, el, d, c, m):
    """Lumen10 2026-12-02: LP1 build mode 2 with element point 0 != 0 on a particle that doesn't move (s223's lamp
    glows: p0 (0, -120, 0), the hangar beams (0, -465, +-211)). LP1 spawns the particle at M(p0 + s) but keeps the
    target at M(s) (0x004DA4A0 passes the shape sample without p0 to 0x004E3920), so the ribbon is a fixed beam from
    the lamp along p0. LP2's mode 2 takes the target from the spawn point itself (0x005BA250 -> 0x005C2180), which
    with p0 folded into the emitter is the particle: a zero-length ribbon. For a static particle the result is the
    fixed polyline lamp -> lamp + p0, i.e. LP2 history mode 1 with the points (p0, 0) on the instance position.
    Returns (d, c, why) or None when the particle moves (then LP2's own mode 2 is used)."""
    # cut-scene sets keep LP2's own mode 2 (Cine9 checked the d22x06 bolt that way; LP1FX_TRAIL2_FIXED=0 = never here)
    if os.environ.get("LP1FX_TRAIL2_FIXED", "1") == "0" or getattr(cv, "demo_sets", False):
        return None
    if m and len(m) >= 0x48:
        sp = struct.unpack_from("<2f", m, 0x28); gr = struct.unpack_from("<2f", m, 0x30); ac = struct.unpack_from("<2f", m, 0x40)
        if any(abs(v) > 1e-4 for v in sp + gr + ac):
            return None
    p0 = el.points[0] if el.points else (0.0, 0.0, 0.0)
    if max(abs(v) for v in p0) < 1.0:
        return None

    class _E:   # el with the beam's two points (head = the particle, tail = the instance origin)
        pass
    e2 = _E(); e2.points = [tuple(p0), (0.0, 0.0, 0.0)]; e2.b, e2.o, e2.f = el.b, el.o, el.f
    return trail_mode1(cv, inst, e2, d, c)


# ------------------------------------------------------------------ self-check
def check():
    tp = templates()
    print("templates:", {k: len(v) for k, v in tp.items()})
    assert len(tp["model"]) == 0x120 and len(tp["light"]) == 0x80
    assert tp["trail1"][0x170] == 1 and tp["trail1"][0x171] == 2
    print("ok")


if __name__ == "__main__":
    import safeargs
    safeargs.check(__doc__)
    if sys.argv[1:2] == ["check"]:
        check()
    else:
        print(__doc__)
