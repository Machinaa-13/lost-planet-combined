"""LP1 rModel (MOD v0x99) -> LP2 rModel (MOD v0xC5), static scenery only. Python 3 stdlib only.

  python lp1_mod.py selftest <LP2 .mod / dir / _scr.arc> ...   round-trip LP2 models (decode -> encode -> compare)
  python lp1_mod.py dump <LP2 .mod>                            print header / materials / meshes
  python lp1_mod.py convert <LP1 .mod> <out.mod> [--prefix lpc\\] [--mesh N,M,...]

LP2 MOD v0xC5 layout (worked out from aArea_1_08_scr / aArea_1_01_scr; loader LP2DX11.exe 0x00545F20, decomp read
by track B, notes\\lp1-map-test-job05-B.md has the full tables):

  header 0x80
    +00 'MOD\\0'  +04 u16 version 0xC5  +06 u16 boneCount  +08 u16 meshCount  +0A u16 materialCount
    +0C u32 vertexCount (sum of mesh vertex counts)  +10 u32 indexCount  +14 u32 triangleCount (= indexCount / 3)
    +18 u32 vertexBufferSize  +1C u32 textureCount  +20 u32 groupCount  +24 u32 boneOffset (0 for scenery)
    +28 u32 groupOffset (0x80)  +2C u32 textureOffset  +30 u32 meshOffset  +34 u32 vertexOffset  +38 u32 indexOffset
    +3C u32 0  +40 f32[4] bounding sphere (AABB centre, radius = farthest vertex)  +50 f32[4] AABB min  +60 f32[4] max
    +70 u32[4] 1000, 3000, 0, 0 (LOD distances)
  groups      0x20 each: u32 id, u32 0, u32 0xCDCDCDCD x2 (uninitialised in the tool), f32[4] sphere
  textures    char[64] each (resource path, no extension), 1-based in materials
  materials   0xA0 each, right after the textures:
    +00 u32 render flags (0x80000043 opaque, 0x80004083 / 0x80000083 blended, 0x80000103 alpha test)
    +04 u32 shader feature bits (nibbles: 0x4000 normal map, 0x400 spec mask, 0x40000 lightmap, 0x400000 alpha-mask
            layer, 0x100000 vertex colour; same family as LP1's)
    +0C..+2C texture slots 0-8 (1-based index, 0 = none): 0 base _BM, 1 normal _NM, 2 mask _MM, 3 lightmap _LM,
            4 (unused in LP2; LP1's _SM), 5 alpha mask _AM, 6 cube _CM, 7, 8.  +74 +78 +7C +98 +9C are texture
            slots too (the loader resolves them; always 0 in the samples).
    +30 f32 1.0   +34/+38/+3C runtime fields (pointer garbage in the files)   +40.. shader constants
            (+48 specular power 16, +50..+58 albedo scale rgb, ...)
  meshes      0x30 each:
    +00 u16 pass mask (0xFDF7 / 0xFCF3 / 0xFFFF; bit 0 = skinned, cleared for some formats)
    +02 u16 vertexCount  +04 u32 group:12 | material:12 << 12 | lod:8 << 24 (0xFF = all)
    +08 u8 1  +09 u8 draw order (0 opaque; 1..n blended)  +0A u8 stride  +0B u8 3 (triangle list)
    +0C u32 first vertex (index of the mesh's first vertex in its stride run)  +10 u32 byte offset of the run
    +14 u32 vertex format (top 20 bits = layout name hash; the loader looks it up in sShader2's global layout table
            and rewrites the low 12 bits with the table index, so the stored low bits don't matter)
    +18 u32 first index  +1C u32 index count  +20 u32 0  +24 u16 bbox count (1)  +26 u16 batch id (recomputed)
    +28 u16 min index  +2A u16 max index  +2C u32 (runtime: pointer to the mesh's bbox, garbage in files)
  bboxes      u32 count, then count x 0x90: u32 0xFF (joint), 12 bytes 0, f32[4] sphere, f32[4] AABB min, f32[4] max,
              f32[16] OBB matrix (row-major, translation in row 3), f32[4] OBB half extents
  vertices    runs of one stride each; a vertex is at vertexOffset + run offset + index * stride
  indices     u16 triangle lists, values relative to the run (= absolute vertex numbers in the run)

Vertex formats (stride; pos is f32x3 everywhere; N/T = u8x4 biased (b-127)/127, w 255; uv = f16x2; C = u8x4):
  0x207D6030 24 P N uv C          unlit / sky (00140080)
  0x49B4F022 28 P N T uv C        vertex-colour lit scenery (00144480)
  0xB86DE023 28 P N T uv lmuv     lightmapped scenery (00044440)   <- LP1 stage meshes
  0x1255302B 32 P N T uv uv2 lmuv lightmapped + alpha-mask layer (00444440)  <- LP1 _AM meshes
  0x9399C02C 32 P N T uv uv2 C    vertex-colour + alpha-mask layer (00544480)
  0xD1A47031 24 P N uv lmuv       distant scenery (enkei)
  0xA7D7D02F 20 P N uv            shadow-caster mesh
  0xA14E0035 28 P N uv uv2? C     (rare; a101 only)
"""
import collections, math, os, struct, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import lpcio
import mtlib, lp1_geo

VF_UNLIT = 0x207D6030
VF_VCOL = 0x49B4F022
VF_LM = 0xB86DE023
VF_LM_AM = 0x1255302B
STRIDES = {0x207D6030: 24, 0x49B4F022: 28, 0xB86DE023: 28, 0x1255302B: 32, 0x9399C02C: 32, 0xD1A47031: 24,
           0xA7D7D02F: 20, 0xA14E0035: 28}

_MESH = struct.Struct("<HHIBBBBIIIIIIHHHHI")   # 0x30
assert _MESH.size == 0x30


# ------------------------------------------------------------------ LP2 MOD v0xC5 reader / writer
class Lp2Model:
    MESH_FIELDS = ("mask", "vcount", "packed", "b8", "order", "stride", "prim", "vstart", "voff", "vfmt",
                   "istart", "icount", "ibase", "nbox", "batch", "imin", "imax", "ptr")

    def __init__(self, d=None):
        self.version = 0xC5
        self.groups, self.textures, self.materials, self.meshes, self.boxes = [], [], [], [], []
        self.vb, self.indices = b"", []
        self.sphere = (0.0,) * 4
        self.bmin = self.bmax = (0.0,) * 4
        self.lod = (1000, 3000, 0, 0)
        self.hdr = {}
        if d is not None:
            self.load(d)

    def load(self, d):
        if d[:4] != b"MOD\0":
            raise ValueError("not a MOD")
        (self.version, nbone, nmesh, nmat, nvert, nidx, ntri, vbsize, ntex, ngroup, o_bone, o_group, o_tex, o_mesh,
         o_vb, o_ib, r3c) = struct.unpack_from("<HHHHIIIIIIIIIIIII", d, 4)
        if self.version != 0xC5:
            raise ValueError("MOD version %x is not LP2's 0xC5" % self.version)
        if nbone:
            raise ValueError("skinned model (%d joints): not supported (scenery only)" % nbone)
        self.hdr = dict(nvert=nvert, nidx=nidx, ntri=ntri, vbsize=vbsize, o_bone=o_bone, o_group=o_group, o_tex=o_tex,
                        o_mesh=o_mesh, o_vb=o_vb, o_ib=o_ib, r3c=r3c, size=len(d))
        self.sphere = struct.unpack_from("<4f", d, 0x40)
        self.bmin = struct.unpack_from("<4f", d, 0x50)
        self.bmax = struct.unpack_from("<4f", d, 0x60)
        self.lod = struct.unpack_from("<4I", d, 0x70)
        self.groups = [d[o_group + 32 * i:o_group + 32 * i + 32] for i in range(ngroup)]
        self.textures = [d[o_tex + 64 * i:o_tex + 64 * i + 64].split(b"\0")[0].decode("latin1") for i in range(ntex)]
        self.tex_raw = [d[o_tex + 64 * i:o_tex + 64 * i + 64] for i in range(ntex)]
        o_mat = o_tex + 64 * ntex
        self.materials = [list(struct.unpack_from("<40I", d, o_mat + 0xA0 * i)) for i in range(nmat)]
        self.meshes = [dict(zip(self.MESH_FIELDS, _MESH.unpack_from(d, o_mesh + 0x30 * i))) for i in range(nmesh)]
        ob = o_mesh + 0x30 * nmesh
        nbox = struct.unpack_from("<I", d, ob)[0]
        self.boxes = [d[ob + 4 + 0x90 * i:ob + 4 + 0x90 * (i + 1)] for i in range(nbox)]
        self.vb = d[o_vb:o_vb + vbsize]
        self.indices = list(struct.unpack_from("<%dH" % nidx, d, o_ib))
        return self

    def encode(self):
        ngroup, ntex, nmat, nmesh = len(self.groups), len(self.textures), len(self.materials), len(self.meshes)
        o_group = 0x80
        o_tex = o_group + 32 * ngroup
        o_mesh = o_tex + 64 * ntex + 0xA0 * nmat
        o_vb = o_mesh + 0x30 * nmesh + 4 + 0x90 * len(self.boxes)
        o_ib = o_vb + len(self.vb)
        nvert = sum(m["vcount"] for m in self.meshes)
        nidx = len(self.indices)
        out = bytearray(b"MOD\0")
        out += struct.pack("<HHHHIIIIIIIIIIIII", self.version, 0, nmesh, nmat, nvert, nidx, nidx // 3, len(self.vb),
                           ntex, ngroup, 0, o_group, o_tex, o_mesh, o_vb, o_ib, 0)
        out += struct.pack("<4f", *self.sphere) + struct.pack("<4f", *self.bmin) + struct.pack("<4f", *self.bmax)
        out += struct.pack("<4I", *self.lod)
        assert len(out) == 0x80
        for g in self.groups:
            out += g
        for i, t in enumerate(self.textures):
            raw = getattr(self, "tex_raw", None)
            if raw and i < len(raw) and raw[i].split(b"\0")[0].decode("latin1") == t:
                out += raw[i]          # keep the tool's bytes after the terminator (round-trip)
            else:
                b = t.encode("latin1")
                assert len(b) < 64, t
                out += b.ljust(64, b"\0")
        for m in self.materials:
            out += struct.pack("<40I", *m)
        for m in self.meshes:
            out += _MESH.pack(*[m[k] for k in self.MESH_FIELDS])
        out += struct.pack("<I", len(self.boxes))
        for b in self.boxes:
            assert len(b) == 0x90
            out += b
        out += self.vb
        out += struct.pack("<%dH" % nidx, *self.indices)
        return bytes(out)

    # -- derived data, recomputed the way the tool does (used by the self-test and the converter)
    def mesh_positions(self, m):
        idx = self.indices[m["istart"]:m["istart"] + m["icount"]]
        used = sorted(set(idx))
        base = m["voff"]
        return used, [struct.unpack_from("<3f", self.vb, base + m["stride"] * k) for k in used]

    def check(self):
        """Compare stored counts / ranges / bounds with values recomputed from the geometry. Returns a list of
        differences (empty = everything the converter generates matches what Capcom's tool wrote)."""
        diffs = []
        h = self.hdr
        if h.get("nvert") != sum(m["vcount"] for m in self.meshes):
            diffs.append("header vertexCount %d != sum %d" % (h.get("nvert"), sum(m["vcount"] for m in self.meshes)))
        if h.get("ntri") != len(self.indices) // 3:
            diffs.append("header triangleCount %d != indices/3" % h.get("ntri"))
        if len(self.boxes) != sum(m["nbox"] for m in self.meshes):
            diffs.append("bbox count %d != sum of mesh nbox" % len(self.boxes))
        run_end = {}
        allp = []
        bi = 0
        for n, m in enumerate(self.meshes):
            used, P = self.mesh_positions(m)
            allp += P
            if (m["imin"], m["imax"]) != (used[0], used[-1]):
                diffs.append("mesh %d min/max %d/%d != used %d/%d" % (n, m["imin"], m["imax"], used[0], used[-1]))
            if m["vstart"] != used[0] or m["vcount"] != used[-1] - used[0] + 1:
                diffs.append("mesh %d vstart/vcount %d/%d vs used %d..%d" % (n, m["vstart"], m["vcount"], used[0], used[-1]))
            if STRIDES.get(m["vfmt"]) not in (None, m["stride"]):
                diffs.append("mesh %d format %08x stride %d" % (n, m["vfmt"], m["stride"]))
            run_end[m["voff"]] = max(run_end.get(m["voff"], 0), m["voff"] + m["stride"] * (m["vstart"] + m["vcount"]))
            box = self.boxes[bi]
            bi += m["nbox"]
            want = bounds_record(P)
            sw = struct.unpack_from("<12f", box, 0x10)
            gw = struct.unpack_from("<12f", want, 0x10)
            if any(abs(a - b) > 1e-3 * max(1.0, abs(a)) for a, b in zip(sw, gw)):
                diffs.append("mesh %d bbox sphere/AABB differ: stored %s calc %s" % (n, [round(x, 2) for x in sw[:8]], [round(x, 2) for x in gw[:8]]))
        # runs are packed back to back
        offs = sorted(run_end)
        for a, b in zip(offs, offs[1:]):
            if run_end[a] != b:
                diffs.append("vertex run at %x ends at %x, next starts at %x" % (a, run_end[a], b))
        if offs and run_end[offs[-1]] != len(self.vb):
            diffs.append("last vertex run ends at %x, buffer is %x" % (run_end[offs[-1]], len(self.vb)))
        mn, mx, sph = model_bounds(allp)
        if any(abs(a - b) > 1e-3 * max(1.0, abs(a)) for a, b in zip(self.bmin[:3] + self.bmax[:3], mn + mx)):
            diffs.append("model AABB stored %s calc %s" % ([round(x) for x in self.bmin[:3] + self.bmax[:3]], [round(x) for x in mn + mx]))
        if any(abs(a - b) > 1e-3 * max(1.0, abs(a)) for a, b in zip(self.sphere, sph)):
            diffs.append("model sphere stored %s calc %s" % ([round(x, 1) for x in self.sphere], [round(x, 1) for x in sph]))
        return diffs


def model_bounds(P):
    mn = tuple(min(p[a] for p in P) for a in range(3))
    mx = tuple(max(p[a] for p in P) for a in range(3))
    c = tuple((a + b) / 2 for a, b in zip(mn, mx))
    r = max(math.dist(p, c) for p in P)
    return mn, mx, c + (r,)


def bounds_record(P):
    """0x90-byte per-mesh bounds: joint 0xFF, sphere (AABB centre + farthest vertex), AABB, and an axis-aligned OBB
    (identity rotation, AABB centre, half extents). Capcom's tool fits a rotated OBB; an axis-aligned one is a valid,
    slightly looser box (the sphere and AABB match the tool exactly)."""
    return bounds_record_from(model_bounds(P))


def bounds_record_from(bounds):
    """bounds_record from model_bounds' (mn, mx, sphere) (FastConv: callers with numpy bounds)"""
    mn, mx, sph = bounds
    c = sph[:3]
    ext = tuple((b - a) / 2 for a, b in zip(mn, mx))
    out = struct.pack("<I12x", 0xFF) + struct.pack("<4f", *sph) + struct.pack("<4f", *(mn + (0.0,)))
    out += struct.pack("<4f", *(mx + (0.0,)))
    out += struct.pack("<16f", 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, c[0], c[1], c[2], 1)
    out += struct.pack("<4f", *(ext + (0.0,)))
    assert len(out) == 0x90
    return out


def tri_winding_score(P, N, tris):
    """Fraction of triangles whose face normal (by winding) points the same way as the vertex normals."""
    good = tot = 0
    for a, b, c in tris:
        pa, pb, pc = P[a], P[b], P[c]
        u = [pb[i] - pa[i] for i in range(3)]
        v = [pc[i] - pa[i] for i in range(3)]
        f = (u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0])
        n = [N[a][i] + N[b][i] + N[c][i] for i in range(3)]
        dot = sum(f[i] * n[i] for i in range(3))
        if abs(dot) > 1e-6:
            tot += 1
            good += dot > 0
    return good / max(1, tot)


def lp2_winding(model, mesh):
    m = mesh
    idx = model.indices[m["istart"]:m["istart"] + m["icount"]]
    P, N = {}, {}
    for k in set(idx):
        o = m["voff"] + m["stride"] * k
        P[k] = struct.unpack_from("<3f", model.vb, o)
        N[k] = [(b - 127) / 127 for b in model.vb[o + 12:o + 15]]
    return tri_winding_score(P, N, [tuple(idx[i:i + 3]) for i in range(0, len(idx) - 2, 3)])


# ------------------------------------------------------------------ LP1 -> LP2 conversion
# LP2 template materials (from scr\Area6\a601\a601_00, which the borrowed 1-08 area loads), texture slots cleared.
# Only (flags, feature bits, vertex format) combinations that LP2's own scenery uses are emitted.
# words +0x30..+0x9C of a601_00 material 0 (identical in material 2), verbatim:
_TPL_TAIL = [0x3F800000, 0x7751AEC4, 0x04170000, 0x30203EF0, 0, 0, 0x41800000, 0x3F4CCCCD, 0x3F99999A, 0x3F99999A,
             0x3F99999A, 0, 0x3F000000, 0x41200000, 0, 0x3F000000, 0x3F800000, 0, 0, 0, 0x3D23D70A, 0x3D23D70A,
             0, 0x3E4CCCCD, 0, 8, 0, 0]
assert len(_TPL_TAIL) == 28
# a601_03 material 9 (alpha test, _NUKI texture) and a601_01 material 0 (sky dome), words +0x30..+0x9C verbatim:
_TPL_TAIL_TEST = [0x3F800000, 0x0000005C, 0x7752C098, 0x30FE8D10, 0, 0, 0x41800000, 0x3F800000, 0x3F99999A,
                  0x3F99999A, 0x3F99999A, 0, 0x3F000000, 0x41200000, 0, 0x3F000000, 0x3F800000, 0, 0, 0, 0x3D23D70A,
                  0x3D23D70A, 0, 0x3E4CCCCD, 0, 8, 0, 0]
_TPL_TAIL_UNLIT = [0x3F800000, 0x7751AEC4, 0x04170000, 0x30206E38, 0, 0, 0x41800000, 0x3F800000, 0x3F800000,
                   0x3F800000, 0x3F800000, 0, 0x3F000000, 0x41200000, 0, 0x3F000000, 0x3F800000, 0, 0, 0, 0x3D23D70A,
                   0x3D23D70A, 0, 0x3E4CCCCD, 0, 8, 0, 0]
TEMPLATES = {
    # name: (render flags, feature bits, vertex format, stride, shader-constant tail)
    "lightmap": (0x80000043, 0x00044440, VF_LM, 28, _TPL_TAIL),          # a601_00 mat0/mat1: BM NM MM LM CM
    "lightmap_am": (0x80004083, 0x00444440, VF_LM_AM, 32, _TPL_TAIL),    # a601_00 mat2: BM NM MM LM AM CM, blended
    "lightmap_test": (0x80000103, 0x00044440, VF_LM, 28, _TPL_TAIL_TEST),  # a601_03 mat9: alpha test (job 06, s113)
    "unlit": (0x80000043, 0x00140080, VF_UNLIT, 24, _TPL_TAIL_UNLIT),    # a601_01 mat0: sky dome, BM only (job 06)
}
SLOT_BM, SLOT_NM, SLOT_MM, SLOT_LM, SLOT_SM, SLOT_AM, SLOT_CM = range(7)


def lp1_materials(m):
    """LP1 0xA0 materials: +00 flags (0x90000043 ...), +04 feature bits (0x00084440 ...), +18..+38 texture slots 0-8
    (same slot order as LP2: BM NM MM LM SM AM CM), +48.. shader constants (+50..+58 albedo scale)."""
    o = m.o_tex + 64 * m.ntex
    out = []
    for i in range(m.nmat):
        w = struct.unpack_from("<40I", m.d, o + 0xA0 * i)
        out.append(dict(flags=w[0], bits=w[1], slots=list(w[6:15]), albedo=w[20:23], raw=w))
    return out


def lp1_groups(m):
    out = []
    for i in range(m.ngroup):
        gid = struct.unpack_from("<I", m.d, m.o_group + 32 * i)[0]
        sph = struct.unpack_from("<4f", m.d, m.o_group + 32 * i + 16)
        out.append((gid, sph))
    return out


def _fix_tangent(n, t):
    """LP1 leaves tangents at ff ff ff ff on meshes without a normal map; give them one perpendicular to N."""
    if t[:3] != b"\xff\xff\xff":
        return t
    nx, ny, nz = [(b - 127) / 127 for b in n[:3]]
    ax = (0.0, 1.0, 0.0) if abs(ny) < 0.9 else (1.0, 0.0, 0.0)
    tx, ty, tz = ay_cross(ax, (nx, ny, nz))
    L = math.sqrt(tx * tx + ty * ty + tz * tz) or 1.0
    return bytes(max(0, min(254, round(c / L * 127 + 127))) for c in (tx, ty, tz)) + b"\xff"


def ay_cross(a, b):
    return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])


def lp2_vertex(v, fmt):
    """LP1 stage vertex (stride 32, format 4) -> LP2 vertex. LP1 layout: P f32x3, N u8x4, T u8x4, then three f16x2
    slots whose meaning depends on the material:
      normal-mapped materials (feature bit 0x4000): +20 uv, +24 uv2 (normal/mask/alpha-mask uv; equal to uv in s112),
                                                    +28 lightmap uv
      no normal map (s112 material 0):              +20 uv, +24 lightmap uv, +28 = ff ff ff ff
    (job 05 first build took +24 as the lightmap uv everywhere -> lightmaps sampled with the tiling base uv.)"""
    p, n, t, uv = v[0:12], v[12:16], v[16:20], v[20:24]
    if v[28:32] == b"\xff\xff\xff\xff":
        uv2, lm = uv, v[24:28]
    else:
        uv2, lm = v[24:28], v[28:32]
    t = _fix_tangent(n, t)
    if fmt == VF_LM:
        return p + n + t + uv + lm
    if fmt == VF_LM_AM:
        return p + n + t + uv + uv2 + lm     # LP2 0x1255302B: uv, uv2 (alpha-mask layer), lightmap uv
    if fmt == VF_UNLIT:
        return p + n + uv + bytes((0x7F, 0x7F, 0x7F, 0xFF))  # LP2 0x207D6030: P N uv C (LP2's sky domes carry 7f7f7fff)
    raise ValueError(fmt)


# Blend 2026-11-07 (Chris: rock on M0-2 snow cliffs drawn as hard-edged panels instead of LP1's soft rock/snow blend).
# LP1's alpha-mask layer materials (feature bit 0x400000 + _AM) take their opacity from the _AM's red channel sampled
# with a FOURTH uv that lives in LP1's second vertex stream (header +0x40 offset / +0x1C size: f16x2 per vertex; mesh
# +0x18 = the mesh's byte offset in it, the mesh +0x24 base vertex applies to it as well). LP1 shader10.arc
# XfMaterialStandard: VS 0xa42a0 o4.xy <- TEXCOORD3, PS 0x3d3340 `sample t4 (AdditionalMap) at v4.xy;
# o0.w = AM.r * v1.z` (v1.z = gXfBlendFactor). The _AM textures are gradient strips along v (s105-10_AM, K_AM-00,
# s101_AM-00) laid along the rock/snow seam by that uv.
# We used the +24 uv (= the tiling base uv in every M0-2 AM mesh), so the strip tiled across the rock: mostly opaque,
# hard straight cut edges. LP2's 0x1255302B uv2 is the same kind of separate mask uv (a601_00: uv2 != uv), so the
# stream-2 uv goes there. 259 of the 264 AM meshes of M1-2 carry it (s223 has none); the other 5 (s106_102, s121,
# no normal map) have a zero stream 2 and keep the old uv. False restores the old behaviour everywhere.
AM_UV_STREAM2 = True


def am_stream2_base(m, n, used):
    """Byte offset in m.d of LP1 mesh n's second-stream vertex 0 (index k is at +4k), or None when the mesh has no
    usable second stream (out of range, or all zero for the vertices it uses)."""
    if not m.vb2size or not used:
        return None
    o = (m.o_vb2 + struct.unpack_from("<I", m.d, m.o_mesh + 0x34 * n + 0x18)[0]
         + 4 * struct.unpack_from("<I", m.d, m.o_mesh + 0x34 * n + 0x24)[0])
    if o < m.o_vb2 or o + 4 * (max(used) + 1) > m.o_vb2 + m.vb2size:
        return None
    vals = [m.d[o + 4 * k:o + 4 * k + 4] for k in used]
    if all(v == b"\0\0\0\0" for v in vals):
        return None
    for v in vals:                                      # finite halves only (exp 0x1F = inf/nan)
        for h in struct.unpack("<2H", v):
            if (h >> 10) & 0x1F == 0x1F:
                return None
    return o


SLOT_NAMES = ["BM", "NM", "MM", "LM", "SM", "AM", "CM"]
RENDER_STATE_BITS = 0x0003F000
USE_LP1_LOD = False   # default for convert(lp1_lod=None); stage_mod turns it on per model (LP1_LOD_MODELS, Shell 2026-11-03)
TWO_SIDED_BIT = 0x00020000


def slot_tag(path):
    """Which slot a texture belongs in, by its name: 0 BM, 1 NM, 2 MM, 3 LM, 4 SM; None = no tag; -1 = placeholder."""
    n = path.split("\\")[-1].upper()
    if n == "NOICON":
        return -1
    for tag, slot in (("_LM", 3), ("_SM", 4), ("_NM", 1), ("-NM-", 1), ("_MM", 2), ("-MM-", 2), ("_BM", 0), ("-BM-", 0)):
        if tag in n:
            return slot
    if n.endswith("MM"):
        return 2
    return None


def fix_slots(names):
    """Job 06 (s104's black floor): some LP1 materials have their textures in the wrong slots (s104 uwamono8: shadow
    mask in the lightmap slot, lightmap in the shadow slot, base map in the mask slot; s621: normal and mask maps
    swapped; s105/s106: a mask map in the normal slot; s131: NOICON placeholders; s102_8: LM/SM swapped). LP2 reads
    slots by position, so the shadow mask (avg 41/255) became s104's lightmap. Slots 0-4 are re-sorted by the name tag
    (_BM _NM _MM _LM _SM); a texture with a different tag than its slot and no replacement leaves the slot empty (the
    neutral texture is used); untagged names stay where they are, and the base map is never emptied."""
    names = list(names)
    tags = {k: slot_tag(names[k]) for k in range(1, min(5, len(names))) if names[k]}
    out = list(names)
    for slot in range(1, min(5, len(names))):
        own = [names[k] for k in sorted(tags, key=lambda k: k != slot) if tags[k] == slot]
        if own:
            out[slot] = own[0]
        elif names[slot] and tags.get(slot) is not None and (tags[slot] != slot) and slot != 0:
            out[slot] = None
    return out


def material_kind(lm, names):
    """LP2 template for an LP1 material (job 06 rules):
    no lightmap and no lightmap bits (s211 sky, bits 0x00000080) -> unlit; alpha-mask layer -> lightmap_am (blended,
    also for LP1 alpha-test + _AM, which LP2's scenery never combines); alpha test (render flag 0x100) -> lightmap_test;
    everything else -> lightmap."""
    if not names[SLOT_LM] and not (lm["bits"] & 0x000F0000):
        return "unlit"
    if (lm["bits"] & 0x00400000) and names[SLOT_AM]:
        return "lightmap_am"
    if lm["flags"] & 0x100:
        return "lightmap_test"
    return "lightmap"


SKY_EXTENT = 300000.0


def lp1_sky_materials(m, mats1):
    """Job 06 (s102's zenith): LP1 also keeps sky domes inside ordinary scenery models (s102_2 'K_BM-05', s132_8,
    s141_1, s201, s204_1, s401_s2, s402_02, s621_05, s622): a lightmapped material with only a base map and a
    lightmap (feature bits 0x00040040), render flags without 0x00C00000 (set on all fogged scenery), on meshes at
    least SKY_EXTENT across. LP2's lightmap shader fogs them away and shades the pole (the dark disc at the zenith);
    they become unlit sky meshes like the uModelSky domes. Returns the set of such material indices."""
    big, small = set(), set()
    for n, me in enumerate(m.meshes):
        mt = mats1[me["material"]]
        if mt["bits"] != 0x00040040 or mt["flags"] & 0x00C00000:
            continue
        vbase = (m.o_vb + struct.unpack_from("<I", m.d, m.o_mesh + 0x34 * n + 0x14)[0]
                 + 32 * struct.unpack_from("<I", m.d, m.o_mesh + 0x34 * n + 0x24)[0])
        P = [struct.unpack_from("<3f", m.d, vbase + 32 * k) for k in range(me["vstart"], me["vstart"] + me["vcount"])]
        ext = max(max(p[i] for p in P) - min(p[i] for p in P) for i in range(3)) if P else 0
        (big if ext >= SKY_EXTENT else small).add(me["material"])
    return big - small


def convert(lp1_data, prefix="lpc\\", only_meshes=None, flat_nm=None, black_mm=None, black_cm=None, lp1_consts=False,
            lm_scale_mult=1.0, soft_alpha=None, white_lm=None, lp1_lod=None, am_uv_stream2=None,  # Blend 2026-11-07
            lm_gain_by_tex=None):   # Lumen13 2026-12-02: {LP1 lightmap basename (lower): extra material lightmap gain}
    """LP1 MOD v0x99 bytes -> (LP2 MOD v0xC5 bytes, report dict). Texture paths get `prefix` in front of LP1's paths
    (so they resolve to the converted loose .tex files). flat_nm / black_mm: paths of neutral textures used when an
    LP1 material has no normal / mask map but the LP2 template expects one.
    am_uv_stream2 (None = AM_UV_STREAM2): _AM layer uv from LP1's second vertex stream (Blend 2026-11-07)."""
    use_s2 = AM_UV_STREAM2 if am_uv_stream2 is None else am_uv_stream2   # Blend 2026-11-07
    m = lp1_geo.Lp1Model(lp1_data)
    if m.bones:
        raise ValueError("skinned LP1 model: not supported yet")
    mats1 = lp1_materials(m)
    out = Lp2Model()
    rep = dict(meshes=[], materials=[], dropped=collections.Counter(), warnings=[])
    tex_index = {}

    def tex(path):
        if path not in tex_index:
            out.textures.append(path)
            tex_index[path] = len(out.textures)
        return tex_index[path]

    # materials
    mat_tpl = []
    sky_mats = lp1_sky_materials(m, mats1)
    for i, lm in enumerate(mats1):
        s = lm["slots"]
        names = [m.textures[k - 1] if k else None for k in s]
        fixed = fix_slots(names)
        if fixed != names:
            rep["dropped"]["LP1 texture slots re-sorted by name (%s)" % ", ".join(
                "%s<-%s" % (SLOT_NAMES[k], (names[k] or "-").split("\\")[-1]) for k in range(5) if fixed[k] != names[k])] += 1
            names = fixed
        kind = "unlit" if i in sky_mats else material_kind(lm, names)
        # job 06 (s104's warehouse roof): LP1's flag-0x100 materials are blended, not alpha tested (XfMaterialStandard
        # has no discard). With a soft alpha (frosted glass, lava/neon glow, snow drifts) LP2's alpha test cut most of
        # it away; they become LP2's blended layer material with the base map's alpha as the layer mask.
        if kind == "lightmap_test" and soft_alpha and names[SLOT_BM] in soft_alpha:
            kind = "alpha_blend"
            rep["dropped"]["soft-alpha LP1 material (flag 0x100) -> blended layer, alpha as AM"] += 1
        if i in sky_mats:
            rep["dropped"]["LP1 sky dome inside a scenery model -> unlit sky (lightmap dropped)"] += 1
        flags, bits, vf, stride, tail = TEMPLATES["lightmap_am" if kind == "alpha_blend" else kind]
        # job 06 (s104's see-through snow slab): LP1's render-state bits 0x0003F000 are the same field LP2's scenery
        # uses (LP2 has 0x4000...0x3C000 in the same combinations); they were dropped before. 0x20000 is set on LP1's
        # one-sided snow sheets that are seen from behind (s104 uwamono8 mesh 18), so it reads as "no culling".
        flags = (flags & ~RENDER_STATE_BITS) | (lm["flags"] & RENDER_STATE_BITS)
        w = [flags, bits, 0] + [0] * 9 + list(tail)   # shader constants stay LP2's (tuned for its lighting)
        if kind != "unlit" and (lp1_consts or lm_scale_mult != 1.0):
            # job 06 (Lumen, notes\lp1-look.md §3): +0x50..+0x58 is LP1's gXfLightMapScale per material (mostly 1.0;
            # s104 1.35, s201 0.49-0.6, s132/s151 up to 4.96); the a601 tail has 1.2 for every material.
            sc = [struct.unpack("<f", struct.pack("<I", lm["raw"][20 + c]))[0] for c in range(3)] if lp1_consts else \
                [struct.unpack("<f", struct.pack("<I", w[20 + c]))[0] for c in range(3)]
            for c in range(3):
                w[20 + c] = struct.unpack("<I", struct.pack("<f", sc[c] * lm_scale_mult))[0]
        if kind != "unlit" and lm_gain_by_tex and names[SLOT_LM]:   # Lumen13 2026-12-02 (stage_mod.LAMP_LM_GAIN)
            g = lm_gain_by_tex.get(names[SLOT_LM].replace(chr(92), "/").split("/")[-1].lower())
            if g:
                for c in range(3):
                    w[20 + c] = struct.unpack("<I", struct.pack("<f", struct.unpack("<f", struct.pack("<I", w[20 + c]))[0] * g))[0]
                rep["dropped"]["lamp lightmap %s x%g (LAMP_LM_GAIN)" % (names[SLOT_LM].replace(chr(92), "/").split("/")[-1], g)] += 1
        if kind == "unlit":
            use = {SLOT_BM: names[SLOT_BM]}
        else:
            use = {SLOT_BM: names[SLOT_BM], SLOT_NM: names[SLOT_NM] or flat_nm, SLOT_MM: names[SLOT_MM] or black_mm,
                   SLOT_LM: names[SLOT_LM] or white_lm, SLOT_CM: names[SLOT_CM] or black_cm}
            if not names[SLOT_LM] and white_lm:
                # LP1 binds its NullWhite texture when a material has no lightmap (s104's roof glass)
                rep["dropped"]["no lightmap in LP1 -> white lightmap (LP1's NullWhite)"] += 1
            if not names[SLOT_CM] and black_cm:
                rep["dropped"]["no _CM in LP1: the borrowed area's cube map (ambient SH)"] += 1
        if kind == "lightmap_am":
            use[SLOT_AM] = names[SLOT_AM]
        if kind == "alpha_blend":
            use[SLOT_AM] = soft_alpha[names[SLOT_BM]]
        for slot, p in use.items():
            if p:
                w[3 + slot] = tex(p if p.startswith(prefix) or p in (flat_nm, black_mm, black_cm, white_lm) else prefix + p)
        if names[SLOT_SM]:
            rep["dropped"]["_SM texture (LP2 has no slot-4 user)"] += 1
        if len(names) > 8 and names[8]:
            rep["dropped"]["slot-8 texture (%s-style _OM; LP2 has no user)" % names[8].split("\\")[-1][:4]] += 1
        if not names[SLOT_LM] and kind != "unlit" and not white_lm:
            rep["warnings"].append("material %d has no lightmap; LP2 lightmap template used anyway" % i)
        if lm["flags"] & 0xFFFF != flags & 0xFFFF or lm["flags"] & 0x0FFC0000:
            rep["dropped"]["render flags %08x -> %08x" % (lm["flags"], flags)] += 1
        if lm["bits"] not in (bits, 0x00084440, 0x00484440, 0x00000080):
            rep["dropped"]["feature bits %08x -> %08x" % (lm["bits"], bits)] += 1
        out.materials.append(w)
        mat_tpl.append((kind, vf, stride))   # alpha_blend: lightmap_am's format
        rep["materials"].append(dict(lp1=i, kind=kind, lp1_flags="%08x/%08x" % (lm["flags"], lm["bits"]),
                                     textures=[n for n in names if n]))

    # groups
    for gid, sph in lp1_groups(m):
        out.groups.append(struct.pack("<IIII4f", gid, 0, 0xCDCDCDCD, 0xCDCDCDCD, *sph))

    # meshes: one vertex run per LP2 format; each mesh gets its own compact vertex range
    runs = collections.OrderedDict()            # (vf, run number) -> [stride, bytearray, count]
    order = 0
    plan = []
    for n, me in enumerate(m.meshes):
        if only_meshes is not None and n not in only_meshes:
            continue
        if me["stride"] != 32 or me["prim"] != 6:
            rep["warnings"].append("LP1 mesh %d: stride %d prim %d not handled" % (n, me["stride"], me["prim"]))
            continue
        kind, vf, stride = mat_tpl[me["material"]]
        if lp1_lod == "near" and m.d[m.o_mesh + 0x34 * n + 5] == 0xFE:
            # Hive3 2026-11-26: LP1's far set left out (see the LOD mask below)
            rep["dropped"]["LP1 far-LOD mesh (0xFE) left out: near set only, always drawn"] += 1
            continue
        tris = m.triangles(me)
        if not tris:
            continue
        plan.append((n, me, kind, vf, stride, tris))
    run_order = [VF_LM, VF_LM_AM, VF_UNLIT]
    plan.sort(key=lambda x: run_order.index(x[3]))   # one vertex run per format: lightmapped, alpha-mask, unlit
    tmp = []
    cur = {}                                    # vf -> key of the run being filled
    for n, me, kind, vf, stride, tris in plan:
        # LP1 mesh +0x14 = byte offset of the mesh's vertex block in the vertex buffer (+0x18 = the same for the
        # 4-byte second stream); indices are relative to it. 0 in s112; big stages (s204, s412...) use it to get
        # past the 65536-vertex limit of u16 indices (job 06 fix: those meshes came out garbled).
        # LP1 mesh +0x24 = base vertex added to every index (s411, s412, s602...: the other way past 65536)
        vbase = (m.o_vb + struct.unpack_from("<I", m.d, m.o_mesh + 0x34 * n + 0x14)[0]
                 + 32 * struct.unpack_from("<I", m.d, m.o_mesh + 0x34 * n + 0x24)[0])
        used = sorted({k for t in tris for k in t})
        # u16 indices are relative to the run, so a run holds at most 65536 vertices; start another run of the same
        # format when the next mesh wouldn't fit (job 06: s102 and others have >65535 lightmapped vertices)
        key = cur.setdefault(vf, (vf, 0))
        if runs.get(key) and runs[key][2] + len(used) > 0x10000:
            key = cur[vf] = (vf, key[1] + 1)
        run = runs.setdefault(key, [stride, bytearray(), 0])
        remap = {}
        P, N = {}, {}
        s2 = am_stream2_base(m, n, used) if (use_s2 and kind == "lightmap_am") else None   # Blend 2026-11-07
        if s2 is not None:
            rep["dropped"]["_AM layer uv from LP1's second vertex stream (was the +24 uv)"] += 1
        for k in used:
            v = m.d[vbase + 32 * k:vbase + 32 * k + 32]
            remap[k] = run[2]
            lv = lp2_vertex(v, vf)
            if kind == "alpha_blend":
                lv = lv[:24] + lv[20:24] + lv[28:]      # the layer mask (base map alpha) uses the base uv
            elif s2 is not None:                        # Blend 2026-11-07: LP2 uv2 (the AM uv) <- LP1 TEXCOORD3
                lv = lv[:24] + m.d[s2 + 4 * k:s2 + 4 * k + 4] + lv[28:]
            run[1] += lv
            P[run[2]] = struct.unpack_from("<3f", v, 0)
            N[run[2]] = [(b - 127) / 127 for b in v[12:15]]
            run[2] += 1
        if run[2] > 0x10000:
            raise ValueError("one LP1 mesh has more than 65536 vertices (%d); mesh split needed" % len(used))
        ltris = [(remap[a], remap[b], remap[c]) for a, b, c in tris]
        if TWO_SIDED_BIT and mats1[me["material"]]["flags"] & TWO_SIDED_BIT:
            # job 06 (s104's see-through snow sheet): LP1 materials with render bit 0x20000 are one-sided sheets that the
            # player can stand behind (s104 uwamono8 mesh 18: all 112 wall triangles face away from Chris's spot). We
            # don't know for sure that LP2 reads that bit as "no culling", so the back faces are added explicitly.
            ltris += [(a, c, b) for a, b, c in ltris]
            rep["dropped"]["render bit 0x20000 -> back faces added (two-sided)"] += 1
        tmp.append((n, me, kind, key, stride, ltris, P, N, remap[used[0]], len(used)))
    # lay out runs
    voffs, vb = {}, bytearray()
    for key, (stride, data, cnt) in runs.items():
        voffs[key] = len(vb)
        vb += data
    out.vb = bytes(vb)
    allp = []
    for n, me, kind, key, stride, ltris, P, N, first, cnt in tmp:
        vf = key[0]
        idx = [k for t in ltris for k in t]
        if kind in ("lightmap_am", "alpha_blend"):
            order += 1
        mat = me["material"]
        # pass mask: LP2's terrain uses 0xFDF7; its sky domes (a601_01/_04) use 0xFCE3 (bits 0x0114 off). Job 06:
        # s211's LP1 sky with 0xFDF7 drew black in game, so unlit (sky) meshes take the sky domes' mask.
        mask = 0xFCE3 if kind == "unlit" else 0xFDF7
        # LOD mask (job 06): LP1 mesh +5 = 0x01 near detail, 0xFE the far versions, 0xFF both; LP2 uses 0x01, 0x0E
        # and 0xFF. Before, every mesh was 0xFF, so near and far versions of the same wall were drawn on top of each other.
        lod1 = m.d[m.o_mesh + 0x34 * n + 5]
        # Off by default (job 06): LP2's switch distances (header +0x70: 1000/3000, a601's) are not LP1's, so near
        # detail might vanish 10 m away. Shell 2026-11-03, tested in game (s111's hive dome, LP2x): with the masks
        # mapped, LP2 draws the 0x01 meshes and never the 0x0E ones, from inside and from 266 m away, even with header
        # distances 100/200 -- the header doesn't switch scenery LODs at our settings, so mapped = "LP1's near set
        # only". That is right where the near set covers the far one (s111_s: with both drawn, its far shell lay over
        # the near one as a pinwheel of triangles). Elsewhere (s104 uwamono7 / souko_soto / zimen2, s102_10, s121)
        # LP1's far meshes also hold geometry the near set lacks, which LP1 shows from afar; there both stay drawn.
        # Hive3 2026-11-26 (s111): lp1_lod="near": the far set is left out above and the near set gets 0xFF. With the masks
        # mapped, LP2 drew s111_s's FAR set at every s111 view (A/B in LP2m: zeroing the 0x0E meshes' pass mask took the
        # sac, the boss chamber's ceiling and walls away; zeroing the 0x01 meshes changed nothing): LP2 switches by the
        # header distances (+0x70, 1000 / 3000) from the model's centre, and the hive dome is far bigger than that. So
        # ours showed LP1's coarse distant shell (shallow nest holes, a601-flat lighting, material x0.9) where LP1 shows
        # its near set (deep holes; the chamber's x3.0 / x3.5 lightmap materials).
        use_lod = USE_LP1_LOD if lp1_lod is None else lp1_lod
        lod = 0xFF if lp1_lod == "near" else ({0x01: 0x01, 0xFE: 0x0E}.get(lod1, 0xFF) if use_lod else 0xFF)
        out.meshes.append(dict(mask=mask, vcount=cnt, packed=(me["group"] & 0xFFF) | (mat << 12) | (lod << 24),
                               b8=1, order=order if kind in ("lightmap_am", "alpha_blend") else 0, stride=stride, prim=3,
                               vstart=first, voff=voffs[key], vfmt=vf, istart=len(out.indices), icount=len(idx),
                               ibase=0, nbox=1, batch=0, imin=first, imax=first + cnt - 1, ptr=0))
        out.indices += idx
        pts = list(P.values())
        allp += pts
        out.boxes.append(bounds_record(pts))
        rep["meshes"].append(dict(lp1=n, material=mat, kind=kind, vfmt="%08X" % vf, vertices=cnt,
                                  triangles=len(ltris), winding=round(tri_winding_score(P, N, ltris), 3)))
    mn, mx, sph = model_bounds(allp)
    out.bmin, out.bmax, out.sphere = mn + (0.0,), mx + (0.0,), sph
    out.lod = (1000, 3000, 0, 0)
    rep["textures"] = list(out.textures)
    rep["totals"] = dict(meshes=len(out.meshes), vertices=sum(x["vcount"] for x in out.meshes),
                         triangles=len(out.indices) // 3, lp1_triangles=m.unk14, materials=len(out.materials),
                         textures=len(out.textures))
    return out.encode(), rep


def make_plane_model(x0, z0, x1, z1, y, bm, nm, mm, lm, cm, div=8, unlit=False, uv_tiles=(64.0, 64.0)):
    """A flat, upward-facing LP2 scenery model (lightmap template) covering x0..x1 / z0..z1 at height y, div x div
    cells. Job 06: LP1's OceanWater surface (s104's "pit" is a dark sea 35 m below the cliff edge). Texture slots get
    the given paths (BM / NM / MM / LM / CM); the lightmap UV is the centre of lm, so a plain white lm and a plain
    colour bm give one flat colour, lit like the other scenery (fogged).
    Lumen2 2026-11-04: in game this lightmap plane renders black (s104's "dark band" where LP1 has its bright frozen
    sea; even a red base map stayed black, cause not traced). unlit=True builds it on the unlit template instead
    (LP2's sky pass, base map only, like the backdrop), with uv_tiles base-map repeats across the plane."""
    flags, bits, vf, stride, tail = TEMPLATES["unlit" if unlit else "lightmap"]
    out = Lp2Model()
    if unlit:
        out.textures = [bm]
        w = [flags, bits, 0] + [0] * 9 + list(tail)
        w[3 + SLOT_BM] = 1
    else:
        out.textures = [bm, nm, mm, lm, cm]
        w = [flags, bits, 0] + [0] * 9 + list(tail)
        for slot, ti in ((SLOT_BM, 1), (SLOT_NM, 2), (SLOT_MM, 3), (SLOT_LM, 4), (SLOT_CM, 5)):
            w[3 + slot] = ti
        for c in range(3):                              # lightmap scale 1.0 (the template's 1.2 would brighten it)
            w[20 + c] = struct.unpack("<I", struct.pack("<f", 1.0))[0]
    out.materials = [w]
    half = lambda f: struct.pack("<e", f)
    vb, P = bytearray(), []
    for j in range(div + 1):
        for i in range(div + 1):
            x, z = x0 + (x1 - x0) * i / div, z0 + (z1 - z0) * j / div
            v = struct.pack("<3f", x, y, z) + bytes((127, 254, 127, 0)) + bytes((254, 127, 127, 0))
            v += half(i * uv_tiles[0] / div) + half(j * uv_tiles[1] / div) + half(0.5) + half(0.5) + half(0.5) + half(0.5)
            vb += lp2_vertex(v, vf)
            P.append((x, y, z))
    idx = []
    for j in range(div):
        for i in range(div):
            a, b, c, d = j * (div + 1) + i, j * (div + 1) + i + 1, (j + 1) * (div + 1) + i, (j + 1) * (div + 1) + i + 1
            idx += [a, c, b, b, c, d]                    # counter-clockwise seen from above (normal +y)
    if tri_winding_score({k: p for k, p in enumerate(P)}, {k: (0.0, 1.0, 0.0) for k in range(len(P))},
                         [tuple(idx[k:k + 3]) for k in range(0, len(idx), 3)]) < 0.5:
        idx = [v for k in range(0, len(idx), 3) for v in (idx[k], idx[k + 2], idx[k + 1])]
    if unlit:   # both windings, as the backdrop (the sky pass's cull mode isn't known)
        idx += [v for k in range(0, len(idx), 3) for v in (idx[k], idx[k + 2], idx[k + 1])]
    mn, mx, sph = model_bounds(P)
    out.groups = [struct.pack("<IIII4f", 0, 0, 0xCDCDCDCD, 0xCDCDCDCD, *sph)]
    out.vb = bytes(vb)
    n = len(P)
    out.meshes = [dict(mask=0xFCE3 if unlit else 0xFDF7, vcount=n, packed=0 | (0 << 12) | (0xFF << 24), b8=1, order=0,
                       stride=stride, prim=3, vstart=0, voff=0, vfmt=vf, istart=0, icount=len(idx), ibase=0, nbox=1,
                       batch=0, imin=0, imax=n - 1, ptr=0)]
    out.indices = idx
    out.boxes = [bounds_record(P)]
    out.bmin, out.bmax, out.sphere = mn + (0.0,), mx + (0.0,), sph
    out.lod = (1000, 3000, 0, 0)
    return out.encode()


BACKDROP_RADIUS = 3000000.0   # cm; LP2's camera far plane in our LP1 stages is 4,000,000 (read in game, 2026-11-02)


def make_backdrop_model(centre, radius, bm, seg=48, rings=24):
    """Horizon (2026-11-02, edges and voids): a closed sphere around the stage, drawn in LP2's sky pass (unlit
    template, mask 0xFCE3, base map only), both windings so it shows from inside whatever the cull mode. With a plain
    texture in the stage's fog colour it fills every direction that no LP1 sky dome or scenery covers: below the
    domes' rims (LP1's domes are static open hemispheres; a camera above the rim saw LP2's black clear colour), past
    the edges of LP1's backdrop models and, in stages far from the origin, outside LP2's own 349k domes. LP1's
    viewport clears to a colour of its own (sCamera::Viewport mClearColor at +0x90, next to mFogColor at +0x1D0);
    LP2 clears to black."""
    flags, bits, vf, stride, tail = TEMPLATES["unlit"]
    out = Lp2Model()
    out.textures = [bm]
    w = [flags, bits, 0] + [0] * 9 + list(tail)
    w[3 + SLOT_BM] = 1
    out.materials = [w]
    half = lambda f: struct.pack("<e", f)
    vb, P = bytearray(), []
    for j in range(rings + 1):
        th = math.pi * j / rings                         # 0 = top
        for i in range(seg + 1):
            ph = 2 * math.pi * i / seg
            d = (math.sin(th) * math.cos(ph), math.cos(th), math.sin(th) * math.sin(ph))
            p = tuple(centre[k] + radius * d[k] for k in range(3))
            n = bytes(max(0, min(254, int(round(127 - 127 * d[k])))) for k in range(3)) + b"\0"   # inward
            vb += struct.pack("<3f", *p) + n + half(i / seg) + half(j / rings) + bytes((0x7F, 0x7F, 0x7F, 0xFF))
            P.append(p)
    idx = []
    for j in range(rings):
        for i in range(seg):
            a, b, c, d = j * (seg + 1) + i, j * (seg + 1) + i + 1, (j + 1) * (seg + 1) + i, (j + 1) * (seg + 1) + i + 1
            idx += [a, c, b, b, c, d, a, b, c, b, d, c]   # both windings
    mn, mx, sph = model_bounds(P)
    out.groups = [struct.pack("<IIII4f", 0, 0, 0xCDCDCDCD, 0xCDCDCDCD, *sph)]
    out.vb = bytes(vb)
    n = len(P)
    out.meshes = [dict(mask=0xFCE3, vcount=n, packed=0 | (0 << 12) | (0xFF << 24), b8=1, order=0, stride=stride,
                       prim=3, vstart=0, voff=0, vfmt=vf, istart=0, icount=len(idx), ibase=0, nbox=1, batch=0,
                       imin=0, imax=n - 1, ptr=0)]
    out.indices = idx
    out.boxes = [bounds_record(P)]
    out.bmin, out.bmax, out.sphere = mn + (0.0,), mx + (0.0,), sph
    out.lod = (1000, 3000, 0, 0)
    return out.encode()


# ------------------------------------------------------------------ self-test
def _iter_models(paths):
    for p in paths:
        if os.path.isdir(p):
            for f in sorted(os.listdir(p)):
                if f.endswith((".rModel", ".mod")):
                    yield f, open(os.path.join(p, f), "rb").read()
        elif p.lower().endswith(".arc"):
            for e in mtlib.Arc(p).entries:
                if e.type == mtlib.type_id("rModel"):
                    yield e.name, e.data
        else:
            yield os.path.basename(p), open(p, "rb").read()


def selftest(paths):
    n_ok = n_diff = 0
    derived = collections.Counter()
    wind = []
    for name, d in _iter_models(paths):
        try:
            mdl = Lp2Model(d)
        except ValueError as ex:
            print("skip", name, ex)
            continue
        enc = mdl.encode()
        if enc == d:
            n_ok += 1
            status = "identical"
        else:
            n_diff += 1
            first = next((i for i in range(min(len(d), len(enc))) if d[i] != enc[i]), min(len(d), len(enc)))
            status = "DIFFERS at 0x%x (len %d vs %d)" % (first, len(enc), len(d))
        diffs = mdl.check()
        for x in diffs:
            derived[x.split(" ")[0] + " " + x.split(" ")[2] if x.startswith("mesh") else x.split(" stored")[0]] += 1
        w = [lp2_winding(mdl, me) for me in mdl.meshes[:4]]
        wind += w
        print("%-45s %-12s meshes %3d  derived-diffs %d" % (name[-45:], status, len(mdl.meshes), len(diffs)))
        for x in diffs[:3]:
            print("      ", x[:160])
    print("\nround-trip: %d identical, %d differ" % (n_ok, n_diff))
    print("derived-field differences by kind:", dict(derived))
    if wind:
        print("LP2 winding score (fraction of triangles whose winding agrees with the vertex normals): "
              "mean %.3f min %.3f" % (sum(wind) / len(wind), min(wind)))
    return n_diff == 0


def dump(path):
    mdl = Lp2Model(open(path, "rb").read())
    print(mdl.hdr, "sphere", mdl.sphere, "min", mdl.bmin, "max", mdl.bmax, "lod", mdl.lod)
    for i, t in enumerate(mdl.textures):
        print(" tex %d %s" % (i + 1, t))
    for i, w in enumerate(mdl.materials):
        print(" mat %2d %08x %08x slots %s" % (i, w[0], w[1], w[3:12]))
    for i, me in enumerate(mdl.meshes):
        print(" mesh %2d" % i, {k: (hex(v) if k in ("mask", "packed", "vfmt", "voff", "ptr") else v) for k, v in me.items()})


def to_obj(path, out):
    """LP2 MOD -> OBJ (positions + first UV), one group per mesh; for visual checks with objview.py."""
    mdl = Lp2Model(open(path, "rb").read())
    with open(out, "w") as f:
        base = 1
        for n, me in enumerate(mdl.meshes):
            idx = mdl.indices[me["istart"]:me["istart"] + me["icount"]]
            lo, hi = min(idx), max(idx)
            for k in range(lo, hi + 1):
                o = me["voff"] + me["stride"] * k
                f.write("v %.3f %.3f %.3f\n" % struct.unpack_from("<3f", mdl.vb, o))
            f.write("g mesh%03d_mat%02d_%08x\n" % (n, (me["packed"] >> 12) & 0xFFF, me["vfmt"]))
            for i in range(0, len(idx) - 2, 3):
                f.write("f %d %d %d\n" % tuple(base + x - lo for x in idx[i:i + 3]))
            base += hi - lo + 1


def main():
    cmd = sys.argv[1]
    if cmd == "obj":
        to_obj(sys.argv[2], sys.argv[3])
    elif cmd == "selftest":
        sys.exit(0 if selftest(sys.argv[2:]) else 1)
    elif cmd == "dump":
        dump(sys.argv[2])
    elif cmd == "convert":
        args = sys.argv[2:]
        only = None
        prefix = "lpc\\"
        if "--mesh" in args:
            only = {int(x) for x in args[args.index("--mesh") + 1].split(",")}
        if "--prefix" in args:
            prefix = args[args.index("--prefix") + 1]
        data, rep = convert(open(args[0], "rb").read(), prefix, only)
        lpcio.write(args[1], data)
        print(rep["totals"], dict(rep["dropped"]), rep["warnings"])


if __name__ == "__main__":
    import safeargs
    safeargs.check(__doc__)
    main()
