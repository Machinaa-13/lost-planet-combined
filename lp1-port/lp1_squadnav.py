"""Squad3 2026-11-24: the s223 squad's walk graph for the DLL's path planner (lp1_squadnav.cpp).

Reads the stage's nav mesh with the grapple links (lpc\\<stage>\\grapple\\Navi.lnv from lp1_grapple.py; falls back to
lpc\\<stage>\\walk_<area>\\Navi.lnv) and writes lpc\\<stage>\\squad\\nav.txt: vertices and triangles with their
directed neighbour edges and attribute (0x800 = grapple link). New file only; never touches Capcom files.

  python lp1_squadnav.py s223 [--root <game copy>]      (default game\\LP2; then relink the copies)
"""
import argparse, math, os, sys
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import lp1_lnv

ROOT = r"D:\Lost Planet Combined"
GAME = os.path.join(ROOT, "game", "LP2")


def find_mesh(root, stage):
    lpc = os.path.join(root, "nativePC", "lpc", stage)
    for p in (os.path.join(lpc, "grapple", "Navi.lnv"),):
        if os.path.exists(p):
            return p
    for d in sorted(os.listdir(lpc)) if os.path.isdir(lpc) else []:
        p = os.path.join(lpc, d, "Navi.lnv")
        if d.startswith("walk_") and os.path.exists(p):
            return p
    return None


def jump_links(V, P, dy_min=60.0, dy_max=160.0, out_cm=60.0, min_len=60.0):
    """Steps LP1's squad jumps up and down (LP1 act 0x0400; s223's pit -> hm41_move[0x3C] is 1.3 m): from a boundary
    edge of a triangle (no neighbour there), 60 cm out at 1/4, 1/2, 3/4 of the edge, a floor 60..160 cm higher.
    One link per edge (the first point that has one). Returns (lower, edge, upper, edge, takeoff xyz, landing xyz)."""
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
                    links.append((ti, e, tj, -1, (tx, ty, tz), (lx, y, lz)))
                    break
    return links


def run(stage, root):
    src = find_mesh(root, stage) or find_mesh(GAME, stage)
    if not src:
        raise SystemExit("no nav mesh for %s (run lp1_grapple.py %s first)" % (stage, stage))
    m = lp1_lnv.read(open(src, "rb").read())[0]
    V, P = m["verts"], m["polys"]
    out_dir = os.path.join(root, "nativePC", "lpc", stage, "squad")
    os.makedirs(out_dir, exist_ok=True)
    p = os.path.join(out_dir, "nav.txt")
    if os.path.exists(p) and os.stat(p).st_nlink > 1:   # never write through a hard link into another copy
        os.remove(p)
    links = 0
    jumps = jump_links(V, P)
    with open(p + ".tmp", "w", newline="\r\n") as f:
        f.write("# Squad3 2026-11-24: %s walk graph for lp1_squadnav.cpp (lp1_squadnav.py, from %s)\n" % (
            stage, os.path.relpath(src, root)))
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
        os.path.relpath(p, root), len(V), len(P), links, len(jumps), os.path.relpath(src, root)))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("stage")
    ap.add_argument("--root", default=GAME)
    a = ap.parse_args()
    if os.path.exists(os.path.join(ROOT, "work", "STOP")):
        raise SystemExit("work\\STOP exists: not started")
    run(a.stage, a.root)


if __name__ == "__main__":
    main()
