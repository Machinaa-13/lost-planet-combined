"""LP1 deep snow: draw the drift where people stand in it (Match, 2026-11-08; smooth offset: Drift2, 2026-11-08).
Python 3 stdlib only.

python lp1_deepsnow.py [stage ...] [--out <game>\\nativePC\\lpc] [--dry] [--max-drop 60] [--mode smooth|snap]
                       [--radius 150] [--force]

Chris (2026-11-08, s104): "the snow is still high in the entrance to the parking lot". Measured (Match):
  - walk heights are LP1's (player settles at y -17044 in LP1 and -17043 in ours at (-6900, 1500));
  - LP1's bullet SBC (tamas) has two layers over a drift: the deep-snow face (attribute 0x80000200, Havok material 1,
    the surface people stand on) and, 30-40 cm above it, a 0x80000100 face (bullets only, not in Havok). The scenery
    snow mesh (Fyuki01 materials) sits on that upper layer (s104 uwamono8 meshes at -17008);
  - real LP1 (LP1 door, same free-camera pose 2.5 m from Wayne) shows his boots on the snow, the drift under the
    overpass lower than ours; ours had him knee-deep. Lowering s104's two drift meshes 36 cm in a test copy gave
    LP1's picture (shots work\\scratch\\match\\shots\\match_wade_drift.png / ours_before_ / ours_test36_).
How LP1 draws it lower is not found (no deep-snow vertex offset in the mesh data or flags); this reproduces the result.

--mode smooth (default, Drift2 2026-11-08). Chris (18:21, s104): "the snow textures ... are blocky". The first version
(--mode snap) moved only the vertices lying within 8 cm of a 0x80000100 face onto the deep face below. s104's snow
render mesh is denser than the collision and sits +-5..20 cm around the fluff face (only ~60 % of its vertices within
8 cm), so neighbouring vertices moved 0 and 35-60 cm: 18,000 of 32,000 touched triangles were torn (zimen / zimen2 /
uwamono8 big flat facets), and single wall / fence / building vertices on the snow line were pulled down into dark
spikes (base, uwamono1-7). Smooth mode instead lowers every scenery vertex by one continuous drop field:
  - the drift depth D = fluff face - deep face below it (0 where there is no deep face), sampled on a 50 cm lattice
    (one entry per fluff layer, so stacked layers stay apart);
  - per vertex: a Gaussian average (sigma radius/2, out to --radius) of the lattice depths of the fluff layer nearest
    to that vertex, times a vertical weight (1 within -15..+25 cm of that fluff face, fading to 0 over 40 cm), so the
    snow surface and whatever meets it (wall feet, fences) move together and the drift edges ramp out over ~1.5 m;
  - the drop is a continuous function of position: shared / duplicated vertices (lightmap and _AM layers, LODs, seams
    between models) move identically, nothing tears; normals are turned with the drop field's slope; mesh / model
    bounds are recomputed.
At Match's measuring point (the parking drift, -6900 1500) the drop is the full depth (35 cm), as before.

Per stage it rewrites the stage's converted scenery models in place (lpc\\scr\\stageN\\<stage>\\*.mod, temp + replace,
so a hard-linked game copy keeps the old file) and writes lpc\\<stage>\\deepsnow_report.json. ALWAYS run it on fresh
stage_mod.py output: stage_mod rewrites the models from LP1, this lowers them. The report keeps each model's hash
before / after; a model whose hash is the recorded "after" is skipped (already lowered), so running it twice is safe.
--force lowers again regardless. Stages without a 0x80000200 layer are left alone.
"""
# Match 2026-11-08: new file (LP1 deep-snow drift drawn at the deep-snow walk height)
# Drift2 2026-11-08: smooth drop field (default) instead of the per-vertex snap (blocky snow); idempotent per model
import argparse, hashlib, json, math, os, struct, sys
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mtlib, lp1_geo, lp1_mod

SRC1 = os.path.join(mtlib.ROOT, "source-files", "LP1")
GAME_LPC = os.path.join(mtlib.ROOT, "game", "LP2", "nativePC", "lpc")
DEEP, FLUFF = 0x80000200, 0x80000100
CELL = 200.0
ON_FLUFF = 8.0          # snap mode: a vertex is "on" the fluff layer within this distance (cm)
MIN_DROP = 10.0         # snap mode
SKIP = ("sora", "enkei", "lpc_backdrop", "lpc_ocean")
# smooth mode
LATTICE = 50.0          # drift-depth lattice step (cm)
RADIUS = 150.0          # horizontal smoothing radius (cm); Gaussian sigma = RADIUS / 2
BAND_LO, BAND_HI = -15.0, 25.0   # vertex height - fluff height with full weight (cm)
RAMP = 40.0             # weight fades to 0 over this much beyond the band (cm)
MIN_MOVE = 0.5          # vertices that would move less than this stay (cm)


def tamas(stage):
    a = mtlib.Arc(os.path.join(SRC1, stage + ".arc"))
    for e in a.entries:
        n = e.name.lower().replace("/", "\\")
        if n.endswith("\\tamas" + stage[1:]) or n.endswith("\\tamas" + stage):
            return lp1_geo.Lp1Collision(e.data)
    for e in a.entries:   # any tamas* collision in the stage archive
        if "\\tamas" in e.name.lower():
            return lp1_geo.Lp1Collision(e.data)
    return None


class Grid:
    """x/z grid of triangles (y at a point by barycentric interpolation)."""
    def __init__(self, tris):
        self.tris, self.cells = tris, {}
        for i, (a, b, c) in enumerate(tris):
            x0, x1 = min(a[0], b[0], c[0]), max(a[0], b[0], c[0])
            z0, z1 = min(a[2], b[2], c[2]), max(a[2], b[2], c[2])
            for gx in range(int(math.floor(x0 / CELL)), int(math.floor(x1 / CELL)) + 1):
                for gz in range(int(math.floor(z0 / CELL)), int(math.floor(z1 / CELL)) + 1):
                    self.cells.setdefault((gx, gz), []).append(i)

    def heights(self, x, z):
        out = []
        for i in self.cells.get((int(math.floor(x / CELL)), int(math.floor(z / CELL))), ()):
            a, b, c = self.tris[i]
            v0 = (c[0] - a[0], c[2] - a[2]); v1 = (b[0] - a[0], b[2] - a[2]); v2 = (x - a[0], z - a[2])
            den = v0[0] * v1[1] - v1[0] * v0[1]
            if abs(den) < 1e-9:
                continue
            u = (v2[0] * v1[1] - v1[0] * v2[1]) / den
            v = (v0[0] * v2[1] - v2[0] * v0[1]) / den
            if u >= -1e-4 and v >= -1e-4 and u + v <= 1 + 1e-4:
                out.append(a[1] + u * (c[1] - a[1]) + v * (b[1] - a[1]))
        return out

    def near(self, x, z, r):
        """any triangle in the cells within r of (x, z)"""
        for gx in range(int(math.floor((x - r) / CELL)), int(math.floor((x + r) / CELL)) + 1):
            for gz in range(int(math.floor((z - r) / CELL)), int(math.floor((z + r) / CELL)) + 1):
                if (gx, gz) in self.cells:
                    return True
        return False


class DropField:
    """Continuous drift drop: lattice of (fluff height, depth) per fluff layer, Gaussian-filtered per vertex."""
    def __init__(self, gd, gf, max_drop, radius=RADIUS):
        self.gd, self.gf, self.max_drop, self.radius = gd, gf, max_drop, radius
        self.cache = {}
        r = int(math.ceil(radius / LATTICE))
        s2 = 2.0 * (radius / 2.0) ** 2
        self.offs = [(i, j, math.exp(-((i * LATTICE) ** 2 + (j * LATTICE) ** 2) / s2))
                     for i in range(-r, r + 1) for j in range(-r, r + 1)
                     if (i * LATTICE) ** 2 + (j * LATTICE) ** 2 <= radius ** 2 + 1e-6]

    def depth(self, gap):
        """drift depth used for a fluff-to-deep gap: the gap up to max_drop, then tapering back to 0 (no jump)"""
        if gap <= 0:
            return 0.0
        if gap <= self.max_drop:
            return gap
        return max(0.0, 2.0 * self.max_drop - gap)

    def point(self, i, j):
        k = (i, j)
        v = self.cache.get(k)
        if v is None:
            x, z = i * LATTICE, j * LATTICE
            fl = self.gf.heights(x, z)
            dp = self.gd.heights(x, z)
            v = []
            for f in sorted(set(round(h, 1) for h in fl)):
                below = [h for h in dp if h <= f + 2.0]
                v.append((f, self.depth(f - max(below)) if below else 0.0))
            self.cache[k] = v
        return v

    @staticmethod
    def weight(d):
        if BAND_LO <= d <= BAND_HI:
            return 1.0
        if d > BAND_HI:
            return max(0.0, 1.0 - (d - BAND_HI) / RAMP)
        return max(0.0, 1.0 - (BAND_LO - d) / RAMP)

    def drop(self, x, y, z):
        if not self.gf.near(x, z, self.radius):
            return 0.0
        ci, cj = int(round(x / LATTICE)), int(round(z / LATTICE))
        # Gaussian weights around the vertex itself (not the lattice point): continuous in x / z
        sw = acc = 0.0
        s2 = 2.0 * (self.radius / 2.0) ** 2
        r2 = (self.radius + LATTICE) ** 2
        for di, dj, _ in self.offs:
            i, j = ci + di, cj + dj
            dx, dz = i * LATTICE - x, j * LATTICE - z
            q = dx * dx + dz * dz
            if q > r2:
                continue
            g = math.exp(-q / s2) * max(0.0, 1.0 - q / r2)
            sw += g
            ents = self.point(i, j)
            if not ents:
                continue
            f, dd = min(ents, key=lambda e: abs(e[0] - y))
            if dd:
                acc += g * dd * self.weight(y - f)
        return acc / sw if sw else 0.0


def scr_dir(out_root, stage):
    for n in range(1, 7):
        d = os.path.join(out_root, "scr", "stage%d" % n, stage)
        if os.path.isdir(d):
            return d
    return None


def _md5(b):
    return hashlib.md5(b).hexdigest()


def _turn_normal(vb, o, gx, gz):
    """normal (u8x4 biased at +12) of a surface displaced by y' = y - drop(x, z): n' = (nx + gx ny, ny, nz + gz ny)"""
    n = [(vb[o + 12 + i] - 127) / 127.0 for i in range(3)]
    m = [n[0] + gx * n[1], n[1], n[2] + gz * n[1]]
    l = math.sqrt(sum(c * c for c in m)) or 1.0
    for i in range(3):
        vb[o + 12 + i] = max(0, min(255, int(round(m[i] / l * 127.0 + 127.0))))


def lower_model(m, mode, field, gd, gf, max_drop):
    """returns (moved vertex count, max drop, torn-triangle count after) and updates m in place"""
    vb = bytearray(m.vb)
    moved, seen, maxd = {}, set(), 0.0
    for me in m.meshes:
        st, base = me["stride"], me.get("voff", 0)
        for k in range(me["vstart"], me["vstart"] + me["vcount"]):
            o = base + k * st
            if o in seen or o + 12 > len(vb):
                continue
            seen.add(o)
            x, y, z = struct.unpack_from("<3f", vb, o)
            if mode == "snap":
                if not any(abs(h - y) <= ON_FLUFF for h in gf.heights(x, z)):
                    continue
                below = [h for h in gd.heights(x, z) if MIN_DROP <= y - h <= max_drop]
                if not below:
                    continue
                d = y - max(below)
            else:
                d = field.drop(x, y, z)
                if d < MIN_MOVE:
                    continue
                if st >= 16:
                    e = 25.0
                    gx = (field.drop(x + e, y, z) - field.drop(x - e, y, z)) / (2 * e)
                    gz = (field.drop(x, y, z + e) - field.drop(x, y, z - e)) / (2 * e)
                    if abs(gx) > 1e-4 or abs(gz) > 1e-4:
                        _turn_normal(vb, o, gx, gz)
            struct.pack_into("<f", vb, o + 4, y - d)
            moved[o] = d
            maxd = max(maxd, d)
    if not moved:
        return 0, 0.0, 0
    m.vb = bytes(vb)
    # torn triangles (the snap's blocky facets / spikes): the vertices of one triangle moved more than 20 cm apart AND
    # more than a quarter of the triangle's horizontal size apart (a smooth drop over a big or upright triangle, e.g.
    # a wall whose foot follows the snow, is not a tear)
    torn = 0
    for me in m.meshes:
        base, st = me["voff"], me["stride"]
        idx = m.indices[me["istart"]:me["istart"] + me["icount"]]
        for t in range(0, len(idx) - 2, 3):
            os3 = [base + st * k for k in idx[t:t + 3]]
            ds = [moved.get(o, 0.0) for o in os3]
            dd = max(ds) - min(ds)
            if dd <= 20.0:
                continue
            P = [struct.unpack_from("<f", vb, o)[0] for o in os3], [struct.unpack_from("<f", vb, o + 8)[0] for o in os3]
            size = max(math.hypot(P[0][a] - P[0][b], P[1][a] - P[1][b]) for a, b in ((0, 1), (1, 2), (2, 0)))
            ys = [struct.unpack_from("<f", vb, o + 4)[0] + dv for o, dv in zip(os3, ds)]   # before the move
            if max(ys) - min(ys) > size:      # upright (wall, fence post): its foot follows the snow
                continue
            if dd > 0.25 * size:
                torn += 1
    # bounds: per-mesh boxes and the model box / sphere (the lowered parts may stick out under the old ones)
    if len(m.boxes) == len(m.meshes) and all(me["nbox"] == 1 for me in m.meshes):
        allp = []
        for n, me in enumerate(m.meshes):
            used, P = m.mesh_positions(me)
            allp += P
            if P:
                m.boxes[n] = lp1_mod.bounds_record(P)
        if allp:
            mn, mx, sph = lp1_mod.model_bounds(allp)
            m.bmin = tuple(mn) + (m.bmin[3],)
            m.bmax = tuple(mx) + (m.bmax[3],)
            m.sphere = tuple(sph)
    return len(moved), maxd, torn


def convert_stage(stage, out_root, dry=False, max_drop=60.0, mode="smooth", radius=RADIUS, force=False):
    col = tamas(stage)
    rep = dict(stage=stage, mode=mode, max_drop=max_drop, radius=radius, models={}, moved=0)
    if col is None:
        rep["skipped"] = "no tamas collision"
        return rep
    static = [k for k, p in enumerate(col.parts) if p.get("part_id", -1) == -1] or [0]
    fp = col.face_part if len(col.face_part) == len(col.faces) else [static[0]] * len(col.faces)
    deep = [tuple(col.verts[f[k]] for k in range(3)) for f, p in zip(col.faces, fp) if f[3] == DEEP and p in static]
    fluff = [tuple(col.verts[f[k]] for k in range(3)) for f, p in zip(col.faces, fp) if f[3] == FLUFF and p in static]
    rep.update(deep_faces=len(deep), fluff_faces=len(fluff))
    if not deep or not fluff:
        rep["skipped"] = "no deep-snow / fluff layers"
        return rep
    gd, gf = Grid(deep), Grid(fluff)
    field = DropField(gd, gf, max_drop, radius) if mode == "smooth" else None
    d = scr_dir(out_root, stage)
    if d is None:
        rep["skipped"] = "no converted scenery folder"
        return rep
    rp = os.path.join(out_root, stage, "deepsnow_report.json")
    old = {}
    try:
        old = json.load(open(rp)).get("hashes", {})
    except (OSError, ValueError):
        pass
    rep["hashes"] = {}
    for fn in sorted(os.listdir(d)):
        if not fn.endswith(".mod") or os.path.splitext(fn)[0].lower() in SKIP:
            continue
        p = os.path.join(d, fn)
        data = open(p, "rb").read()
        h_in = _md5(data)
        if not force and old.get(fn, {}).get("out") == h_in:
            rep["models"][fn] = "already lowered (hash = last run's output)"
            rep["hashes"][fn] = old[fn]
            continue
        try:
            m = lp1_mod.Lp2Model(data)
        except Exception as ex:
            rep["models"][fn] = "unreadable: %s" % ex
            continue
        n, maxd, torn = lower_model(m, mode, field, gd, gf, max_drop)
        if n:
            out = m.encode()
            rep["models"][fn] = dict(moved=n, max_drop=round(maxd, 1), torn_triangles=torn)
            rep["moved"] += n
            rep["hashes"][fn] = {"in": h_in, "out": _md5(out)}
            if not dry:
                tmp = p + ".tmp"
                with open(tmp, "wb") as f:
                    f.write(out)
                os.replace(tmp, p)
    if not dry:
        os.makedirs(os.path.dirname(rp), exist_ok=True)
        with open(rp + ".tmp", "w") as f:
            json.dump(rep, f, indent=1)
        os.replace(rp + ".tmp", rp)
    return rep


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("stages", nargs="*")
    ap.add_argument("--out", default=GAME_LPC)
    ap.add_argument("--dry", action="store_true")
    ap.add_argument("--max-drop", type=float, default=60.0)
    ap.add_argument("--mode", choices=("smooth", "snap"), default="smooth",
                    help="smooth: continuous drop field (default); snap: Match's first version (blocky)")
    ap.add_argument("--radius", type=float, default=RADIUS, help="smooth: horizontal filter radius (cm)")
    ap.add_argument("--force", action="store_true", help="lower again even if a model is already the last output")
    a = ap.parse_args()
    stages = a.stages or ["s104"]
    for s in stages:
        if any(os.path.exists(os.path.join(w, "STOP")) for w in (mtlib.WORK, os.path.join(mtlib.ROOT, "work"))):
            print("STOP file found; stopping before", s)
            break
        r = convert_stage(s, a.out, a.dry, a.max_drop, a.mode, a.radius, a.force)
        print(s, {k: v for k, v in r.items() if k not in ("models", "hashes")}, r.get("models"))


if __name__ == "__main__":
    main()
