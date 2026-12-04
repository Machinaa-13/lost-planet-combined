"""LP2 rModel (MOD v0xC5): read, decode to primitives, rebuild. Pure Python, no bpy.

Layout (LP2DX11.exe loader 0x00545F20; notes\\lp1-map-test.md, notes\\engine\\rendering.md, lp1_mod.py / lp1_char.py):
  header 0x80: 'MOD\\0', u16 0xC5, u16 boneCount, u16 meshCount, u16 materialCount, u32 vertexCount, indexCount,
    triangleCount, vertexBufferSize, textureCount, groupCount, boneOffset, groupOffset, textureOffset, meshOffset,
    vertexOffset, indexOffset, u32 (0x3C), f32[4] sphere, f32[4] AABB min, f32[4] AABB max, u32[4] LOD distances.
  bones (boneOffset, skinned models): n x 24 (u8 id, u8 parent index, u8 mirror index, u8, f32 furthest vertex,
    f32 length, f32[3] offset), n x 64 local matrix, n x 64 inverse bind, u8[256] id -> index.
    Matrices are row-major for row vectors (translation in row 3). Inverse bind = dequantisation x inverse(world):
    s16 positions p = q / 32767 x S + qmin (one S for all axes).
  groups 0x20 (u32 id, 3 x u32, f32[4] sphere); textures char[64] (path, no extension), 1-based in materials;
  materials 0xA0 (40 u32; words 3..11 texture slots 0 BM, 1 NM, 2 MM, 3 LM, 4 -, 5 AM, 6 CM, 7, 8; word 1 low byte
    = skinning 0x81 1-weight, 0x82 2-weight, 0x83 4-weight, 0x84 8-weight, 0x80 / 0x40 none);
  meshes 0x30: u16 pass mask, u16 vertexCount, u32 group:12 | material:12 << 12 | lod:8 << 24, u8 b8 (0x01 static,
    0x09 / 0x11 / 0x21 / 0x29.. skinned), u8 draw order, u8 stride, u8 3 (triangle list), u32 vertexStart, u32 run
    byte offset, u32 vertex format, u32 indexStart, u32 indexCount, u32 (+0x20), u16 box count, u16 batch, u16 min
    index, u16 max index, u32 runtime pointer (garbage in files);
  boxes: u32 count, count x 0x90 (u32 joint (0xFF static), 12 bytes, f32[4] sphere, f32[4] AABB min, f32[4] max,
    f32[16] OBB matrix, f32[4] OBB half extents), each mesh owns `box count` in mesh order;
  vertices: runs (one stride each); a mesh's vertex k is at vertexOffset + run offset + k * stride;
  indices: u16 triangle lists, relative to the run.
"""
import math, struct, zlib

try:
    from . import layouts
except ImportError:
    import layouts

MESH = struct.Struct("<HHIBBBBIIIIIIHHHHI")
MESH_FIELDS = ("mask", "vcount", "packed", "b8", "order", "stride", "prim", "vstart", "voff", "vfmt",
               "istart", "icount", "ibase", "nbox", "batch", "imin", "imax", "ptr")
HDR = struct.Struct("<HHHHIIIIIIIIIIIII")
IDENT = [1.0, 0, 0, 0, 0, 1.0, 0, 0, 0, 0, 1.0, 0, 0, 0, 0, 1.0]


# ------------------------------------------------------------------ small matrix helpers (row vectors, row-major)
def mat_mul(a, b):
    return [sum(a[r * 4 + k] * b[k * 4 + c] for k in range(4)) for r in range(4) for c in range(4)]


def mat_inv(m):
    """General 4x4 inverse (Gauss-Jordan)."""
    a = [list(m[r * 4:r * 4 + 4]) + [1.0 if c == r else 0.0 for c in range(4)] for r in range(4)]
    for c in range(4):
        p = max(range(c, 4), key=lambda r: abs(a[r][c]))
        if abs(a[p][c]) < 1e-12:
            raise ValueError("singular matrix")
        a[c], a[p] = a[p], a[c]
        f = a[c][c]
        a[c] = [x / f for x in a[c]]
        for r in range(4):
            if r != c and a[r][c]:
                g = a[r][c]
                a[r] = [x - g * y for x, y in zip(a[r], a[c])]
    return [a[r][4 + c] for r in range(4) for c in range(4)]


def xform(p, m):
    return tuple(p[0] * m[c] + p[1] * m[4 + c] + p[2] * m[8 + c] + m[12 + c] for c in range(3))


def f32(x):
    return struct.unpack("<f", struct.pack("<f", x))[0]


# ------------------------------------------------------------------ records
class Bone:
    __slots__ = ("id", "parent", "mirror", "b3", "furthest", "length", "offset", "local", "inv")

    def __init__(self, id, parent=-1, mirror=-1, local=None, inv=None, b3=0, furthest=0.0, length=None, offset=None):
        self.id, self.parent, self.mirror, self.b3 = id, parent, mirror, b3
        self.local = list(local) if local is not None else list(IDENT)
        self.inv = list(inv) if inv is not None else None
        self.furthest = furthest
        self.offset = tuple(offset) if offset is not None else tuple(self.local[12:15])
        self.length = length if length is not None else math.sqrt(sum(x * x for x in self.offset))


class Prim:
    """One mesh (primitive) decoded: canonical vertices (layouts.Layout.decode), their raw bytes, triangles with
    vertex numbers local to the primitive (0 = the mesh's vertexStart), the mesh record and its boxes."""

    def __init__(self):
        self.rec = {}
        self.verts = []
        self.raw = None
        self.tris = []
        self.boxes = None        # stored 0x90 records (None = recompute)
        self.run = 0
        self.unchanged = False
        self.layout = None

    @property
    def group(self):
        return self.rec["packed"] & 0xFFF

    @property
    def material(self):
        return (self.rec["packed"] >> 12) & 0xFFF

    @property
    def lod(self):
        return (self.rec["packed"] >> 24) & 0xFF


class Model:
    def __init__(self, d=None):
        self.version = 0xC5
        self.bones, self.groups, self.textures, self.tex_raw, self.materials, self.meshes = [], [], [], [], [], []
        self.boxes = []          # per mesh: list of 0x90 records
        self.remap = bytes(b"\xff" * 256)
        self.vb, self.indices = b"", []
        self.sphere = (0.0,) * 4
        self.bmin = self.bmax = (0.0,) * 4
        self.lod = (1000, 3000, 0, 0)
        self.r3c = 0
        self.ntri = None
        self.data = d
        if d is not None:
            self.load(d)

    # -------------------------------------------------------------- raw read / write
    def load(self, d):
        if d[:4] != b"MOD\0":
            raise ValueError("not a MOD file")
        h = HDR.unpack_from(d, 4)
        (self.version, nbone, nmesh, nmat, nvert, nidx, ntri, vbsize, ntex, ngroup, o_bone, o_group, o_tex, o_mesh,
         o_vb, o_ib, self.r3c) = h
        if self.version != 0xC5:
            raise ValueError("MOD version 0x%X is not LP2's 0xC5" % self.version)
        self.sphere = struct.unpack_from("<4f", d, 0x40)
        self.bmin = struct.unpack_from("<4f", d, 0x50)
        self.bmax = struct.unpack_from("<4f", d, 0x60)
        self.lod = struct.unpack_from("<4I", d, 0x70)
        self.bones = []
        if nbone:
            for i in range(nbone):
                bid, par, mir, b3, fur, ln, ox, oy, oz = struct.unpack_from("<BBBBff3f", d, o_bone + 24 * i)
                loc = struct.unpack_from("<16f", d, o_bone + 24 * nbone + 64 * i)
                inv = struct.unpack_from("<16f", d, o_bone + 88 * nbone + 64 * i)
                self.bones.append(Bone(bid, -1 if par == 255 else par, -1 if mir == 255 else mir, loc, inv, b3, fur,
                                       ln, (ox, oy, oz)))
            self.remap = d[o_bone + 152 * nbone:o_bone + 152 * nbone + 256]
        self.groups = [d[o_group + 32 * i:o_group + 32 * i + 32] for i in range(ngroup)]
        self.tex_raw = [d[o_tex + 64 * i:o_tex + 64 * i + 64] for i in range(ntex)]
        self.textures = [r.split(b"\0")[0].decode("latin1") for r in self.tex_raw]
        o_mat = o_tex + 64 * ntex
        self.materials = [list(struct.unpack_from("<40I", d, o_mat + 0xA0 * i)) for i in range(nmat)]
        self.meshes = [dict(zip(MESH_FIELDS, MESH.unpack_from(d, o_mesh + 0x30 * i))) for i in range(nmesh)]
        ob = o_mesh + 0x30 * nmesh
        nbox = struct.unpack_from("<I", d, ob)[0]
        allb = [d[ob + 4 + 0x90 * i:ob + 4 + 0x90 * (i + 1)] for i in range(nbox)]
        self.boxes, k = [], 0
        for m in self.meshes:
            self.boxes.append(allb[k:k + m["nbox"]])
            k += m["nbox"]
        self.extra_boxes = allb[k:]
        self.vb = d[o_vb:o_vb + vbsize]
        self.indices = list(struct.unpack_from("<%dH" % nidx, d, o_ib))
        self.tail = d[o_ib + 2 * nidx:]
        self.ntri = ntri          # not always indexCount / 3 (Capcom's tool counted more on some parts); kept
        self.hdr = dict(nvert=nvert, ntri=ntri, o_bone=o_bone, o_group=o_group, o_tex=o_tex, o_mesh=o_mesh,
                        o_vb=o_vb, o_ib=o_ib)
        return self

    def encode(self):
        """Write the model as stored (no recomputation)."""
        nb = len(self.bones)
        bones = b""
        if nb:
            info = b"".join(struct.pack("<BBBBff3f", b.id, 255 if b.parent < 0 else b.parent,
                                        255 if b.mirror < 0 else b.mirror, b.b3, b.furthest, b.length, *b.offset)
                            for b in self.bones)
            loc = b"".join(struct.pack("<16f", *b.local) for b in self.bones)
            inv = b"".join(struct.pack("<16f", *(b.inv or IDENT)) for b in self.bones)
            bones = info + loc + inv + bytes(self.remap)
        o_bone = 0x80 if nb else 0
        o_group = 0x80 + len(bones)
        o_tex = o_group + 32 * len(self.groups)
        o_mesh = o_tex + 64 * len(self.textures) + 0xA0 * len(self.materials)
        allb = [b for bl in self.boxes for b in bl] + list(getattr(self, "extra_boxes", []))
        o_vb = o_mesh + 0x30 * len(self.meshes) + 4 + 0x90 * len(allb)
        o_ib = o_vb + len(self.vb)
        nvert = sum(m["vcount"] for m in self.meshes)
        nidx = len(self.indices)
        out = bytearray(b"MOD\0")
        ntri = self.ntri if getattr(self, "ntri", None) is not None else nidx // 3
        out += HDR.pack(self.version, nb, len(self.meshes), len(self.materials), nvert, nidx, ntri, len(self.vb),
                        len(self.textures), len(self.groups), o_bone, o_group, o_tex, o_mesh, o_vb, o_ib, self.r3c)
        out += struct.pack("<4f", *self.sphere) + struct.pack("<4f", *self.bmin) + struct.pack("<4f", *self.bmax)
        out += struct.pack("<4I", *self.lod)
        out += bones
        for g in self.groups:
            out += g
        for i, t in enumerate(self.textures):
            raw = self.tex_raw[i] if i < len(self.tex_raw) else None
            if raw and raw.split(b"\0")[0].decode("latin1") == t:
                out += raw
            else:
                b = t.encode("latin1")
                if len(b) >= 64:
                    raise ValueError("texture path longer than 63 characters: %s" % t)
                out += b.ljust(64, b"\0")
        for m in self.materials:
            out += struct.pack("<40I", *m)
        for m in self.meshes:
            out += MESH.pack(*[m[k] for k in MESH_FIELDS])
        out += struct.pack("<I", len(allb))
        for b in allb:
            out += b
        out += self.vb
        out += struct.pack("<%dH" % nidx, *self.indices)
        out += getattr(self, "tail", b"")
        return bytes(out)

    # -------------------------------------------------------------- skeleton helpers
    def world(self, i):
        b = self.bones[i]
        return b.local if b.parent < 0 else mat_mul(b.local, self.world(b.parent))

    def worlds(self):
        out = []
        for b in self.bones:
            out.append(b.local if b.parent < 0 else mat_mul(b.local, out[b.parent]))
        return out

    def quant(self):
        """(qmin, S) of the s16 positions, from bone 0's inverse bind (S x inverse(world0) => row 3 = qmin - world0
        when world0 has no rotation; in general deq = inv0^-1... solved through world0)."""
        if not self.bones or not self.bones[0].inv:
            return tuple(self.bmin[:3]), max(max(b - a for a, b in zip(self.bmin[:3], self.bmax[:3])), 1e-6)
        deq = mat_mul(self.bones[0].inv, self.world(0))
        return (deq[12], deq[13], deq[14]), deq[0]

    def material_skinning(self, mi):
        return self.materials[mi][1] & 0xFF if mi < len(self.materials) else 0

    # -------------------------------------------------------------- decode
    def runs(self):
        offs = sorted({m["voff"] for m in self.meshes})
        return {o: i for i, o in enumerate(offs)}

    def primitives(self, decode=True):
        qmin, S = self.quant()
        runs = self.runs()
        out = []
        for n, m in enumerate(self.meshes):
            p = Prim()
            p.rec = dict(m)
            p.index = n
            p.boxes = list(self.boxes[n])
            p.run = runs[m["voff"]]
            # +0x20 = base vertex inside the run (D3D BaseVertexLocation): runs over 65,536 vertices restart their
            # u16 numbering there (senkan_hontai, vsf0: a second segment at 65,400)
            st, base = m["stride"], m["voff"] + m["stride"] * (m["ibase"] + m["vstart"])
            p.raw = [self.vb[base + st * k:base + st * (k + 1)] for k in range(m["vcount"])]
            idx = self.indices[m["istart"]:m["istart"] + m["icount"]]
            vs = m["vstart"]
            p.tris = [(idx[i] - vs, idx[i + 1] - vs, idx[i + 2] - vs) for i in range(0, len(idx) - 2, 3)]
            try:
                p.layout = layouts.layout(m["vfmt"])
            except KeyError:
                p.layout = None
            if decode and p.layout:
                p.verts = [p.layout.decode(r, qmin, S) for r in p.raw]
            out.append(p)
        return out


# ------------------------------------------------------------------ bounds
def aabb(P):
    mn = tuple(min(p[a] for p in P) for a in range(3))
    mx = tuple(max(p[a] for p in P) for a in range(3))
    return mn, mx


def sphere_of(P):
    mn, mx = aabb(P)
    c = tuple((a + b) / 2 for a, b in zip(mn, mx))
    return c + (max(math.dist(p, c) for p in P),)


def box_record(P, joint):
    """0x90 box: joint, sphere (AABB centre, farthest point), AABB, axis-aligned OBB (Capcom's tool fits a rotated
    one; an axis-aligned box is a valid, slightly looser fit)."""
    mn, mx = aabb(P)
    sph = sphere_of(P)
    c = sph[:3]
    ext = tuple((b - a) / 2 for a, b in zip(mn, mx))
    out = struct.pack("<I12x", joint) + struct.pack("<4f", *sph) + struct.pack("<4f", *(mn + (0.0,)))
    out += struct.pack("<4f", *(mx + (0.0,)))
    out += struct.pack("<16f", 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, c[0], c[1], c[2], 1)
    out += struct.pack("<4f", *(ext + (0.0,)))
    return out


# ------------------------------------------------------------------ build
B8_FOR = {"1wt": 0x09, "2wt": 0x11, "4wt": 0x21, "8wt": 0x31}


def default_b8(lay):
    if not lay.skinned:
        return 0x01
    for k, v in B8_FOR.items():
        if lay.name.endswith(k):
            return v
    return 0x21


def build(model, prims, qmode="keep"):
    """Rebuild a MOD from `model` (bones, groups, textures, materials, header extras) and primitives.

    Each prim: rec (mask, packed, b8, order, vfmt, ibase, batch, ptr, prim), layout, verts (canonical), raw (hints or
    None), tris (local), run, boxes (stored records or []), unchanged (True = keep its stored boxes).
    qmode "keep": keep the model's quantisation (qmin / S) if every position fits, else refit to the new AABB."""
    skinned_any = any(p.layout.pos[1] == 5 for p in prims)
    allp = [v["pos"] for p in prims for v in p.verts]
    if not allp:
        raise ValueError("nothing to export (no vertices)")
    mn, mx = aabb(allp)
    old_q = model.quant() if model.bones and model.bones[0].inv else None
    qmin, S = old_q if old_q else (mn, max(max(b - a for a, b in zip(mn, mx)), 1.0))
    eps = 1e-3 + 4e-6 * (S + max(abs(x) for x in qmin))   # float32 in Blender: a few ulps of big models
    if skinned_any and (not old_q or qmode != "keep" or any(mn[a] < qmin[a] - eps or mx[a] > qmin[a] + S + eps
                                                             for a in range(3))):
        qmin, S = mn, max(max(b - a for a, b in zip(mn, mx)), 1.0)
        requant = True
    else:
        requant = False
    # vertex runs
    runs = {}
    for p in prims:
        runs.setdefault(p.run, []).append(p)
    order = sorted(runs)
    vb = bytearray()
    voff = {}
    first = {}
    for r in order:
        voff[r] = len(vb)
        k = 0
        seg = 0          # base vertex of the current u16 segment (mesh +0x20)
        strides = {p.layout.stride for p in runs[r]}
        if len(strides) != 1:
            raise ValueError("vertex run %d mixes strides %s" % (r, sorted(strides)))
        for p in runs[r]:
            if len(p.verts) > 0x10000:
                raise ValueError("one mesh has %d vertices (u16 indices allow 65536): split it" % len(p.verts))
            if k - seg + len(p.verts) > 0x10000:
                seg = k
            first[id(p)] = (k - seg, seg)
            hints = p.raw if (p.raw is not None and not requant) else None
            for i, v in enumerate(p.verts):
                raw = hints[i] if hints and i < len(hints) and hints[i] is not None else None
                vb += p.layout.encode(v, raw, qmin, S)
            k += len(p.verts)
    # meshes, indices, boxes
    out = Model()
    out.version, out.lod, out.r3c = model.version, model.lod, model.r3c
    out.textures, out.tex_raw, out.materials = list(model.textures), list(model.tex_raw), [list(m) for m in model.materials]
    out.vb = bytes(vb)
    worlds = model.worlds() if model.bones else []
    changed_any = requant
    out.meshes, out.boxes, out.indices = [], [], []
    pts_by_group = {}
    furthest = {}
    for p in prims:   # mesh order = prims order
        f, seg = first[id(p)]
        n = len(p.verts)
        idx = [f + a for t in p.tris for a in t]
        rec = dict(p.rec)
        lay = p.layout
        rec.update(vcount=n, stride=lay.stride, vstart=f, voff=voff[p.run], ibase=seg, istart=len(out.indices),
                   icount=len(idx),
                   imin=min(idx) if idx else f, imax=max(idx) if idx else f, prim=rec.get("prim", 3) or 3)
        if (rec.get("vfmt", 0) >> 12) != (lay.full >> 12):
            rec["vfmt"] = lay.full
        out.indices += idx
        P = [v["pos"] for v in p.verts]
        keep_boxes = p.unchanged and p.boxes is not None and not requant   # some meshes have 0 boxes
        if keep_boxes:
            boxes = list(p.boxes)
        else:
            changed_any = True
            boxes = []
            if lay.skinned and worlds:
                perj = {}
                for v in p.verts:
                    for j, w in v.get("skin", []):
                        if w >= 0.5 / 255 and j < len(worlds):
                            perj.setdefault(j, []).append(v["pos"])
                for j in sorted(perj):
                    W = worlds[j][12:15]
                    boxes.append(box_record([tuple(q[a] - W[a] for a in range(3)) for q in perj[j]], j))
            if not boxes and P:
                boxes = [box_record(P, 0xFF)]
        for v in p.verts:
            for j, w in v.get("skin", []):
                if w >= 0.5 / 255 and j < len(worlds):
                    furthest[j] = max(furthest.get(j, 0.0), math.dist(v["pos"], worlds[j][12:15]))
        rec["nbox"] = len(boxes)
        out.meshes.append(rec)
        out.boxes.append(boxes)
        pts_by_group.setdefault(p.group, []).extend(P)
    # bones
    out.bones = []
    for i, b in enumerate(model.bones):
        nb = Bone(b.id, b.parent, b.mirror, b.local, b.inv, b.b3, b.furthest, b.length, b.offset)
        if requant or nb.inv is None:
            deq = [S, 0, 0, 0, 0, S, 0, 0, 0, 0, S, 0, qmin[0], qmin[1], qmin[2], 1]
            nb.inv = mat_mul(deq, mat_inv(worlds[i]))
        if changed_any:
            nb.furthest = furthest.get(i, 0.0)
        out.bones.append(nb)
    if model.bones:
        # keep the stored id -> index table: Capcom's leaves some bones out (vs41: 0xFF where a bone has that ID)
        if len(model.remap) == 256 and (model.data or bytes(model.remap) != b"\xff" * 256):
            out.remap = bytes(model.remap)
        else:
            rm = bytearray(b"\xff" * 256)
            for i, b in enumerate(model.bones):
                rm[b.id] = i
            out.remap = bytes(rm)
    # groups: keep stored records; recompute the sphere of groups whose meshes changed
    gids = []
    for g in model.groups:
        gids.append(struct.unpack_from("<I", g, 0)[0])
    out.groups = []
    for g in model.groups:
        gid = struct.unpack_from("<I", g, 0)[0]
        if changed_any and gid in pts_by_group:
            g = g[:16] + struct.pack("<4f", *sphere_of(pts_by_group[gid]))
        out.groups.append(g)
    for gid in sorted(set(pts_by_group) - set(gids)):
        out.groups.append(struct.pack("<4I", gid, 0, 0, 0) + struct.pack("<4f", *sphere_of(pts_by_group[gid])))
    # header bounds
    if changed_any or not model.data:
        out.bmin, out.bmax, out.sphere = mn + (0.0,), mx + (0.0,), sphere_of(allp)
    else:
        out.bmin, out.bmax, out.sphere = model.bmin, model.bmax, model.sphere
    out.ntri = getattr(model, "ntri", None) if not changed_any and len(out.indices) == len(model.indices) else None
    out.extra_boxes = list(getattr(model, "extra_boxes", [])) if not changed_any else []
    out.tail = getattr(model, "tail", b"") if not changed_any else b""
    return out.encode()


def crc_tris(tris):
    return zlib.crc32(struct.pack("<%dI" % (3 * len(tris)), *[a for t in tris for a in t])) & 0xFFFFFFFF
