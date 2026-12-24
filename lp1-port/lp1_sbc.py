"""LP2 SBC (rCollision 'SBC\\xFF') reader / writer, and LP1 'SBC1' -> LP2 SBC converter. Python 3 stdlib only.

  python lp1_sbc.py selftest [files...]      decode LP2 SBCs, re-encode, compare (default: every *.51FC779F in
                                             source-files\\LP2); prints byte-identical / differing counts
  python lp1_sbc.py convert <lp1.sbc> <out.sbc> [--kind atari|tama]
  python lp1_sbc.py info <file>              header / part / material summary of either version

LP2 SBC layout (all little endian; worked out from 181 LP2 files, rCollision load 0x0066E730, fields from the
rCollision property list: mHeader.Id/Version, PartsInfoNum, MaterialNum, PolygonNum, VertexNum, VertexColorNum,
PolygonColorNum, BoundingAABB):

  0x00  char[4] 'SBC\\xFF'   u32 version 2009052600 (0x77BFB5B8)
  0x08  u16 partCount  u16 materialCount  u32 polygonCount  u32 vertexCount  u32 vertexColorCount (0)
  0x18  u32 polygonColorCount (0)  u32 0
  0x20  AABB  f32 min[3], 0, max[3], 0               (whole file)
  0x40  parts, partCount x 0x30:
          AABB (0x20)  u32 tool pointer (garbage, ignored)  u32 firstPolygon  u32 firstVertex  s32 partId (-1 = none)
        polygons, polygonCount x 0x20:
          f32 normal[3]  u16 v0, v1, v2 (part-local vertex numbers)  u16 material  12 bytes 0
        vertices, vertexCount x 0x10: f32 x, y, z, 0
        materials, materialCount x 0x20:
          u32 attribute  u32 0  u32 0  u32 surface (hit-effect material; 0xFF in walk collision)  u32 0
          12 bytes tool garbage (uninitialised memory in Capcom's files; we write 0)
        BVHC block for each part (its polygons), then one BVHC block over the parts (leaves = part numbers)

  BVHC block (version 2008120100): a 4-wide BVH (two levels of a binary tree folded into one node)
  0x00  'BVHC'  u32 2008120100  u32 1  u32 0
  0x10  AABB of the block
  0x30  u32 nodeCount  u32 leafCount  u32 0  u32 0
  0x40  u16 leaf[leafCount]      leaf values in depth-first order (each leaf = one polygon / part)
        (no padding, even when leafCount is odd)
        nodes, nodeCount x 0x70, numbered in depth-first pre-order, node 0 = root:
          +00 u8 mask x 4 (the same byte 4 times: one copy per SIMD lane)
                bit i     (0x01 << i): child slot i is an inner node
                bit 4 + i (0x10 << i): child slot i is a leaf
                neither: slot empty (value 0, bounds = the block's AABB)
          +04 u16 child[4]   inner: node number; leaf: polygon number (part-local) / part number
          +0C u32 0
          +10 f32 minX[4], minY[4], minZ[4], maxX[4], maxY[4], maxZ[4]   (structure of arrays, one lane per slot)
        Slots 0/1 hold the children of the left binary child, slots 2/3 those of the right one; a binary child
        that is a leaf occupies slot 0 (or 2) and leaves slot 1 (or 3) empty.

Polygon normals are recomputed from the vertices (cross(v1 - v0, v2 - v0), normalised, float32).
"""
import collections, glob, math, os, struct, sys
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import lpcio  # noqa: E402

MAGIC = b"SBC\xff"
VERSION = 2009052600
BVHC_VERSION = 2008120100
NODE = 0x70
f32 = lambda x: struct.unpack("<f", struct.pack("<f", x))[0]


class Part:
    __slots__ = ("aabb", "ptr", "first_poly", "first_vert", "part_id", "npoly", "nvert", "bvh")


class Material:
    __slots__ = ("attr", "surface", "raw")

    def __init__(self, attr, surface, raw=None):
        self.attr, self.surface, self.raw = attr, surface, raw


class Bvh:
    """Decoded BVHC block. nodes: list of (mask, children[4], bounds[4] as (minx,miny,minz,maxx,maxy,maxz))."""
    __slots__ = ("aabb", "nodes", "leaves", "hdr")


def _aabb(d, o):
    v = struct.unpack_from("<8f", d, o)
    return (v[0], v[1], v[2], v[4], v[5], v[6])


def _pack_aabb(b):
    return struct.pack("<8f", b[0], b[1], b[2], 0.0, b[3], b[4], b[5], 0.0)


def read_bvhc(d, o):
    if d[o:o + 4] != b"BVHC":
        raise ValueError("no BVHC at %x" % o)
    t = Bvh()
    t.hdr = struct.unpack_from("<III", d, o + 4)
    t.aabb = _aabb(d, o + 0x10)
    nn, nl = struct.unpack_from("<II", d, o + 0x30)
    t.leaves = list(struct.unpack_from("<%dH" % nl, d, o + 0x40))
    p = o + 0x40 + 2 * nl
    t.nodes = []
    for k in range(nn):
        q = p + NODE * k
        mask = d[q]
        ch = struct.unpack_from("<4H", d, q + 4)
        s = struct.unpack_from("<24f", d, q + 0x10)
        bounds = [tuple(s[j * 4 + c] for j in range(6)) for c in range(4)]
        t.nodes.append((mask, ch, bounds, d[q:q + 4], d[q + 0x0C:q + 0x10]))
    return t, p + NODE * nn


def write_bvhc(t):
    out = bytearray(b"BVHC")
    out += struct.pack("<III", BVHC_VERSION, 1, 0)
    out += _pack_aabb(t.aabb)
    out += struct.pack("<IIII", len(t.nodes), len(t.leaves), 0, 0)
    out += struct.pack("<%dH" % len(t.leaves), *t.leaves)
    for n in t.nodes:
        mask, ch, bounds = n[0], n[1], n[2]
        out += bytes([mask] * 4)
        out += struct.pack("<4HI", *ch, 0)
        out += struct.pack("<24f", *[bounds[c][j] for j in range(6) for c in range(4)])
    return bytes(out)


class Sbc:
    """LP2 SBC in memory. polys: list of (normal(3), v0, v1, v2, material) with part-local vertex numbers.
    verts: list of (x, y, z). parts: list of Part (first_poly / first_vert index into polys / verts)."""

    def __init__(self):
        self.parts, self.polys, self.verts, self.materials = [], [], [], []
        self.aabb = None
        self.bvh_parts, self.bvh_top = [], None

    # ------------------------------------------------------------------ read
    @classmethod
    def read(cls, d):
        if d[:4] != MAGIC:
            raise ValueError("not an LP2 SBC")
        s = cls()
        ver, np_, nm, npoly, nvert, nvc, npc, z = struct.unpack_from("<IHHIIIII", d, 4)
        if ver != VERSION:
            raise ValueError("SBC version %d" % ver)
        s.aabb = _aabb(d, 0x20)
        o = 0x40
        for i in range(np_):
            p = Part()
            p.aabb = _aabb(d, o)
            p.ptr, p.first_poly, p.first_vert, p.part_id = struct.unpack_from("<IIIi", d, o + 0x20)
            s.parts.append(p)
            o += 0x30
        for i in range(npoly):
            n = struct.unpack_from("<3f", d, o)
            v0, v1, v2, m = struct.unpack_from("<4H", d, o + 12)
            s.polys.append((n, v0, v1, v2, m))
            o += 0x20
        for i in range(nvert):
            s.verts.append(struct.unpack_from("<3f", d, o))
            o += 0x10
        for i in range(nm):
            a, _, _, surf = struct.unpack_from("<IIII", d, o)
            s.materials.append(Material(a, surf, d[o:o + 0x20]))
            o += 0x20
        for k, p in enumerate(s.parts):
            nxt = s.parts[k + 1] if k + 1 < len(s.parts) else None
            p.npoly = (nxt.first_poly if nxt else npoly) - p.first_poly
            p.nvert = (nxt.first_vert if nxt else nvert) - p.first_vert
            p.bvh, o = read_bvhc(d, o)
        s.bvh_top, o = read_bvhc(d, o)
        if o != len(d):
            raise ValueError("%d bytes after the last BVHC" % (len(d) - o))
        return s

    # ------------------------------------------------------------------ write
    def write(self, keep_garbage=True):
        """keep_garbage: write the tool pointers / material padding read from a Capcom file (byte-identical
        round trip). New files get zeros there."""
        out = bytearray(MAGIC)
        out += struct.pack("<IHHIIIII", VERSION, len(self.parts), len(self.materials), len(self.polys),
                           len(self.verts), 0, 0, 0)
        out += _pack_aabb(self.aabb)
        for p in self.parts:
            out += _pack_aabb(p.aabb)
            out += struct.pack("<IIIi", p.ptr if keep_garbage else 0, p.first_poly, p.first_vert, p.part_id)
        for n, v0, v1, v2, m in self.polys:
            out += struct.pack("<3f4H", n[0], n[1], n[2], v0, v1, v2, m) + bytes(12)
        for x, y, z in self.verts:
            out += struct.pack("<4f", x, y, z, 0.0)
        for m in self.materials:
            rec = struct.pack("<IIIII", m.attr, 0, 0, m.surface, 0)
            rec += m.raw[0x14:0x20] if (keep_garbage and m.raw) else bytes(12)
            out += rec
        for p in self.parts:
            out += write_bvhc(p.bvh)
        out += write_bvhc(self.bvh_top)
        return bytes(out)

    # ------------------------------------------------------------------ build
    def poly_aabb(self, part, i):
        n, a, b, c, m = self.polys[part.first_poly + i]
        vs = [self.verts[part.first_vert + k] for k in (a, b, c)]
        return (min(v[0] for v in vs), min(v[1] for v in vs), min(v[2] for v in vs),
                max(v[0] for v in vs), max(v[1] for v in vs), max(v[2] for v in vs))

    def rebuild(self):
        """Recompute every AABB and BVH from polygons / vertices / parts (what a converter does)."""
        boxes_all = []
        for p in self.parts:
            boxes = [self.poly_aabb(p, i) for i in range(p.npoly)]
            p.aabb = union(boxes)
            p.bvh = build_bvh(boxes)
            boxes_all.append(p.aabb)
        self.aabb = union(boxes_all)
        self.bvh_top = build_bvh(boxes_all)


# ---------------------------------------------------------------------- BVH builder
def union(boxes):
    return (min(b[0] for b in boxes), min(b[1] for b in boxes), min(b[2] for b in boxes),
            max(b[3] for b in boxes), max(b[4] for b in boxes), max(b[5] for b in boxes))


def _binary(items, boxes):
    """Binary tree over item indices: ('leaf', i) or ('node', left, right, box).
    Split: longest axis of the centroid bounds, median by centroid (object median). This matches the LP2 tool
    for most nodes, not all (see notes: the BVH bytes differ, the content is equivalent)."""
    if len(items) == 1:
        return ("leaf", items[0])
    cen = {i: ((boxes[i][0] + boxes[i][3]) * 0.5, (boxes[i][1] + boxes[i][4]) * 0.5,
               (boxes[i][2] + boxes[i][5]) * 0.5) for i in items}
    lo = [min(cen[i][a] for i in items) for a in range(3)]
    hi = [max(cen[i][a] for i in items) for a in range(3)]
    ax = max(range(3), key=lambda a: hi[a] - lo[a])
    s = sorted(items, key=lambda i: (cen[i][ax], i))
    h = len(s) // 2
    return ("node", _binary(s[:h], boxes), _binary(s[h:], boxes))


def _box(t, boxes):
    if t[0] == "leaf":
        return boxes[t[1]]
    return union([_box(t[1], boxes), _box(t[2], boxes)])


def build_bvh(boxes, tree=None):
    """4-wide BVHC from per-leaf AABBs (leaf value = index into boxes)."""
    t = Bvh()
    t.hdr = (BVHC_VERSION, 1, 0)
    t.aabb = union(boxes)
    root = tree or _binary(list(range(len(boxes))), boxes)
    t.nodes, t.leaves = [], []
    empty = t.aabb

    def emit(bn):
        # bn is a binary inner node (or a lone leaf at the root); returns this 4-node's number
        idx = len(t.nodes)
        t.nodes.append(None)
        slots = []
        halves = [bn[1], bn[2]] if bn[0] == "node" else [bn, None]
        for h in halves:
            if h is None:
                slots += [None, None]
            elif h[0] == "leaf":
                slots += [h, None]
            else:
                slots += [h[1], h[2]]
        mask, ch, bounds = 0, [0, 0, 0, 0], [empty] * 4
        for k, sl in enumerate(slots):
            if sl is None:
                continue
            bounds[k] = _box(sl, boxes)
            if sl[0] == "leaf":
                mask |= 0x10 << k
                ch[k] = sl[1]
                t.leaves.append(sl[1])
            else:
                mask |= 0x01 << k
                ch[k] = emit(sl)
        t.nodes[idx] = (mask, tuple(ch), bounds)
        return idx

    emit(root)
    return t


def bvh_to_binary(t):
    """Decoded BVHC -> the binary tree it encodes (inverse of build_bvh's folding)."""
    def unfold(k):
        mask, ch, bounds = t.nodes[k][0], t.nodes[k][1], t.nodes[k][2]

        def slot(i):
            if mask & (0x10 << i):
                return ("leaf", ch[i])
            if mask & (0x01 << i):
                return unfold(ch[i])
            return None
        halves = []
        for a, b in ((0, 1), (2, 3)):
            x, y = slot(a), slot(b)
            if x is None and y is None:
                halves.append(None)
            elif y is None:
                halves.append(x)          # a leaf (or a lone inner node) sitting in slot 0 / 2
            else:
                halves.append(("node", x, y))
        if halves[1] is None:
            return halves[0]
        return ("node", halves[0], halves[1])
    return unfold(0)


def normal(a, b, c):
    """cross(b - a, c - a) * (1 / |n|), every step rounded to float32 (bit-identical to the LP2 tool on all
    11,199 polygons checked)."""
    ux, uy, uz = f32(b[0] - a[0]), f32(b[1] - a[1]), f32(b[2] - a[2])
    vx, vy, vz = f32(c[0] - a[0]), f32(c[1] - a[1]), f32(c[2] - a[2])
    nx = f32(f32(uy * vz) - f32(uz * vy))
    ny = f32(f32(uz * vx) - f32(ux * vz))
    nz = f32(f32(ux * vy) - f32(uy * vx))
    ln = f32(math.sqrt(f32(f32(f32(nx * nx) + f32(ny * ny)) + f32(nz * nz))))
    if ln == 0:
        return (0.0, 1.0, 0.0)
    r = f32(1.0 / ln)
    return (f32(nx * r), f32(ny * r), f32(nz * r))


# ---------------------------------------------------------------------- LP1 -> LP2
# LP1 face attribute (u32 at face+0x1C) -> LP2 material record (attribute, surface).
# LP1 0x3FFFFF00 = plain collision (every filter bit 8..29 set). LP2's plain walk collision (atari) uses
# 0x19F8F6FF / surface 0xFF; plain bullet collision (tama) 0x19F68BFF with a surface number for hit effects.
# LP1 special attributes 0x8000xxxx keep their low bits on LP2's special flag 0x40000000 (LP2 uses 0x40001000,
# 0x40002000, 0x40004000, 0x40080000 ... in the same places LP1 uses 0x80001000, 0x80080000 ...). The meaning of
# the special bits is not decoded yet; for walking only the plain attribute matters.
LP2_PLAIN = {"atari": (0x19F8F6FF, 0xFF), "tama": (0x19F68BFF, 0x00)}


# Every special attribute that occurs in LP2's 181 distinct SBC files. A mapped LP1 special that LP2 never uses
# (LP1 s211's bullet-collision 0x80000100 / 0x80000200) falls back to the plain attribute rather than inventing
# an LP2 value nothing was designed for.
LP2_SPECIALS = {0x40000000, 0x40000400, 0x40000800, 0x40001000, 0x40002000, 0x40004000, 0x40004400, 0x40010000,
                0x40010800, 0x40020000, 0x40030000, 0x40040000, 0x40040100, 0x40040200, 0x40040800, 0x40040900,
                0x40060000, 0x40060800, 0x40080000, 0x40082000, 0x40086000, 0x40100000, 0x40102000, 0x40105000,
                0x44000000, 0x44080000, 0xE0000000, 0xE0002000}
UNMAPPED = collections.Counter()   # LP1 specials that fell back to plain (reported by from_lp1)


def map_attr(a, kind):
    if a == 0x3FFFFF00:
        return LP2_PLAIN[kind]
    if a & 0x80000000:
        v = 0x40000000 | (a & 0x3FFFFFFF)
        if v in LP2_SPECIALS:
            return (v, 0xFF if kind == "atari" else 0x00)
        UNMAPPED["%08x" % a] += 1
    return LP2_PLAIN[kind]


PART_LIMIT = 0xFFFF   # polygon and vertex numbers inside a part are u16


def _split(faces, verts, limit=PART_LIMIT):
    """Split a face list into chunks whose polygon and vertex counts fit in u16 (median cut along the longest
    axis of the face centroids). LP1 s112 fits in one part."""
    nv = len({v for f in faces for v in f[:3]})
    if len(faces) <= limit and nv <= limit:
        return [faces]
    cen = [tuple(sum(verts[f[k]][a] for k in range(3)) / 3.0 for a in range(3)) for f in faces]
    ax = max(range(3), key=lambda a: max(c[a] for c in cen) - min(c[a] for c in cen))
    order = sorted(range(len(faces)), key=lambda i: cen[i][ax])
    h = len(order) // 2
    return _split([faces[i] for i in order[:h]], verts, limit) + _split([faces[i] for i in order[h:]], verts, limit)


def from_lp1(d, kind="atari", limit=PART_LIMIT):
    import lp1_geo
    c = lp1_geo.Lp1Collision(d)
    s = Sbc()
    mats = {}
    UNMAPPED.clear()
    faces = [f for f in c.faces if f[0] != f[1] and f[1] != f[2] and f[0] != f[2]]
    for chunk in _split(faces, c.verts, limit):
        p = Part()
        p.ptr, p.first_poly, p.first_vert, p.part_id = 0, len(s.polys), len(s.verts), -1
        used = sorted({v for f in chunk for v in f[:3]})
        remap = {v: k for k, v in enumerate(used)}
        lv = [tuple(f32(x) for x in c.verts[v]) for v in used]
        s.verts += lv
        for a, b, cc, attr in chunk:
            key = map_attr(attr, kind)
            if key not in mats:
                mats[key] = len(mats)
            va, vb, vc = remap[a], remap[b], remap[cc]
            s.polys.append((normal(lv[va], lv[vb], lv[vc]), va, vb, vc, mats[key]))
        p.npoly, p.nvert = len(chunk), len(lv)
        s.parts.append(p)
    if len(mats) > 0xFFFF or len(s.parts) > 0xFFFF:
        raise ValueError("too many materials / parts")
    s.materials = [Material(a, surf) for (a, surf), _ in sorted(mats.items(), key=lambda kv: kv[1])]
    s.rebuild()
    return s, dict(lp1_faces=c.nface, polys=len(s.polys), verts=len(s.verts), parts=len(s.parts),
                   dropped_degenerate=c.nface - len(faces),
                   materials=["%08x/%x" % (m.attr, m.surface) for m in s.materials],
                   attrs=dict(collections.Counter("%08x" % f[3] for f in c.faces)),
                   unmapped_specials=dict(UNMAPPED))


# ---------------------------------------------------------------------- checks
def verify(s):
    """Structural checks a loader relies on; returns a list of problems (empty = fine)."""
    bad = []
    for k, p in enumerate(s.parts):
        if sorted(p.bvh.leaves) != list(range(p.npoly)):
            bad.append("part %d: BVH leaves are not a permutation of its polygons" % k)
        for i in range(p.npoly):
            n, a, b, c, m = s.polys[p.first_poly + i]
            if max(a, b, c) >= p.nvert or m >= len(s.materials):
                bad.append("part %d poly %d: index out of range" % (k, i))
                break
        # every leaf box must be inside its slot bounds
        for mask, ch, bounds, *_ in p.bvh.nodes:
            for j in range(4):
                if mask & (0x10 << j):
                    bb = s.poly_aabb(p, ch[j])
                    bo = bounds[j]
                    if any(bb[q] < bo[q] - 1e-3 for q in range(3)) or any(bb[q] > bo[q] + 1e-3 for q in range(3, 6)):
                        bad.append("part %d: leaf %d outside its bounds" % (k, ch[j]))
    return bad


def _sections(b, s):
    """Byte ranges of an SBC written from s: header, parts, polys, verts, materials, bvh."""
    o1 = 0x40 + 0x30 * len(s.parts)
    o2 = o1 + 0x20 * len(s.polys)
    o3 = o2 + 0x10 * len(s.verts)
    o4 = o3 + 0x20 * len(s.materials)
    return dict(header=b[:0x40], polys=b[o1:o2], verts=b[o2:o3], bvh=b[o4:],
                parts=b"".join(b[0x40 + 0x30 * k:0x40 + 0x30 * k + 0x20] + b[0x40 + 0x30 * k + 0x24:0x40 + 0x30 * k + 0x30]
                               for k in range(len(s.parts))),
                materials=b"".join(b[o3 + 0x20 * k:o3 + 0x20 * k + 0x14] for k in range(len(s.materials))))


def selftest(paths, quick=False):
    """1) decode -> encode must give the original bytes.
    2) rebuild from geometry only (recompute AABBs, normals, BVH; zero the tool garbage) and report which
    sections still match the Capcom file."""
    same = diff = 0
    rep = collections.Counter()
    for f in paths:
        d = open(f, "rb").read()
        s = Sbc.read(d)
        out = s.write(keep_garbage=True)
        if out == d:
            same += 1
        else:
            diff += 1
            print("DIFF", f, len(d), len(out))
        # conventions the builder relies on
        for t in [p.bvh for p in s.parts] + [s.bvh_top]:
            for mask, ch, bounds, lanes, pad in t.nodes:
                rep["node mask replicated x4"] += lanes == bytes([mask] * 4)
                rep["nodes"] += 1
                for j in range(4):
                    if not mask & (0x11 << j):
                        rep["empty slots"] += 1
                        rep["empty slot = (0, block AABB)"] += ch[j] == 0 and bounds[j] == t.aabb
        if quick:
            continue
        # 2) rebuild
        orig = _sections(d, s)
        r = Sbc.read(d)
        r.polys = [(normal(*[r.verts[p.first_vert + k] for k in (a, b, c)]), a, b, c, m)
                   for p in r.parts for (n, a, b, c, m) in r.polys[p.first_poly:p.first_poly + p.npoly]]
        r.rebuild()
        new = _sections(r.write(keep_garbage=False), r)
        rep["files"] += 1
        for k in orig:
            rep["rebuilt %s identical" % k] += orig[k] == new[k]
        rep["rebuilt BVH valid"] += not verify(Sbc.read(r.write(keep_garbage=False)))
        if orig["polys"] != new["polys"]:
            nb = sum(1 for i in range(len(s.polys)) if s.polys[i][0] != r.polys[i][0])
            rep["normals differing (polys)"] += nb
            rep["normals max abs diff x1e6"] = max(rep["normals max abs diff x1e6"], int(1e6 * max(
                max(abs(x - y) for x, y in zip(s.polys[i][0], r.polys[i][0])) for i in range(len(s.polys)))))
    print("byte-identical decode/encode round trip: %d / %d files" % (same, same + diff))
    for k, v in sorted(rep.items()):
        print("  %s: %d" % (k, v))
    return diff == 0


def main():
    cmd = sys.argv[1] if len(sys.argv) > 1 else "selftest"
    if cmd == "selftest":
        paths = sys.argv[2:] or sorted(set(glob.glob(os.path.join(HERE, "..", "..", "source-files", "LP2", "**",
                                                                  "*.51FC779F"), recursive=True)))
        ok = selftest(paths)
        sys.exit(0 if ok else 1)
    elif cmd == "convert":
        kind = sys.argv[sys.argv.index("--kind") + 1] if "--kind" in sys.argv else (
            "tama" if "tama" in os.path.basename(sys.argv[2]).lower() else "atari")
        s, info = from_lp1(open(sys.argv[2], "rb").read(), kind)
        out = s.write(keep_garbage=False)
        chk = Sbc.read(out)
        probs = verify(chk)
        lpcio.write(sys.argv[3], out)
        print(info, "bytes", len(out), "problems", probs[:5])
    elif cmd == "info":
        d = open(sys.argv[2], "rb").read()
        if d[:4] == b"SBC1":
            import lp1_geo
            print(lp1_geo.Lp1Collision(d).summary())
        else:
            s = Sbc.read(d)
            print(dict(parts=len(s.parts), polys=len(s.polys), verts=len(s.verts),
                       materials=["%08x/%x" % (m.attr, m.surface) for m in s.materials],
                       aabb=[round(x) for x in s.aabb],
                       part_info=[(p.first_poly, p.npoly, p.first_vert, p.nvert, p.part_id, len(p.bvh.nodes))
                                  for p in s.parts[:8]]))


if __name__ == "__main__":
    import safeargs
    safeargs.check(__doc__)
    main()
