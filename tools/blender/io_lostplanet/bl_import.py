"""Import: LP2 MOD v0xC5 / LP1 MOD v0x99 (loose file, unpacked folder or .arc) -> Blender."""
import json, os, struct, zlib

import bpy
from bpy.props import BoolProperty, CollectionProperty, EnumProperty, FloatProperty, StringProperty
from bpy_extras.io_utils import ImportHelper
from mathutils import Matrix, Vector

from . import common
from .common import to_bl, nrm_to_bl, mat_to_bl
from .formats import arc, mod1, mod2, tex

try:
    import numpy as np
except ImportError:      # pragma: no cover
    np = None

SLOT_NAMES = ["BM", "NM", "MM", "LM", "S4", "AM", "CM", "S7", "S8"]
UV_NAMES = {0: "UVMap", 1: "UV_NormalMap", 2: "UV_LightMap", 3: "UV_AlphaMap"}
BL_VER = bpy.app.version


def _hex(b):
    return bytes(b).hex()


# ------------------------------------------------------------------ armature
def make_armature(name, bones, worlds, s, human, lp1=False, game=2, coll=None):
    """bones: list with .id .parent (index) .mirror .local (+ .inv etc. for LP2). Returns the armature object."""
    arm = bpy.data.armatures.new(name)
    ob = bpy.data.objects.new(name, arm)
    (coll or bpy.context.scene.collection).objects.link(ob)
    ob["lp_game"] = game
    ob["lp_scale"] = s
    add_bones(ob, bones, worlds, s, human, lp1)
    arm.display_type = "STICK"
    ob.show_in_front = True
    return ob


def _edit_mode(ob):
    vl = bpy.context.view_layer
    for o in list(vl.objects.selected):
        o.select_set(False)
    vl.objects.active = ob
    ob.select_set(True)
    bpy.ops.object.mode_set(mode="EDIT")


def add_bones(ob, bones, worlds, s, human, lp1=False):
    """Add the bones the armature doesn't have yet (by LP2 / LP1 ID). Existing bones are kept as they are."""
    arm = ob.data
    have = {common.bone_id(b): b.name for b in arm.bones}
    todo = [i for i, b in enumerate(bones) if b.id not in have]
    names = dict(have)
    for i in todo:
        names[bones[i].id] = common.bone_name(bones[i].id, human, lp1)
    if not todo:
        return names
    prev_active = bpy.context.view_layer.objects.active
    prev_mode = prev_active.mode if prev_active else "OBJECT"
    if prev_active and prev_mode != "OBJECT":
        bpy.ops.object.mode_set(mode="OBJECT")
    _edit_mode(ob)
    eb = arm.edit_bones
    kids = {}
    for i, b in enumerate(bones):
        if b.parent >= 0:
            kids.setdefault(b.parent, []).append(i)
    for i in todo:
        b = bones[i]
        M = mat_to_bl(worlds[i], s)
        head = M.translation
        L = 0.0
        for k in kids.get(i, []):
            L = max(L, (mat_to_bl(worlds[k], s).translation - head).length)
        L = max(L, 3.0 * s) if L > 1e-6 else 5.0 * s
        e = eb.new(names[b.id])
        e.head = (0, 0, 0)
        e.tail = (0, L, 0)
        e.matrix = M
        if b.parent >= 0:
            pname = names.get(bones[b.parent].id)
            if pname and pname in eb:
                e.parent = eb[pname]
    bpy.ops.object.mode_set(mode="OBJECT")
    for i in todo:
        b = bones[i]
        bb = arm.bones[names[b.id]]
        bb["lp_id"] = b.id
        bb["lp_local"] = [float(x) for x in b.local]
        if b.mirror >= 0 and b.mirror < len(bones):
            bb["lp_mirror_id"] = bones[b.mirror].id
    if prev_active and prev_active != ob:
        bpy.context.view_layer.objects.active = prev_active
    return names


# ------------------------------------------------------------------ textures / materials
def tex_dir(src, opt_dir):
    if opt_dir:
        return bpy.path.abspath(opt_dir)
    if bpy.data.filepath:
        return os.path.join(os.path.dirname(bpy.data.filepath), "lp_textures")
    p = common.prefs()
    if p and p.texture_dir:
        return bpy.path.abspath(p.texture_dir)
    return os.path.join(os.path.expanduser("~"), "Documents", "LP Blender", "textures")


def pixel_crc(img):
    """CRC of an image's pixels quantised to bytes (to tell later whether the user changed it)."""
    n = len(img.pixels)
    if np is not None:
        a = np.empty(n, np.float32)
        img.pixels.foreach_get(a)
        return zlib.crc32(np.clip(np.round(a * 255), 0, 255).astype(np.uint8).tobytes()) & 0xFFFFFFFF
    return zlib.crc32(bytes(max(0, min(255, int(round(x * 255)))) for x in img.pixels[:])) & 0xFFFFFFFF


def load_texture(finder, res, outdir, mode, report, cache):
    """Find res (LP2 / LP1 resource path), write PNG / DDS under outdir, load it. Returns (image or None, info)."""
    if res in cache:
        return cache[res]
    data, where = finder.find(res, arc.T_TEX2, "tex")
    if data is None:
        data, where = finder.find(res, arc.T_TEX1, "tex")
    if data is None:
        report.append("texture not found: %s" % res)
        cache[res] = (None, None)
        return cache[res]
    try:
        t = tex.parse(data)
    except ValueError as ex:
        report.append("texture %s: %s" % (res, ex))
        cache[res] = (None, None)
        return cache[res]
    info = dict(format=t.format, width=t.width, height=t.height, mips=t.mips, group=t.group, src=where,
                game=t.game)
    rel = res.replace("/", "\\").replace("\\", os.sep)
    if mode == "DDS" and t.format in tex.BC1_FORMATS | tex.BC3_FORMATS:
        path = os.path.join(outdir, rel + ".dds")
        os.makedirs(os.path.dirname(path), exist_ok=True)
        if not os.path.exists(path):
            tex.write_dds(path, t)
    else:
        path = os.path.join(outdir, rel + ".png")
        os.makedirs(os.path.dirname(path), exist_ok=True)
        try:
            w, h, px = tex.to_rgba(t)
        except ValueError as ex:
            report.append("texture %s: %s" % (res, ex))
            cache[res] = (None, info)
            return cache[res]
        info["orig_crc"] = None
        if not os.path.exists(path):
            tex.write_png(path, w, h, px)
    img = bpy.data.images.load(path, check_existing=True)
    if t.format not in tex.SRGB_FORMATS:
        try:
            img.colorspace_settings.name = "Non-Color"
        except TypeError:
            pass
    img["lp_res"] = res
    img["lp_format"] = t.format
    img["lp_info"] = json.dumps(info)
    if "lp_orig_crc" not in img.keys():
        # crc of what the game has (decoded), taken from a fresh decode, not the file (the file may be edited)
        try:
            w, h, px = tex.to_rgba(t)
            tmp = bpy.data.images.new("__lp_tmp", w, h, alpha=True)
            if np is not None:
                a = np.frombuffer(px, np.uint8).reshape(h, w, 4)[::-1].astype(np.float32) / 255.0
                tmp.pixels.foreach_set(a.ravel())
            else:
                rows = [px[(h - 1 - y) * w * 4:(h - y) * w * 4] for y in range(h)]
                tmp.pixels[:] = [x / 255.0 for x in b"".join(rows)]
            img["lp_orig_crc"] = "%08x" % pixel_crc(tmp)
            bpy.data.images.remove(tmp)
        except Exception as ex:      # noqa: BLE001
            report.append("texture %s: crc %s" % (res, ex))
    cache[res] = (img, info)
    return cache[res]


def make_material(name, words, slots, finder, outdir, mode, report, cache, has_uv):
    """words: 40 u32 (LP2 layout); slots: 9 resource paths or None."""
    mat = bpy.data.materials.new(name)
    mat["lp_words"] = _hex(struct.pack("<40I", *words))
    for k, p in enumerate(slots):
        mat["lp_tex%d" % k] = p or ""
    mat.use_nodes = True
    nt = mat.node_tree
    bsdf = next((n for n in nt.nodes if n.type == "BSDF_PRINCIPLED"), None)
    flags = words[0]
    shadow = (flags & 0xFF) == 0x07 and not any(slots)
    if shadow:
        mat.diffuse_color = (0.1, 0.1, 0.1, 1)
        if bsdf:
            bsdf.inputs["Base Color"].default_value = (0.05, 0.05, 0.05, 1)
    x = -700
    for k, p in enumerate(slots):
        if not p:
            continue
        img, info = load_texture(finder, p, outdir, mode, report, cache) if mode != "NONE" else (None, None)
        node = nt.nodes.new("ShaderNodeTexImage")
        node.name = "lp_slot_%d" % k
        node.label = "LP %s  %s" % (SLOT_NAMES[k], p.split("\\")[-1])
        node.location = (x, 300 - 280 * k)
        if img:
            node.image = img
        uvname = UV_NAMES[{1: 1, 3: 2, 5: 3}.get(k, 0)] if k in (1, 3, 5) else UV_NAMES[0]
        if uvname in has_uv:
            uvn = nt.nodes.new("ShaderNodeUVMap")
            uvn.uv_map = uvname
            uvn.location = (x - 220, 300 - 280 * k)
            nt.links.new(uvn.outputs["UV"], node.inputs["Vector"])
        if not bsdf or not img:
            continue
        if k == 0:
            nt.links.new(node.outputs["Color"], bsdf.inputs["Base Color"])
            if info and info["format"] in (23,) and (flags & 0x100 or flags & 0x4000):
                nt.links.new(node.outputs["Alpha"], bsdf.inputs["Alpha"])
                for attr, val in (("blend_method", "CLIP"),):
                    try:
                        setattr(mat, attr, val)
                    except (AttributeError, TypeError):
                        pass
        elif k == 1:
            nm = nt.nodes.new("ShaderNodeNormalMap")
            nm.location = (x + 350, -150)
            if "UV_NormalMap" in has_uv:
                nm.uv_map = "UV_NormalMap"
            nt.links.new(node.outputs["Color"], nm.inputs["Color"])
            nt.links.new(nm.outputs["Normal"], bsdf.inputs["Normal"])
    return mat


# ------------------------------------------------------------------ meshes
def _set_normals(me, normals):
    """normals: per vertex (Blender space)."""
    me.polygons.foreach_set("use_smooth", [True] * len(me.polygons))
    if BL_VER < (4, 1, 0):
        me.use_auto_smooth = True
    try:
        me.normals_split_custom_set_from_vertices(normals)
    except RuntimeError:
        pass


def build_mesh(name, verts, tris, s, coll, uv_channels, colour):
    """verts: canonical (LP space); returns (object, degenerate triangles [(position, tri)])."""
    co = [to_bl(v["pos"], s) for v in verts]
    faces, degen = [], []
    for i, t in enumerate(tris):
        if t[0] == t[1] or t[1] == t[2] or t[0] == t[2] or max(t) >= len(verts) or min(t) < 0:
            degen.append([i, list(t)])
        else:
            faces.append(t)
    me = bpy.data.meshes.new(name)
    me.from_pydata(co, [], faces)
    nloop = len(me.loops)
    lv = [0] * nloop
    me.loops.foreach_get("vertex_index", lv)
    for ch in uv_channels:
        uvl = me.uv_layers.new(name=UV_NAMES.get(ch, "UV%d" % ch))
        flat = []
        for vi in lv:
            u, v = verts[vi].get("uv", {}).get(ch, (0.0, 0.0))
            flat += (u, 1.0 - v)
        uvl.data.foreach_set("uv", flat)
    if colour:
        ca = me.color_attributes.new("Col", "BYTE_COLOR", "POINT")
        flat = []
        for v in verts:
            c = v.get("col", (255, 255, 255, 255))
            flat += (c[0] / 255.0, c[1] / 255.0, c[2] / 255.0, c[3] / 255.0)
        try:
            ca.data.foreach_set("color_srgb", flat)
        except (AttributeError, TypeError):
            ca.data.foreach_set("color", flat)
    me.update()
    if verts and "nrm" in verts[0]:
        _set_normals(me, [nrm_to_bl(v.get("nrm", (0, 1, 0))) for v in verts])
    ob = bpy.data.objects.new(name, me)
    coll.objects.link(ob)
    return ob, degen


def add_raw(me, raw, stride):
    n = (stride + 3) // 4
    for k in range(n):
        at = me.attributes.new("lp_raw%d" % k, "INT", "POINT")
        vals = [struct.unpack_from("<i", r.ljust(4 * n, b"\0"), 4 * k)[0] for r in raw]
        at.data.foreach_set("value", vals)


def add_weights(ob, verts, joint_names):
    groups = {}
    batches = {}
    for i, v in enumerate(verts):
        acc = {}
        for j, w in v.get("skin", []):
            if 0 < w < 1e30:
                acc[j] = acc.get(j, 0.0) + w
        for j, w in acc.items():
            batches.setdefault((j, w), []).append(i)
    for (j, w), idx in batches.items():
        nm = joint_names.get(j, "j_unknown_%d" % j)
        if nm not in groups:
            groups[nm] = ob.vertex_groups.get(nm) or ob.vertex_groups.new(name=nm)
        groups[nm].add(idx, w, "ADD")


def link_armature(ob, arm_ob):
    ob.parent = arm_ob
    mod = ob.modifiers.new("Armature", "ARMATURE")
    mod.object = arm_ob


def sub_collection(parent, name, hidden):
    c = bpy.data.collections.new(name)
    parent.children.link(c)
    c["lp_sub"] = True
    if hidden:
        c.hide_viewport = False
        c.hide_render = True
        _hide_in_layer(c)
    return c


def _hide_in_layer(c):
    def walk(lc):
        if lc.collection == c:
            lc.hide_viewport = True
            return True
        return any(walk(ch) for ch in lc.children)
    try:
        walk(bpy.context.view_layer.layer_collection)
    except AttributeError:
        pass


def is_human(res_path, bone_ids):
    p = res_path.lower().replace("/", "\\")
    return "\\hm\\" in p or ({0, 1, 8, 9, 10, 11} <= set(bone_ids) and len(bone_ids) <= 60 and "\\vs\\" not in p)


def import_lp2(context, d, res_path, src, finder, opts, report, arm_ob=None):
    s = opts["scale"]
    m = mod2.Model(d)
    prims = m.primitives()
    stem = res_path.replace("/", "\\").split("\\")[-1] or "model"
    coll = bpy.data.collections.new(stem)
    (opts.get("parent_coll") or context.scene.collection).children.link(coll)
    worlds = m.worlds()
    human = is_human(res_path, [b.id for b in m.bones])
    names = {}
    if m.bones:
        if arm_ob is None:
            arm_ob = make_armature(stem + "_skeleton", m.bones, worlds, s, human, coll=coll)
            arm_ob["lp_human"] = human
        else:
            add_bones(arm_ob, m.bones, worlds, s, human)
        names = {}
        for b in arm_ob.data.bones:
            bid = common.bone_id(b)
            if bid is not None:
                names[bid] = b.name
    qmin, S = m.quant()
    model_info = dict(
        game=2, version=m.version, lod=list(m.lod), r3c=m.r3c, ntri=m.ntri, nidx=len(m.indices),
        sphere=list(m.sphere), bmin=list(m.bmin), bmax=list(m.bmax), groups=[_hex(g) for g in m.groups],
        textures=list(m.textures), tex_raw=[_hex(t) for t in m.tex_raw],
        extra_boxes=[_hex(b) for b in getattr(m, "extra_boxes", [])], tail=_hex(getattr(m, "tail", b"")),
        bones=[dict(id=b.id, parent=b.parent, mirror=b.mirror, b3=b.b3, furthest=b.furthest, length=b.length,
                    offset=list(b.offset), local=list(b.local), inv=list(b.inv) if b.inv else None) for b in m.bones],
        remap=_hex(m.remap) if m.bones else "", qmin=list(qmin), S=S, nmesh=len(m.meshes))
    coll["lp_model"] = json.dumps(model_info)
    coll["lp_res_path"] = res_path
    coll["lp_source"] = src
    coll["lp_scale"] = s
    coll["lp_game"] = 2
    if arm_ob is not None:
        coll["lp_armature"] = arm_ob.name
    # materials
    outdir = tex_dir(src, opts.get("tex_dir"))
    cache = opts.setdefault("tex_cache", {})
    uv_all = set()
    for p in prims:
        if p.layout:
            uv_all |= {UV_NAMES.get(k, "UV%d" % k) for k in p.layout.uv}
    mats = []
    for i, w in enumerate(m.materials):
        slots = [m.textures[t - 1] if 0 < t <= len(m.textures) else None for t in w[3:12]]
        mat = make_material("%s_m%02d" % (stem, i), w, slots, finder, outdir, opts["textures"], report, cache, uv_all)
        mat["lp_model"] = coll.name
        mat["lp_index"] = i
        mats.append(mat)
    coll["lp_materials"] = json.dumps([mt.name for mt in mats])
    subs = {}
    for p in prims:
        if p.layout is None:
            report.append("%s mesh %d: unknown vertex format %08X (skipped; export will drop it)"
                          % (stem, p.index, p.rec["vfmt"]))
            continue
        mi = p.material
        shadow = mi < len(m.materials) and (m.materials[mi][0] & 0xFF) == 0x07 and not any(m.materials[mi][3:12])
        far = (p.lod & 1) == 0
        key = "shadow" if shadow else "far" if far else None
        target = coll
        if key:
            if key not in subs:
                subs[key] = sub_collection(coll, "%s %s" % (stem, "shadow casters" if key == "shadow" else "far LODs"),
                                           True)
            target = subs[key]
        name = "%s_%03d" % (stem, p.index)
        ob, degen = build_mesh(name, p.verts, p.tris, s, target, sorted(p.layout.uv),
                               p.layout.col is not None)
        add_raw(ob.data, p.raw, p.layout.stride)
        if mi < len(mats):
            ob.data.materials.append(mats[mi])
        info = dict(rec=p.rec, boxes=[_hex(b) for b in p.boxes], run=p.run, tri_crc=mod2.crc_tris(p.tris),
                    ntris=len(p.tris), nverts=len(p.verts), degen=degen, index=p.index)
        ob["lp_mesh"] = json.dumps(info)
        ob["lp_model"] = coll.name
        ob["lp_vfmt"] = "%08X" % p.rec["vfmt"]
        ob["lp_group"] = p.group
        ob["lp_lod"] = p.lod
        ob["lp_order"] = p.rec["order"]
        if p.layout.skinned and arm_ob is not None:
            bone_ids = [b.id for b in m.bones]
            jn = {k: names.get(bid, common.bone_name(bid)) for k, bid in enumerate(bone_ids)}
            add_weights(ob, p.verts, jn)
            link_armature(ob, arm_ob)
    return coll, arm_ob


def import_lp1(context, d, res_path, src, finder, opts, report, arm_ob=None):
    s = opts["scale"]
    m = mod1.Lp1Model(d)
    prims = m.primitives()
    stem = res_path.replace("/", "\\").split("\\")[-1] or "lp1model"
    coll = bpy.data.collections.new(stem + " (LP1)")
    (opts.get("parent_coll") or context.scene.collection).children.link(coll)
    coll["lp_game"] = 1
    coll["lp_res_path"] = res_path
    coll["lp_source"] = src
    coll["lp_scale"] = s
    worlds = m.worlds()
    human = is_human(res_path, [b.id for b in m.bones])
    bind_lp2 = opts.get("bind_lp2") and arm_ob is not None and arm_ob.get("lp_game", 2) == 2
    names = {}
    if m.bones:
        if bind_lp2:
            # LP1 meshes are in LP2's model space (cm, y up, hips at the origin): bind the vertices to the LP2
            # armature's bones by ID (core table), extras to their mapped parent (lp1_char.py's route)
            lp2names = {common.bone_id(b): b.name for b in arm_ob.data.bones}
            mapped = {}
            for i, b in enumerate(m.bones):
                if b.id in mod1.LP1_TO_LP2 and mod1.LP1_TO_LP2[b.id] in lp2names:
                    mapped[i] = mod1.LP1_TO_LP2[b.id]
                else:
                    best, bd = None, 4.5
                    pid = mapped.get(b.parent, 0) if b.parent >= 0 else 0
                    for cb in arm_ob.data.bones:
                        cid = common.bone_id(cb)
                        if cid is None or not cb.parent or common.bone_id(cb.parent) != pid:
                            continue
                        dist = (Vector(to_bl(worlds[i][12:15], s)) - cb.head_local).length / s
                        if dist < bd:
                            best, bd = cid, dist
                    mapped[i] = best if best is not None else pid
            names = {i: lp2names.get(bid, common.bone_name(bid)) for i, bid in mapped.items()}
            coll["lp_armature"] = arm_ob.name
        else:
            if arm_ob is None or arm_ob.get("lp_game", 2) != 1:
                arm_ob = make_armature(stem + "_skeleton_LP1", m.bones, worlds, s, human, lp1=True, game=1, coll=coll)
            else:
                add_bones(arm_ob, m.bones, worlds, s, human, lp1=True)
            idn = {common.bone_id(b): b.name for b in arm_ob.data.bones}
            names = {i: idn.get(b.id, common.bone_name(b.id, human, True)) for i, b in enumerate(m.bones)}
            coll["lp_armature"] = arm_ob.name
    outdir = tex_dir(src, opts.get("tex_dir"))
    cache = opts.setdefault("tex_cache", {})
    mats = []
    used_tex = sorted({t - 1 for w in m.materials for t in w[6:15] if t})
    tex_index = {t: k for k, t in enumerate(used_tex)}
    for i, w in enumerate(m.materials):
        slots = m.texture_slots(i)
        w2 = mod1.lp1_material_to_lp2(w, tex_index)
        mat = make_material("%s_lp1_m%02d" % (stem, i), w2, slots, finder, outdir, opts["textures"], report, cache,
                            {"UVMap", "UV_NormalMap", "UV_LightMap"})
        mat["lp_model"] = coll.name
        mat["lp_lp1_words"] = _hex(struct.pack("<40I", *w))
        mats.append(mat)
    far_coll = None
    for p in prims:
        if p.lod == 0xFE:
            if far_coll is None:
                far_coll = sub_collection(coll, stem + " far LODs (LP1)", True)
            target = far_coll
        else:
            target = coll
        name = "%s_lp1_%03d" % (stem, p.index)
        chans = sorted({k for v in p.verts[:1] for k in v.get("uv", {})}) or [0]
        ob, degen = build_mesh(name, p.verts, p.tris, s, target, chans, False)
        if p.material < len(mats):
            ob.data.materials.append(mats[p.material])
        ob["lp_model"] = coll.name
        ob["lp_group"] = p.group
        ob["lp_lod"] = 0xFF
        ob["lp_order"] = p.order
        if m.bones and arm_ob is not None:
            add_weights(ob, p.verts, names)
            link_armature(ob, arm_ob)
    return coll, arm_ob


# ------------------------------------------------------------------ entry points
def gather(path, filt):
    """-> list of (game, data, resource path, source label, Arc or None)."""
    out = []
    if path.lower().endswith(".arc"):
        a = arc.Arc(path)
        for e in a.entries:
            if e.type not in (arc.T_MODEL2, arc.T_MODEL1):
                continue
            if filt and not any(f.strip().lower() in e.name.lower() for f in filt.split(",") if f.strip()):
                continue
            out.append((2 if e.type == arc.T_MODEL2 else 1, e.data, e.name, "%s|%s" % (path, e.name), a))
    else:
        d = open(path, "rb").read()
        ver = struct.unpack_from("<H", d, 4)[0] if len(d) > 8 else 0
        game = 2 if ver == 0xC5 else 1
        res = guess_res_path(path)
        out.append((game, d, res, path, None))
    return out


def guess_res_path(path):
    """resource path of a loose file from an unpacked archive: the part after a folder named like the archive /
    'nativePC' / 'arcXmlTmpPC' ... ; falls back to the file name."""
    p = os.path.splitext(path)[0].replace("/", "\\")
    low = p.lower()
    for key in ("\\model\\", "\\scr\\", "\\effect\\", "\\event_lp2\\", "\\system\\"):
        i = low.rfind(key)
        if i >= 0:
            return p[i + 1:]
    return os.path.basename(p)


def run_import(context, paths, opts):
    report = []
    arm_ob = None
    if opts.get("use_active_armature"):
        a = context.view_layer.objects.active
        if a is not None and a.type == "ARMATURE":
            arm_ob = a
    if context.view_layer.objects.active and context.view_layer.objects.active.mode != "OBJECT":
        bpy.ops.object.mode_set(mode="OBJECT")
    p = common.prefs()
    extra = [x.strip() for x in (p.search_paths if p else "").split(";") if x.strip()]
    done = []
    for path in paths:
        items = gather(path, opts.get("filter", ""))
        if not items:
            report.append("%s: no models (filter %r)" % (path, opts.get("filter", "")))
        for game, d, res, src, a in items:
            finder = common.Finder(path, a, extra)
            try:
                if game == 2:
                    coll, arm = import_lp2(context, d, res, src, finder, opts, report,
                                           arm_ob if opts.get("share_armature", True) else None)
                else:
                    coll, arm = import_lp1(context, d, res, src, finder, opts, report, arm_ob)
            except (ValueError, struct.error, KeyError) as ex:
                report.append("%s: %s" % (res, ex))
                continue
            if arm is not None and opts.get("share_armature", True) and (game == 2 or arm.get("lp_game") == 1
                                                                          or opts.get("bind_lp2")):
                arm_ob = arm
            done.append(coll.name)
    return done, report


class LP_OT_import_mod(bpy.types.Operator, ImportHelper):
    """Import Lost Planet 2 / Lost Planet 1 models (.mod files from an unpacked archive, or whole .arc archives)"""
    bl_idname = "import_scene.lostplanet_mod"
    bl_label = "Import Lost Planet model"
    bl_options = {"REGISTER", "UNDO", "PRESET"}

    filename_ext = ".mod"
    filter_glob: StringProperty(default="*.mod;*.arc", options={"HIDDEN"})
    files: CollectionProperty(type=bpy.types.OperatorFileListElement, options={"HIDDEN", "SKIP_SAVE"})
    directory: StringProperty(subtype="DIR_PATH", options={"HIDDEN", "SKIP_SAVE"})

    filter: StringProperty(name="Models in .arc", default="",
                           description="Only models whose path contains one of these (comma separated), e.g. "
                                       "'bd2600,lg2600'. Empty = every model in the archive")
    scale: FloatProperty(name="Scale", default=0.01, min=1e-5, max=100.0,
                         description="Blender units per game unit (the game works in centimetres; 0.01 = metres)")
    textures: EnumProperty(name="Textures", default="PNG", items=(
        ("PNG", "PNG (editable)", "Decode textures to PNG (normal maps as ordinary RGB normal maps)"),
        ("DDS", "DDS (exact blocks)", "Write the game's own compressed blocks as DDS"),
        ("NONE", "None", "Don't load textures")))
    tex_dir: StringProperty(name="Texture folder", default="", subtype="DIR_PATH",
                            description="Where decoded textures go (empty: lp_textures next to the .blend, else the "
                                        "add-on preference). Never the game folder")
    share_armature: BoolProperty(name="One skeleton for all parts", default=True,
                                 description="Parts (head / body / legs / backpack) share one armature by bone ID")
    use_active_armature: BoolProperty(name="Add to active armature", default=False,
                                      description="Bind the imported parts to the selected / active armature")
    bind_lp2: BoolProperty(name="LP1: bind to LP2 armature", default=False,
                           description="LP1 characters: weight the mesh to the active LP2 armature's bones (LP1 "
                                       "core bones -> LP2 IDs, extras to the nearest LP2 child / their parent), so "
                                       "it exports as an LP2 part")

    def execute(self, context):
        paths = [os.path.join(self.directory, f.name) for f in self.files if f.name] or [self.filepath]
        opts = dict(scale=self.scale, textures=self.textures, tex_dir=self.tex_dir, filter=self.filter,
                    share_armature=self.share_armature, use_active_armature=self.use_active_armature or self.bind_lp2,
                    bind_lp2=self.bind_lp2)
        done, report = run_import(context, paths, opts)
        for r in report[:20]:
            self.report({"WARNING"}, r)
        if not done:
            self.report({"ERROR"}, "nothing imported")
            return {"CANCELLED"}
        self.report({"INFO"}, "imported %d model(s): %s" % (len(done), ", ".join(done[:6])))
        return {"FINISHED"}


def menu_import(self, context):
    self.layout.operator(LP_OT_import_mod.bl_idname, text="Lost Planet model (.mod / .arc)")


CLASSES = (LP_OT_import_mod,)


def register():
    for c in CLASSES:
        bpy.utils.register_class(c)
    bpy.types.TOPBAR_MT_file_import.append(menu_import)


def unregister():
    bpy.types.TOPBAR_MT_file_import.remove(menu_import)
    for c in reversed(CLASSES):
        bpy.utils.unregister_class(c)
