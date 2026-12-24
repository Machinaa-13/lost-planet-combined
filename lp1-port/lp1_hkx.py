"""LP2 area Havok world (rHkCollision .hkx, Havok-6.6.0-r1 binary packfile) generated from collision triangles,
without MOPP. Python 3 stdlib only.

  python lp1_hkx.py build <lp1 sbc (SBC1) or lp2 sbc> <out.hkx> [--per-body 64]
  python lp1_hkx.py check <file.hkx>          walk the object graph through the fixups and print a summary

Why: grenades and other physics props (uShell01 etc.) are Havok rigid bodies (hkpRigidBody* at uShell01+0xB50,
position read back from Havok every frame); they only collide with the area Havok world, which the script list
loads with mType 15 (sPlanetHavok 0x0084BD60 -> 0x00809E00). Without it they fall through LP1 maps.

What LP2's area files contain (e.g. havokdata\\hava601): hkRootLevelContainer -> hkpPhysicsData (hkpWorldCinfo,
hkpGroupFilter, one hkpPhysicsSystem "Fixed Rigid Bodies") -> one fixed hkpRigidBody -> hkpMoppBvTreeShape ->
hkpMoppCode + hkpSimpleMeshShape (vertices in metres = game cm / 100). The game's loader (0x00809E00) loads the
packfile, creates the hkpWorld from the first area's hkpWorldCinfo, sets rigidBodies[0]'s collision filter info to
0x0FFFFF00 and adds systems[0] (all its bodies) to the world.

The game has no MOPP compiler, so we can't build an hkpMoppBvTreeShape. Instead we split the triangles into small
spatial chunks (<= --per-body triangles, default 64) and give each chunk its own fixed rigid body with a plain
hkpSimpleMeshShape. The broadphase culls bodies; Havok's shape-collection agent tests the few triangles of the
chunks a body overlaps. Every object is a copy of the template's (same class layouts, same __classnames__ and
__types__ sections); only counts, pointers (fixups) and the mesh data change.
"""
import os, struct, sys
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import lpcio
import mtlib

TEMPLATE = os.path.join(mtlib.ROOT, "source-files", "LP2", "aArea_1_08_v", "havokdata", "hava601.36E29465")
SCALE = 0.01   # game cm -> Havok m
FILTER_INFO = 0x0FFFFF00   # what the loader writes into rigidBodies[0] (+0x2C); we write it into every body

# template object offsets inside __data__ (hava601)
T_ROOT, T_PDATA, T_WCINFO, T_FILTER, T_PSYS, T_BODY, T_MESH = 0x0, 0x50, 0x80, 0x160, 0x260, 0x2E0, 0x31B60
BODY_SIZE, MESH_HDR = 0x220, 0x50
BODY_STRIDE = BODY_SIZE + 0x10   # body + its 16-byte name; bodies are consecutive in __data__


class Packfile:
    def __init__(self, d):
        self.d = d
        m0, m1, tag, ver = struct.unpack_from("<IIii", d, 0)
        if (m0, m1, ver) != (0x57E0E057, 0x10C0C010, 7):
            raise ValueError("not a Havok 6.6 packfile")
        self.secs = []
        for i in range(struct.unpack_from("<i", d, 20)[0]):
            o = 64 + 48 * i
            self.secs.append([d[o:o + 20].split(b"\0")[0].decode()] + list(struct.unpack_from("<7I", d, o + 20)))

    def table(self, si, a, b, size):
        s = self.secs[si]
        out = []
        q = s[1] + s[a]
        while q + size <= s[1] + s[b]:
            v = struct.unpack_from("<%di" % (size // 4), self.d, q)
            if v[0] == -1:
                break
            out.append(v)
            q += size
        return out

    def data(self):
        s = self.secs[2]
        return self.d[s[1]:s[1] + s[2]]

    def local(self):
        return {a: b for a, b in self.table(2, 2, 3, 8)}

    def glob(self):
        return {a: (sec, b) for a, sec, b in self.table(2, 3, 4, 12)}

    def virt(self):
        return {a: off for a, sec, off in self.table(2, 4, 5, 12)}

    def classname(self, off):
        s = self.secs[0]
        p = s[1] + off
        return self.d[p:self.d.index(b"\0", p)].decode()


def _pad16(b, fill=b"\0"):
    b = bytearray(b)
    while len(b) % 16:
        b += fill
    return b


def chunks(tris, verts, limit):
    """Median split along the longest axis of the triangle centroids until each chunk has <= limit triangles."""
    cen = [tuple(sum(verts[t[k]][a] for k in range(3)) / 3.0 for a in range(3)) for t in tris]
    out, stack = [], [list(range(len(tris)))]
    while stack:
        idx = stack.pop()
        if len(idx) <= limit:
            out.append(idx)
            continue
        ax = max(range(3), key=lambda a: max(cen[i][a] for i in idx) - min(cen[i][a] for i in idx))
        idx.sort(key=lambda i: cen[i][ax])
        h = len(idx) // 2
        stack += [idx[h:], idx[:h]]
    return [[tris[i] for i in c] for c in out]


def build(tris, verts, template=TEMPLATE, per_body=64, broadphase_for=None):
    """tris: list of (a, b, c) into verts (game cm). Returns the .hkx bytes.
    broadphase_for: vertices (cm) the world must contain. hava601's hkpWorldCinfo has a +-500 m broadphase
    (data +0xB0 min, +0xC0 max); bodies outside it don't collide. If the vertices leave it (LP1 s211 reaches
    x = -603 m), the box is widened to +-(max |coordinate| + 100 m). Note: the game builds the hkpWorld from the
    first area Havok file of the session (0x00809E00), so this only takes effect when ours is that file."""
    t = Packfile(open(template, "rb").read())
    td = t.data()
    vclass = {t.classname(off): off for off in t.virt().values()}
    parts = chunks(tris, verts, per_body)
    n = len(parts)
    data = bytearray(td[:T_PSYS + 0x50])          # root, physics data, world cinfo, group filter, system header
    if broadphase_for:
        lo, hi = struct.unpack_from("<3f", data, T_WCINFO + 0x30), struct.unpack_from("<3f", data, T_WCINFO + 0x40)
        m = max(abs(c) * SCALE for v in broadphase_for for c in v)
        if m > min(min(-x for x in lo), min(hi)) - 10.0:
            r = float(int(m) + 100)
            struct.pack_into("<3f", data, T_WCINFO + 0x30, -r, -r, -r)
            struct.pack_into("<3f", data, T_WCINFO + 0x40, r, r, r)
    struct.pack_into("<II", data, T_PSYS + 0x0C, n, 0xC0000000 | n)   # m_rigidBodies size / capacity
    local = [(0x00, 0x10), (0x10, 0x20), (0x14, 0x40), (0x5C, 0x70)]
    # root variant -> physics data / its hkClass in __types__; physics data -> world cinfo, systems[0];
    # world cinfo -> collision filter
    glob = [(0x18, 2, 0x50), (0x1C, 1, t.glob()[0x1C][1]), (0x58, 2, 0x80), (0x70, 2, 0x260), (0xD8, 2, 0x160)]
    assert {a: v for a, *v in glob[:5]} == {a: list(v) for a, v in t.glob().items() if a < 0x100}, "template changed"
    virt = [(T_ROOT, "hkRootLevelContainer"), (T_PDATA, "hkpPhysicsData"), (T_WCINFO, "hkpWorldCinfo"),
            (T_FILTER, "hkpGroupFilter"), (T_PSYS, "hkpPhysicsSystem")]
    ptrs = len(data)
    local.append((T_PSYS + 0x08, ptrs))
    data += bytes(4 * n)
    data = _pad16(data)
    name = len(data)
    local.append((T_PSYS + 0x38, name))
    data += td[0x2C0:0x2E0]                      # "Fixed Rigid Bodies"
    bodies = []
    for i in range(n):
        b = len(data)
        bodies.append(b)
        body = bytearray(td[T_BODY:T_BODY + BODY_SIZE + 0x10])   # body + its name "hav"
        struct.pack_into("<I", body, 0x2C, FILTER_INFO)
        if i == 0:
            # Marker for the DLL (work\lp1-port\dll\lp1_havok_unload.cpp): on area unload the game removes only
            # rigidBodies[0] from the world (sPlanetHavok 0x0084BA40 / 0x0084B8E0 -> 0x00808260) and then frees
            # the packfile, so bodies 1..n-1 would be left in the world pointing at freed memory (the crash on
            # leaving 1-08). Body 0's name "lpc<n>" tells the hook how many bodies follow, BODY_STRIDE apart.
            struct.pack_into("16s", body, BODY_SIZE, (b"lpc%d" % n).ljust(16, b"\0"))
        data += body
        glob.append((ptrs + 4 * i, 2, b))
        local.append((b + 0x74, b + BODY_SIZE))
        virt.append((b, "hkpRigidBody"))
    assert all(b == bodies[0] + k * BODY_STRIDE for k, b in enumerate(bodies)), "bodies must be consecutive"
    stats = dict(bodies=n, triangles=0, vertices=0)
    for i, ch in enumerate(parts):
        m = len(data)
        used = sorted({v for tri in ch for v in tri})
        remap = {v: k for k, v in enumerate(used)}
        hdr = bytearray(td[T_MESH:T_MESH + MESH_HDR])
        vo = m + MESH_HDR
        to = vo + 16 * len(used)
        struct.pack_into("<II", hdr, 0x1C, len(used), 0xC0000000 | len(used))
        struct.pack_into("<II", hdr, 0x28, len(ch), 0xC0000000 | len(ch))
        data += hdr
        for v in used:
            x, y, z = verts[v]
            data += struct.pack("<4f", x * SCALE, y * SCALE, z * SCALE, 0.0)
        for a, b_, c in ch:
            data += struct.pack("<3iHH", remap[a], remap[b_], remap[c], 0, 0)
        local += [(m + 0x18, vo), (m + 0x24, to)]
        glob.append((bodies[i] + 0x10, 2, m))
        virt.append((m, "hkpSimpleMeshShape"))
        stats["triangles"] += len(ch)
        stats["vertices"] += len(used)
    data = _pad16(data)
    # fixup tables (each padded to 16 with 0xFF)
    loc_off = len(data)
    data += b"".join(struct.pack("<ii", a, b) for a, b in sorted(local))
    data = _pad16(data, b"\xff")
    glob_off = len(data)
    data += b"".join(struct.pack("<iii", a, s, b) for a, s, b in sorted(glob))
    data = _pad16(data, b"\xff")
    virt_off = len(data)
    data += b"".join(struct.pack("<iii", a, 0, vclass[c]) for a, c in sorted(virt))
    data = _pad16(data, b"\xff")
    end = len(data)
    s = t.secs[2]
    head = bytearray(t.d[:s[1]])
    struct.pack_into("<6I", head, 64 + 48 * 2 + 24, loc_off, glob_off, virt_off, end, end, end)
    return bytes(head + data), stats


def check(d):
    """Resolve the object graph of a packfile and summarise it (works on Capcom's files and ours)."""
    p = Packfile(d)
    dd = p.data()
    loc, glo, vir = p.local(), p.glob(), p.virt()
    cls = {a: p.classname(off) for a, off in vir.items()}
    def ptr(a):
        if a in loc:
            return loc[a]
        if a in glo:
            return glo[a][1]
        return None
    pdata = ptr(0x18)   # hkRootLevelContainer variant 0 -> object
    assert cls.get(pdata) == "hkpPhysicsData", cls.get(pdata)
    systems = ptr(pdata + 0x0C)
    nsys = struct.unpack_from("<i", dd, pdata + 0x10)[0]
    out = dict(classes=sorted(set(cls.values())), systems=nsys, bodies=0, triangles=0, vertices=0, bad=[])
    for si in range(nsys):
        sysobj = ptr(systems + 4 * si)
        rb = ptr(sysobj + 0x08)
        nrb = struct.unpack_from("<i", dd, sysobj + 0x0C)[0]
        for bi in range(nrb):
            body = ptr(rb + 4 * bi)
            if cls.get(body) != "hkpRigidBody":
                out["bad"].append("body %d not a rigid body" % bi)
                continue
            out["bodies"] += 1
            shape = ptr(body + 0x10)
            if cls.get(shape) == "hkpMoppBvTreeShape":
                shape = ptr(shape + 0x34)
            if cls.get(shape) != "hkpSimpleMeshShape":
                out["bad"].append("body %d shape %s" % (bi, cls.get(shape)))
                continue
            nv = struct.unpack_from("<i", dd, shape + 0x1C)[0]
            nt = struct.unpack_from("<i", dd, shape + 0x28)[0]
            to = ptr(shape + 0x24)
            mx = max(max(struct.unpack_from("<3i", dd, to + 16 * k)) for k in range(nt)) if nt else -1
            if mx >= nv:
                out["bad"].append("body %d index %d >= %d vertices" % (bi, mx, nv))
            out["triangles"] += nt
            out["vertices"] += nv
    return out


def main():
    if sys.argv[1] == "check":
        print(check(open(sys.argv[2], "rb").read()))
        return
    if sys.argv[1] == "build":
        src = open(sys.argv[2], "rb").read()
        per = int(sys.argv[sys.argv.index("--per-body") + 1]) if "--per-body" in sys.argv else 64
        tris, verts = triangles_of(src)
        out, st = build(tris, verts, per_body=per)
        lpcio.write(sys.argv[3], out)
        print(st, check(out))


def triangles_of(src):
    """(triangles, vertices in game cm) from an LP1 SBC1 or an LP2 SBC, or a list of them (merged)."""
    if isinstance(src, (list, tuple)):
        tris, verts = [], []
        for s in src:
            t, v = triangles_of(s)
            base = len(verts)
            verts += list(v)
            tris += [(a + base, b + base, c + base) for a, b, c in t]
        return tris, verts
    if src[:4] == b"SBC1":
        import lp1_geo
        c = lp1_geo.Lp1Collision(src)
        return [f[:3] for f in c.faces if len(set(f[:3])) == 3], c.verts
    import lp1_sbc
    s = lp1_sbc.Sbc.read(src)
    tris = [(p.first_vert + a, p.first_vert + b, p.first_vert + c)
            for p in s.parts for (_, a, b, c, _) in s.polys[p.first_poly:p.first_poly + p.npoly]]
    return tris, s.verts


if __name__ == "__main__":
    import safeargs
    safeargs.check(__doc__)
    main()
