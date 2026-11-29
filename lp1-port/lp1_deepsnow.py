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

    rims = None   # Lumen4 2026-11-24: Grid-like dict of rim points (x, z, allowed drop), see find_rims

    def drop(self, x, y, z):
        d = self._drop(x, y, z)
        if self.rims and d > 0.0:
            d = min(d, self.cap(x, z, d))
        return d

    def cap(self, x, z, d):
        """the snow may sink no deeper than a rim it meets: within RIM_R of a rim point the drop ramps from the rim's
        own drop up to the free drop (continuous in x / z)"""
        best = d
        for gx in range(int(math.floor((x - RIM_R) / CELL)), int(math.floor((x + RIM_R) / CELL)) + 1):
            for gz in range(int(math.floor((z - RIM_R) / CELL)), int(math.floor((z + RIM_R) / CELL)) + 1):
                for rx, rz, rd in self.rims.get((gx, gz), ()):
                    q = math.hypot(rx - x, rz - z)
                    if q < RIM_R:
                        t = max(0.0, (q - RIM_R0) / (RIM_R - RIM_R0))
                        t = t * t * (3.0 - 2.0 * t)
                        best = min(best, rd + (d - rd) * t)
        return best

    def _drop(self, x, y, z):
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


# SnowCover 2026-11-28: objects keep LP1's depth in the drift. LP1 places its target marks at the deep-snow face and
# draws the drift there at the 0x80000100 face 30-40 cm higher, so they stand half in the snow (s104's mark at
# (-7318, -17544, 10262): its foot 36 cm under the drawn snow, the coin 57 cm tall). convert_stage() lowers the drawn
# drift by the drop field; without the same drop under them the objects came out on top of the snow (Chris, 11-28:
# "some of them should be in snow"). object_sink() = how far our drawn snow moved above a placement: the drop at the
# lowest fluff face from 60 cm below to 150 cm above it (0 outside a drift). Used by lp1_osf.py (SNOW_SINK, target
# marks only: wrecks / drums are Havok bodies that settle on LP1's walk face, pickups sit 35 cm over their record).
_sink_fields = {}


def object_sink(stage, x, y, z, max_drop=60.0, radius=RADIUS):
    if stage not in _sink_fields:
        col = tamas(stage)
        f = None
        if col is not None:
            static = [k for k, p in enumerate(col.parts) if p.get("part_id", -1) == -1] or [0]
            fp = col.face_part if len(col.face_part) == len(col.faces) else [static[0]] * len(col.faces)
            deep = [tuple(col.verts[q[k]] for k in range(3)) for q, p in zip(col.faces, fp) if q[3] == DEEP and p in static]
            fluff = [tuple(col.verts[q[k]] for k in range(3)) for q, p in zip(col.faces, fp) if q[3] == FLUFF and p in static]
            if deep and fluff:
                f = DropField(Grid(deep), Grid(fluff), max_drop, radius)
        _sink_fields[stage] = f
    field = _sink_fields[stage]
    if field is None:
        return 0.0
    fl = sorted(h for h in field.gf.heights(x, z) if y - 60.0 <= h <= y + 150.0)
    if not fl or not any(h <= fl[0] + 2.0 for h in field.gd.heights(x, z)):
        return 0.0
    return field.drop(x, fl[0], z)


# SnowCover2 2026-11-28: LP1's wrecks are Havok bodies that settle at the start: measured in real LP1 (s104, LP1o, all
# 11 uOm8613 / uOm8602): each ends on the first walk surface (any up-facing tamas face but the bullets-only 0x80000100
# one) from 30 cm below to 50 cm above its record (k3 +43, k5 +36, k7 +26, k4 +6, a garage saloon -20), and stays put
# when there is none (k8: the deep face is 56 cm up). LP2's copies stay at the record. lp1_osf.py (CAR_SETTLE).
_walk_grids = {}


def settle_height(stage, x, y, z, below=30.0, above=50.0):
    """the walk surface an LP1 wreck at (x, y, z) settles on, or None"""
    if stage not in _walk_grids:
        col = tamas(stage)
        g = None
        if col is not None:
            tris = []
            for f in col.faces:
                if f[3] == FLUFF:
                    continue
                a, b, c = (col.verts[f[k]] for k in range(3))
                u = [b[i] - a[i] for i in range(3)]
                v = [c[i] - a[i] for i in range(3)]
                n = (u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0])
                ln = math.sqrt(n[0] ** 2 + n[1] ** 2 + n[2] ** 2) or 1.0
                if abs(n[1]) / ln > 0.5:
                    tris.append((a, b, c))
            g = Grid(tris) if tris else None
        _walk_grids[stage] = g
    g = _walk_grids[stage]
    if g is None:
        return None
    hs = [h for h in g.heights(x, z) if -below <= h - y <= above]
    return max(hs) if hs else None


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


# ---------------------------------------------------------------- uncovered lightmap texels (Lumen4, 2026-11-24)
# Blizzard (s104-WC04, the mound's black stair edge): lowering the drift uncovers the parts of rocks, walls and kerbs
# that sat under LP1's snow surface. LP1 baked those texels inside the snow: black. They are filled from the lit texels
# next to them (same lightmap), so the drop keeps the boots-on-snow height without black bands. A texel is uncovered
# when its surface point lay under a fluff face (snow surface) before the drop and lies above the lowered snow after it.
BURIED = 3.0            # cm below the fluff face counts as buried
# Rims (Lumen4 2026-11-24, s104-WC04 second cause): a rock / slab / kerb edge that stands at the snow surface drops
# less than the snow around it (its top is above the vertical band), so the lowered snow pulled away from it and showed
# its dark, never-lit side (the mound slab's black crescent, its stair-step = the snow layer's alpha edge). Around such
# rims the snow drops no deeper than the rim itself, ramping back to the full drop over RIM_R.
RIM_R0, RIM_R = 80.0, 200.0   # cm: full hold within RIM_R0 of a rim, back to the free drop at RIM_R
RIM_GAP = 5.0           # a non-snow vertex that drops this much less than the snow at its spot is a rim
RIM_NY = 0.6            # rims face up (normal y): the top of a slab / kerb, not a wall (the parking drift is all walls)
RIM_LO, RIM_HI = -10.0, 60.0   # rim vertices sit this close to the fluff face (cm)
REACH = 90.0            # only burial this close to the snow surface (deeper parts stay under the lowered snow too)
# (2026-11-24 second pass: the mound's band came from the drift mesh itself: vertices 5-50 cm under the fluff face were
# baked black by LP1 and are dragged down with the snow, so "moved" counts as uncovered too; light texels stay.)
FILL_PASSES = 48        # dilation passes (texels) from the lit neighbours
DARK = 60               # only candidate texels darker than this (0-255 average) are filled


def _is_snow(m, me):
    w = m.materials[(me["packed"] >> 12) & 0xFFF]
    bm = m.textures[w[3] - 1].lower() if w[3] else ""
    return "yuki" in bm.rsplit(chr(92), 1)[-1]


def find_rims(models, field, gf):
    """{grid cell: [(x, z, allowed drop)]} from the lightmapped vertices at the snow surface (rock, slab, kerb, and the
    snow mesh's own raised edges, e.g. the rim of the hole a slab sits in) that would drop RIM_GAP less than the
    snow surface there"""
    import lp1_mod as L
    rims, seen = {}, set()
    for m in models:
        for me in m.meshes:
            if me["vfmt"] not in (L.VF_LM, L.VF_LM_AM):
                continue
            for k in range(me["vstart"], me["vstart"] + me["vcount"]):
                o = me.get("voff", 0) + k * me["stride"]
                if o + 12 > len(m.vb):
                    continue
                x, y, z = struct.unpack_from("<3f", m.vb, o)
                if me["stride"] >= 16 and (m.vb[o + 13] - 127) / 127.0 < RIM_NY:
                    continue   # walls / fences: their feet follow the snow already; only flat tops (slabs, kerbs) hold it
                key = (round(x), round(y), round(z))
                if key in seen:
                    continue
                seen.add(key)
                fs = [f for f in gf.heights(x, z) if RIM_LO <= y - f <= RIM_HI]
                if not fs:
                    continue
                f = min(fs, key=lambda h: abs(y - h))
                dv, ds = field._drop(x, y, z), field._drop(x, f, z)
                if ds - dv > RIM_GAP:
                    rims.setdefault((int(math.floor(x / CELL)), int(math.floor(z / CELL))), []).append((x, z, dv))
    return rims


def _lm_texels(m, vb_old, gf, lm_slot):
    """{lightmap texture name: [triangles ((pos, lightmap uv) x 3)]} of the model's lightmapped triangles that reach
    the snow line, from its positions before the drop (vb_old)"""
    import lp1_mod as L
    out = {}
    for me in m.meshes:
        if me["vfmt"] not in (L.VF_LM, L.VF_LM_AM):
            continue
        w = m.materials[(me["packed"] >> 12) & 0xFFF]
        if not w[3 + lm_slot]:
            continue
        lm = m.textures[w[3 + lm_slot] - 1]
        lmo = 24 if me["vfmt"] == L.VF_LM else 28
        idx = m.indices[me["istart"]:me["istart"] + me["icount"]]
        V = {}
        for k in set(idx):
            o = me["voff"] + me["stride"] * k
            V[k] = (struct.unpack_from("<3f", vb_old, o), struct.unpack_from("<2e", vb_old, o + lmo),
                    struct.unpack_from("<f", m.vb, o + 4)[0])   # y after the drop
        for t in range(0, len(idx) - 2, 3):
            tri = [V[idx[t]], V[idx[t + 1]], V[idx[t + 2]]]
            P = [v[0] for v in tri]
            ys = [q[1] for q in P]
            cx, cz = sum(q[0] for q in P) / 3.0, sum(q[2] for q in P) / 3.0
            hs = gf.heights(cx, cz) + [hh for q in P for hh in gf.heights(q[0], q[2])]
            if not any(min(ys) - REACH <= hh - BURIED and hh - REACH <= max(ys) for hh in hs):
                continue
            out.setdefault(lm, []).append(tri)
    return out


def _uncovered(tris, size, field, gf):
    """(texels uncovered by the drop, texels covered by these triangles), top-mip indices"""
    w, h = size
    hit, cov = set(), set()
    for tri in tris:
        P = [v[0] for v in tri]
        xs = [v[1][0] * w - 0.5 for v in tri]
        ys_ = [v[1][1] * h - 0.5 for v in tri]
        x0, x1 = max(0, int(min(xs))), min(w - 1, int(max(xs)) + 1)
        y0, y1 = max(0, int(min(ys_))), min(h - 1, int(max(ys_)) + 1)
        den = (ys_[1] - ys_[2]) * (xs[0] - xs[2]) + (xs[2] - xs[1]) * (ys_[0] - ys_[2])
        if abs(den) < 1e-9 or (x1 - x0 + 1) * (y1 - y0 + 1) > 1000000:
            continue
        for y in range(y0, y1 + 1):
            for x in range(x0, x1 + 1):
                b0 = ((ys_[1] - ys_[2]) * (x - xs[2]) + (xs[2] - xs[1]) * (y - ys_[2])) / den
                b1 = ((ys_[2] - ys_[0]) * (x - xs[2]) + (xs[0] - xs[2]) * (y - ys_[2])) / den
                b2 = 1.0 - b0 - b1
                if b0 < -0.02 or b1 < -0.02 or b2 < -0.02:
                    continue
                k = y * w + x
                cov.add(k)
                px = b0 * P[0][0] + b1 * P[1][0] + b2 * P[2][0]
                py = b0 * P[0][1] + b1 * P[1][1] + b2 * P[2][1]
                pz = b0 * P[0][2] + b1 * P[1][2] + b2 * P[2][2]
                ny = b0 * tri[0][2] + b1 * tri[1][2] + b2 * tri[2][2]   # the surface point after the drop
                above = [f for f in gf.heights(px, pz) if py < f - BURIED and f - py <= REACH]
                if not above:
                    continue
                f = min(above)
                snow = f - field.drop(px, f, pz)               # the lowered snow surface
                # buried before and now either above the lowered snow, or dragged down with it (the drift mesh and the
                # feet of slabs / walls stretch: their buried, black texels spread over the visible band)
                if ny > snow + 1.0 or ny < py - 2.0:
                    hit.add(k)
    return hit, cov


def fill_lightmap(tex, hit):
    """LP2 BC1 lightmap (format 19 / 25) with the texels in `hit` (top-mip indices) filled from their unfilled
    neighbours (repeated 4-neighbour averaging); the lower mips are rebuilt from the top. Returns (bytes, filled)."""
    import stage_mod as S
    a, b, c, fmt = struct.unpack_from("<IIII", tex, 4)
    mips, w, h = (b >> 4) & 31, (b >> 17) & 0x1FFF, c & 0x1FFF
    assert fmt in (19, 25), fmt
    offs = struct.unpack_from("<%dI" % mips, tex, 0x14)
    bw = max(1, (w + 3) // 4)
    img = [(0, 0, 0)] * (w * h)
    for k in range(bw * max(1, (h + 3) // 4)):
        blk = S._dxt1_block(tex[offs[0] + 8 * k:offs[0] + 8 * k + 8])
        for i, (rgb, _) in enumerate(blk):
            x, y = (k % bw) * 4 + i % 4, (k // bw) * 4 + i // 4
            if x < w and y < h:
                img[y * w + x] = tuple(rgb)
    todo = set(k for k in hit if sum(img[k]) < 3 * DARK)
    hit = set(todo)
    for _ in range(FILL_PASSES):
        if not todo:
            break
        done = {}
        for k in todo:
            x, y = k % w, k // w
            acc, n = [0, 0, 0], 0
            for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)):
                xx, yy = x + dx, y + dy
                if 0 <= xx < w and 0 <= yy < h and (yy * w + xx) not in todo:
                    q = img[yy * w + xx]
                    acc[0] += q[0]; acc[1] += q[1]; acc[2] += q[2]; n += 1
            if n:
                done[k] = (acc[0] // n, acc[1] // n, acc[2] // n)
        for k, v in done.items():
            img[k] = v
        todo -= set(done)
    levels = []
    cur, cw, ch = img, w, h
    for m in range(mips):
        if m:
            nw, nh = max(1, cw // 2), max(1, ch // 2)
            nxt = []
            for y in range(nh):
                for x in range(nw):
                    ps = [cur[min(ch - 1, 2 * y + j) * cw + min(cw - 1, 2 * x + i)] for j in (0, 1) for i in (0, 1)]
                    nxt.append(tuple(sum(q[r] for q in ps) // 4 for r in range(3)))
            cur, cw, ch = nxt, nw, nh
        lvl = bytearray()
        for by in range(max(1, (ch + 3) // 4)):
            for bx in range(max(1, (cw + 3) // 4)):
                px = [cur[min(ch - 1, by * 4 + i // 4) * cw + min(cw - 1, bx * 4 + i % 4)] for i in range(16)]
                lvl += S._dxt1_encode(px)
        levels.append(bytes(lvl))
    hdr = bytearray(tex[:0x14])
    start = 0x14 + 4 * mips
    table, body = bytearray(), bytearray()
    for lv in levels:
        table += struct.pack("<I", start + len(body))
        body += lv
    return bytes(hdr + table + body), len(hit) - len(todo)


def convert_stage(stage, out_root, dry=False, max_drop=60.0, mode="smooth", radius=RADIUS, force=False, fill=True,
                  rims=True):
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
    rims_on = rims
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
    pend = {}   # lightmap -> triangles at the snow line (Lumen4 2026-11-24)
    if field is not None and rims_on:   # Lumen4 2026-11-24: rims from every model that will be lowered (before any drop)
        todo_models = []
        for fn in sorted(os.listdir(d)):
            if not fn.endswith(".mod") or os.path.splitext(fn)[0].lower() in SKIP:
                continue
            data = open(os.path.join(d, fn), "rb").read()
            if not force and old.get(fn, {}).get("out") == _md5(data):
                continue
            try:
                todo_models.append(lp1_mod.Lp2Model(data))
            except Exception:
                pass
        field.rims = find_rims(todo_models, field, gf)
        rep["rim_points"] = sum(len(v) for v in field.rims.values())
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
        vb_old = m.vb
        n, maxd, torn = lower_model(m, mode, field, gd, gf, max_drop)
        if n and field is not None and fill:   # Lumen4 2026-11-24: this model's triangles at the snow line, per lightmap
            for lm, tris in _lm_texels(m, vb_old, gf, lp1_mod.SLOT_LM).items():
                pend.setdefault(lm, []).extend(tris)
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
    # Lumen4 2026-11-24 (s104-WC04): fill the lightmap texels the drop uncovered
    rep["filled_texels"] = {}
    for lm, tris in sorted(pend.items()):
        lp = os.path.join(out_root, lm[4:] + ".tex") if lm.lower().startswith("lpc" + chr(92)) else None
        if not lp or not os.path.exists(lp):
            continue
        tex = open(lp, "rb").read()
        a_, b_, c_, fmt = struct.unpack_from("<IIII", tex, 4)
        if fmt not in (19, 25):
            rep["filled_texels"][lm] = "format %d: not filled" % fmt
            continue
        hit, cov = _uncovered(tris, ((b_ >> 17) & 0x1FFF, c_ & 0x1FFF), field, gf)
        if not hit:
            continue
        new, nfill = fill_lightmap(tex, hit)
        rep["filled_texels"][lm] = dict(uncovered=len(hit), filled=nfill, texels_at_snow_line=len(cov))
        print("filled", lm, len(hit), "uncovered texels")
        if not dry:
            with open(lp + ".tmp", "wb") as f:
                f.write(new)
            os.replace(lp + ".tmp", lp)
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
    ap.add_argument("--no-fill", dest="fill", action="store_false", help="don't fill the lightmap texels the drop uncovers")
    ap.add_argument("--no-rims", dest="rims", action="store_false", help="don't hold the snow up at rock / slab rims")
    a = ap.parse_args()
    stages = a.stages or ["s104"]
    for s in stages:
        if any(os.path.exists(os.path.join(w, "STOP")) for w in (mtlib.WORK, os.path.join(mtlib.ROOT, "work"))):
            print("STOP file found; stopping before", s)
            break
        r = convert_stage(s, a.out, a.dry, a.max_drop, a.mode, a.radius, a.force, a.fill, a.rims)
        print(s, {k: v for k, v in r.items() if k not in ("models", "hashes")}, r.get("models"))


if __name__ == "__main__":
    main()
