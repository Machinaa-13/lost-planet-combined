"""LP1 rModel (MOD v0x99 / 0x98) reader for import (static scenery and skinned characters / VS). Pure Python.
Same reading as work\\lp1-port\\lp1_geo.py (Lp1Model) and lp1_char.py (Lp1Skin), kept here so the add-on stands
alone. Import only: LP1 content goes back out as LP2 models (export), never as LP1 files.

Header: +04 u16 version, +06 u16 boneCount, +08 u16 meshCount, +0A u16 materialCount, +0C u32 vertexCount,
  +10 indexCount, +14 ?, +18 vertexBufferSize, +1C vertexBuffer2Size, +20 textureCount, +24 groupCount,
  +28 paletteCount, +2C boneOffset, +30 groupOffset, +34 textureOffset, +38 meshOffset, +3C vertexOffset,
  +40 vertexBuffer2Offset, +44 indexOffset, +50 sphere, +60 AABB min, +70 AABB max.
Bones: as LP2 (n x 24 info, n x 64 local, n x 64 inverse bind, 256 remap), then paletteCount x 36 (u32 n, u8[32]).
Meshes 0x34: +00 u16 group, +02 u16 material, +04 u8 lod, +05 u8 lod mask, +06 u8 draw order, +07 u8 weights,
  +08 u8 stride, +09 u8 format, +0C u16 vertexCount, +10 u32 vertexStart, +14 u32 vertex byte offset,
  +1C u32 indexStart, +20 u32 indexCount, +24 u32 base vertex, +28 u8 primitive (strips), +2C u8 box count,
  +2D u8 palette index.  Indices: u16 strips (degenerate-stitched) relative to the mesh's base.
Vertices (stride 32): static f32 pos, u8x4 normal, u8x4 tangent, f16 uv, f16 uv2 / lightmap uv, (+28 lightmap uv or
  ff ff ff ff); skinned s16[3] pos normalised per axis over the header AABB, u8[4] joints (palette slots), u8[4]
  weights, u8[4] normal, u8[4] tangent, f16 uv, f16 uv2; 8-weight (fk00 / fk01): u8[8] joints +08, u8[8] weights
  +10, normal +18, uv +1C.
LP1 materials: +00 flags, +04 feature bits, words 6..14 texture slots (BM NM MM LM SM AM CM ..).
"""
import struct

try:
    from .mod2 import mat_mul
except ImportError:
    from mod2 import mat_mul


def _h(x):
    return struct.unpack("<e", struct.pack("<H", x))[0]


class Lp1Prim:
    def __init__(self):
        self.verts, self.tris = [], []
        self.material = self.group = self.lod = self.order = 0
        self.index = 0


class Lp1Bone:
    def __init__(self, id, parent, mirror, local):
        self.id, self.parent, self.mirror, self.local = id, parent, mirror, local


class Lp1Model:
    def __init__(self, d):
        if d[:4] != b"MOD\0":
            raise ValueError("not a MOD file")
        self.version, nb, nmesh, nmat = struct.unpack_from("<HHHH", d, 4)
        if self.version not in (0x98, 0x99):
            raise ValueError("MOD version 0x%X is not LP1's" % self.version)
        (self.nvert, self.nidx, _u14, self.vbsize, self.vb2size, ntex, ngroup, self.npal, o_bone, o_group, o_tex,
         o_mesh, self.o_vb, self.o_vb2, self.o_ib) = struct.unpack_from("<15I", d, 0x0C)
        self.d = d
        self.bmin = struct.unpack_from("<3f", d, 0x60)
        self.bmax = struct.unpack_from("<3f", d, 0x70)
        self.textures = [d[o_tex + 64 * i:o_tex + 64 * i + 64].split(b"\0")[0].decode("latin1") for i in range(ntex)]
        o = o_tex + 64 * ntex
        self.materials = [list(struct.unpack_from("<40I", d, o + 0xA0 * i)) for i in range(nmat)]
        self.bones, self.pals = [], []
        if nb:
            for i in range(nb):
                bid, par, mir = struct.unpack_from("<BBB", d, o_bone + 24 * i)
                loc = list(struct.unpack_from("<16f", d, o_bone + 24 * nb + 64 * i))
                self.bones.append(Lp1Bone(bid, -1 if par == 255 else par, -1 if mir == 255 else mir, loc))
            op = o_bone + 152 * nb + 256
            for i in range(self.npal):
                n = struct.unpack_from("<I", d, op + 36 * i)[0]
                self.pals.append(list(d[op + 36 * i + 4:op + 36 * i + 4 + n]))
        self.meshes = []
        for i in range(nmesh):
            o = o_mesh + 0x34 * i
            group, mat, lod, lodmask, order, nw, stride, vf = struct.unpack_from("<HHBBBBBB", d, o)
            vcount = struct.unpack_from("<H", d, o + 0x0C)[0]
            vstart, voffb = struct.unpack_from("<II", d, o + 0x10)
            istart, icount, base = struct.unpack_from("<III", d, o + 0x1C)
            prim, nbox, pal = d[o + 0x28], d[o + 0x2C], d[o + 0x2D]
            self.meshes.append(dict(group=group, material=mat, lod=lod, lodmask=lodmask, order=order, nw=nw,
                                    stride=stride, vfmt=vf, vcount=vcount, vstart=vstart,
                                    vbase=voffb // max(1, stride) + base, istart=istart, icount=icount, prim=prim,
                                    pal=pal))

    def worlds(self):
        out = []
        for b in self.bones:
            out.append(b.local if b.parent < 0 else mat_mul(b.local, out[b.parent]))
        return out

    def strip(self, me):
        idx = struct.unpack_from("<%dH" % me["icount"], self.d, self.o_ib + 2 * me["istart"])
        tris, k = [], 0
        if me["prim"] in (5, 7):
            for i in range(len(idx) - 2):
                a, b, c = idx[i], idx[i + 1], idx[i + 2]
                if a == 0xFFFF:
                    k = 0
                    continue
                if 0xFFFF in (b, c):
                    k += 1
                    continue
                if not (a == b or b == c or a == c):
                    tris.append((a, b, c) if k % 2 == 0 else (b, a, c))
                k += 1
        else:      # 6 in scenery: strips too (lp1_geo); treat 4 as a list just in case
            if me["prim"] == 4:
                tris = [tuple(idx[i:i + 3]) for i in range(0, len(idx) - 2, 3)]
            else:
                return self.strip(dict(me, prim=5))
        return tris

    def vertex(self, me, k):
        d = self.d
        o = self.o_vb + 32 * (me["vbase"] + k)
        v = {}
        if self.bones:
            q = struct.unpack_from("<3h", d, o)
            v["pos"] = tuple(self.bmin[a] + q[a] / 32767.0 * (self.bmax[a] - self.bmin[a]) for a in range(3))
            pal = self.pals[me["pal"]] if me["pal"] < len(self.pals) else list(range(256))
            if me["vfmt"] == 8:
                j, w = d[o + 8:o + 16], d[o + 16:o + 24]
                n, t, uvo = d[o + 24:o + 28], None, o + 28
            else:
                j, w = d[o + 8:o + 12], d[o + 12:o + 16]
                n, t, uvo = d[o + 16:o + 20], d[o + 20:o + 24], o + 24
            skin = [(pal[j[a]] if j[a] < len(pal) else 0, w[a] / 255.0) for a in range(len(w)) if w[a]]
            v["skin"] = skin or [(pal[j[0]] if j[0] < len(pal) else 0, 1.0)]
            v["nrm"] = tuple((b - 127) / 127.0 for b in n[:3])
            if t and t[:3] != b"\xff\xff\xff":
                v["tan"] = tuple((b - 127) / 127.0 for b in t[:3])
            v["uv"] = {0: tuple(_h(x) for x in struct.unpack_from("<2H", d, uvo))}
        else:
            v["pos"] = struct.unpack_from("<3f", d, o)
            v["nrm"] = tuple((b - 127) / 127.0 for b in d[o + 12:o + 15])
            if d[o + 16:o + 19] != b"\xff\xff\xff":
                v["tan"] = tuple((b - 127) / 127.0 for b in d[o + 16:o + 19])
            uv0 = tuple(_h(x) for x in struct.unpack_from("<2H", d, o + 20))
            uv = {0: uv0}
            if d[o + 28:o + 32] == b"\xff\xff\xff\xff":
                uv[2] = tuple(_h(x) for x in struct.unpack_from("<2H", d, o + 24))
            else:
                uv[1] = tuple(_h(x) for x in struct.unpack_from("<2H", d, o + 24))
                uv[2] = tuple(_h(x) for x in struct.unpack_from("<2H", d, o + 28))
            v["uv"] = uv
        return v

    def primitives(self):
        out = []
        for n, me in enumerate(self.meshes):
            if me["stride"] != 32:
                continue
            tris = self.strip(me)
            p = Lp1Prim()
            p.index, p.material, p.group, p.lod, p.order = n, me["material"], me["group"], me["lodmask"], me["order"]
            lo = me["vstart"]
            hi = lo + me["vcount"]
            used = {k for t in tris for k in t}
            if used:
                lo, hi = min(lo, min(used)), max(hi, max(used) + 1)
            p.verts = [self.vertex(me, k) for k in range(lo, hi)]
            p.tris = [(a - lo, b - lo, c - lo) for a, b, c in tris]
            out.append(p)
        return out

    def texture_slots(self, mi):
        w = self.materials[mi]
        return [self.textures[k - 1] if k and k - 1 < len(self.textures) else None for k in w[6:15]]


# LP1 human bone IDs (lp1_char.py) and their LP2 IDs (CORE): used to bind LP1 meshes to an LP2 armature
LP1_TO_LP2 = {0: 1, 1: 2, 2: 3, 3: 4, 4: 5, 5: 6, 6: 7, 7: 8, 8: 9, 9: 10, 10: 11, 11: 12, 12: 13, 13: 14, 14: 15,
              15: 16, 16: 17, 17: 18, 18: 19, 19: 20, 20: 21}


def lp1_material_to_lp2(w1, tex_index):
    """LP1 material words -> LP2 words (Capcom's own rule, read off LP2's hmff vs LP1's hm00; lp1_char.lp2_material).
    tex_index: LP1 texture index (0-based) -> LP2 texture index (0-based)."""
    w = [0] * 40
    w[0], w[1] = w1[0], w1[1]
    if (w1[1] & 0xFF) == 0x84:
        w[0], w[1] = w1[0] & ~0x08000000, (w1[1] & ~0xFF) | 0x83
    if (w1[0] & 0xFF) == 0x07 and not any(w1[6:15]):
        w[0] = w1[0] & ~0x01000000
        w[12] = 0x3F800000
        w[16:28] = [0, 0, 0x41800000, 0x3F800000, 0x3F800000, 0x3F800000, 0x3F800000, 0x3F800000, 0x3F333333,
                    0x42480000, 0x3F800000, 0x3F000000]
        return w
    for s in range(9):
        t = w1[6 + s]
        w[3 + s] = tex_index[t - 1] + 1 if t and (t - 1) in tex_index else 0
    w[12] = 0x3F800000
    w[16:29] = w1[16:29]
    w[32] = w[33] = 0x3D23D70A
    w[35] = 0x3E4CCCCD
    w[37] = 8
    return w
