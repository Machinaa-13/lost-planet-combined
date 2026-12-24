"""LP2 navigation mesh list (rAINavigationMeshList, 'LNV' v9) reader / writer, and a generator that builds one
from LP1 walk collision. Python 3 stdlib only.

  python lp1_lnv.py selftest [file.lnv ...]          decode -> encode must be byte-identical (default: 1-08's)
  python lp1_lnv.py info <file.lnv>
  python lp1_lnv.py build <lp1 or lp2 sbc> <out.lnv> [--name Area_X] [--slope 50]

Used by partner AI (cThinkPlHm*): cTraceManager (0x00FB6D90) creates cAINavPathTrace "PATH" tracers that search
the mesh that ScrList mType 29 hands to the AI system (0x0087E290 -> [0x018528E0]+0x24). Loader: 0x006E7840
(container) and 0x00763230 (one mesh).

Layout (all little endian; strings are u32 length + characters + a 0 byte; 'v3' = 3 x f32):
  'LNV\\0'  u32 9  u8 meshCount
  per mesh:
    str path (e.g. tool\\AI\\NaviMesh\\Area1_08\\Navi_1_08)  str name (Area_1_08)
    u16 h0  u8 h1  u8 h2  u8 n + n bytes   u32 n + n x v3        (1-08: 0, 0, 255, -, none)
    str bodyName   u32 vertexCount  u32 polygonCount  u32 extraCount
    vertexCount x v3                                            (game cm)
    polygonCount x polygon:
      u32 id   u32 n + n x u32 (1-08: [0])   u8 flag   v3 (1-08: 0,0,1)   f32 (0)
      u8 m + m x u32 (none)   u32 k + k x u32 vertex numbers (triangles: k = 3)
      u32 j + j x (u32 neighbour polygon, u32 0, u32 local edge e = (v[e], v[e+1]), f32 distance)
    area tree: u32 count, count x node:
      str name ('root' / 'area_aabb')  u32 0  u32 1  u8 0  f32 min[3] max[3]
      u16 firstPolygon  u16 endPolygon  s16 parent  u8 n + n x u8 children  u8 n + n x u8 linked areas  u16 tag
    u16 (8)   u32 edgeTotal  u32 polygonCount  u32 vertexRefTotal
    extraCount x (u32 + 0x20 bytes)
    quadtree: u8 levels  u32 nodeCount (= (4^levels - 1) / 3)  AABB (f32 min[3], 0, max[3], 0)
      nodeCount x (u32 n + n x (u32 polygon, u32 0))    (1-08: only the deepest level is filled)
"""
import collections, math, os, struct, sys
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import lpcio
import mtlib

TEMPLATE_AREA = "aArea_1_08"


class R:
    def __init__(self, d):
        self.d, self.p = d, 0

    def u(self, fmt):
        v = struct.unpack_from("<" + fmt, self.d, self.p)
        self.p += struct.calcsize("<" + fmt)
        return v if len(v) > 1 else v[0]

    def s(self):
        n = self.u("I")
        t = self.d[self.p:self.p + n]
        if self.d[self.p + n] != 0:
            raise ValueError("string without terminator at %x" % self.p)
        self.p += n + 1
        return t.decode("latin1")


class W:
    def __init__(self):
        self.b = bytearray()

    def u(self, fmt, *v):
        self.b += struct.pack("<" + fmt, *v)

    def s(self, t):
        t = t.encode("latin1")
        self.u("I", len(t))
        self.b += t + b"\0"


def read(d):
    r = R(d)
    if r.u("4s") != b"LNV\0" or r.u("I") != 9:
        raise ValueError("not LNV v9")
    meshes = []
    for _ in range(r.u("B")):
        m = dict(path=r.s(), name=r.s(), h0=r.u("H"), h1=r.u("B"), h2=r.u("B"))
        n = r.u("B")
        m["hbytes"] = d[r.p:r.p + n]
        r.p += n
        m["hverts"] = [r.u("3f") for _ in range(r.u("I"))]
        m["body"] = r.s()
        nv, npoly, nextra = r.u("III")
        m["verts"] = [r.u("3f") for _ in range(nv)]
        polys = []
        for _ in range(npoly):
            q = dict(id=r.u("I"))
            q["lst"] = [r.u("I") for _ in range(r.u("I"))]
            q["flag"] = r.u("B")
            q["v3"] = r.u("3f")
            q["f"] = r.u("f")
            q["nb"] = [r.u("I") for _ in range(r.u("B"))]
            q["vi"] = [r.u("I") for _ in range(r.u("I"))]
            q["edges"] = [r.u("IIIf") for _ in range(r.u("I"))]
            polys.append(q)
        m["polys"] = polys
        nodes = []
        for _ in range(r.u("I")):
            nd = dict(name=r.s(), a=r.u("I"), b=r.u("I"), c=r.u("B"), box=r.u("6f"))
            nd["p0"], nd["p1"], nd["parent"] = r.u("HHh")
            nd["children"] = [r.u("B") for _ in range(r.u("B"))]
            nd["links"] = [r.u("B") for _ in range(r.u("B"))]
            nd["tag"] = r.u("H")
            nodes.append(nd)
        m["nodes"] = nodes
        m["t16"] = r.u("H")
        m["totals"] = r.u("III")
        m["extra"] = []
        for _ in range(nextra):
            a = r.u("I")
            m["extra"].append((a, d[r.p:r.p + 0x20]))
            r.p += 0x20
        m["levels"] = r.u("B")
        ncell = r.u("I")
        m["qbox"] = r.u("8f")
        m["cells"] = [[r.u("II") for _ in range(r.u("I"))] for _ in range(ncell)]
        meshes.append(m)
    if r.p != len(d):
        raise ValueError("%d bytes left over" % (len(d) - r.p))
    return meshes


def write(meshes):
    w = W()
    w.u("4sIB", b"LNV\0", 9, len(meshes))
    for m in meshes:
        w.s(m["path"])
        w.s(m["name"])
        w.u("HBB", m["h0"], m["h1"], m["h2"])
        w.u("B", len(m["hbytes"]))
        w.b += m["hbytes"]
        w.u("I", len(m["hverts"]))
        for v in m["hverts"]:
            w.u("3f", *v)
        w.s(m["body"])
        w.u("III", len(m["verts"]), len(m["polys"]), len(m["extra"]))
        for v in m["verts"]:
            w.u("3f", *v)
        for q in m["polys"]:
            w.u("II", q["id"], len(q["lst"]))
            for x in q["lst"]:
                w.u("I", x)
            w.u("B3ff", q["flag"], *q["v3"], q["f"])
            w.u("B", len(q["nb"]))
            for x in q["nb"]:
                w.u("I", x)
            w.u("I", len(q["vi"]))
            for x in q["vi"]:
                w.u("I", x)
            w.u("I", len(q["edges"]))
            for e in q["edges"]:
                w.u("IIIf", *e)
        w.u("I", len(m["nodes"]))
        for nd in m["nodes"]:
            w.s(nd["name"])
            w.u("IIB6f", nd["a"], nd["b"], nd["c"], *nd["box"])
            w.u("HHh", nd["p0"], nd["p1"], nd["parent"])
            w.u("B", len(nd["children"]))
            for x in nd["children"]:
                w.u("B", x)
            w.u("B", len(nd["links"]))
            for x in nd["links"]:
                w.u("B", x)
            w.u("H", nd["tag"])
        w.u("H", m["t16"])
        w.u("III", *m["totals"])
        for a, raw in m["extra"]:
            w.u("I", a)
            w.b += raw
        w.u("BI", m["levels"], len(m["cells"]))
        w.u("8f", *m["qbox"])
        for c in m["cells"]:
            w.u("I", len(c))
            for a, b in c:
                w.u("II", a, b)
    return bytes(w.b)


def template():
    p = os.path.join(mtlib.ROOT, "source-files", "LP2", "arcXmlTmpPC", TEMPLATE_AREA + ".arc")
    for e in mtlib.Arc(p).entries:
        if e.type == mtlib.type_id("rAINavigationMeshList"):
            return e.name, e.data
    raise FileNotFoundError(p)


# ---------------------------------------------------------------------- generator
f32 = lambda x: struct.unpack("<f", struct.pack("<f", x))[0]


def morton(x, z, bits):
    r = 0
    for b in range(bits):
        r |= ((x >> b) & 1) << (2 * b) | ((z >> b) & 1) << (2 * b + 1)
    return r


def quadtree(polys, verts, qbox, levels):
    """Polygon lists per quadtree node. Like the LP2 tool (checked on all 2,715 polygons of 1-08): only the
    deepest level is filled; a polygon goes into every cell its x/z bounds touch; cells are numbered in Morton
    order with x in the low bit; entries are sorted by polygon number."""
    g = 2 ** (levels - 1)
    base = sum(4 ** k for k in range(levels - 1))
    cells = [[] for _ in range(base + g * g)]
    cw, ch = (qbox[4] - qbox[0]) / g, (qbox[6] - qbox[2]) / g
    clamp = lambda v: max(0, min(g - 1, v))
    for pi, q in enumerate(polys):
        vs = [verts[i] for i in q["vi"]]
        i0 = clamp(int((min(v[0] for v in vs) - qbox[0]) / cw))
        i1 = clamp(int((max(v[0] for v in vs) - qbox[0]) / cw))
        k0 = clamp(int((min(v[2] for v in vs) - qbox[2]) / ch))
        k1 = clamp(int((max(v[2] for v in vs) - qbox[2]) / ch))
        for i in range(i0, i1 + 1):
            for k in range(k0, k1 + 1):
                cells[base + morton(i, k, levels - 1)].append((pi, 0))
    return cells


def walkable(src, slope_deg=50.0):
    """src: one SBC (bytes) or a list of them (merged)."""
    if isinstance(src, (list, tuple)):
        verts, tris = [], []
        weld = {}
        for s in src:
            v, t = walkable_one(s, slope_deg)
            ids = []
            for p in v:
                key = tuple(round(x * 10) for x in p)
                if key not in weld:
                    weld[key] = len(verts)
                    verts.append(p)
                ids.append(weld[key])
            tris += [tuple(ids[i] for i in tri) for tri in t]
        return verts, [t for t in tris if len(set(t)) == 3]
    return walkable_one(src, slope_deg)


def walkable_one(src, slope_deg=50.0):
    """Upward-facing plain-attribute triangles (normal.y >= cos(slope)) of an LP1 SBC1 or LP2 SBC, with
    vertices welded at 0.1 cm. Returns (verts, triangles)."""
    import lp1_sbc
    if src[:4] == b"SBC1":
        import lp1_geo
        c = lp1_geo.Lp1Collision(src)
        tris = [(a, b, cc) for a, b, cc, attr in c.faces if attr == 0x3FFFFF00 or not attr & 0x80000000]
        vin = c.verts
    else:
        s = lp1_sbc.Sbc.read(src)
        vin = s.verts
        tris = [(p.first_vert + a, p.first_vert + b, p.first_vert + cc)
                for p in s.parts for (_, a, b, cc, mi) in s.polys[p.first_poly:p.first_poly + p.npoly]
                if not s.materials[mi].attr & 0x40000000]
    lim = math.cos(math.radians(slope_deg))
    weld, verts, out = {}, [], []
    for t in tris:
        if len(set(t)) < 3:
            continue
        n = lp1_sbc.normal(*[vin[i] for i in t])
        if n[1] < lim:
            continue
        ids = []
        for i in t:
            key = tuple(round(x * 10) for x in vin[i])
            if key not in weld:
                weld[key] = len(verts)
                verts.append(tuple(f32(x) for x in vin[i]))
            ids.append(weld[key])
        if len(set(ids)) == 3:
            out.append(tuple(ids))
    return verts, out


def tjunction_links(verts, tris, edges, tol=2.0, min_overlap=10.0):
    """LP1 collision has T-junctions (a long edge on one side, several short ones on the other), so shared-vertex
    adjacency leaves the walkable surface in ~90 islands. Link boundary edges that lie on the same line (within
    `tol` cm) and overlap by at least `min_overlap` cm. Returns {(poly, local edge): [neighbour polys]}."""
    bnd = [(pi, e) for pi, t in enumerate(tris) for e in range(3)
           if len(edges[frozenset((t[e], t[(e + 1) % 3]))]) == 1]
    cell = 200.0
    grid = collections.defaultdict(list)
    seg = {}
    for pi, e in bnd:
        a, b = verts[tris[pi][e]], verts[tris[pi][(e + 1) % 3]]
        seg[(pi, e)] = (a, b)
        for k in {(int(a[0] // cell), int(a[2] // cell)), (int(b[0] // cell), int(b[2] // cell)),
                  (int((a[0] + b[0]) / 2 // cell), int((a[2] + b[2]) / 2 // cell))}:
            grid[k].append((pi, e))
    out = collections.defaultdict(list)
    for key, lst in grid.items():
        near = [x for dx in (-1, 0, 1) for dz in (-1, 0, 1) for x in grid.get((key[0] + dx, key[1] + dz), ())]
        for s1 in lst:
            a, b = seg[s1]
            ab = [b[k] - a[k] for k in range(3)]
            L = math.sqrt(sum(x * x for x in ab))
            if L < 1e-3:
                continue
            u = [x / L for x in ab]
            for s2 in near:
                if s2[0] == s1[0] or s2[0] in out[s1]:
                    continue
                c, d = seg[s2]
                # distance of c, d from the line a-b and their projections onto it
                ok = True
                ts = []
                for p in (c, d):
                    w = [p[k] - a[k] for k in range(3)]
                    t = sum(w[k] * u[k] for k in range(3))
                    perp = math.sqrt(max(0.0, sum(x * x for x in w) - t * t))
                    if perp > tol:
                        ok = False
                        break
                    ts.append(t)
                if not ok:
                    continue
                lo, hi = max(0.0, min(ts)), min(L, max(ts))
                if hi - lo >= min_overlap:
                    out[s1].append(s2[0])
    return out


def step_links(verts, tris, edges, h_tol=25.0, v_max=50.0, min_overlap=30.0):
    """Job 06: LP1 walk collision is full of small steps (kerbs, pads, plates): walkable surfaces whose boundary
    edges run side by side in plan view (within h_tol cm) but at different heights (up to v_max cm), so the nav
    mesh breaks into islands; many stage starts sit on a 10-polygon pad. Link such boundary edges (overlap in plan
    view >= min_overlap cm). Returns {(poly, local edge): [neighbour polys]} like tjunction_links."""
    bnd = [(pi, e) for pi, t in enumerate(tris) for e in range(3)
           if len(edges[frozenset((t[e], t[(e + 1) % 3]))]) == 1]
    cell = 200.0
    grid = collections.defaultdict(list)
    seg = {}
    for pi, e in bnd:
        a, b = verts[tris[pi][e]], verts[tris[pi][(e + 1) % 3]]
        seg[(pi, e)] = (a, b)
        for k in {(int(a[0] // cell), int(a[2] // cell)), (int(b[0] // cell), int(b[2] // cell)),
                  (int((a[0] + b[0]) / 2 // cell), int((a[2] + b[2]) / 2 // cell))}:
            grid[k].append((pi, e))
    out = collections.defaultdict(list)
    for key, lst in grid.items():
        near = [x for dx in (-1, 0, 1) for dz in (-1, 0, 1) for x in grid.get((key[0] + dx, key[1] + dz), ())]
        for s1 in lst:
            a, b = seg[s1]
            dx, dz = b[0] - a[0], b[2] - a[2]
            L = math.hypot(dx, dz)
            if L < 1e-3:
                continue
            ux, uz = dx / L, dz / L
            for s2 in near:
                if s2[0] == s1[0] or s2[0] in out[s1]:
                    continue
                c, d = seg[s2]
                ts, ok = [], True
                for p in (c, d):
                    wx, wz = p[0] - a[0], p[2] - a[2]
                    t = wx * ux + wz * uz
                    if abs(wx * uz - wz * ux) > h_tol:
                        ok = False
                        break
                    ts.append(t)
                if not ok:
                    continue
                lo, hi = max(0.0, min(ts)), min(L, max(ts))
                if hi - lo < min_overlap:
                    continue
                tm = (lo + hi) * 0.5
                y1 = a[1] + (b[1] - a[1]) * (tm / L)
                t0, t1 = ts
                y2 = c[1] + (d[1] - c[1]) * ((tm - t0) / (t1 - t0)) if abs(t1 - t0) > 1e-6 else c[1]
                if abs(y1 - y2) <= v_max:
                    out[s1].append(s2[0])
    return out


def build(verts, tris, tpl_mesh, steps=False):
    """A one-mesh LNV in the template's shape: same names / header bytes, one 'root' + one 'area_aabb' node.
    steps: also link walkable surfaces across small steps (step_links); s112's tested mesh is built without."""
    cen = [tuple(f32(sum(verts[i][k] for i in t) / 3.0) for k in range(3)) for t in tris]
    edges = collections.defaultdict(list)
    for pi, t in enumerate(tris):
        for e in range(3):
            edges[frozenset((t[e], t[(e + 1) % 3]))].append((pi, e))
    extra = tjunction_links(verts, tris, edges)
    if steps:
        for k, v in step_links(verts, tris, edges).items():
            extra[k] = list(dict.fromkeys(extra.get(k, []) + v))
    polys = []
    nedge = 0
    for pi, t in enumerate(tris):
        el = []
        for e in range(3):
            nbs = [pj for pj, _ in edges[frozenset((t[e], t[(e + 1) % 3]))] if pj != pi]
            nbs += [pj for pj in extra.get((pi, e), ()) if pj not in nbs]
            for pj in nbs:
                el.append((pj, 0, e, f32(math.dist(cen[pi], cen[pj]))))
        nedge += len(el)
        polys.append(dict(id=pi, lst=[0], flag=0, v3=(0.0, 0.0, 1.0), f=0.0, nb=[], vi=list(t), edges=el))
    lo = [min(v[k] for v in verts) for k in range(3)]
    hi = [max(v[k] for v in verts) for k in range(3)]
    n = len(polys)
    nodes = [dict(name="root", a=0, b=1, c=0, box=tuple(lo + hi), p0=0, p1=n, parent=-1, children=[1], links=[], tag=1),
             dict(name="area_aabb", a=0, b=1, c=0, box=tuple(lo + hi), p0=0, p1=n, parent=0, children=[], links=[], tag=2)]
    mx, mz = (hi[0] - lo[0]) * 0.001 + 2.0, (hi[2] - lo[2]) * 0.001 + 2.0
    qbox = (f32(lo[0] - mx), f32(lo[1] - 1000.0), f32(lo[2] - mz), 0.0,
            f32(hi[0] + mx), f32(hi[1] + 1000.0), f32(hi[2] + mz), 0.0)
    levels = tpl_mesh["levels"]
    m = dict(tpl_mesh)
    m.update(verts=verts, polys=polys, nodes=nodes, totals=(nedge, n, 3 * n), extra=[], qbox=qbox,
             cells=quadtree(polys, verts, qbox, levels))
    return m


def components(m):
    """Connected groups of polygons (through edges), largest first."""
    seen, comps = set(), []
    for s in range(len(m["polys"])):
        if s in seen:
            continue
        st, c = [s], []
        seen.add(s)
        while st:
            x = st.pop()
            c.append(x)
            for nb, _, _, _ in m["polys"][x]["edges"]:
                if nb not in seen:
                    seen.add(nb)
                    st.append(nb)
        comps.append(c)
    return sorted(comps, key=len, reverse=True)


def selftest(paths=None):
    items = [(p, open(p, "rb").read()) for p in paths] if paths else [template()]
    ok = True
    for name, d in items:
        ms = read(d)
        same = write(ms) == d
        # the quadtree rule: rebuild the cells from polygons + box and compare
        qt = all(quadtree(m["polys"], m["verts"], m["qbox"], m["levels"]) == m["cells"] for m in ms)
        print("%s: %d bytes, round trip %s, quadtree rebuilt %s" % (name, len(d), "identical" if same else "DIFFERENT",
                                                                     "identical" if qt else "different"))
        ok &= same
    return ok


def main():
    cmd = sys.argv[1] if len(sys.argv) > 1 else "selftest"
    if cmd == "selftest":
        sys.exit(0 if selftest(sys.argv[2:] or None) else 1)
    if cmd == "info":
        for m in read(open(sys.argv[2], "rb").read()):
            print(m["path"], m["name"], "verts", len(m["verts"]), "polys", len(m["polys"]), "nodes",
                  [(n["name"], n["p0"], n["p1"]) for n in m["nodes"]], "levels", m["levels"],
                  "components", [len(c) for c in components(m)[:8]])
    if cmd == "build":
        slope = float(sys.argv[sys.argv.index("--slope") + 1]) if "--slope" in sys.argv else 50.0
        verts, tris = walkable(open(sys.argv[2], "rb").read(), slope)
        tm = read(template()[1])[0]
        m = build(verts, tris, tm)
        out = write([m])
        assert write(read(out)) == out
        lpcio.write(sys.argv[3], out)
        print("verts", len(verts), "polys", len(tris), "bytes", len(out), "components", [len(c) for c in components(m)[:8]])


if __name__ == "__main__":
    import safeargs
    safeargs.check(__doc__)
    main()
