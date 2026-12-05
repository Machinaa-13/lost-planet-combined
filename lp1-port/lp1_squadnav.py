"""Squad3 2026-11-24: the s223 squad's walk graph for the DLL's path planner (lp1_squadnav.cpp).

Reads the stage's nav mesh with the grapple links (lpc\\<stage>\\grapple\\Navi.lnv from lp1_grapple.py; falls back to
lpc\\<stage>\\walk_<area>\\Navi.lnv) and writes lpc\\<stage>\\squad\\nav.txt: vertices and triangles with their
directed neighbour edges and attribute (0x800 = grapple link). New file only; never touches Capcom files.

  python lp1_squadnav.py s223 [--root <game folder> | --out LP2<x>] [--no-walls]   (default game\LP2; then relink)
"""
import argparse, math, os, sys
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import lp1_lnv

ROOT = os.path.dirname(os.path.dirname(HERE))     # BuildAll 2026-12-04: was a hard-coded D:\Lost Planet Combined (build_all's --out never reached it)
GAME = os.path.join(ROOT, "game", "LP2")


def _rel(p, root):
    try:
        return os.path.relpath(p, root)
    except ValueError:   # another drive
        return p


def lpc_of(root):
    """root = a game folder (its nativePC\lpc) or, for --out, an lpc folder itself (the train's --data convention)."""
    sub = os.path.join(root, "nativePC", "lpc")
    return sub if os.path.isdir(os.path.join(root, "nativePC")) or not os.path.isdir(root) else root


def find_mesh(root, stage):
    lpc = os.path.join(lpc_of(root), stage)
    for p in (os.path.join(lpc, "grapple", "Navi.lnv"),):
        if os.path.exists(p):
            return p
    for d in sorted(os.listdir(lpc)) if os.path.isdir(lpc) else []:
        p = os.path.join(lpc, d, "Navi.lnv")
        if d.startswith("walk_") and os.path.exists(p):
            return p
    return None


def jump_links(V, P, dy_min=60.0, dy_max=160.0, out_cm=60.0, min_len=30.0, col=None):
    """Steps LP1's squad jumps up and down (LP1 act 0x0400; s223's pit -> hm41_move[0x3C] is 1.3 m): from a boundary
    edge of a triangle (no neighbour there), 60 cm out at 1/4, 1/2, 3/4 of the edge, a floor 60..160 cm higher.
    One link per edge (the first point that has one). Returns (lower, edge, upper, edge, takeoff xyz, landing xyz).
    With col (load_walls), a step whose way over (40 and 100 cm above the landing) hits a wall is left out (Squad4)."""
    def cen(q):
        return [sum(V[i][k] for i in q["vi"][:3]) / 3.0 for k in range(3)]
    grid = {}
    for ti, q in enumerate(P):
        xs = [V[i][0] for i in q["vi"][:3]]
        zs = [V[i][2] for i in q["vi"][:3]]
        for gx in range(int(min(xs) // 400), int(max(xs) // 400) + 1):
            for gz in range(int(min(zs) // 400), int(max(zs) // 400) + 1):
                grid.setdefault((gx, gz), []).append(ti)

    def floor_at(x, z):
        out = []
        for ti in grid.get((int(x // 400), int(z // 400)), []):
            A, B, C = (V[i] for i in P[ti]["vi"][:3])
            d = (B[2] - C[2]) * (A[0] - C[0]) + (C[0] - B[0]) * (A[2] - C[2])
            if abs(d) < 1e-6:
                continue
            l1 = ((B[2] - C[2]) * (x - C[0]) + (C[0] - B[0]) * (z - C[2])) / d
            l2 = ((C[2] - A[2]) * (x - C[0]) + (A[0] - C[0]) * (z - C[2])) / d
            l3 = 1 - l1 - l2
            if min(l1, l2, l3) >= -0.01:
                out.append((ti, l1 * A[1] + l2 * B[1] + l3 * C[1]))
        return out

    links = []
    for ti, q in enumerate(P):
        used = {e[2] for e in q["edges"]}
        c = cen(q)
        for e in range(3):
            if e in used:
                continue
            A, B = V[q["vi"][e]], V[q["vi"][(e + 1) % 3]]
            dx, dz = B[0] - A[0], B[2] - A[2]
            L = math.hypot(dx, dz)
            if L < min_len:
                continue
            nx, nz = -dz / L, dx / L
            if (c[0] - A[0]) * nx + (c[2] - A[2]) * nz > 0:   # outward = away from the triangle
                nx, nz = -nx, -nz
            for t in (0.5, 0.25, 0.75):
                tx, tz = A[0] + dx * t, A[2] + dz * t
                ty = A[1] + (B[1] - A[1]) * t
                lx, lz = tx + nx * out_cm, tz + nz * out_cm
                hit = [(tj, y) for tj, y in floor_at(lx, lz) if tj != ti and dy_min <= y - ty <= dy_max]
                if hit:
                    tj, y = min(hit, key=lambda h: h[1])
                    if col is not None and any(col.hits((tx - nx * 20, y + h, tz - nz * 20), (lx, y + h, lz))
                                               for h in (40.0, 100.0)):
                        continue
                    links.append((ti, e, tj, -1, (tx, ty, tz), (lx, y, lz)))
                    break
    return links


# ------------------------------------------------------------------ walls the mesh doesn't know (Squad4 2026-11-24)
# LP1's walk floors run on under its walls (s223: one 72 floor triangle reaches from z -51327 to -56881 under the
# 6 m thick wall at z -54523 .. -55118 west of the pit), and Squad2's mesh keeps those floor faces as they are, so a
# straight line "on the mesh" can go through a wall. LP1's own characters are stopped by the walk collision's walls.
# Here: (1) triangles that a wall crosses inside are bisected (longest edge first, conforming) down to ~60 cm,
# (2) every neighbour edge whose crossing (centroid -> edge middle -> neighbour's centroid, 45 and 100 cm over the
# floor) hits a wall of LP1's walk collision is dropped both ways, (3) jump steps through a wall are dropped.

WALL_NY = 0.3          # |normal.y| below this = a wall face
WALL_H = (45.0, 100.0)  # test heights over the floor (cm): low curbs (< 45 cm) and overhangs (> 1 m) don't cut
REFINE_MAX = 60.0      # cm: longest edge of a triangle a wall crosses inside, after bisection
INSET = 10.0           # cm: a wall only on a triangle's rim (within 10 cm) doesn't need a bisection
CLEAR = 30.0           # cm: a crossing that passes closer than this to a wall (at 45 cm) is too narrow to walk


def load_walls(stage):
    """LP1's walk collision (rScrList kind 1, static parts) wall faces, in lp1_grapple.Collision for segment tests,
    plus their xz footprints [(x0, z0, x1, z1, ylo, yhi)] in a 4 m grid for the bisection test."""
    import mtlib, lp1_geo, build_stage, lp1_grapple
    arc = mtlib.Arc(os.path.join(ROOT, "source-files", "LP1", stage + ".arc"))
    cols = [lp1_geo.Lp1Collision(e.data) for _, _, kind, e in build_stage.lp1_collisions(arc) if kind == 1]
    col = lp1_grapple.Collision(cols)
    walls = []
    for t in col.tris:
        nrm = lp1_grapple.cross(lp1_grapple.sub(t[1], t[0]), lp1_grapple.sub(t[2], t[0]))
        L = lp1_grapple.length(nrm)
        if L < 1e-6 or abs(nrm[1] / L) >= WALL_NY:
            continue
        walls.append(t)
    col.tris = walls
    col.grid = {}
    foot = []
    for i, t in enumerate(walls):
        # footprint = the two xz points farthest apart
        a, b = max(((p, q) for p in t for q in t), key=lambda pq: (pq[0][0] - pq[1][0]) ** 2 + (pq[0][2] - pq[1][2]) ** 2)
        foot.append((a[0], a[2], b[0], b[2], min(p[1] for p in t), max(p[1] for p in t)))
        x0, x1 = min(p[0] for p in t), max(p[0] for p in t)
        z0, z1 = min(p[2] for p in t), max(p[2] for p in t)
        for gx in range(int(x0 // col.CELL), int(x1 // col.CELL) + 1):
            for gz in range(int(z0 // col.CELL), int(z1 // col.CELL) + 1):
                col.grid.setdefault((gx, gz), []).append(i)
    col.foot = foot
    return col


def _clip_inside(p, q, tri, inset):
    """Does the xz segment p -> q pass through triangle tri (3 xz points) shrunk by `inset` cm? (Cyrus-Beck)"""
    t0, t1 = 0.0, 1.0
    area = (tri[1][0] - tri[0][0]) * (tri[2][1] - tri[0][1]) - (tri[2][0] - tri[0][0]) * (tri[1][1] - tri[0][1])
    s = 1.0 if area > 0 else -1.0
    dx, dz = q[0] - p[0], q[1] - p[1]
    for k in range(3):
        a, b = tri[k], tri[(k + 1) % 3]
        ex, ez = b[0] - a[0], b[1] - a[1]
        L = math.hypot(ex, ez)
        if L < 1e-6:
            return False
        nx, nz = -ez * s / L, ex * s / L          # inward normal
        f0 = (p[0] - a[0]) * nx + (p[1] - a[1]) * nz - inset   # >= 0 inside
        fd = dx * nx + dz * nz
        if abs(fd) < 1e-9:
            if f0 < 0:
                return False
            continue
        t = -f0 / fd
        if fd > 0:
            t0 = max(t0, t)
        else:
            t1 = min(t1, t)
        if t0 > t1:
            return False
    return True


def cut_walls(V, P, col, refine_max=REFINE_MAX, log=print):
    """Returns (V, P) in the same dict form as lp1_lnv ({"vi", "lst", "edges": [(nb, 0, localEdge, 0)]}), with the
    triangles walls cross bisected and the neighbour edges through walls dropped. Grapple-link triangles (attribute
    != 0) are kept as they are. A join that isn't a shared edge (Squad2's drop / island joins, up to 45 cm apart) goes
    over to the pieces: each piece of the joined edge joins the nearest piece of the other triangle."""
    V = [list(v) for v in V]
    T = []        # [a, b, c]
    attr = []
    conn = []     # per edge: had a neighbour (shared edge) in the source mesh / is new inside a split triangle
    keep = []     # per source triangle: its non-shared joins [(local edge, source nb)]
    src = []      # source triangle
    oe = []       # per edge: the source triangle's edge it lies on (-1 = new, inside a split triangle)
    frozen = set()
    for ti, q in enumerate(P):
        vi = list(q["vi"][:3])
        a = q["lst"][0] if q.get("lst") else 0
        cs, ks = [False] * 3, []
        for (nb, _, k, _d) in q["edges"]:
            x, y = vi[k], vi[(k + 1) % 3]
            nv = P[nb]["vi"][:3]
            if any((nv[j], nv[(j + 1) % 3]) in ((y, x), (x, y)) for j in range(3)):
                cs[k] = True
            else:
                ks.append((k, nb))
        if a:
            frozen.add(ti)
        T.append(vi); attr.append(a); conn.append(cs); keep.append(ks); src.append(ti); oe.append([0, 1, 2])
    alive = [True] * len(T)
    emap = {}

    def ekey(x, y):
        return (x, y) if x < y else (y, x)

    def add_edges(t):
        for k in range(3):
            emap.setdefault(ekey(T[t][k], T[t][(k + 1) % 3]), set()).add(t)

    def del_edges(t):
        for k in range(3):
            emap[ekey(T[t][k], T[t][(k + 1) % 3])].discard(t)

    for t in range(len(T)):
        add_edges(t)
    mids = {}

    def elen(t, k):
        a, b = V[T[t][k]], V[T[t][(k + 1) % 3]]
        return math.hypot(a[0] - b[0], a[2] - b[2])

    def longest(t):
        return max(range(3), key=lambda k: elen(t, k))

    def split_edge(key):
        """bisect every live triangle that has edge `key`"""
        if key not in mids:
            a, b = V[key[0]], V[key[1]]
            V.append([(a[i] + b[i]) * 0.5 for i in range(3)])
            mids[key] = len(V) - 1
        m = mids[key]
        for t in list(emap.get(key, ())):
            k = next(k for k in range(3) if ekey(T[t][k], T[t][(k + 1) % 3]) == key)
            a, b, c = T[t][k], T[t][(k + 1) % 3], T[t][(k + 2) % 3]
            ca, cb, cc = conn[t][k], conn[t][(k + 1) % 3], conn[t][(k + 2) % 3]
            oa, ob, oc = oe[t][k], oe[t][(k + 1) % 3], oe[t][(k + 2) % 3]
            del_edges(t)
            alive[t] = False
            for tri, cs, os_ in (([a, m, c], [ca, True, cc], [oa, -1, oc]), ([m, b, c], [ca, cb, True], [oa, ob, -1])):
                T.append(tri); attr.append(attr[t]); conn.append(cs); src.append(src[t]); oe.append(os_)
                alive.append(True)
                add_edges(len(T) - 1)
                yield_new.append(len(T) - 1)

    def can_split(key):
        return not any(src[u] in frozen and u < len(P) for u in emap.get(key, ()))

    def lepp(t, depth=0):
        """Rivara: bisect t's longest edge after its neighbour's longest edge became the same edge"""
        if not alive[t]:
            return
        k = longest(t)
        key = ekey(T[t][k], T[t][(k + 1) % 3])
        if not can_split(key):
            return False
        for u in list(emap.get(key, ())):
            if u != t and alive[u] and depth < 30:
                ku = longest(u)
                if ekey(T[u][ku], T[u][(ku + 1) % 3]) != key and elen(u, ku) > elen(t, k) + 1e-3:
                    lepp(u, depth + 1)
        if alive[t] and key in emap and t in emap[key]:
            split_edge(key)
        return True

    def floor_y(t):
        return min(V[i][1] for i in T[t]), max(V[i][1] for i in T[t])

    def crossed(t):
        """a wall crosses t's inside at walking height"""
        xs = [V[i][0] for i in T[t]]; zs = [V[i][2] for i in T[t]]
        ylo, yhi = floor_y(t)
        tri = [(V[i][0], V[i][2]) for i in T[t]]
        seen = set()
        for gx in range(int(min(xs) // col.CELL), int(max(xs) // col.CELL) + 1):
            for gz in range(int(min(zs) // col.CELL), int(max(zs) // col.CELL) + 1):
                for w in col.grid.get((gx, gz), ()):
                    if w in seen:
                        continue
                    seen.add(w)
                    x0, z0, x1, z1, wl, wh = col.foot[w]
                    if wh < ylo + WALL_H[0] or wl > yhi + WALL_H[1]:
                        continue
                    if _clip_inside((x0, z0), (x1, z1), tri, INSET):
                        return True
        return False

    yield_new = []
    work = [t for t in range(len(T)) if t not in frozen and crossed(t)]
    first = len(work)
    skipped = 0
    while work:
        t = work.pop()
        if not alive[t] or max(elen(t, k) for k in range(3)) <= refine_max:
            continue
        yield_new.clear()
        if lepp(t) is False:
            skipped += 1
            continue
        work.extend(u for u in yield_new if alive[u] and crossed(u))
        if alive[t] and crossed(t):
            work.append(t)
    # renumber
    live = [t for t in range(len(T)) if alive[t]]
    newid = {t: i for i, t in enumerate(live)}
    pieces = {}   # source triangle -> its live pieces
    for t in live:
        pieces.setdefault(src[t], []).append(t)

    def cen(t):
        return [sum(V[i][k] for i in T[t]) / 3.0 for k in range(3)]

    def blocked(t, k, u):
        if attr[t] or attr[u]:
            return False
        a, b = V[T[t][k]], V[T[t][(k + 1) % 3]]
        mid = [(a[i] + b[i]) * 0.5 for i in range(3)]
        ct, cu = cen(t), cen(u)
        if abs(cu[1] - mid[1]) > 60.0:   # a drop join: the cliff under it is no wall to it
            return False
        for h in WALL_H:
            pts = ([ct[0], ct[1] + h, ct[2]], [mid[0], mid[1] + h, mid[2]], [cu[0], cu[1] + h, cu[2]])
            if col.hits(pts[0], pts[1]) or col.hits(pts[1], pts[2]):
                return True
        # the body's width: the same crossing 30 cm to either side (a 56 cm gap between a pillar and the pit's rim in
        # s223's tunnel is no way for a member; LP1's go through the pit)
        dx, dz = cu[0] - ct[0], cu[2] - ct[2]
        L = math.hypot(dx, dz)
        if L > 1e-3:
            ox, oz = -dz / L * CLEAR, dx / L * CLEAR
            h = WALL_H[0]
            for sgn in (1, -1):
                pts = [[p[0] + ox * sgn, p[1] + h, p[2] + oz * sgn] for p in (ct, mid, cu)]
                if col.hits(pts[0], pts[1]) or col.hits(pts[1], pts[2]):
                    return True
        return False

    out, cut = [], 0
    for t in live:
        edges = []
        for k in range(3):
            if not conn[t][k]:
                continue
            for u in emap.get(ekey(T[t][k], T[t][(k + 1) % 3]), ()):
                if u == t or not alive[u]:
                    continue
                if blocked(t, k, u):
                    cut += 1
                    continue
                edges.append((newid[u], 0, k, 0.0))
        for k in range(3):
            for (sk, nb) in keep[src[t]]:
                if oe[t][k] != sk or nb not in pieces:
                    continue
                a, b = V[T[t][k]], V[T[t][(k + 1) % 3]]
                mid = [(a[i] + b[i]) * 0.5 for i in range(3)]
                u = min(pieces[nb], key=lambda u: math.dist(cen(u), mid))
                if blocked(t, k, u):
                    cut += 1
                    continue
                edges.append((newid[u], 0, k, 0.0))
        out.append({"vi": list(T[t]), "lst": [attr[t]], "edges": edges})
    log("walls: %d wall faces; %d triangles crossed inside by a wall, %d -> %d triangles (bisected to <= %.0f cm; "
        "%d held: next to a grapple link), %d neighbour edges through a wall dropped" % (
            len(col.tris), first, len(P), len(out), refine_max, skipped, cut // 2))
    return V, out


def run(stage, root, walls=True):
    src = find_mesh(root, stage) or find_mesh(GAME, stage)
    if not src:
        raise SystemExit("no nav mesh for %s (run lp1_grapple.py %s first)" % (stage, stage))
    m = lp1_lnv.read(open(src, "rb").read())[0]
    V, P = m["verts"], m["polys"]
    col = None
    if walls:
        col = load_walls(stage)
        V, P = cut_walls(V, P, col)
    out_dir = os.path.join(lpc_of(root), stage, "squad")
    os.makedirs(out_dir, exist_ok=True)
    p = os.path.join(out_dir, "nav.txt")
    if os.path.exists(p) and os.stat(p).st_nlink > 1:   # never write through a hard link into another copy
        os.remove(p)
    links = 0
    jumps = jump_links(V, P, col=col)
    with open(p + ".tmp", "w", newline="\r\n") as f:
        f.write("# Squad3 2026-11-24: %s walk graph for lp1_squadnav.cpp (lp1_squadnav.py, from %s%s)\n" % (
            stage, _rel(src, root), "; cut by LP1's walk-collision walls, Squad4" if col else ""))
        f.write("# V x y z  |  T v0 v1 v2 attr n (neighbour localEdge) x n   (edge e = v[e] -> v[e+1]; directed)\n")
        f.write("counts %d %d\n" % (len(V), len(P)))
        for v in V:
            f.write("V %.1f %.1f %.1f\n" % tuple(v))
        for q in P:
            attr = q["lst"][0] if q.get("lst") else 0
            links += attr & 0x800 != 0
            vi = q["vi"][:3]
            ed = [(e[0], e[2]) for e in q["edges"]]
            f.write("T %d %d %d %d %d %s\n" % (vi[0], vi[1], vi[2], attr, len(ed), " ".join("%d %d" % e for e in ed)))
        f.write("# J lower edge upper edge  takeoff x y z  landing x y z   (a 60..160 cm step: LP1 act 0x0400 jump)\n")
        for (ti, ei, tj, ej, take, land) in jumps:
            f.write("J %d %d %d %d %.1f %.1f %.1f %.1f %.1f %.1f\n" % ((ti, ei, tj, ej) + tuple(take) + tuple(land)))
    os.replace(p + ".tmp", p)
    print("wrote %s: %d vertices, %d triangles (%d grapple-link triangles, %d jump steps) from %s" % (
        _rel(p, root), len(V), len(P), links, len(jumps), _rel(src, root)))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("stage")
    ap.add_argument("--root", default=GAME)
    ap.add_argument("--out", help="a game copy to write into instead of --root: a name (LP2w), its folder, or an "
                    "lpc folder (no nativePC inside: the train's --data --out)")
    ap.add_argument("--no-walls", action="store_true", help="keep the mesh as it is (Squad3's nav.txt, no wall cuts)")
    a = ap.parse_args()
    if os.path.exists(os.path.join(ROOT, "work", "STOP")):
        raise SystemExit("work\\STOP exists: not started")
    root = a.root
    if a.out:
        root = a.out if os.path.isabs(a.out) else os.path.join(ROOT, "game", a.out)
    run(a.stage, root, walls=not a.no_walls)


if __name__ == "__main__":
    main()
