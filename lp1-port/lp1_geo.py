"""Readers for LP1 stage geometry and collision, with OBJ export for checking (Python 3 stdlib only).

  python lp1_geo.py mod <file.mod> <out.obj>     LP1 rModel v0x99 -> OBJ (positions, UV, per-material groups)
  python lp1_geo.py sbc <file.sbc> <out.obj>     LP1 rCollision 'SBC1' -> OBJ (triangles, one group per attribute)
  python lp1_geo.py arc <s112.arc> <out dir>     both, for every model / collision in an LP1 stage archive

Layouts (worked out from s112.arc; loader checks from LostPlanetDX10.exe):

MOD v0x99 (rModel load 0x004A1B90 accepts 0x99 and 0x98):
  +04 u16 version  +06 u16 boneCount  +08 u16 meshCount  +0A u16 materialCount
  +0C u32 vertexCount  +10 u32 indexCount  +14 u32 ?  +18 u32 vertexBufferSize  +1C u32 vertexBuffer2Size
  +20 u32 textureCount  +24 u32 groupCount  +28 u32 boneOffset  +2C u32 ?  +30 u32 groupOffset  +34 u32 textureOffset
  +38 u32 meshOffset  +3C u32 vertexOffset  +40 u32 vertexBuffer2Offset  +44 u32 indexOffset
  +50 bounding sphere f32[4]  +60 bbox min f32[4]  +70 bbox max f32[4]  +80 u32 LOD distances 1000, 3000 ...
  groups 0x20 each; textures char[64] each (resource paths); materials 0xA0 each (after textures);
  meshes 0x34 each at meshOffset (meshCount records; more data follows up to vertexOffset, not decoded):
    +00 u16 group  +02 u16 material  +04 u8 lod  +05 u8 0xFF  +08 u8 vertexStride  +09 u8 vertexFormat
    +0C u16 vertexCount  +0E u16 lastIndex  +10 u32 vertexStart  +1C u32 indexStart  +20 u32 indexCount
    +14 u32 vertex byte offset  +24 u32 base vertex  +28 u8 primitive (5 / 6 / 7: all strips)  +2A u16 = vertexStart
  stage vertex (stride 32, format 4): f32 pos[3], u8x4 normal, u8x4 tangent, f16 uv[2], f16 lightmapUV[2], u8x4 colour
  indices: u16 triangle strips (degenerate-stitched), relative to the mesh's vertex base
  me["vbase"] = +14 / stride + +24: index 0's vertex number in the whole vertex buffer (Geo 2026-11-26). Models over
  65,536 vertices need it (s223-00 / -01: +24 = 63284 / 64439 / 128114 ...; s104 uwamono6 / 8; vs08 meshes 376-378;
  ak10 / ak02 / vs33); +14 is used by the face rigs (hm90-95, fk00) and some s104 scenery (souko_naka, tenzyou).
  vertexStart / vertexCount are relative to it as well. triangles(me) keeps relative numbers (the callers that already
  add the base themselves: lp1_mod, lp1_demo, lp1_ak10_model, lp1_akrid, lp1_fxtypes, qa_render_model);
  triangles(me, absolute=True) and vertices(me) give buffer vertex numbers. No LP1 model uses a 0xFFFF strip cut
  (all 486 checked, lp1_geo_check.py); if one did, the winding restarts even after it (D3D10 strip-cut rule).

SBC1 (rCollision load 0x0048FD20):
  +00 'SBC1' +04 u32 fileSize +08 u16 6, u16 1, u16 1, u8 1, u8 depth  +10 u32 partOffset +14 u32 faceOffset
  +18 u32 extraOffset  +1C u32 vertexOffset  +20 u32 faceCount  +24 u32 faceCount  +28 u32 partCount
  +2C u32 vertexCount  +30 bbox f32 min[3] max[3]
  +50 BVH nodes, (faceCount + 1) x 12 bytes (quantised)
  parts 0x20 each; faces 0x30 each: +10 u16 v0, v1, v2, +1C u32 attribute (surface / filter bits);
  extra 0x10; vertices f32[4].
"""
import collections, os, struct, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import mtlib


def half(h):
    return struct.unpack("<e", struct.pack("<H", h))[0]


class Lp1Model:
    def __init__(self, d, absolute=False):
        """absolute=True (Geo 2026-11-26): mesh "vstart" and triangles() are buffer vertex numbers (base added);
        default: as before, relative to each mesh's base (callers that add +14 / +24 themselves keep working)."""
        self.absolute = absolute
        if d[:4] != b"MOD\0":
            raise ValueError("not a MOD")
        self.version, self.bones, self.nmesh, self.nmat = struct.unpack_from("<HHHH", d, 4)
        if self.version not in (0x98, 0x99):
            raise ValueError("MOD version %x is not LP1's" % self.version)
        (self.nvert, self.nidx, self.unk14, self.vbsize, self.vb2size, self.ntex, self.ngroup, self.o_bone,
         self.unk2c, self.o_group, self.o_tex, self.o_mesh, self.o_vb, self.o_vb2, self.o_ib) = struct.unpack_from("<15I", d, 0x0C)
        self.bbox = struct.unpack_from("<3f", d, 0x60) + struct.unpack_from("<3f", d, 0x70)
        self.textures = [d[self.o_tex + 64 * i:self.o_tex + 64 * i + 64].split(b"\0")[0].decode("latin1")
                         for i in range(self.ntex)]
        self.meshes = []
        for o in range(self.o_mesh, self.o_mesh + 0x34 * self.nmesh, 0x34):
            r = struct.unpack_from("<HHBBHBBHHHIIIIIIBBH", d, o)
            self.meshes.append(dict(group=r[0], material=r[1], lod=r[2], stride=r[5], vfmt=r[6], flags=r[7],
                                    vcount=r[8], last=r[9], vstart=r[10], istart=r[13], icount=r[14],
                                    prim=r[16], base=r[18]))
        for n, me in enumerate(self.meshes):
            o14, b24 = struct.unpack_from("<I", d, self.o_mesh + 0x34 * n + 0x14)[0],                 struct.unpack_from("<I", d, self.o_mesh + 0x34 * n + 0x24)[0]
            me["vbase"] = o14 // max(1, me["stride"]) + b24
            me["vstart_rel"] = me["vstart"]
            if absolute:
                me["vstart"] += me["vbase"]
        self.d = d

    def vertex(self, i, stride=32):
        o = self.o_vb + stride * i
        x, y, z = struct.unpack_from("<3f", self.d, o)
        u, v = struct.unpack_from("<HH", self.d, o + 20)
        return (x, y, z), (half(u), half(v))

    def triangles(self, m, absolute=None):
        """the mesh's strip as triangles (degenerates dropped). Vertex numbers are relative to the mesh's vertex base
        (me["vbase"]) unless absolute (default: the model's own absolute flag). Parity counts from the strip start and from every 0xFFFF cut (Geo 2026-11-26:
        it used to count across a cut; no LP1 model has one, so no output changed)."""
        idx = struct.unpack_from("<%dH" % m["icount"], self.d, self.o_ib + 2 * m["istart"])
        add = m.get("vbase", 0) if (self.absolute if absolute is None else absolute) else 0
        tris = []
        k = 0                                   # position in the current strip
        for i in range(len(idx) - 2):
            a, b, c = idx[i], idx[i + 1], idx[i + 2]
            if a == 0xFFFF:
                k = 0
                continue
            if 0xFFFF in (b, c):
                k += 1
                continue
            if not (a == b or b == c or a == c):
                t = (a, b, c) if k % 2 == 0 else (b, a, c)
                tris.append(tuple(x + add for x in t) if add else t)
            k += 1
        return tris

    def vertices(self, m):
        """buffer vertex numbers of the mesh's vertex range (vertexStart / vertexCount + its base)"""
        b = m.get("vbase", 0) + m.get("vstart_rel", m["vstart"])
        return range(b, b + m["vcount"])

    def summary(self):
        c = collections.Counter((m["stride"], m["vfmt"], m["prim"], m["lod"]) for m in self.meshes)
        return dict(version=hex(self.version), vertices=self.nvert, indices=self.nidx, meshes=len(self.meshes),
                    materials=self.nmat, textures=self.ntex, groups=self.ngroup, bbox=[round(x) for x in self.bbox],
                    mesh_kinds={str(k): v for k, v in c.items()})

    def to_obj(self, path):
        with open(path, "w") as f:
            f.write("# LP1 MOD v%x -> OBJ (lp1_geo.py)\n" % self.version)
            for i in range(self.nvert):
                (x, y, z), (u, v) = self.vertex(i)
                f.write("v %.3f %.3f %.3f\nvt %.5f %.5f\n" % (x, y, z, u, 1 - v))
            for n, m in enumerate(self.meshes):
                if m["stride"] != 32:
                    continue
                f.write("g mesh%03d_mat%02d_lod%d\n" % (n, m["material"], m["lod"]))
                for a, b, c in self.triangles(m, absolute=True):
                    f.write("f %d/%d %d/%d %d/%d\n" % (a + 1, a + 1, b + 1, b + 1, c + 1, c + 1))


class Lp1Collision:
    def __init__(self, d):
        if d[:4] != b"SBC1":
            raise ValueError("not SBC1")
        h = struct.unpack_from("<4sIHHHBBIIIIIIII6f", d, 0)
        self.o_part, self.o_face, self.o_extra, self.o_vert = h[7:11]
        self.nface, _, self.npart, self.nvert = h[11:15]
        self.bbox = h[15:21]
        self.verts = [struct.unpack_from("<3f", d, self.o_vert + 16 * i) for i in range(self.nvert)]
        # Parts (job 06): npart records of 6 x u32 at o_part: (0, firstFace, ?, firstVertex, index, partId);
        # record 0's third field is the number of further parts. Face vertex numbers are part-local, so they are
        # made global here (self.faces always holds global vertex numbers). partId -1 = static; other ids are
        # LP1's movable pieces (lifts, doors), whose geometry is in their own frame (see self.parts).
        self.parts = []
        for k in range(self.npart):
            r = struct.unpack_from("<6i", d, self.o_part + 24 * k)
            first_face = 0 if k == 0 else r[1]
            first_vert = 0 if k == 0 else r[3]
            self.parts.append(dict(first_face=first_face, first_vert=first_vert, part_id=r[5]))
        bounds = [p["first_face"] for p in self.parts] + [self.nface]
        ok = all(bounds[k] <= bounds[k + 1] for k in range(len(bounds) - 1)) and \
            all(0 <= p["first_vert"] <= self.nvert for p in self.parts)
        if not ok:  # unexpected layout: fall back to one part (old behaviour)
            self.parts = [dict(first_face=0, first_vert=0, part_id=-1)]
            bounds = [0, self.nface]
        self.face_part = []
        self.faces = []
        for k, p in enumerate(self.parts):
            vs = p["first_vert"]
            for i in range(bounds[k], bounds[k + 1]):
                o = self.o_face + 0x30 * i
                a, b, c = struct.unpack_from("<3H", d, o + 0x10)
                attr = struct.unpack_from("<I", d, o + 0x1C)[0]
                self.faces.append((a + vs, b + vs, c + vs, attr))
                self.face_part.append(k)

    def summary(self):
        return dict(faces=self.nface, vertices=self.nvert, parts=self.npart, bbox=[round(x) for x in self.bbox],
                    attributes=dict(collections.Counter("%08x" % f[3] for f in self.faces).most_common(12)))

    def to_obj(self, path):
        with open(path, "w") as f:
            f.write("# LP1 SBC1 -> OBJ (lp1_geo.py)\n")
            for v in self.verts:
                f.write("v %.3f %.3f %.3f\n" % v)
            by = collections.defaultdict(list)
            for a, b, c, attr in self.faces:
                by[attr].append((a, b, c))
            for attr, fs in by.items():
                f.write("g attr_%08x\n" % attr)
                for a, b, c in fs:
                    f.write("f %d %d %d\n" % (a + 1, b + 1, c + 1))


def main():
    cmd = sys.argv[1]
    if cmd in ("mod", "sbc"):
        d = open(sys.argv[2], "rb").read()
        o = Lp1Model(d) if cmd == "mod" else Lp1Collision(d)
        print(o.summary())
        o.to_obj(sys.argv[3])
    elif cmd == "arc":
        out = sys.argv[3]
        os.makedirs(out, exist_ok=True)
        for e in mtlib.Arc(sys.argv[2]).entries:
            base = os.path.join(out, e.name.replace("\\", "_"))
            if e.type == mtlib.lp1_type_id("rModel"):
                m = Lp1Model(e.data)
                print(e.name, m.summary())
                m.to_obj(base + "_mod.obj")
            elif e.type == mtlib.lp1_type_id("rCollision"):
                c = Lp1Collision(e.data)
                print(e.name, c.summary())
                c.to_obj(base + "_sbc.obj")


if __name__ == "__main__":
    import safeargs
    safeargs.check(__doc__)
    main()
