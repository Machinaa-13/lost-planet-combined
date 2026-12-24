#!/usr/bin/env python3
r"""LP1 cartridge-case models for LP2's uOm8201 (Gloss, 2026-11-24; parity s223-OB09 / s104-OB02).

LP2 kept LP1's cartridge case class uOm8201 (src\lp1\lp1_casings.cpp spawns it on LP1 stages), but ships an empty
arcLp2Xml\autoArc\uOm8201.arc: its four models are missing. uOm8201::loadResources 0x00D0B7F0 asks for
  model\om\om8201\om8201   kinds 0-3, 7, 13, 17-23   (machine gun / rifle cases)
  model\om\om8206\om8206   kinds 4-6, 16             (shotgun shell: LP1 uWp05 ejects kind 16)
  model\om\om8202\om8202   kinds 8-12                (VS cases)
  model\sh\sh17\sh17       kinds 14-15
LP1 has all four (core.arc, rigid MOD v0x99 with one bone): converted here onto LP2's one-joint object layout (MOD v0xC5,
vertex 0x01CB8011, b8 0x09, LP2's own Om8250 materials as the template), textures through lp1_tex (normal maps format 31,
mask maps 25 like the other unit materials), written under lpc\model\... (lpc\model\om\om8201\om8201 etc.).
No redirect table: src\lp1\lp1_casings.cpp loads them itself and sets them on each case it spawns (letting
uOm8201's own class loader find model\om\om8201\om8201 crashed the area load every time, see there).

    python lp1_casing.py [--out <game>\nativePC\lpc] [--dry]
"""
import argparse
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mtlib, lp1_geo, lp1_tex, lp1_char, stage_mod  # noqa: E402

B = chr(92)
GAME_LPC = os.path.join(mtlib.ROOT, "game", "LP2", "nativePC", "lpc")
MODELS = ["model\\om\\om8201\\om8201", "model\\om\\om8206\\om8206", "model\\om\\om8202\\om8202", "model\\sh\\sh17\\sh17"]
SRC_ARC = "core"
IDENT = [1.0, 0, 0, 0, 0, 1.0, 0, 0, 0, 0, 1.0, 0, 0, 0, 0, 1.0]


VF_RIGID = 0x01CB8011   # LP2's one-joint object vertex (stride 20): s16[3] pos (quantised over the AABB), u16 0,
                        # u8[4] normal (w 7f), u8[4] tangent (w ff), f16[2] uv; meshes b8 0x09, triangle lists
# LP2's own lit one-joint object material (Om8250 material 0: flags 0x80000043, bits 0x4881, words +0x30..+0x9C) and
# its shadow-caster material (material 1: 0x80000007 / 0x81), slots cleared
TAIL_LIT = [0x3F800000, 0x89, 0x7752C098, 0x26AC32E8, 0xBCF5C28F, 0x3FA00000, 0x41800000, 0x3E000000, 0x3F800000,
            0x3F800000, 0x3F800000, 0, 0x3F000000, 0x41200000, 0, 0x3F000000, 0x3F800000, 0, 0, 0, 0, 0, 0,
            0x3E4CCCCD, 0, 8, 0, 0]
TAIL_SHADOW = [0x3F800000, 0x89, 0x7752C098, 0x26AC32E8, 0, 0, 0x41800000, 0x3F800000, 0x3F800000, 0x3F800000,
               0x3F800000, 0x3F800000, 0x3F333333, 0x42480000, 0x3F800000, 0x3F000000, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
               0, 0]


def convert(d, tex_prefix, lp1_words=False, groups=None):
    """LP1 rigid MOD (1 bone) -> LP2 one-joint object MOD (the layout of LP2's own Om8250 & co.). Returns (bytes, rep).
    lp1_words (Doors1 2026-12-23, lp1_doors.py LIT_UNITS): the material keeps LP1's own shading words 16..28 (specular,
    fresnel, tints; the same slots in LP2, lp1_char.lp2_material) instead of Om8250's, textures keep their full path under
    tex_prefix, and the vertices stay where they are (they are in model space already, the joint is only LP1's light point);
    a model with more joints is written in its bind pose. groups: only these mesh groups (None = all)."""
    import math
    skin = lp1_char.Lp1Skin(d)
    if len(skin.ids) != 1 and not lp1_words:
        raise ValueError("expected one bone, got %d" % len(skin.ids))
    wm = IDENT if lp1_words else skin.wmat[0]
    # materials / textures in LP1 order
    tex_used = sorted({t - 1 for m in skin.mats for t in m[6:15] if t})
    tex_map = {t: i for i, t in enumerate(tex_used)}
    textures = [tex_prefix + (skin.m.textures[t] if lp1_words else skin.m.textures[t].split(B)[-1]) for t in tex_used]
    materials = []
    for m in skin.mats:
        if skin.is_shadow(skin.mats.index(m)):
            materials.append([m[0] & ~0x01000000, 0x81, 0] + [0] * 9 + TAIL_SHADOW)
        else:
            w = [m[0], 0x4881 if m[7] else 0x0881, 0] + [0] * 9 + TAIL_LIT
            for s in range(7):
                t = m[6 + s]
                w[3 + s] = tex_map[t - 1] + 1 if t else 0
            if lp1_words:
                w[16:29] = m[16:29]
                if w[0] & 0x100:   # LP1: blended (s124's frosted panes). LP2 reads it as an alpha test and drops the glass (Room1, d22x00)
                    w[0] = (w[0] & ~0x1C0) | 0x80
            materials.append(w)
    # vertices: one run, meshes in LP1 order
    verts, meshes, indices = [], [], []
    for mi, me in enumerate(skin.meshes):
        if me["stride"] != 32 or (groups is not None and me["group"] not in groups):
            continue
        local, vl = {}, []
        tris = skin.m.triangles(me)
        for t in tris:
            for k in t:
                if k not in local:
                    local[k] = len(vl)
                    v = skin.vertex(k, me["pal"])
                    p = lp1_char.xform(v["p"], wm) if wm != IDENT else v["p"]
                    vl.append(dict(p=p, n=v["n"], t=v["t"], uv=v["uv"]))
        first = len(verts)
        verts += vl
        istart = len(indices)
        for t in tris:
            indices += [first + local[k] for k in t]
        meshes.append(dict(mi=mi, first=first, n=len(vl), istart=istart, icount=len(indices) - istart,
                           mat=me["material"], group=me["group"], order=me["order"]))
    P = [v["p"] for v in verts]
    mn = tuple(min(p[a] for p in P) for a in range(3))
    mx = tuple(max(p[a] for p in P) for a in range(3))
    S = max(max(b - a for a, b in zip(mn, mx)), 1.0)
    centre = tuple((a + b) / 2 for a, b in zip(mn, mx))
    radius = max(math.dist(p, centre) for p in P)

    def q(p):
        return tuple(max(0, min(32767, int(round((p[a] - mn[a]) / S * 32767)))) for a in range(3))

    def qp(p):
        return tuple(mn[a] + c / 32767 * S for a, c in enumerate(q(p)))
    vb = bytearray()
    for v in verts:
        tan = bytes(v["t"][:3]) + b"\xff" if v["t"][:3] != b"\xff\xff\xff" else b"\xc8\xc8\xc8\xff"
        vb += struct.pack("<3hH", *q(v["p"]), 0) + bytes(v["n"][:3]) + b"\x7f" + tan
        vb += struct.pack("<HH", lp1_char.f16(v["uv"][0]), lp1_char.f16(v["uv"][1]))
    boxes, mrecs = [], []
    for k, m in enumerate(meshes):
        boxes.append(lp1_char.bounds_box([qp(verts[i]["p"]) for i in range(m["first"], m["first"] + m["n"])], 0))
        mrecs.append(dict(mask=0xFFFF, vcount=m["n"], packed=(m["group"] & 0xFFF) | (m["mat"] << 12) | (0xFF << 24),
                          b8=0x09, order=m["order"], stride=20, prim=3, vstart=m["first"], voff=0, vfmt=VF_RIGID,
                          istart=m["istart"], icount=m["icount"], ibase=0, nbox=1, batch=k, imin=m["first"],
                          imax=m["first"] + m["n"] - 1, ptr=0))
    groups = [struct.pack("<4I", 0, 0, 0, 0) + struct.pack("<4f", *(centre + (radius,)))]
    furthest = max(math.dist(p, (0.0, 0.0, 0.0)) for p in P)
    deq = [S, 0, 0, 0, 0, S, 0, 0, 0, 0, S, 0, mn[0], mn[1], mn[2], 1]
    remap = bytearray(b"\xff" * 256)
    remap[0] = 0
    bones = struct.pack("<BBBBff3f", 0, 255, 0, 0, furthest, 0.0, 0.0, 0.0, 0.0) + struct.pack("<16f", *IDENT)
    bones += struct.pack("<16f", *deq) + bytes(remap)
    o_bone = 0x80
    o_group = o_bone + len(bones)
    o_tex = o_group + 32 * len(groups)
    o_mesh = o_tex + 64 * len(textures) + 0xA0 * len(materials)
    o_vb = o_mesh + 0x30 * len(mrecs) + 4 + 0x90 * len(boxes)
    o_ib = o_vb + len(vb)
    out = bytearray(b"MOD\0")
    out += struct.pack("<HHHHIIIIIIIIIIIII", 0xC5, 1, len(mrecs), len(materials), len(verts), len(indices),
                       len(indices) // 3, len(vb), len(textures), len(groups), o_bone, o_group, o_tex, o_mesh,
                       o_vb, o_ib, 0)
    out += struct.pack("<4f", *(centre + (radius,))) + struct.pack("<4f", *(mn + (0.0,)))
    out += struct.pack("<4f", *(mx + (0.0,))) + struct.pack("<4I", 1000, 3000, 3, 0)
    out += bones
    for g in groups:
        out += g
    for t in textures:
        out += t.encode("latin1").ljust(64, b"\0")
    for w in materials:
        out += struct.pack("<40I", *w)
    for m in mrecs:
        out += lp1_char._MESH.pack(*[m[k] for k in lp1_char.MESH_FIELDS])
    out += struct.pack("<I", len(boxes))
    for b in boxes:
        out += b
    out += vb + struct.pack("<%dH" % len(indices), *indices)
    rep = dict(meshes=len(mrecs), triangles=len(indices) // 3, vertices=len(verts), textures=textures,
               bbox=[round(x, 1) for x in mn + mx], materials=["%08x/%08x" % (w[0], w[1]) for w in materials])
    return bytes(out), rep, skin


def build(out, dry=False):
    root = os.path.dirname(out)                    # ...\nativePC
    t_tex1, t_mod1 = mtlib.lp1_type_id("rTexture"), mtlib.lp1_type_id("rModel")
    arc = mtlib.Arc(os.path.join(mtlib.ROOT, "source-files", "LP1", SRC_ARC + ".arc"))
    by = {(e.name.lower(), e.type): e.data for e in arc.entries}
    rep = {}
    for path in MODELS:
        d = by.get((path.lower(), t_mod1))
        if d is None:
            raise RuntimeError("%s not in %s.arc" % (path, SRC_ARC))
        folder = path.rsplit(B, 1)[0]
        dst_dir = "lpc" + B + folder
        mod, r, skin = convert(d, dst_dir + B)
        files = {path.split(B)[-1] + ".mod": mod}
        for t in r["textures"]:
            base = t.split(B)[-1]
            src = by.get(((folder + B + base).lower(), t_tex1))
            if src is None:
                raise RuntimeError("texture %s missing" % base)
            tex, tinfo = lp1_tex.convert(src, base)
            if "NM" in base.upper() and (src[0x14:0x18] != b"DXT5" or (src[6] >> 4) != 3):
                tex = stage_mod.flat_normal_tex()
            files[base + ".tex"] = tex
        rep[path] = dict(meshes=r["meshes"], triangles=r["triangles"], vertices=r["vertices"], textures=r["textures"],
                         bbox=r["bbox"], materials=r["materials"])
        if not dry:
            for fn, data in files.items():
                stage_mod.write(os.path.join(root, dst_dir, fn), data)
    return rep


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default=GAME_LPC)
    ap.add_argument("--dry", action="store_true")
    a = ap.parse_args()
    import json
    print(json.dumps(build(a.out, a.dry), indent=1))


if __name__ == "__main__":
    main()
