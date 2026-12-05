"""Export: Blender -> LP2 MOD v0xC5 (+ TEX for edited textures), as loose files, an LPC redirect folder, or a copy of
the source .arc with the entries replaced."""
import json, math, os, struct

import bpy
from bpy.props import BoolProperty, EnumProperty, StringProperty
from bpy_extras.io_utils import ExportHelper
from mathutils import Matrix

from . import common
from .common import from_bl, nrm_from_bl, mat_from_bl
from .formats import arc, layouts, mod2, tex
from .bl_import import UV_NAMES, pixel_crc

try:
    import numpy as np
except ImportError:      # pragma: no cover
    np = None

BL_VER = bpy.app.version
UV_CH = {v: k for k, v in UV_NAMES.items()}
# material skinning byte (word 1 low byte) -> vertex layout for new meshes (colour / shadow)
LAYOUT_FOR_SKIN = {0x81: ("IASkinTOB1wt", "IASkinBridge1wt"), 0x82: ("IASkinTB2wt", "IASkinBridge2wt"),
                   0x83: ("IASkinTB4wt", "IASkinBridge4wt"), 0x84: ("IASkinTOB8wt", "IASkinBridge8wt")}
SHADOW_FOR = {"1wt": "IASkinBridge1wt", "2wt": "IASkinBridge2wt", "4wt": "IASkinBridge4wt", "8wt": "IASkinBridge8wt"}
DEFAULT_FMT = {0: 19, 1: 31, 2: 25, 3: 32, 5: 25, 6: 32}


class ExportError(Exception):
    pass


def _unhex(s):
    return bytes.fromhex(s) if s else b""


def model_objects(coll):
    out = []

    def walk(c):
        for o in c.objects:
            if o.type == "MESH" and o not in out:
                out.append(o)
        for ch in c.children:
            walk(ch)
    walk(coll)

    def key(o):
        try:
            return (0, json.loads(o["lp_mesh"])["index"], o.name)
        except (KeyError, ValueError):
            return (1, 0, o.name)
    return sorted(out, key=key)


def find_armature(coll, objs):
    name = coll.get("lp_armature")
    if name and name in bpy.data.objects:
        return bpy.data.objects[name]
    for o in objs:
        for md in o.modifiers:
            if md.type == "ARMATURE" and md.object:
                return md.object
        if o.parent and o.parent.type == "ARMATURE":
            return o.parent
    return None


# ------------------------------------------------------------------ bones
def armature_bones(arm_ob, s):
    """{id: dict(name, parent_id, local, world, mirror_id)} from the armature's rest pose (+ stored lp_local)."""
    out = {}
    for b in arm_ob.data.bones:
        bid = common.bone_id(b)
        if bid is None:
            continue
        world = mat_from_bl(b.matrix_local, s)
        pid = common.bone_id(b.parent) if b.parent else None
        out[bid] = dict(name=b.name, parent=pid, world=world, mirror=b.get("lp_mirror_id"),
                        local=list(b["lp_local"]) if "lp_local" in b.keys() else None)
    for bid, r in out.items():
        if r["local"] is None:
            if r["parent"] is None:
                r["local"] = r["world"]
            else:
                r["local"] = mod2.mat_mul(r["world"], mod2.mat_inv(out[r["parent"]]["world"]))
    return out


def part_bones(info, arm, used_ids):
    """-> list of mod2.Bone. Keeps the imported part's bone list (exact data) and appends any bone the weights now
    use (with its ancestors), parents first."""
    bones, ids = [], []
    if info and info.get("bones"):
        for b in info["bones"]:
            bones.append(mod2.Bone(b["id"], b["parent"], b["mirror"], b["local"], b["inv"], b["b3"], b["furthest"],
                                   b["length"], b["offset"]))
            ids.append(b["id"])
    need = set(used_ids) - set(ids)
    if not bones and arm:
        need |= {0} if 0 in arm else set()
    for bid in list(need):
        b = bid
        while b is not None and b in arm:
            need.add(b)
            b = arm[b]["parent"]
    missing = [b for b in need - set(ids) if b not in arm]
    if missing:
        raise ExportError("weights use bones the armature doesn't have: %s" % missing)

    def depth(b):
        n = 0
        while arm[b]["parent"] is not None:
            b = arm[b]["parent"]
            n += 1
        return n
    for bid in sorted(need - set(ids), key=lambda b: (depth(b), b)):
        r = arm[bid]
        par = ids.index(r["parent"]) if r["parent"] in ids else -1
        bones.append(mod2.Bone(bid, par, -1, r["local"], None))
        ids.append(bid)
    for i, b in enumerate(bones):        # mirror links for appended bones
        if b.mirror < 0 and bid_in(arm, b.id) and arm[b.id]["mirror"] in ids:
            b.mirror = ids.index(arm[b.id]["mirror"])
    return bones


def bid_in(arm, bid):
    return bid in arm


# ------------------------------------------------------------------ mesh -> primitives
def corner_normals(me):
    n = len(me.loops)
    if BL_VER >= (4, 1, 0):
        arr = [0.0] * (3 * n)
        me.corner_normals.foreach_get("vector", arr)
    else:
        me.calc_normals_split()
        arr = [0.0] * (3 * n)
        me.loops.foreach_get("normal", arr)
    return [tuple(arr[3 * i:3 * i + 3]) for i in range(n)]


def corner_tangents(me, uvname):
    try:
        me.calc_tangents(uvmap=uvname)
    except RuntimeError:
        return None
    n = len(me.loops)
    arr = [0.0] * (3 * n)
    me.loops.foreach_get("tangent", arr)
    return [tuple(arr[3 * i:3 * i + 3]) for i in range(n)]


def read_raw(me, stride, nverts):
    n = (stride + 3) // 4
    cols = []
    for k in range(n):
        at = me.attributes.get("lp_raw%d" % k)
        if at is None or at.domain != "POINT" or at.data_type != "INT":
            return None
        vals = [0] * nverts
        at.data.foreach_get("value", vals)
        cols.append(vals)
    out = []
    for i in range(nverts):
        out.append(b"".join(struct.pack("<i", cols[k][i]) for k in range(n))[:stride])
    return out


def object_prims(ob, s, lay_default, mat_index_of, joint_of, minfo, qmin, S, report):
    """One Blender mesh object -> list of (Prim, material index). Splits by material."""
    me = ob.data
    info = json.loads(ob["lp_mesh"]) if "lp_mesh" in ob.keys() else None
    nv = len(me.vertices)
    co = [0.0] * (3 * nv)
    me.vertices.foreach_get("co", co)
    pos = [from_bl(co[3 * i:3 * i + 3], s) for i in range(nv)]
    vfmt = int(ob["lp_vfmt"], 16) if "lp_vfmt" in ob.keys() else None
    lay = layouts.layout(vfmt) if vfmt else lay_default(ob)
    raw = read_raw(me, lay.stride, nv) if info else None
    # loops
    nl = len(me.loops)
    lv = [0] * nl
    me.loops.foreach_get("vertex_index", lv)
    normals = corner_normals(me)
    uvs = {}
    for uvl in me.uv_layers:
        ch = UV_CH.get(uvl.name)
        if ch is None:
            if uvl.name == me.uv_layers[0].name and 0 not in uvs:
                ch = 0
            else:
                continue
        a = [0.0] * (2 * nl)
        uvl.data.foreach_get("uv", a)
        uvs[ch] = [(a[2 * i], 1.0 - a[2 * i + 1]) for i in range(nl)]
    base_uv = next((l.name for l in me.uv_layers if UV_CH.get(l.name) == 0), me.uv_layers[0].name if me.uv_layers else None)
    tangents = corner_tangents(me, base_uv) if (lay.tan and base_uv) else None
    col = None
    ca = me.color_attributes.get("Col") if hasattr(me, "color_attributes") else None
    if ca is not None and lay.col is not None:
        a = [0.0] * (4 * len(ca.data))
        try:
            ca.data.foreach_get("color_srgb", a)
        except (AttributeError, TypeError):
            ca.data.foreach_get("color", a)
        q = [max(0, min(255, int(round(x * 255)))) for x in a]
        col = [tuple(q[4 * i:4 * i + 4]) for i in range(len(ca.data))]
        col_corner = ca.domain == "CORNER"
    # weights
    skin = [[] for _ in range(nv)]
    if lay.skinned:
        gname = {g.index: g.name for g in ob.vertex_groups}
        for v in me.vertices:
            for g in v.groups:
                if g.weight > 0 and g.group in gname:
                    j = joint_of(gname[g.group])
                    if j is not None:
                        skin[v.index].append((j, g.weight))
        unw = sum(1 for k in skin if not k)
        if unw:
            report.append("%s: %d vertices without weights (bound to the root)" % (ob.name, unw))
    # polygons -> triangles (per material)
    me.calc_loop_triangles()
    polys_by_mat = {}
    tri_corners = []     # (material slot, [loop a, b, c])
    for p in me.polygons:
        if p.loop_total == 3:
            tri_corners.append((p.material_index, [p.loop_start, p.loop_start + 1, p.loop_start + 2]))
        else:
            tri_corners.append((p.material_index, None, p.index))
    if any(t[1] is None for t in tri_corners):
        lt_by_poly = {}
        for lt in me.loop_triangles:
            lt_by_poly.setdefault(lt.polygon_index, []).append(list(lt.loops))
        tc2 = []
        for t in tri_corners:
            if t[1] is not None:
                tc2.append(t)
            else:
                for l3 in lt_by_poly.get(t[2], []):
                    tc2.append((t[0], l3))
        tri_corners = tc2
    for slot, loops in tri_corners:
        polys_by_mat.setdefault(slot, []).append(loops)
    out = []
    single = len(polys_by_mat) <= 1
    for slot in sorted(polys_by_mat) or [0]:
        loops_list = polys_by_mat.get(slot, [])
        # LP2 vertices: Blender vertices in index order, each split by distinct corner data
        var = {}      # (vi, key) -> lp vertex index
        first_of = {}
        corners_of = {}
        for tri in loops_list:
            for l in tri:
                corners_of.setdefault(lv[l], []).append(l)
        vlist, vraw, vmap_tri = [], [], {}

        loop_to_v = {}
        verts_used = range(nv) if single else sorted(corners_of)
        for vi in verts_used:
            ls = corners_of.get(vi)
            if not ls:
                # a vertex no triangle uses (LP2 keeps them inside a mesh's range): keep its own data
                v = dict(pos=pos[vi])
                if raw:
                    old = lay.decode(raw[vi], qmin, S)
                    v.update({k: old[k] for k in old if k != "pos"})
                v["skin"] = skin[vi] or v.get("skin", [(0, 1.0)])
                vlist.append(v)
                vraw.append(raw[vi] if raw else None)
                continue
            seen = {}
            hint = raw[vi] if raw else None
            for l in ls:
                v = dict(pos=pos[vi], nrm=nrm_from_bl(normals[l]))
                if uvs:
                    v["uv"] = {ch: uvs[ch][l] for ch in uvs}
                if tangents:
                    v["tan"] = nrm_from_bl(tangents[l])
                if col is not None:
                    v["col"] = col[l] if col_corner else col[vi]
                if lay.skinned:
                    v["skin"] = skin[vi] or [(0, 1.0)]
                # corners that give the same vertex bytes are one LP2 vertex (the first keeps the raw hint)
                k = lay.encode(v, hint, qmin, S) if hint is not None else repr(sorted((x, repr(y)) for x, y in v.items()))
                if k in seen:
                    loop_to_v[l] = seen[k]
                    continue
                seen[k] = len(vlist)
                loop_to_v[l] = len(vlist)
                vraw.append(hint if len(seen) == 1 else None)
                vlist.append(v)
        tris = [tuple(loop_to_v[l] for l in tri) for tri in loops_list]
        p = mod2.Prim()
        p.layout = lay
        p.verts, p.raw, p.tris = vlist, vraw if raw else None, tris
        if info and single:
            p.rec = dict(info["rec"])
            p.boxes = [_unhex(b) for b in info["boxes"]]
            p.run = info["run"]
            for pos_i, t in info.get("degen", []):           # degenerate triangles Blender can't hold
                if len(vlist) == info["nverts"] and pos_i <= len(p.tris):
                    p.tris.insert(pos_i, tuple(t))
            same_topo = len(vlist) == info["nverts"] and mod2.crc_tris(p.tris) == info["tri_crc"]
            p.unchanged = same_topo and raw is not None and all(
                r is not None and lay.encode(v, r, qmin, S) == r for v, r in zip(vlist, vraw))
        else:
            p.rec = None
            p.unchanged = False
            p.run = None
            if info:
                p.base_rec = dict(info["rec"])
                p.run = info["run"]
        p.obj = ob
        p.slot = slot
        out.append(p)
    return out


def _layout_default(mats_words):
    def pick(ob):
        w1 = 0
        if ob.data.materials:
            m = ob.data.materials[0]
            if m is not None and "lp_words" in m.keys():
                w1 = struct.unpack_from("<I", _unhex(m["lp_words"]), 4)[0]
        skinned = any(md.type == "ARMATURE" for md in ob.modifiers) or ob.vertex_groups
        if (w1 & 0xFF) in LAYOUT_FOR_SKIN:
            return layouts.by_name(LAYOUT_FOR_SKIN[w1 & 0xFF][0])
        return layouts.by_name("IASkinTB4wt" if skinned else "IANonSkinTBC")
    return pick


# ------------------------------------------------------------------ the collection -> MOD
def export_model(coll, opts, report):
    """-> (mod bytes, list of (slot resource path, material, image, slot index)) for the texture step."""
    info = json.loads(coll["lp_model"]) if "lp_model" in coll.keys() else None
    s = float(coll.get("lp_scale", opts.get("scale", 0.01)))
    objs = [o for o in model_objects(coll) if not (opts.get("selected_only") and not o.select_get())]
    if not objs:
        raise ExportError("collection %s has no mesh objects" % coll.name)
    arm_ob = find_armature(coll, objs)
    arm = armature_bones(arm_ob, s) if arm_ob else {}
    name_to_id = {}
    if arm_ob:
        for b in arm_ob.data.bones:
            bid = common.bone_id(b)
            if bid is not None:
                name_to_id[b.name] = bid
    used = set()
    for o in objs:
        gn = {g.index: g.name for g in o.vertex_groups}
        for v in o.data.vertices:
            for g in v.groups:
                if g.weight > 0 and gn.get(g.group) in name_to_id:
                    used.add(name_to_id[gn[g.group]])
    bones = part_bones(info, arm, used) if (arm or info) else []
    id_index = {b.id: i for i, b in enumerate(bones)}

    def joint_of(gname):
        bid = name_to_id.get(gname, common.id_from_name(gname))
        return id_index.get(bid)

    # materials and textures
    mat_names = json.loads(coll["lp_materials"]) if "lp_materials" in coll.keys() else []
    mats = [bpy.data.materials.get(n) for n in mat_names]
    for o in objs:
        for m in o.data.materials:
            if m is not None and m not in mats:
                mats.append(m)
    textures = list(info["textures"]) if info else []
    tex_raw = [_unhex(t) for t in info["tex_raw"]] if info else []
    words_all = []
    tex_jobs = []
    template = None
    for m in mats:
        if m is not None and "lp_words" in m.keys():
            template = m
            break
    for mi, m in enumerate(mats):
        if m is None:
            raise ExportError("material %d of %s was deleted; keep the imported materials" % (mi, coll.name))
        src = m if "lp_words" in m.keys() else template
        if src is None:
            raise ExportError("material %s has no LP2 data (lp_words); give the object an imported LP2 material "
                              "or copy one (Lost Planet panel > Copy LP2 material)" % m.name)
        w = list(struct.unpack("<40I", _unhex(src["lp_words"])))
        for k in range(9):
            pth = m.get("lp_tex%d" % k, src.get("lp_tex%d" % k, "")) if src is not m else m.get("lp_tex%d" % k, "")
            if pth:
                pth = pth.replace("/", "\\")
                if pth not in textures:
                    textures.append(pth)
                w[3 + k] = textures.index(pth) + 1
                node = m.node_tree.nodes.get("lp_slot_%d" % k) if m.use_nodes and m.node_tree else None
                if node is not None and node.image is not None:
                    tex_jobs.append((pth, m, node.image, k))
            else:
                w[3 + k] = 0
        words_all.append(w)
    mat_index = {m.name: i for i, m in enumerate(mats)}
    # quantisation of the stored model (used to decode raw hints)
    if info and info.get("bones"):
        qmin, S = tuple(info["qmin"]), info["S"]
    else:
        qmin, S = (0.0, 0.0, 0.0), 1.0
    lay_default = _layout_default(words_all)
    prims = []
    for o in objs:
        for p in object_prims(o, s, lay_default, mat_index, joint_of, info, qmin, S, report):
            mslot = o.data.materials[p.slot] if p.slot < len(o.data.materials) else None
            mi = mat_index.get(mslot.name, 0) if mslot is not None else 0
            if p.rec is None:
                base = getattr(p, "base_rec", None)
                if base is None:
                    sib = next((q.rec for q in prims if q.rec and q.material == mi), None)
                    base = dict(sib) if sib else dict(mask=0xFFFF if p.layout.skinned else 0xFDF7, b8=mod2.default_b8(p.layout),
                                                      order=0, prim=3, ibase=0, batch=0, ptr=0, packed=0,
                                                      vfmt=p.layout.full)
                p.rec = dict(base)
                if (p.rec.get("vfmt", 0) >> 12) != (p.layout.full >> 12):
                    p.rec["vfmt"] = p.layout.full
                    p.rec["b8"] = mod2.default_b8(p.layout)
            grp = int(o.get("lp_group", p.rec["packed"] & 0xFFF))
            lod = int(o.get("lp_lod", (p.rec["packed"] >> 24) & 0xFF))
            p.rec["packed"] = (grp & 0xFFF) | ((mi & 0xFFF) << 12) | ((lod & 0xFF) << 24)
            p.rec["order"] = int(o.get("lp_order", p.rec.get("order", 0)))
            if p.layout.skinned:
                over = [len([1 for _, w in v["skin"] if w > 0]) for v in p.verts]
                if over and max(over) > p.layout.njoint:
                    report.append("%s: %d vertices have more than %d weights (kept the largest; Limit Total in "
                                  "Weight Paint mode fixes it)" % (o.name, sum(1 for x in over if x > p.layout.njoint),
                                                                   p.layout.njoint))
                if max((j for v in p.verts for j, _ in v["skin"]), default=0) > 255 and p.layout.joints[0][1] == 8:
                    raise ExportError("%s: joint index over 255" % o.name)
            prims.append(p)
    if opts.get("rebuild_shadows"):
        prims = rebuild_shadows(prims, words_all, report)
    # vertex runs: imported meshes keep theirs; new ones join the last run of their stride (the builder starts a new
    # u16 segment, mesh +0x20, whenever a run passes 65,536 vertices)
    run_stride, counts = {}, {}
    for p in prims:
        if p.run is not None:
            run_stride.setdefault(p.run, p.layout.stride)
    for p in prims:
        if p.run is not None and run_stride[p.run] != p.layout.stride:
            p.run = None
        if p.run is not None:
            counts[p.run] = counts.get(p.run, 0) + len(p.verts)
    next_run = max(run_stride, default=-1) + 1
    for p in prims:
        if p.run is not None:
            continue
        cand = [r for r, st in run_stride.items() if st == p.layout.stride]
        if cand:
            p.run = cand[-1]
        else:
            p.run = next_run
            run_stride[next_run] = p.layout.stride
            next_run += 1
        counts[p.run] = counts.get(p.run, 0) + len(p.verts)
    # model stub
    model = mod2.Model()
    model.bones = bones
    if bones:
        rm = bytearray(b"\xff" * 256)
        for i, b in enumerate(bones):
            rm[b.id] = i
        if info and info.get("remap"):
            rm = bytearray(_unhex(info["remap"]))      # the stored table, plus the bones the export added
            for i, b in enumerate(bones[len(info["bones"]):], len(info["bones"])):
                rm[b.id] = i
        model.remap = bytes(rm)
    model.textures, model.tex_raw = textures, tex_raw
    model.materials = words_all
    if info:
        model.data = b"imported"
        model.lod, model.r3c, model.ntri = tuple(info["lod"]), info["r3c"], info["ntri"]
        model.indices = [0] * info["nidx"]
        model.sphere, model.bmin, model.bmax = tuple(info["sphere"]), tuple(info["bmin"]), tuple(info["bmax"])
        model.groups = [_unhex(g) for g in info["groups"]]
        model.extra_boxes = [_unhex(b) for b in info["extra_boxes"]]
        model.tail = _unhex(info["tail"])
    else:
        model.lod = (1000, 3000, 3, 0) if bones else (1000, 3000, 0, 0)
    try:
        data = mod2.build(model, prims, qmode="keep")
    except ValueError as ex:
        raise ExportError(str(ex))
    return data, tex_jobs


def rebuild_shadows(prims, words, report):
    """Drop the shadow-caster meshes and make new ones from the visible meshes drawn at LOD 0 (same positions and
    weights, the model's shadow material, LP2's bridge layout for the weight count)."""
    def is_shadow(p):
        w = words[p.material] if p.material < len(words) else [0, 0]
        return (w[0] & 0xFF) == 0x07 and not any(w[3:12])
    shadows = [p for p in prims if is_shadow(p)]
    if not shadows:
        report.append("no shadow caster meshes in this model: nothing to rebuild")
        return prims
    tpl = shadows[0]
    keep = [p for p in prims if not is_shadow(p)]
    new = []
    for p in keep:
        if not p.layout.skinned or not (p.lod & 1):
            continue
        suffix = next((k for k in SHADOW_FOR if p.layout.name.endswith(k)), "4wt")
        lay = layouts.by_name(SHADOW_FOR[suffix])
        q = mod2.Prim()
        q.layout = lay
        q.verts = [dict(pos=v["pos"], nrm=(0.0, 0.0, 0.0), skin=v.get("skin", [(0, 1.0)])) for v in p.verts]
        q.tris = list(p.tris)
        q.raw = None
        q.unchanged = False
        q.rec = dict(tpl.rec)
        q.rec["vfmt"] = lay.full
        q.rec["packed"] = (p.rec["packed"] & 0xFFF) | (tpl.rec["packed"] & 0xFFF000) | (p.rec["packed"] & 0xFF000000)
        q.run = None
        new.append(q)
    report.append("shadow casters rebuilt: %d meshes -> %d" % (len(shadows), len(new)))
    return keep + new


# ------------------------------------------------------------------ textures
def image_rgba(img):
    w, h = img.size
    n = w * h * 4
    if np is not None:
        a = np.empty(n, np.float32)
        img.pixels.foreach_get(a)
        a = np.clip(np.round(a * 255), 0, 255).astype(np.uint8).reshape(h, w, 4)[::-1]
        return w, h, a.tobytes()
    px = [max(0, min(255, int(round(x * 255)))) for x in img.pixels[:]]
    rows = [bytes(px[(h - 1 - y) * w * 4:(h - y) * w * 4]) for y in range(h)]
    return w, h, b"".join(rows)


def export_textures(jobs, force, report):
    """-> {resource path: TEX bytes} for edited textures (or all with force)."""
    out = {}
    for pth, mat, img, k in jobs:
        if pth in out:
            continue
        orig = img.get("lp_orig_crc")
        if not force and orig is not None and "%08x" % pixel_crc(img) == orig and pth == img.get("lp_res", pth):
            continue
        fmt = int(img.get("lp_format", DEFAULT_FMT.get(k, 19)))
        if fmt not in tex.BC1_FORMATS | tex.BC3_FORMATS | {39}:
            report.append("%s: format %d can't be written; saved as BC3" % (pth, fmt))
            fmt = 32
        try:
            infod = json.loads(img.get("lp_info", "{}"))
        except ValueError:
            infod = {}
        w, h, px = image_rgba(img)
        like = None
        if infod.get("width") == w and infod.get("height") == h:
            like = tex.Texture()
            like.width, like.height, like.mips, like.group = w, h, infod.get("mips", 1), infod.get("group", 1)
        t = tex.from_rgba(w, h, px, fmt, like=like)
        out[pth] = tex.write_lp2(t)
    return out


# ------------------------------------------------------------------ writing
def _unlink_write(path, data):
    """Write a new file; an existing one is deleted first (test copies share files by hard link)."""
    os.makedirs(os.path.dirname(path), exist_ok=True)
    if os.path.exists(path):
        os.remove(path)
    with open(path, "wb") as f:
        f.write(data)


def write_redirect(nativepc, modname, coll, mod_data, textures, report, tex_mode="replace"):
    r"""LPC redirect folder: <nativePC>\lpc\<modname>\<resource path>.mod / .tex and
    <nativePC>\lpc\redirect_<modname>.txt (load it with LPC.ini [Redirect] Always=lpc\redirect_<modname>.txt).
    tex_mode "replace": edited textures keep their game paths in the model and are redirected by name (rTexture game
    path -> our file): what skins need (LP2 binds a custom part's colour textures by name). "rename": the model
    references lpc\<modname>\<path> (+ a self-redirect so the loose file is loaded)."""
    B = "\\"
    res = coll["lp_res_path"].replace("/", B)
    pre = "lpc" + B + modname + B
    new_res = pre + res
    lines = ["# Lost Planet Blender add-on export (%s). LPC.ini [Redirect] Always=lpc%sredirect_%s.txt"
             % (coll.name, B, modname), "rModel\t%s\t%s" % (res, new_res)]
    model = mod2.Model(mod_data)
    tex_out = {}
    for pth, data in textures.items():
        np_ = pth if pth.lower().startswith("lpc" + B) else pre + pth
        tex_out[np_] = data
        if tex_mode == "rename" and np_ != pth and pth in model.textures:
            i = model.textures.index(pth)
            model.textures[i] = np_
            model.tex_raw[i] = b""
            lines.append("rTexture\t%s\t%s" % (np_, np_))
        elif np_ != pth:
            lines.append("rTexture\t%s\t%s" % (pth, np_))
        else:
            lines.append("rTexture\t%s\t%s" % (np_, np_))
    mod_data = model.encode()
    _unlink_write(os.path.join(nativepc, new_res + ".mod"), mod_data)
    for np_, data in tex_out.items():
        _unlink_write(os.path.join(nativepc, np_ + ".tex"), data)
    table = os.path.join(nativepc, "lpc", "redirect_%s.txt" % modname)
    _unlink_write(table, ("\n".join(lines) + "\n").encode("latin1"))
    return [new_res + ".mod"] + [t + ".tex" for t in tex_out] + [table]


class LP_OT_export_mod(bpy.types.Operator, ExportHelper):
    """Export the active Lost Planet model collection (or the selected objects' model) as an LP2 model"""
    bl_idname = "export_scene.lostplanet_mod"
    bl_label = "Export LP2 model"
    bl_options = {"REGISTER", "PRESET"}

    filename_ext = ".mod"
    filter_glob: StringProperty(default="*.mod;*.arc", options={"HIDDEN"})
    target: EnumProperty(name="Write", default="FILE", items=(
        ("FILE", "Loose .mod (+ .tex)", "The model at the chosen path; edited textures as .tex files next to it, "
                                        "in their resource folders"),
        ("ARC", "Copy of the source .arc", "A copy of the archive the model came from with the model and the "
                                           "edited textures replaced (saved at the chosen path; the source is never "
                                           "changed)"),
        ("LPC", "Lost Planet Combined redirect", "nativePC\\lpc\\<name>\\ + lpc\\redirect_<name>.txt for our DLL "
                                                 "(choose the nativePC folder of a TEST copy)")))
    mod_name: StringProperty(name="Mod name", default="blender", description="Folder / table name for the LPC target")
    tex_mode: EnumProperty(name="Edited textures", default="replace", items=(
        ("replace", "Replace by name", "Keep the model's texture paths; redirect the game's texture to the edited "
                                       "file (skins: works for every model that uses the texture)"),
        ("rename", "New paths", "The model references the edited textures under lpc\\<mod name>\\")))
    textures: EnumProperty(name="Textures", default="EDITED", items=(
        ("EDITED", "Edited only", "Textures whose pixels differ from the game's"),
        ("ALL", "All", "Every texture the materials use"), ("NONE", "None", "Model only")))
    rebuild_shadows: BoolProperty(name="Rebuild shadow casters", default=False,
                                  description="Replace the shadow-only meshes with copies of the visible meshes "
                                              "(use after changing the shape of a part)")
    selected_only: BoolProperty(name="Selected objects only", default=False)

    def invoke(self, context, event):
        coll = active_model(context)
        if coll is not None and not self.filepath:
            self.filepath = common.safe_name(coll.get("lp_res_path", coll.name).split("\\")[-1]) + ".mod"
        return ExportHelper.invoke(self, context, event)

    def execute(self, context):
        coll = active_model(context)
        if coll is None:
            self.report({"ERROR"}, "select an object of an imported model (or its collection)")
            return {"CANCELLED"}
        report = []
        try:
            data, jobs = export_model(coll, dict(rebuild_shadows=self.rebuild_shadows,
                                                 selected_only=self.selected_only), report)
            texs = export_textures(jobs, self.textures == "ALL", report) if self.textures != "NONE" else {}
            written = self.write(coll, data, texs, report)
        except (ExportError, OSError) as ex:
            self.report({"ERROR"}, str(ex))
            return {"CANCELLED"}
        for r in report[:20]:
            self.report({"WARNING"}, r)
        self.report({"INFO"}, "wrote %s" % ", ".join(os.path.basename(w) for w in written[:6]))
        return {"FINISHED"}

    def write(self, coll, data, texs, report):
        path = bpy.path.abspath(self.filepath)
        if self.target == "FILE":
            _unlink_write(path, data)
            out = [path]
            root = os.path.dirname(path)
            for pth, d in texs.items():
                p = os.path.join(root, pth.replace("\\", os.sep) + ".tex")
                _unlink_write(p, d)
                out.append(p)
            return out
        if self.target == "ARC":
            src = coll.get("lp_source", "")
            src_arc = src.split("|")[0]
            if not src_arc.lower().endswith(".arc") or not os.path.isfile(src_arc):
                raise ExportError("the model didn't come from an .arc; use a loose .mod")
            if not path.lower().endswith(".arc"):
                path = os.path.splitext(path)[0] + ".arc"
            if os.path.normcase(os.path.abspath(path)) == os.path.normcase(os.path.abspath(src_arc)):
                raise ExportError("choose another file name: the source archive is never overwritten")
            a = arc.Arc(src_arc)
            for e in a.entries:
                _ = e.data
            e = a.find(coll["lp_res_path"], arc.T_MODEL2)
            if e is None:
                a.add(coll["lp_res_path"], arc.T_MODEL2, data)
            else:
                e.data = data
            for pth, d in texs.items():
                t = a.find(pth, arc.T_TEX2)
                if t is None:
                    a.add(pth, arc.T_TEX2, d)
                else:
                    t.data = d
            a.save(path)
            return [path]
        native = path if os.path.isdir(path) else os.path.dirname(path)
        return write_redirect(native, common.safe_name(self.mod_name), coll, data, texs, report, self.tex_mode)


def active_model(context):
    ob = context.view_layer.objects.active
    names = []
    if ob is not None and "lp_model" in ob.keys():
        names.append(ob["lp_model"])
    for c in bpy.data.collections:
        if "lp_res_path" in c.keys() and c.name in names:
            return c
    if ob is not None:
        for c in ob.users_collection:
            cur = c
            for _ in range(4):
                if "lp_res_path" in cur.keys():
                    return cur
                par = next((p for p in bpy.data.collections if cur.name in p.children), None)
                if par is None:
                    break
                cur = par
    try:
        c = context.collection
        if c is not None and "lp_res_path" in c.keys():
            return c
    except AttributeError:
        pass
    return None


def menu_export(self, context):
    self.layout.operator(LP_OT_export_mod.bl_idname, text="Lost Planet 2 model (.mod)")


CLASSES = (LP_OT_export_mod,)


def register():
    for c in CLASSES:
        bpy.utils.register_class(c)
    bpy.types.TOPBAR_MT_file_export.append(menu_export)


def unregister():
    bpy.types.TOPBAR_MT_file_export.remove(menu_export)
    for c in reversed(CLASSES):
        bpy.utils.unregister_class(c)
