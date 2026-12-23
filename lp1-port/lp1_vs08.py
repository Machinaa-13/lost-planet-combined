"""LP1's uVs08 (the squad leader's VS in s223) on LP2's uVs00 (Props2, 2026-11-08; audit #8). Python 3 stdlib only.

python lp1_vs08.py [--out <game>\\nativePC\\lpc] [--model vs08|vs00|vs05|vs04|vse3] [--env-cube lp1|none|r,g,b,scale] [--dry]
  (VsModel2 2026-11-26: --model vs05 / vs04 / vse3 = LP1's uVs05 / uVs04 / uVsE3 models with ALL of LP1's bones (LP2's
   class skeleton + LP1's extras, see lp1_reference()); src\\lp1\\lp1_vsmodels.cpp hands them out on LP1 stages. Every
   model also gets its own neutral environment cube lp1_env_CM in the materials' _CM slot (ENV_CUBE; --env-cube none =
   the old output). DATA: run all five: --model vs08 (default), vs00, vs05, vs04, vse3.)
  (Squad4: --model vs00 = LP1's own vs00, the player's tan VS in s223 (s223-VI10) -> lpc\\vs\\vs00\\vs00_full)

LP1 uVs08 is a variant of LP1's vs00 (the open-cockpit VS): its model model\\vs\\vs08\\vs08 (m00_s220.arc, 77 bones,
65,901 vertices) has vs00's skeleton plus two hand bones (100 / 101 on the arms). LP2's uVs00 draws LP2's own copy of
vs00 (arcLp2Xml\\autoArc\\uVs00.arc model\\vs\\vs25\\vs00, 57 bones): 47 of LP1's bone IDs are there with the same parent
and the same offset, 8 differ by a few cm (the shoulders 10 / 14 sit 7 cm further out and 14 cm higher in LP2, the
hands 100 / 101 hang from 9 instead of 20 / 21), 22 LP1 bones (weapon / hatch / cable extras 40..72) are not in LP2.
So the conversion is Kin's (lp1_char.py, LP1 humans on LP2's human skeleton) with LP2's vs00 skeleton as the
reference: LP1's mesh stays as it is, each LP1 bone maps to the LP2 bone with the same ID, an extra to its mapped
parent, and the bind pose is LP2's, so LP2's uVs00 motions drive it.

Writes (new files only):
  lpc\\vs\\<name>\\<name>_full.mod   LP2 MOD v0xC5 on LP2's vs00 skeleton (all 57 bones), in LP2 vs00's own rigid VS layout
                                  (VsModel 2026-11-25, --layout rigid, the default; see build_rigid)
  lpc\\vs\\<name>\\<name>_*.tex      its textures (lp1_tex; DXT1 '_NM' that aren't normal maps -> flat, like lp1_char)
  lpc\\vs\\<name>\\report.json
Data for the DLL: run both  `lp1_vs08.py`  and  `lp1_vs08.py --model vs00`  (into game\\LP2, or --out <copy>\\nativePC\\lpc).
work\\dll\\src\\lp1\\lp1_squadlook.cpp hands the models out in uVs00's set-up on LP1 stages: vs08 to the squad's uVs08
stand-in (lp1_squad.py VS_REMAP_LP1, record 5 on s223; [LP1Test] Lp1Vs08Model=3), vs00 to every other uVs00 (your bay VS,
LP1's tan vs00; [LP1Test] Lp1Vs00Model=1).
"""
import argparse, collections, json, math, os, struct, sys
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mtlib, lp1_tex, stage_mod
import lp1_char as K

B = chr(92)
SRC1 = os.path.join(mtlib.ROOT, "source-files", "LP1")
GAME_LPC = os.path.join(mtlib.ROOT, "game", "LP2", "nativePC", "lpc")
LP1_ARC, LP1_MODEL = "m00_s220", B.join(("model", "vs", "vs08", "vs08"))
LP2_ARC, LP2_MODEL = ("arcLp2Xml", "autoArc", "uVs00.arc"), B.join(("model", "vs", "vs25", "vs00"))
OUT_REL = B.join(("lpc", "vs", "vs08")) + B


# VsModel2 2026-11-26: LP1's other Mission 0 / 1 VSs. name -> (LP1 archive, LP2 class archive, LP2 class model, layout,
# lp1_bones). layout: "rigid" = LP2 vs00's 2-weight VS layout (LP1 materials 0x82), "rigid1" = LP2's 1-weight VS layout
# (0x81: vs04 / vs05 / vse3 in LP2), "skin4" = the 4-weight layout (LP1's vs04 / vs05 materials say 0x83, so the shader
# wants it). lp1_bones: keep every LP1 bone (LP2's class skeleton first, in LP2's order, then LP1's extra bones in LP1's
# order), so no LP1 part is welded to a parent it doesn't have in LP1 (see lp1_reference()).
MODELS = {
    "vs08": ("m00_s220", LP2_ARC, LP2_MODEL, "rigid", False),
    "vs00": ("m00_s220", LP2_ARC, LP2_MODEL, "rigid", False),
    "vs05": ("m10_s100", ("arcLp2Xml", "autoArc", "uVs05.arc"), B.join(("model", "vs", "vs22", "vs05")), "skin4", True),
    "vs04": ("m10_s100", ("arcLp2Xml", "autoArc", "uVs04.arc"), B.join(("model", "vs", "vs23", "vs04")), "skin4", True),
    "vse3": ("m10_s100", ("arcLp2Xml", "autoArc", "uVsE3.arc"), B.join(("model", "vs", "vse3", "vse3")), "rigid1", True),
}


def vs_reference(lp2_arc=LP2_ARC, lp2_model=LP2_MODEL):
    """An LP2 VS class skeleton by bone ID (default LP2's vs00), in the shape lp1_char.build_model wants (parent, local,
    mirror, world)."""
    d = K._arc_entry(K._lp2_file(*lp2_arc), lp2_model, K.T_MODEL2)
    src = K.Lp2Bones(d)
    ref = collections.OrderedDict()
    for i, (bid, par, mir, _z, _f, _l, _x, _y, _zz) in enumerate(src.info):
        ref[bid] = dict(parent=None if par == 255 else src.ids[par], local=src.loc[i],
                        mirror=None if mir == 255 else src.ids[mir])
    for bid, r in ref.items():   # parents come first
        r["world"] = r["local"] if r["parent"] is None else K.mat_mul(r["local"], ref[r["parent"]]["world"])
    return ref


def lp1_reference(skin, lp2ref):
    """VsModel2 2026-11-26: LP2's class skeleton + every LP1 bone it lacks.

    Why (measured in real LP1, s104 uVs05 walk / jump / land / strafe, joints read with the game paused,
    work\\scratch\\vsmodel2\\lp1_vs05_joints2.json): LP1 moves a VS's bones in three ways, and LP2 still does all three
    the same way once the bones exist in the model:
      - motion tracks: LP2's vs04 / vs05 motion lists are LP1's (same slots, same frames, the same tracks for bones
        14..26, e.g. the shoulder / arm joints 17 / 18 / 21 / 22), but LP2's own vs22\\vs05 / vs23\\vs04 skeletons
        don't have those bones, so the tracks did nothing;
      - code: the leg pistons 29/30 and 33/34 are aimed at each other after the motion (LP1 uVs04::vfunc_321 /
        uVs05::vfunc_53 -> 0x007CBAD0; LP2 the same calls, uVitalSuit::vfunc_88 0x00B672C0 / uVs05::vfunc_53 ->
        0x00B37E50), by joint ID;
      - nothing: the other extras (feet 44..46 / 50..52, struts 41..43 / 47..49, 28 / 32, shoulder pods 37 / 38)
        keep their bind pose under their LP1 parent (0.00 deg / 0.00 cm change in every sample).
    So the model needs LP1's bones with LP1's parents: LP2's bones keep LP2's order (indices LP2 code may use) and
    bind; a shared ID takes LP1's parent and bind instead when LP1 weights vertices to it and its LP1 parent differs
    (vs04's 39 / 40: LP1 parent 0, LP2 hips 1 / 6); LP1-only IDs follow in LP1's order (parents first)."""
    ref = collections.OrderedDict((bid, dict(r)) for bid, r in lp2ref.items())
    used = set()
    for me in skin.meshes:
        pal = skin.pals[me["pal"]] if me["pal"] < len(skin.pals) else []
        for b in pal:
            if b < len(skin.ids):
                used.add(skin.ids[b])
    pid = {bid: (skin.ids[skin.par[i]] if skin.par[i] != 255 else None) for i, bid in enumerate(skin.ids)}
    mid = {bid: (skin.ids[skin.binfo[i][2]] if skin.binfo[i][2] != 255 else None) for i, bid in enumerate(skin.ids)}
    loc = {bid: skin.loc[i] for i, bid in enumerate(skin.ids)}
    how = {}
    for bid in skin.ids:
        if bid in ref:
            if bid in used and pid[bid] != ref[bid]["parent"] and pid[bid] in ref:
                ref[bid].update(parent=pid[bid], local=loc[bid])
                how[bid] = "lp1 parent %s (LP2 %s)" % (pid[bid], lp2ref[bid]["parent"])
            continue
        ref[bid] = dict(parent=pid[bid], local=loc[bid], mirror=mid[bid])
        how[bid] = "lp1 extra"
    # parents before children (a re-parented shared bone may now come before its new parent)
    order, seen = [], set()

    def visit(b):
        if b in seen:
            return
        p = ref[b]["parent"]
        if p is not None:
            visit(p)
        seen.add(b)
        order.append(b)
    for b in list(ref):
        visit(b)
    ref = collections.OrderedDict((b, ref[b]) for b in order)
    for bid, r in ref.items():
        if r.get("mirror") is not None and r["mirror"] not in ref:
            r["mirror"] = None
        r["world"] = r["local"] if r["parent"] is None else K.mat_mul(r["local"], ref[r["parent"]]["world"])
    return ref, how


# ------------------------------------------------------------------ LP2's VS mesh layout (VsModel, 2026-11-25)
# Why the 4-weight human layout drew nothing on a uVs00 (Squad4's "only the cockpit pod", which was LP2's own separate
# piece): LP1's VS materials say rigid skinning (word 1 low byte 0x82, like every LP2 vs00 material), so the shader
# expects LP2's rigid VS input layout, not the human 0x14D40019 one. LP2's vs00 (model\vs\vs25\vs00, 1,117 meshes, all
# b8 0x11 = up to 2 weights) uses exactly three layouts:
#   0xC31F2014 (24 B, colour): s16[3] pos, s16 weight0 (/32767; 0x7FFF = one joint), u8[4] normal (w 0x7F),
#              u8[4] tangent (w 0xFF), f16[2] uv, f16 joint0, f16 joint1 (joints = model bone indices, as floats)
#   0x6A2E1016 (24 B, colour, LOD 1 only): the same, tangent w byte varies (not needed: we write 0xC31F2014)
#   0xDB7DA00D (16 B, shadow casters, material 0x80000007): s16[3] pos, u8 joint0, u8 joint1, u8[4] normal (w 0),
#              f16 weight0, f16 weight1
# LP1's vs00 / vs08 are rigid too (65,575 of 65,707 vertices one bone, the rest two), so nothing is lost.
VF_VS_COLOUR, VF_VS_SHADOW = 0xC31F2014, 0xDB7DA00D
LP2_VS_LOD = (2000, 5000, 3, 0)
# VsModel2 2026-11-26: LP2's 1-weight VS layout (materials 0x81: LP2's own vs04 / vs05 / vse3, LP1's vse3), read off
# LP2's vse3 / vs22\vs05:
#   0x01CB8011 (20 B, b8 0x09): s16[3] pos, u16 joint (model bone index), u8[4] normal (w 0x7F), u8[4] tangent, f16[2] uv
#   0xB098300C (12 B, b8 0x09, shadow casters): s16[3] pos, u16 joint, u8[4] normal (w 0xFF)
VF_VS1_COLOUR, VF_VS1_SHADOW = 0x01CB8011, 0xB098300C
LP2_VS1_LOD = (1000, 3000, 3, 0)


def vs_template_materials():
    """LP2 vs00's own material blocks (for --mat lp2): colour template = material 4 (BM/NM/MM, no detail map),
    shadow = material 1."""
    d = K._arc_entry(K._lp2_file(*LP2_ARC), LP2_MODEL, K.T_MODEL2)
    m = K.Lp2Skin(d)
    return m.mats[4], m.mats[1]


def build_rigid(skin, ref, tris, vert, tex_prefix, mat_mode="lp1", one=False):
    """One LP2 VS model in LP2 vs00's own layout (all of LP2's vs00 skeleton, rigid / 2-weight vertices);
    one=True (VsModel2): LP2's 1-weight VS layout (0x01CB8011 / 0xB098300C) for 0x81 materials."""
    COL, SHD = (VF_VS1_COLOUR, VF_VS1_SHADOW) if one else (VF_VS_COLOUR, VF_VS_SHADOW)
    blist = list(ref)
    bidx = {bid: i for i, bid in enumerate(blist)}
    mats_used = sorted({skin.meshes[mi]["material"] for mi, _ in tris})
    tex_used = sorted({t - 1 for m in mats_used for t in skin.mats[m][6:15] if t})
    tex_map = {t: i for i, t in enumerate(tex_used)}
    mat_map = {m: i for i, m in enumerate(mats_used)}
    textures = [tex_prefix + skin.m.textures[t].split(B)[-1] for t in tex_used]
    materials = []
    tmpl = vs_template_materials() if mat_mode == "lp2" else None
    for m in mats_used:
        w = K.lp2_material(skin.mats[m], tex_map)
        if tmpl:
            if skin.is_shadow(m):
                w = list(tmpl[1])
            else:
                t = list(tmpl[0])
                t[3:12] = w[3:12]          # LP1's BM / NM / MM (slots 1..3), nothing else
                w = t
        materials.append(w)
    allp = [vert(mi, k)["p"] for mi, t in tris for k in t]
    mn = tuple(min(p[a] for p in allp) for a in range(3))
    mx = tuple(max(p[a] for p in allp) for a in range(3))
    S = max(max(b - a for a, b in zip(mn, mx)), 1.0)
    centre = tuple((a + b) / 2 for a, b in zip(mn, mx))
    radius = max(math.dist(p, centre) for p in allp)

    def q(p):
        return tuple(max(0, min(32767, int(round((p[a] - mn[a]) / S * 32767)))) for a in range(3))

    def qp(p):
        return tuple(mn[a] + c / 32767 * S for a, c in enumerate(q(p)))

    world = {bid: ref[bid]["world"] for bid in blist}
    by_mesh = collections.OrderedDict()
    for mi, t in tris:
        by_mesh.setdefault(mi, []).append(t)
    runs = {COL: bytearray(), SHD: bytearray()}
    counts = {COL: 0, SHD: 0}
    meshes, boxes, indices = [], [], []
    furthest = collections.defaultdict(float)
    group_pts = collections.defaultdict(list)
    order = sorted(by_mesh, key=lambda mi: skin.is_shadow(skin.meshes[mi]["material"]))
    for mi in order:
        me = skin.meshes[mi]
        shadow = skin.is_shadow(me["material"])
        fmt = SHD if shadow else COL
        local, verts = {}, []
        for t in by_mesh[mi]:
            for k in t:
                if k not in local:
                    local[k] = len(verts)
                    verts.append(vert(mi, k))
        first = counts[fmt]
        buf = runs[fmt]
        perj = collections.defaultdict(list)
        for v in verts:
            w = list(v["w"][:2])
            tot = sum(x for _, x in w) or 1.0
            w = [(b, x / tot) for b, x in w]
            if len(w) == 1 or w[1][1] < 0.5 / 255:
                w = [(w[0][0], 1.0), (0, 0.0)]
            j0, j1 = bidx[w[0][0]], (bidx[w[1][0]] if w[1][1] > 0 else 0)
            qq = q(v["p"])
            for bid, wt in w:
                if wt > 0:
                    perj[bidx[bid]].append(qp(v["p"]))
                    furthest[bid] = max(furthest[bid], math.dist(v["p"], world[bid][12:15]))
            group_pts[me["group"]].append(v["p"])
            nrm = bytes(v["n"][:3])
            if one:
                buf += struct.pack("<3hH", *qq, j0) + nrm + (b"\xff" if shadow else b"\x7f")
                if not shadow:
                    tan = (bytes(v["t"][:3]) if v["t"][:3] != b"\xff\xff\xff" else b"\xc8\xc8\xc8") + bytes([v["shade"]])
                    buf += tan + struct.pack("<HH", K.f16(v["uv"][0]), K.f16(v["uv"][1]))
            elif shadow:
                buf += struct.pack("<3hBB", *qq, j0, j1) + nrm + b"\0"
                buf += struct.pack("<HH", K.f16(w[0][1]), K.f16(w[1][1]))
            else:
                tan = (bytes(v["t"][:3]) if v["t"][:3] != b"\xff\xff\xff" else b"\xc8\xc8\xc8") + bytes([v["shade"]])
                w0 = 0x7FFF if w[1][1] == 0 else int(round(w[0][1] * 32767))
                buf += struct.pack("<3hh", *qq, w0) + nrm + b"\x7f" + tan
                buf += struct.pack("<HHHH", K.f16(v["uv"][0]), K.f16(v["uv"][1]), K.f16(float(j0)), K.f16(float(j1)))
        counts[fmt] += len(verts)
        istart = len(indices)
        for t in by_mesh[mi]:
            indices += [first + local[k] for k in t]
        mesh_boxes = []
        for ji in sorted(perj):
            W = world[blist[ji]][12:15]
            mesh_boxes.append(K.bounds_box([tuple(p[a] - W[a] for a in range(3)) for p in perj[ji]], ji))
        boxes += mesh_boxes
        meshes.append(dict(mask=0xFFFF, vcount=len(verts),
                           packed=(me["group"] & 0xFFF) | (mat_map[me["material"]] << 12) | (0xFF << 24),
                           b8=0x09 if one else 0x11, order=me["order"],
                           stride=(12 if shadow else 20) if one else (16 if shadow else 24), prim=3, vstart=first,
                           voff=fmt,
                           vfmt=fmt, istart=istart, icount=len(indices) - istart, ibase=0, nbox=len(mesh_boxes),
                           batch=len(meshes), imin=first, imax=first + len(verts) - 1, ptr=0))
    run_off = {COL: 0, SHD: len(runs[COL])}
    for m in meshes:
        m["voff"] = run_off[m["voff"]]
    vb = bytes(runs[COL]) + bytes(runs[SHD])
    assert counts[COL] <= 0xFFFF and counts[SHD] <= 0xFFFF
    groups = []
    for gid in sorted(group_pts):
        P = group_pts[gid]
        gmn = [min(p[a] for p in P) for a in range(3)]
        gmx = [max(p[a] for p in P) for a in range(3)]
        c = tuple((a + b) / 2 for a, b in zip(gmn, gmx))
        groups.append(struct.pack("<4I", gid, 0, 0, 0) + struct.pack("<4f", *(c + (max(math.dist(p, c) for p in P),))))
    deq = [S, 0, 0, 0, 0, S, 0, 0, 0, 0, S, 0, mn[0], mn[1], mn[2], 1]
    bone_info, bone_loc, bone_inv = bytearray(), bytearray(), bytearray()
    remap = bytearray(b"\xff" * 256)
    for i, bid in enumerate(blist):
        r = ref[bid]
        par = 255 if r["parent"] is None else bidx[r["parent"]]
        mi = bidx.get(r["mirror"], 255) if r["mirror"] is not None else 255
        off = r["local"][12:15]
        bone_info += struct.pack("<BBBBff3f", bid, par, mi, 0, furthest.get(bid, 0.0), math.sqrt(sum(x * x for x in off)), *off)
        bone_loc += struct.pack("<16f", *r["local"])
        bone_inv += struct.pack("<16f", *K.mat_mul(deq, K.mat_inv_affine(r["world"])))
        remap[bid] = i
    bones = bytes(bone_info + bone_loc + bone_inv + remap)
    o_bone = 0x80
    o_group = o_bone + len(bones)
    o_tex = o_group + 32 * len(groups)
    o_mesh = o_tex + 64 * len(textures) + 0xA0 * len(materials)
    o_vb = o_mesh + 0x30 * len(meshes) + 4 + 0x90 * len(boxes)
    o_ib = o_vb + len(vb)
    nvert = sum(m["vcount"] for m in meshes)
    out = bytearray(b"MOD\0")
    out += struct.pack("<HHHHIIIIIIIIIIIII", 0xC5, len(blist), len(meshes), len(materials), nvert, len(indices),
                       len(indices) // 3, len(vb), len(textures), len(groups), o_bone, o_group, o_tex, o_mesh,
                       o_vb, o_ib, 0)
    out += struct.pack("<4f", *(centre + (radius,))) + struct.pack("<4f", *(mn + (0.0,)))
    out += struct.pack("<4f", *(mx + (0.0,))) + struct.pack("<4I", *(LP2_VS1_LOD if one else LP2_VS_LOD))
    assert len(out) == 0x80
    out += bones
    for g in groups:
        out += g
    for t in textures:
        b = t.encode("latin1")
        assert len(b) < 64, t
        out += b.ljust(64, b"\0")
    for m in materials:
        out += struct.pack("<40I", *m)
    for m in meshes:
        out += K._MESH.pack(*[m[k] for k in K.MESH_FIELDS])
    out += struct.pack("<I", len(boxes))
    for b in boxes:
        out += b
    out += vb
    out += struct.pack("<%dH" % len(indices), *indices)
    rep = dict(bones=blist, meshes=len(meshes), triangles=len(tris), vertices=nvert, textures=textures,
               materials=len(materials), size=len(out), bbox=[round(x, 1) for x in mn + mx],
               layout="rigid1" if one else "rigid",
               mat_mode=mat_mode)
    return bytes(out), rep


# ------------------------------------------------------------------ LP1's environment reflection (VsModel2, 2026-11-26)
# LP2's VS pixel shader adds tEnvMap(reflect) x fEnvMapPower (word 19) x fresnel (words 16 / 17, LP1's own) x mask; with
# no cube in the material's _CM slot (slot 6 = word 9) LP2 binds its area cube (1-08's teal room), which gave our LP1 VSs
# a blue-purple sheen on dark metal (VsLook). A material's own cube wins (tested: a red cube in slot 6 turned the whole
# VS red), so our LP1 VS materials get their own neutral cube. LP1 reflects system\texture\XfEnvCube, which LP1's
# uEnvMap re-renders every 60 frames around the player (s104: unit at line 30, +0x9C parent = you, centre +185, near 1,
# far 500,000, +0x88 interval 0x3C); measured against real LP1 (s104 parked uVs05, front view, legs / torso boxes), its
# effect on the VS is a near-neutral white at about 1.2 x: legs LP1 (77, 96, 105) / ours (74, 89, 100) (no cube: (48,
# 63, 75)), torso (68, 80, 80) / (71, 82, 90) (no cube (46, 58, 67)). BC3 alpha = 1 / scale (the shader divides by a).
ENV_CUBE = (255, 255, 255, 1.2)       # r, g, b, scale
# Paint1 2026-12-22: LP1's per-vertex shade = the tangent's 4th byte (vs04 mean 150 of 255, 124 on dark machinery, 193 on
# bright armour; vse3 all 255). LP1's XfMaterialStandard multiplies specular, reflection and the per-pixel lights by it
# (blob 0x11809c, v1.w), not the SH light; LP2's VS pixel shader (695ad245d7f2a18d, v2.w) does the same and the SH light
# too. We used to write 255. --vertex-shade none = that.
SHADE = True


def env_cube_tex(r=255, g=255, b=255, scale=1.2, size=8):
    """LP2 TEX v0x87 cube (type 6, 6 faces, one mip, BC3 = format 32), one colour; alpha = 1 / scale; zero SH block."""
    n = (size // 4) * (size // 4)
    c = ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)
    a = max(1, min(255, int(round(255 / max(scale, 1.0)))))
    block = bytes([a, a]) + bytes(6) + struct.pack("<HHI", c, c, 0)
    hdr = b"TEX\0" + struct.pack("<I", 0x87) + struct.pack("<I", 6 | (1 << 4) | (6 << 9) | (size << 17))
    hdr += struct.pack("<I", size | (1 << 13)) + struct.pack("<I", 32) + b"\0" * 0x6C
    face = block * n
    start = len(hdr) + 4 * 6
    return hdr + b"".join(struct.pack("<I", start + len(face) * i) for i in range(6)) + face * 6


def add_env_cube(d, cube_rel):
    """Our MOD with `cube_rel` appended to its texture list and set in every colour material's _CM slot (word 9)."""
    d = bytearray(d)
    hdr = list(struct.unpack_from("<HHHHIIIIIIIIIIIII", d, 4))
    ntex, nmat, o_tex = hdr[8], hdr[3], hdr[12]
    ins = o_tex + 64 * ntex
    d[ins:ins] = cube_rel.encode("latin1").ljust(64, b"\0")
    hdr[8] += 1
    for k in (13, 14, 15):           # o_mesh, o_vb, o_ib follow the texture names
        hdr[k] += 64
    struct.pack_into("<HHHHIIIIIIIIIIIII", d, 4, *hdr)
    mo = ins + 64
    for i in range(nmat):
        w = list(struct.unpack_from("<40I", d, mo + 0xA0 * i))
        if (w[0] & 0xFF) == 7 and not any(w[3:12]):   # shadow casters
            continue
        w[9] = ntex + 1
        struct.pack_into("<40I", d, mo + 0xA0 * i, *w)
    return bytes(d)


def check_rigid(d):
    """Re-read a rigid VS model: joints in range, weights sum to 1, indices inside each mesh, boxes match."""
    m = K.Lp2Skin(d)
    probs = []
    if m.o_ib + 2 * m.nidx != len(d):
        probs.append("file size")
    if sum(x["nbox"] for x in m.meshes) != len(m.boxes):
        probs.append("box count")
    for n, me in enumerate(m.meshes):
        idx = m.indices[me["istart"]:me["istart"] + me["icount"]]
        if idx and (min(idx) < me["imin"] or max(idx) > me["imax"]):
            probs.append("mesh %d indices" % n)
        for k in range(me["vstart"], me["vstart"] + me["vcount"]):
            o = m.o_vb + me["voff"] + me["stride"] * k
            if me["vfmt"] in (VF_VS1_COLOUR, VF_VS1_SHADOW):
                j, w = [struct.unpack_from("<H", d, o + 6)[0]], [1.0]
            elif me["vfmt"] == VF_VS_COLOUR:
                w0 = struct.unpack_from("<h", d, o + 6)[0] / 32767
                j = [K.half(x) for x in struct.unpack_from("<HH", d, o + 20)]
                w = [w0, 1 - w0 if w0 < 0.9999 else 0.0]
            else:
                j = list(d[o + 6:o + 8])
                w = [K.half(x) for x in struct.unpack_from("<HH", d, o + 12)]
            if abs(sum(w) - 1) > 0.01 or any(ww > 0 and (jj != int(jj) or jj >= m.nbone) for jj, ww in zip(j, w)):
                probs.append("mesh %d vertex %d joints %s weights %s" % (n, k, j, w))
                break
    return probs


def convert(lp1_data, prefix, rigid=True, mat_mode="lp1", model="vs08", layout=None):
    _arc1, lp2_arc, lp2_model, _lay, lp1_bones = MODELS[model]
    layout = layout or ("rigid" if rigid else "skin4")
    ref = vs_reference(lp2_arc, lp2_model)
    skin = K.Lp1Skin(lp1_data, absolute=True)   # Geo 2026-11-26: meshes 376-378 sit past vs08's 65,289 base
    bmap, how = {}, {}
    ref_how, bind_off = {}, {}
    if lp1_bones:                               # VsModel2: LP1's whole skeleton (lp1_reference)
        lp2ref = ref
        ref, ref_how = lp1_reference(skin, lp2ref)
        for i, bid in enumerate(skin.ids):      # shared bones on LP2's bind: how far LP1's bind is from it
            if bid in lp2ref and bid not in ref_how:
                bind_off[bid] = round(math.dist(skin.world[i], ref[bid]["world"][12:15]), 2)
    for i, bid in enumerate(skin.ids):          # parents before children in LP1's list
        if bid in ref and bid in ref_how:
            bmap[i], how[i] = bid, ref_how[bid]
        elif bid in ref:
            bmap[i], how[i] = bid, "same id"
        else:
            p = skin.par[i]
            bmap[i], how[i] = (bmap[p] if p != 255 else 0), "parent"
    vcache = {}

    def vert(mi, k):
        if (mi, k) not in vcache:
            v = skin.vertex(k, skin.meshes[mi]["pal"])
            acc = collections.defaultdict(float)
            for b, w in v["bones"]:
                acc[bmap[b]] += w / 255.0
            tot = sum(acc.values()) or 1.0
            v["w"] = sorted(((bid, w / tot) for bid, w in acc.items()), key=lambda x: -x[1])[:4]
            v["shade"] = v["t"][3] if SHADE else 255
            vcache[(mi, k)] = v
        return vcache[(mi, k)]

    # 2 of vs08's 379 meshes (376, 378: palette 1, 16 bones) carry joint slots past their palette: left out
    d, ovb, bad = skin.d, skin.m.o_vb, []
    for mi, me in enumerate(skin.meshes):
        pal = skin.pals[me["pal"]] if me["pal"] < len(skin.pals) else []
        for k in range(me["vstart"], me["vstart"] + me["vcount"]):
            j, w = d[ovb + 32 * k + 8:ovb + 32 * k + 12], d[ovb + 32 * k + 12:ovb + 32 * k + 16]
            if any(w[a] and j[a] >= len(pal) for a in range(4)) or (not any(w) and j[0] >= len(pal)):
                bad.append(mi)
                break
    tris = [(mi, t) for mi, me in enumerate(skin.meshes) if mi not in bad for t in skin.m.triangles(me)]
    if layout in ("rigid", "rigid1"):
        data, rep = build_rigid(skin, ref, tris, vert, prefix, mat_mode, one=layout == "rigid1")
    else:
        data, rep = K.build_model(skin, ref, tris, vert, prefix, True, all_bones=True)
        rep["layout"] = "skin4"
    rep["dropped_meshes"] = bad
    rep["bind_offsets"] = {str(b): o for b, o in bind_off.items() if o > 0.05}
    rep["bones_map"] = [dict(lp1_id=skin.ids[i], lp2_id=bmap[i], how=how[i]) for i in range(len(skin.ids))]
    return data, rep


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default=GAME_LPC)
    ap.add_argument("--model", default="vs08", choices=tuple(MODELS),
                    help="vs00 (Squad4): LP1's own vs00 (the player's tan VS in s223) -> lpc/vs/vs00/vs00_full; "
                         "vs05 / vs04 / vse3 (VsModel2): LP1's uVs05 / uVs04 / uVsE3 with all of LP1's bones")
    ap.add_argument("--layout", default=None, choices=("rigid", "rigid1", "skin4"),
                    help="default per model (MODELS): rigid = LP2 vs00's 2-weight VS layout (LP1 materials 0x82: vs08 / "
                         "vs00), rigid1 = LP2's 1-weight VS layout (0x81: vse3), skin4 = the 4-weight layout (0x83: vs04 / "
                         "vs05; a layout the materials don't say draws nothing)")
    ap.add_argument("--mat", default="lp1", choices=("lp1", "lp2"),
                    help="lp1: LP1's material words (lp1_char rule); lp2: LP2 vs00's material blocks with LP1's textures")
    ap.add_argument("--env-cube", default="lp1",
                    help="lp1 (default, VsModel2): the materials' own neutral cube (ENV_CUBE, LP1's measured reflection) "
                         "in the _CM slot; r,g,b,scale for another; none = no cube (LP2 binds its area cube: the old sheen)")
    ap.add_argument("--vertex-shade", default="lp1", choices=("lp1", "none"), help="LP1's per-vertex shade (SHADE)")
    ap.add_argument("--dry", action="store_true")
    a = ap.parse_args()
    global SHADE
    SHADE = a.vertex_shade == "lp1"
    name = a.model
    lp1_arc, lp2_arc, lp2_model, layout, _all = MODELS[name]
    layout = a.layout or layout
    lp1_model = B.join(("model", "vs", name, name))
    out_rel = B.join(("lpc", "vs", name)) + B
    out_dir = os.path.join(a.out, "vs", name)
    lp1 = K.lp1_resource(lp1_arc, lp1_model, mtlib.lp1_type_id("rModel"))
    data, rep = convert(lp1, out_rel, layout != "skin4", a.mat, model=name, layout=layout)
    problems = check_rigid(data) if layout != "skin4" else K.check(data)
    files = {name + "_full.mod": data}
    if a.env_cube != "none":
        env = ENV_CUBE if a.env_cube == "lp1" else tuple(float(x) for x in a.env_cube.split(","))
        cube_rel = out_rel + "lp1_env_CM"
        data = add_env_cube(data, cube_rel)
        problems += check_rigid(data) if layout != "skin4" else K.check(data)
        files = {name + "_full.mod": data, "lp1_env_CM.tex": env_cube_tex(int(env[0]), int(env[1]), int(env[2]), env[3])}
        rep["textures"] = list(rep["textures"])
    flat = []
    for t in rep["textures"]:
        base = t.split(B)[-1]
        if base == "lp1_env_CM":
            continue
        src = K.lp1_resource(lp1_arc, B.join(("model", "vs", name, base)), mtlib.lp1_type_id("rTexture"))
        files[base + ".tex"], tinfo = lp1_tex.convert(src, base)
        if "_NM" in base.upper() and (src[0x14:0x18] != b"DXT5" or (src[6] >> 4) != 3):
            files[base + ".tex"] = stage_mod.flat_normal_tex()
            flat.append(base)
        elif tinfo.get("scale_lost"):
            files[base + ".tex"] = K.bake_colour_scale(files[base + ".tex"], tinfo["scale"][:3])
    rep2 = dict(source="%s:%s" % (lp1_arc, lp1_model), lp2_skeleton="%s:%s" % (B.join(lp2_arc), lp2_model),
                vertices=rep.get("vertices"), triangles=rep.get("triangles"), bones=len(rep.get("bones", [])),
                textures=rep["textures"], flat_normal=flat, check=problems, dropped_meshes=rep["dropped_meshes"],
                bones_map=rep["bones_map"], layout=layout, mat=a.mat, env_cube=a.env_cube)
    if _all:
        rep2.update(bone_ids=rep.get("bones"), bind_offsets=rep.get("bind_offsets"))
    print(name + "_full.mod: %d bytes, %s vertices, %s triangles, %d bones, %d textures, check %s" % (
        len(data), rep.get("vertices"), rep.get("triangles"), len(rep.get("bones", [])), len(rep["textures"]),
        problems[:3] or "ok"))
    if a.dry:
        return
    os.makedirs(out_dir, exist_ok=True)
    lp1_tex.fix_clear_masks(files)       # Hair1 2026-12-22: LP2 draws no see-through material with a DXT5 mask
    files["report.json"] = json.dumps(rep2, indent=1).encode()
    for fn, d in files.items():
        p = os.path.join(out_dir, fn)
        with open(p + ".tmp", "wb") as f:
            f.write(d)
        os.replace(p + ".tmp", p)
    print("written to", out_dir)


if __name__ == "__main__":
    main()
