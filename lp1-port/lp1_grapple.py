# Squad2 2026-11-08: grapple links for AI partners on LP1 stages (LP2's own way of making partners grapple).
"""Grapple (anchor) links in a stage's generated nav mesh, so LP2's AI partners grapple up where you do.

  python lp1_grapple.py <stage> [--root <game copy>] [--min-h 200] [--max-h 1000] [--report]
      e.g. python lp1_grapple.py s223 --root "D:\\Lost Planet Combined\\game\\LP2w"   (test copy)
           python lp1_grapple.py s223                                                (lead: game\\LP2)
  python lp1_grapple.py survey <stage> [<stage> ...]     list grapple spots only (no files written)

How LP2 does it (found 2026-11-08, notes\\engine\\ai-and-think.md "Partners grapple"):
  - LP2's nav meshes are ONE connected surface. A ledge you can only grapple up to is joined to the floor below by a
    "link": two triangles from the floor's edge at the wall foot up to the ledge's rim, with polygon attribute 0x800
    (rNavigationMesh::nodeData +8 mpAttribute[0]). 1-08 has 8 such links (6.8 .. 12 m high).
  - The partner's path (cAINavPathTrace) runs over the link like any polygon. cAIPlanMoveTrace::vfunc_07 (0x009988A0)
    calls FUN_00FB6F80: within the next 5 path points and 2 m, a point on a 0x800 polygon whose next point is higher ->
    the aim = the first path point after the link (the rim) - 10 cm; the virtual cursor turns to it (cursor mode 3)
    and, once aimed, the brain presses the anchor (think +0x1C8 bit 4). LP2's own grapple (reel, hang, climb over) does
    the rest. Other link bits: 0x2000000 grapple (aim - 70 cm), 0x8000 (- 20 cm), 0x400 (jump), 0x40000 (drop).
  - Our generated LP1 meshes (lp1_lnv.py) leave every ledge as its own island, so partners never had a path up.

What this writes (new files only; the stage's Navi.lnv stays as it is):
  lpc\\<stage>\\grapple\\Navi.lnv       the stage's mesh + the links
  lpc\\<stage>\\grapple\\grapple.txt    one line per link for the DLL (squad members use the same spots)
  lpc\\<stage>\\grapple\\report.json    spots, heights, checks
  lpc\\redirect_grapple_<stage>.txt    puts the new mesh in place of lpc\\<stage>\\walk_aArea_1_08\\Navi; the DLL
                                       (lp1_grapple.cpp) loads it in front of the stage's tables ([LP1Test] GrappleNav=1)

Spots are found from geometry only:
  - a TOP edge (a nav-mesh boundary edge: the rim of a ledge) and a BOTTOM edge (the floor's boundary at the foot of
    the wall below it) that face each other, overlap by >= 60 cm in plan, are <= 3 m apart horizontally and 2 .. 10 m
    apart in height (the anchor's range is 11 m: uWp00 +0x225C = 1100 cm);
  - they are on different islands, or the walk between them is much longer than the climb;
  - collision checks (LP1's walk + bullet collision, static parts): the wire's line from the hand (1.3 m above the
    foot) to the rim reaches it (anything it hits is within 1 m of the rim), 1.8 m head room on the rim, and the
    landing is a real floor (the top island has >= 2 m2).
  - per island pair at most --per-pair links (default 4), at least 4 m apart.
"""
import argparse, collections, heapq, json, math, os, struct, sys
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mtlib, lp1_lnv, lp1_geo

ROOT = mtlib.ROOT
SRC1 = os.path.join(ROOT, "source-files", "LP1")
GAME = os.path.join(ROOT, "game", "LP2")
WIRE_MAX = 1050.0            # cm: hand -> rim (uWp00 mRange +0x225C = 1100)
JOIN_TOL = 45.0              # cm: plan distance for the extra walk joins between islands (add_links)
ATTR_ANCHOR = 0x800          # LP2's anchor link (FUN_00FB6F80 aims at the rim - 10 cm)
WALK_AREA = "aArea_1_08"
f32 = lp1_lnv.f32


# ------------------------------------------------------------------ vector helpers
def sub(a, b): return (a[0] - b[0], a[1] - b[1], a[2] - b[2])
def add(a, b): return (a[0] + b[0], a[1] + b[1], a[2] + b[2])
def mul(a, s): return (a[0] * s, a[1] * s, a[2] * s)
def dot(a, b): return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]
def cross(a, b): return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])
def length(a): return math.sqrt(dot(a, a))
def hdist(a, b): return math.hypot(a[0] - b[0], a[2] - b[2])


# ------------------------------------------------------------------ collision (ray tests)
class Collision:
    """LP1 walk + bullet faces (static parts only) in a 4 m x/z grid, for segment tests."""
    CELL = 400.0

    def __init__(self, cols):
        self.tris = []
        for c in cols:
            static = [p.get("part_id", -1) == -1 for p in c.parts]
            for k, (a, b, cc, attr) in enumerate(c.faces):
                part = c.face_part[k] if k < len(c.face_part) else 0
                if part < len(static) and not static[part]:
                    continue
                t = (c.verts[a], c.verts[b], c.verts[cc])
                if length(cross(sub(t[1], t[0]), sub(t[2], t[0]))) < 1e-3:
                    continue
                self.tris.append(t)
        self.grid = collections.defaultdict(list)
        for i, t in enumerate(self.tris):
            x0, x1 = min(v[0] for v in t), max(v[0] for v in t)
            z0, z1 = min(v[2] for v in t), max(v[2] for v in t)
            for gx in range(int(x0 // self.CELL), int(x1 // self.CELL) + 1):
                for gz in range(int(z0 // self.CELL), int(z1 // self.CELL) + 1):
                    self.grid[(gx, gz)].append(i)

    def hits(self, p, q):
        """All hit distances (cm from p) of the segment p -> q, sorted."""
        d = sub(q, p)
        L = length(d)
        if L < 1e-3:
            return []
        cand = set()
        steps = int(L // (self.CELL * 0.5)) + 1
        for s in range(steps + 1):
            x = add(p, mul(d, s / steps))
            gx, gz = int(x[0] // self.CELL), int(x[2] // self.CELL)
            for dx in (-1, 0, 1):
                for dz in (-1, 0, 1):
                    cand.update(self.grid.get((gx + dx, gz + dz), ()))
        out = []
        for i in cand:
            a, b, c = self.tris[i]
            e1, e2 = sub(b, a), sub(c, a)
            h = cross(d, e2)
            det = dot(e1, h)
            if abs(det) < 1e-9:
                continue
            f = 1.0 / det
            s = sub(p, a)
            u = f * dot(s, h)
            if u < 0 or u > 1:
                continue
            qv = cross(s, e1)
            v = f * dot(d, qv)
            if v < 0 or u + v > 1:
                continue
            t = f * dot(e2, qv)
            if 0 <= t <= 1:
                out.append(t * L)
        return sorted(out)


def load_collision(stage):
    import build_stage
    arc = mtlib.Arc(os.path.join(SRC1, stage + ".arc"))
    cols = [lp1_geo.Lp1Collision(e.data) for _, _, kind, e in build_stage.lp1_collisions(arc)]
    return Collision(cols)


# ------------------------------------------------------------------ nav mesh analysis
class PolyIndex:
    """Nav polygons by x/z cell, for 'which polygons cover this point' (any height)."""
    CELL = 300.0

    def __init__(self, verts, tris):
        self.V, self.T = verts, tris
        self.grid = collections.defaultdict(list)
        for i, t in enumerate(tris):
            vs = [verts[k] for k in t]
            for gx in range(int(min(v[0] for v in vs) // self.CELL), int(max(v[0] for v in vs) // self.CELL) + 1):
                for gz in range(int(min(v[2] for v in vs) // self.CELL), int(max(v[2] for v in vs) // self.CELL) + 1):
                    self.grid[(gx, gz)].append(i)

    def at(self, x, z):
        """[(height, poly)] of the polygons over (x, z)."""
        out = []
        for i in self.grid.get((int(x // self.CELL), int(z // self.CELL)), ()):
            l = bary(self.V, self.T[i], x, z)
            if l is None or min(l) < -1e-4:
                continue
            a, b, c = [self.V[k] for k in self.T[i]]
            out.append((l[0] * a[1] + l[1] * b[1] + l[2] * c[1], i))
        return out


def bary(V, t, x, z):
    a, b, c = [V[k] for k in t]
    d = (b[0] - a[0]) * (c[2] - a[2]) - (b[2] - a[2]) * (c[0] - a[0])
    if abs(d) < 1e-9:
        return None
    l1 = ((b[0] - x) * (c[2] - z) - (b[2] - z) * (c[0] - x)) / d
    l2 = ((c[0] - x) * (a[2] - z) - (c[2] - z) * (a[0] - x)) / d
    return (l1, l2, 1.0 - l1 - l2)


def comp_of(m):
    comp = {}
    for c, ps in enumerate(lp1_lnv.components(m)):
        for p in ps:
            comp[p] = c
    return comp


def island_area(m, comp):
    V, P = m["verts"], m["polys"]
    area = collections.Counter()
    for i, q in enumerate(P):
        a, b, c = [V[v] for v in q["vi"]]
        area[comp[i]] += abs((b[0] - a[0]) * (c[2] - a[2]) - (b[2] - a[2]) * (c[0] - a[0])) / 2e4
    return area


def path_len(m, src, dst, limit):
    """Walking distance (polygon centroids) from polygon src to dst, None if > limit or not connected."""
    V, P = m["verts"], m["polys"]
    cen = lambda i: [sum(V[v][k] for v in P[i]["vi"]) / 3.0 for k in range(3)]
    best = {src: 0.0}
    h = [(0.0, src)]
    while h:
        d, i = heapq.heappop(h)
        if i == dst:
            return d
        if d > best.get(i, 1e30) or d > limit:
            continue
        ci = cen(i)
        for nb, _, _, _ in P[i]["edges"]:
            nd = d + math.dist(ci, cen(nb))
            if nd < best.get(nb, 1e30):
                best[nb] = nd
                heapq.heappush(h, (nd, nb))
    return None


def rim_edges(m, idx):
    """Edges of walkable polygons with a drop on their outer side: 30 and 60 cm out there is no nav surface within
    80 cm of the edge's height (the edge of a ledge, a walkway, a platform)."""
    V, P = m["verts"], m["polys"]
    out = []
    for i, q in enumerate(P):
        vi = q["vi"]
        cen = [sum(V[v][k] for v in vi) / 3.0 for k in range(3)]
        for e in range(3):
            a, b = V[vi[e]], V[vi[(e + 1) % 3]]
            dx, dz = b[0] - a[0], b[2] - a[2]
            L = math.hypot(dx, dz)
            if L < 80.0:
                continue
            nx, nz = dz / L, -dx / L
            mid = mul(add(a, b), 0.5)
            if (cen[0] - mid[0]) * nx + (cen[2] - mid[2]) * nz > 0:
                nx, nz = -nx, -nz
            drop = True
            for t in (0.25, 0.5, 0.75):
                p = add(a, mul(sub(b, a), t))
                for off in (30.0, 60.0):
                    if any(abs(h - p[1]) < 80.0 for h, _ in idx.at(p[0] + nx * off, p[2] + nz * off)):
                        drop = False
                        break
                if not drop:
                    break
            if drop:
                out.append(dict(poly=i, e=e, a=a, b=b, mid=mid, n=(nx, 0.0, nz), L=L, u=(dx / L, 0.0, dz / L)))
    return out



def thin_islands(m, width=40.0):
    """Islands no one can stand on: every triangle narrower than `width` cm (hand-rail and curb tops). LP2's climb-over
    can leave a partner on one; with no nav polygon of its own there it maps onto the floor below it and walks off.
    Returns the set of their polygons."""
    V, P = m["verts"], m["polys"]
    out = set()
    for c in lp1_lnv.components(m):
        wide = False
        for i in c:
            a, b, cc = [V[v] for v in P[i]["vi"]]
            ar = abs((b[0] - a[0]) * (cc[2] - a[2]) - (b[2] - a[2]) * (cc[0] - a[0])) / 2.0
            longest = max(hdist(a, b), hdist(b, cc), hdist(cc, a))
            if longest > 1e-3 and 2.0 * ar / longest >= width:
                wide = True
                break
        if not wide:
            out.update(c)
    return out


def find_spots(m, col, min_h=200.0, max_h=1000.0, per_pair=4, spacing=400.0, log=print):
    V = m["verts"]
    tris = [tuple(q["vi"]) for q in m["polys"]]
    idx = PolyIndex(V, tris)
    comp = comp_of(m)
    area = island_area(m, comp)
    rims = rim_edges(m, idx)
    stats = collections.Counter(rims=len(rims))
    cands = []
    for rim in rims:
        ct = comp[rim["poly"]]
        if area[ct] < 2.0:
            stats["small_top"] += 1
            continue
        nsamp = max(1, int((rim["L"] - 60.0) // 100.0))
        for k in range(nsamp):
            t = rim["L"] * (k + 0.5) / nsamp
            t = max(55.0, min(rim["L"] - 55.0, t))
            r = add(rim["a"], mul(sub(rim["b"], rim["a"]), t / rim["L"]))
            for d in (350.0, 300.0, 400.0, 250.0, 450.0, 200.0, 150.0):   # LP2's links start 5-6 m out; under the rim the wire fails
                fx, fz = r[0] + rim["n"][0] * d, r[2] + rim["n"][2] * d
                below = [(h, p) for h, p in idx.at(fx, fz) if h < r[1] - 30.0]
                if not below:
                    continue
                h, p = max(below)                       # the first surface under the rim
                dy = r[1] - h
                if not (min_h <= dy <= max_h):
                    continue
                stats["drop"] += 1
                c = dict(rim=rim, r=r, t=t, foot=(fx, h, fz), d=d, dy=dy, foot_poly=p, ct=ct, cb=comp[p])
                why = check_wire(col, c)
                if why:
                    stats["wire:" + why] += 1
                    continue
                cands.append(c)
                break
    log("rim samples with a wire up: %d (%s)" % (len(cands), dict(stats)))
    cands.sort(key=lambda c: abs(c["d"] - 350.0) + c["dy"] * 0.2)
    kept, per = [], collections.defaultdict(list)
    for c in cands:
        if len(per[(c["ct"], c["cb"])]) >= per_pair:
            continue
        if any(hdist(c["r"], o["r"]) < spacing and abs(c["r"][1] - o["r"][1]) < 150 for o in kept):
            continue
        if c["ct"] == c["cb"]:
            walk = path_len(m, c["foot_poly"], c["rim"]["poly"], limit=3 * (c["dy"] + c["d"]) + 1500.0)
            if walk is not None:
                stats["walkable"] += 1
                continue
        kept.append(c)
        per[(c["ct"], c["cb"])].append(c)
    log("kept %d links (%d walkable without)" % (len(kept), stats["walkable"]))
    return kept, comp


def check_wire(col, c):
    """'' if LP2's anchor can take a partner from the foot up to the rim, else why not."""
    n = c["rim"]["n"]
    hand = add(c["foot"], (0.0, 130.0, 0.0))
    aim = add(add(c["r"], (0.0, -10.0, 0.0)), mul(n, 5.0))   # LP2: the rim's path point - 10 cm
    h = col.hits(hand, aim)
    L = length(sub(aim, hand))
    if L > WIRE_MAX:
        return "too_far"
    if h and h[0] < L - 100.0:
        return "blocked"
    if not col.hits(add(c["foot"], (0.0, 60.0, 0.0)), add(c["foot"], (0.0, -80.0, 0.0))):
        return "no_foot_floor"
    land = add(add(c["r"], mul(n, -60.0)), (0.0, 10.0, 0.0))
    if col.hits(land, add(land, (0.0, 180.0, 0.0))):
        return "no_headroom"
    if not col.hits(add(land, (0.0, 50.0, 0.0)), add(land, (0.0, -60.0, 0.0))):
        return "no_floor"
    c["hand"], c["aim"], c["land"] = hand, aim, land
    return ""


# ------------------------------------------------------------------ writing the links
def plane_y(V, t, x, z):
    l = bary(V, t, x, z)
    a, b, c = [V[k] for k in t]
    return f32(l[0] * a[1] + l[1] * b[1] + l[2] * c[1])


def insert_on_edge(V, tris, ti, e, p):
    """Vertex p on local edge e of triangle ti: (a, b, c) -> (a, p, c), (p, b, c). Returns p's vertex number."""
    t = tris[ti]
    a, b, c = t[e], t[(e + 1) % 3], t[(e + 2) % 3]
    V.append(tuple(f32(x) for x in p))
    k = len(V) - 1
    tris[ti] = (a, k, c)
    tris.append((k, b, c))
    return k


def insert_inside(V, tris, ti, x, z):
    """Vertex at (x, z) (on the triangle's plane) inside triangle ti -> 3 triangles. Returns its vertex number."""
    a, b, c = tris[ti]
    V.append((f32(x), plane_y(V, tris[ti], x, z), f32(z)))
    k = len(V) - 1
    tris[ti] = (a, b, k)
    tris.append((b, c, k))
    tris.append((c, a, k))
    return k


def find_tri(V, tris, x, z, near_y, margin=1e-3):
    best = None
    for i, t in enumerate(tris):
        l = bary(V, t, x, z)
        if l is None or min(l) <= margin:
            continue
        y = plane_y(V, t, x, z)
        if best is None or abs(y - near_y) < abs(best[0] - near_y):
            best = (y, i)
    return best[1] if best and abs(best[0] - near_y) < 60.0 else None


def edge_index(t, a, b):
    for k in range(3):
        if {t[k], t[(k + 1) % 3]} == {a, b}:
            return k
    return None


def split_rim(V, tris, p):
    """Put vertex p onto the mesh edge it lies on (the rim). Returns its number."""
    for ti, t in enumerate(tris):
        for e in range(3):
            a, b = V[t[e]], V[t[(e + 1) % 3]]
            ab = sub(b, a)
            L2 = dot(ab, ab)
            if L2 < 1.0:
                continue
            w = dot(sub(p, a), ab) / L2
            if not (0.002 < w < 0.998):
                continue
            q = add(a, mul(ab, w))
            if length(sub(q, p)) < 0.5:
                return insert_on_edge(V, tris, ti, e, q)
    raise RuntimeError("rim point %s is not on a mesh edge" % (r3(p),))


def split_foot(V, tris, f, u, half):
    """Two vertices F1, F2 = f -/+ u * half inside the floor triangle(s) under the rim, joined by an edge.
    F1 goes into its triangle (3 new); F2 then lies inside one of F1's fan triangles or beyond it; inserting it there
    makes F1-F2 an edge only if that triangle has F1, so the segment is shortened until it does."""
    x1, z1 = f[0] - u[0] * half, f[2] - u[2] * half
    ti = find_tri(V, tris, x1, z1, f[1])
    if ti is None:
        return None
    f1 = insert_inside(V, tris, ti, x1, z1)
    for scale in (1.0, 0.75, 0.5, 0.3, 0.15):
        x2, z2 = x1 + u[0] * 2 * half * scale, z1 + u[2] * 2 * half * scale
        for tj, t in enumerate(tris):
            if f1 not in t:
                continue
            l = bary(V, t, x2, z2)
            if l is not None and min(l) > 1e-3:
                return f1, insert_inside(V, tris, tj, x2, z2)
    return None


def add_links(m, spots, half=50.0):
    """Per spot: a 1 m rim segment R1-R2 and a foot segment F1-F2 (up to 1 m) made real mesh edges (triangles split),
    the mesh rebuilt the way lp1_lnv.build makes it, then two 0x800 triangles (R1 R2 F2) (R1 F2 F1) joined to the
    polygon on the rim and to both polygons on the foot segment. LP2's path then crosses the rim and the foot edge
    exactly at the spot (portals are the current polygon's own edge: FUN_0073A9C0)."""
    V = list(m["verts"])
    thin = thin_islands(m)
    tris = [tuple(q["vi"]) for i, q in enumerate(m["polys"]) if i not in thin]
    segs, dropped = [], []
    for s in spots:
        rim = s["rim"]
        t0, t1 = max(5.0, s["t"] - half), min(rim["L"] - 5.0, s["t"] + half)
        r1 = add(rim["a"], mul(sub(rim["b"], rim["a"]), t0 / rim["L"]))
        r2 = add(rim["a"], mul(sub(rim["b"], rim["a"]), t1 / rim["L"]))
        nV, nT = list(V), list(tris)
        try:
            r1i = split_rim(nV, nT, r1)
            r2i = split_rim(nV, nT, r2)
        except RuntimeError as e:
            dropped.append((s, str(e)))
            continue
        ft = split_foot(nV, nT, s["foot"], rim["u"], half)
        if not ft:
            dropped.append((s, "foot segment not inside one floor"))
            continue
        V, tris = nV, nT
        segs.append((s, r1i, r2i, ft[0], ft[1]))
    nm = lp1_lnv.build(V, tris, dict(m), steps=True)
    P, V2 = nm["polys"], nm["verts"]
    cen = lambda vs: tuple(f32(sum(V2[v][k] for v in vs) / 3.0) for k in range(3))
    # walk joins the generator misses: surfaces of two islands that overlap at the same height with their edges a
    # little more than step_links' 25 cm apart in plan (s223: the balcony runs 26 cm onto the platform at z -50208)
    comp = comp_of(nm)
    edges = collections.defaultdict(list)
    for pi, q in enumerate(P):
        t = q["vi"]
        for e in range(3):
            edges[frozenset((t[e], t[(e + 1) % 3]))].append((pi, e))
    joins = 0
    for (pi, e), nbs in lp1_lnv.step_links(V2, [tuple(q["vi"]) for q in P], edges, h_tol=JOIN_TOL, v_max=50.0,
                                            min_overlap=60.0).items():
        for pj in nbs:
            if comp[pi] != comp[pj] and pj not in [x[0] for x in P[pi]["edges"]]:
                P[pi]["edges"].append((pj, 0, e, f32(math.dist(cen(P[pi]["vi"]), cen(P[pj]["vi"])))))
                joins += 1
    nm["walk_joins"] = joins
    by_edge = collections.defaultdict(list)
    for i, q in enumerate(P):
        t = q["vi"]
        for k in range(3):
            by_edge[frozenset((t[k], t[(k + 1) % 3]))].append((i, k))
    for s, r1i, r2i, f1i, f2i in segs:
        tops = by_edge.get(frozenset((r1i, r2i)), [])
        feet = by_edge.get(frozenset((f1i, f2i)), [])
        if not tops or not feet:
            dropped.append((s, "rim / foot segment not an edge after the rebuild"))
            continue
        t1, t2 = len(P), len(P) + 1
        tri1, tri2 = [r1i, r2i, f2i], [r1i, f2i, f1i]
        c1, c2 = cen(tri1), cen(tri2)
        e1 = [(ti, 0, 0, f32(math.dist(c1, cen(P[ti]["vi"])))) for ti, _ in tops] + [(t2, 0, 2, f32(math.dist(c1, c2)))]
        e2 = [(t1, 0, 0, f32(math.dist(c1, c2)))] + [(fi, 0, 1, f32(math.dist(c2, cen(P[fi]["vi"])))) for fi, _ in feet]
        P.append(dict(id=t1, lst=[ATTR_ANCHOR], flag=0, v3=(0.0, 0.0, 1.0), f=0.0, nb=[], vi=tri1, edges=e1))
        P.append(dict(id=t2, lst=[ATTR_ANCHOR], flag=0, v3=(0.0, 0.0, 1.0), f=0.0, nb=[], vi=tri2, edges=e2))
        for ti, le in tops:
            P[ti]["edges"].append((t1, 0, le, f32(math.dist(c1, cen(P[ti]["vi"])))))
        for fi, le in feet:
            P[fi]["edges"].append((t2, 0, le, f32(math.dist(c2, cen(P[fi]["vi"])))))
        s["polys"], s["n_tops"], s["n_feet"] = (t1, t2), len(tops), len(feet)
    n = len(P)
    nedge = sum(len(q["edges"]) for q in P)
    nm["nodes"] = [dict(nd, p1=n) for nd in nm["nodes"]]
    nm.update(polys=P, totals=(nedge, n, 3 * n), cells=lp1_lnv.quadtree(P, V2, nm["qbox"], nm["levels"]))
    return nm, [x[0] for x in segs if "polys" in x[0]], dropped


def drop_joins(nm, col, max_drop=2000.0, per_pair=6, spacing=400.0, log=print):
    """One-way 'step off the edge' joins (an edge record only in the upper polygon's list: LP2's A* follows a
    polygon's own list, so the path can go down here and never up). Where a rim has a lower surface right below it
    (30 .. 80 cm out, 30 cm .. max_drop down, nothing in the way), on another island or a long walk away.
    s223: the hand-rail tops partners land on after LP2's climb-over (an island of their own), and the walkway /
    platform edges you jump down from."""
    P, V = nm["polys"], nm["verts"]
    tris = [tuple(q["vi"]) for q in P]
    real = [i for i, q in enumerate(P) if not (q["lst"] and q["lst"][0])]
    idx = PolyIndex(V, [tris[i] if i in set(real) else (0, 0, 0) for i in range(len(tris))])
    comp = comp_of(nm)
    area = island_area(nm, comp)
    rims = rim_edges(nm, idx)
    cen = lambda vs: tuple(f32(sum(V[v][k] for v in vs) / 3.0) for k in range(3))
    kept = collections.defaultdict(list)
    n = 0
    for rim in rims:
        if P[rim["poly"]]["lst"] and P[rim["poly"]]["lst"][0]:
            continue
        r = rim["mid"]
        for off in (40.0, 70.0):
            fx, fz = r[0] + rim["n"][0] * off, r[2] + rim["n"][2] * off
            below = [(h, p) for h, p in idx.at(fx, fz) if h < r[1] - 30.0 and h > r[1] - max_drop]
            if not below:
                continue
            h, p = max(below)
            if p in [e[0] for e in P[rim["poly"]]["edges"]]:
                break
            if r[1] - h > 250.0 and area[comp[rim["poly"]]] < 20.0:   # off a hand-rail top: only onto what's just below
                break
            key = (comp[rim["poly"]], comp[p])
            if comp[rim["poly"]] == comp[p]:
                if path_len(nm, rim["poly"], p, limit=3 * (r[1] - h) + 1500.0) is not None:
                    break
            if len(kept[key]) >= per_pair or any(hdist(r, o) < spacing for o in kept[key]):
                break
            # the way down is clear (no railing / wall between the rim and the drop)
            a = add(r, (0.0, 40.0, 0.0))
            b = (fx, r[1] + 40.0, fz)
            if col.hits(a, b):
                break
            if col.hits((fx, r[1] + 20.0, fz), (fx, h + 40.0, fz)):
                break
            P[rim["poly"]]["edges"].append((p, 0, rim["e"], f32(math.dist(cen(P[rim["poly"]]["vi"]), cen(P[p]["vi"])))))
            kept[key].append(r)
            n += 1
            break
    nedge = sum(len(q["edges"]) for q in P)
    nm["totals"] = (nedge, len(P), 3 * len(P))
    log("one-way drop joins: %d (%d island pairs)" % (n, len(kept)))
    return n


def reach(m, start, skip_attr=None):
    """m2 of nav surface reachable (directed edges) from the polygon under `start`; skip_attr: don't cross polygons
    with that attribute (0x800 = without the grapple links)."""
    V, P = m["verts"], m["polys"]
    idx = PolyIndex(V, [tuple(q["vi"]) for q in P])
    under = [(start[1] - h, i) for h, i in idx.at(start[0], start[2]) if -100 < start[1] - h < 400]
    if not under:
        return 0.0
    s0 = min(under)[1]
    seen, st = {s0}, [s0]
    while st:
        i = st.pop()
        for nb, _, _, _ in P[i]["edges"]:
            if nb in seen or (skip_attr and P[nb]["lst"] and P[nb]["lst"][0] & skip_attr):
                continue
            seen.add(nb)
            st.append(nb)
    tot = 0.0
    for i in seen:
        a, b, c = [V[v] for v in P[i]["vi"]]
        if P[i]["lst"] and P[i]["lst"][0]:
            continue
        tot += abs((b[0] - a[0]) * (c[2] - a[2]) - (b[2] - a[2]) * (c[0] - a[0])) / 2e4
    return tot


def r3(v):
    return [round(x, 1) for x in v]


def run(stage, root, min_h, max_h, per_pair, write_files=True, log=print):
    src = os.path.join(root, "nativePC", "lpc", stage, "walk_" + WALK_AREA, "Navi.lnv")
    if not os.path.exists(src):
        src = os.path.join(GAME, "nativePC", "lpc", stage, "walk_" + WALK_AREA, "Navi.lnv")
    raw = open(src, "rb").read()
    meshes = lp1_lnv.read(raw)
    m = meshes[0]
    col = load_collision(stage)
    log("%s: nav %d polys, %d islands; collision %d static faces" % (stage, len(m["polys"]),
                                                                       len(lp1_lnv.components(m)), len(col.tris)))
    spots, comp = find_spots(m, col, min_h, max_h, per_pair=per_pair, log=log)
    nm, spots, dropped = add_links(m, spots)
    log("thin islands taken out (hand-rail / curb tops < 40 cm wide): %d polygons" % len(thin_islands(m)))
    log("walk joins between islands (overlapping surfaces, <= %.0f cm apart): %d" % (JOIN_TOL, nm.pop("walk_joins", 0)))
    drops = drop_joins(nm, col, log=log)
    for s, why in dropped:
        log("  dropped spot at %s: %s" % (r3(s["r"]), why))
    rows = []
    for k, s in enumerate(spots):
        rows.append(dict(n=k, foot=r3(s["foot"]), rim=r3(s["r"]), aim=r3(s["aim"]), land=r3(s["land"]),
                         hand=r3(s["hand"]), height=round(s["dy"]), out=round(s["d"]), top_island=s["ct"],
                         bottom_island=s["cb"], link_polys=list(s["polys"]), rim_polys=s["n_tops"],
                         foot_polys=s["n_feet"]))
        log("  link %2d: foot %s -> rim %s  %.1f m up, %.1f m out, islands %d -> %d (joined to %d rim / %d foot polys)" % (
            k, r3(s["foot"]), r3(s["r"]), s["dy"] / 100, s["d"] / 100, s["cb"], s["ct"], s["n_tops"], s["n_feet"]))
    mj = os.path.join(GAME, "nativePC", "lpc", stage, "mission.json")
    if os.path.exists(mj):
        st = json.load(open(mj, encoding="utf-8")).get("start")
        if st:
            total = sum(island_area(nm, comp_of(nm)).values())
            r0, r1, r2 = reach(m, st), reach(nm, st, skip_attr=ATTR_ANCHOR), reach(nm, st)
            log("reach from the stage start %s: %.0f m2 before, %.0f m2 with the walk / drop joins, %.0f m2 with the "
                "grapple links too (of %.0f m2 of nav surface)" % (r3(st), r0, r1, r2, total))
    if not write_files:
        return rows
    out = lp1_lnv.write([nm] + meshes[1:])
    assert lp1_lnv.write(lp1_lnv.read(out)) == out
    lpc = os.path.join(root, "nativePC", "lpc")
    d = os.path.join(lpc, stage, "grapple")
    os.makedirs(d, exist_ok=True)
    for name, data in (("Navi.lnv", out),):
        p = os.path.join(d, name)
        if os.path.exists(p) and os.stat(p).st_nlink > 1:   # never write through a hard link into another copy
            os.remove(p)
        open(p + ".tmp", "wb").write(data)
        os.replace(p + ".tmp", p)
    after = lp1_lnv.components(nm)
    with open(os.path.join(d, "grapple.txt"), "w", newline="\r\n") as f:
        f.write("# Squad2 2026-11-08: grapple links of %s (lp1_grapple.py). One per line:\n" % stage)
        f.write("# n  foot x y z  aim x y z  land x y z  height_cm  top_island bottom_island\n")
        for r in rows:
            f.write("%d\t%s\t%s\t%s\t%d\t%d\t%d\n" % (r["n"], " ".join("%.1f" % x for x in r["foot"]),
                                                      " ".join("%.1f" % x for x in r["aim"]),
                                                      " ".join("%.1f" % x for x in r["land"]), r["height"],
                                                      r["top_island"], r["bottom_island"]))
    json.dump(dict(stage=stage, generated_by="lp1_grapple.py (Squad2 2026-11-08)", source=os.path.relpath(src, ROOT),
                   attr="0x800", links=rows, islands_before=len(lp1_lnv.components(m)), islands_after=len(after),
                   biggest_after=len(after[0])),
              open(os.path.join(d, "report.json"), "w"), indent=1)
    red = os.path.join(lpc, "redirect_grapple_%s.txt" % stage)
    with open(red, "w", newline="\r\n") as f:
        f.write("# Squad2 2026-11-08: %s nav mesh with grapple links (lp1_grapple.py); loaded in front of the stage's\n" % stage)
        f.write("# tables by lp1_grapple.cpp ([LP1Test] GrappleNav=1).\n")
        f.write("rAINavigationMeshList\tlpc\\%s\\walk_%s\\Navi\tlpc\\%s\\grapple\\Navi\n" % (stage, WALK_AREA, stage))
    log("wrote %s (%d links, islands %d -> %d), grapple.txt, report.json, %s" % (
        os.path.relpath(os.path.join(d, "Navi.lnv"), root), len(rows), len(lp1_lnv.components(m)), len(after),
        os.path.relpath(red, root)))
    return rows


def main():
    if len(sys.argv) > 1 and sys.argv[1] == "survey":
        import safeargs
        safeargs.check(__doc__)
        for st in sys.argv[2:]:
            try:
                run(st, GAME, 200.0, 1000.0, 4, write_files=False)
            except FileNotFoundError as e:
                print(st, "missing", e)
        return
    ap = argparse.ArgumentParser()
    ap.add_argument("stage")
    ap.add_argument("--root", default=GAME, help="game copy to write into (default game\\LP2)")
    ap.add_argument("--min-h", type=float, default=200.0)
    ap.add_argument("--max-h", type=float, default=1000.0)
    ap.add_argument("--per-pair", type=int, default=4)
    a = ap.parse_args()
    if os.path.exists(os.path.join(ROOT, "work", "STOP")):
        print("work\\STOP exists: not started")
        return
    run(a.stage, a.root, a.min_h, a.max_h, a.per_pair)


if __name__ == "__main__":
    main()
