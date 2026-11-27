"""LP1 interiors: where LP1's colour filter comes back (Lumen3, 2026-11-06). Python 3 stdlib only.

Chris (2026-11-06, Missions 0/1): "also I think for interiors, filters are fine". Outdoors keep the 2026-11-05 look
(no LP1 filter, fixed comfortable exposure); inside, LP1's tone curves (env_mod.LP1_LOOK_TUNE) are blended in by the
DLL (src\\lp1\\lp1_interior.cpp, [LP1Look] InteriorFilter / InteriorFilterStrength).

    python lp1_interior.py [--stage s104 ...] [--out <game>\\nativePC\\lpc] [--png <dir>] [--cell 200]

How "inside" is found (LP1 has no interior flag: its env schedulers have one filter per stage, its FILETR zones are
no-ops in s223 / s104 / s111, and its weather zones don't follow walls; notes\\lp1-look.md):
  - geometry = the stage's scenery models (scr\\..., LOD 1, without the sky "sora" and far backdrops wider than 100 m...
    100 km) + the static parts of LP1's bullet collision (tama); the walk collision (atari) gives the floors;
  - per 2 m cell, every surface becomes a height interval (near-vertical triangles: their full height, so walls block);
  - for each floor in a cell, from eye height (floor + 1.6 m): open sky straight up = outside (weight 0); under a roof,
    16 tilted rays (8 at 60 degrees, 8 at 35 degrees, 80 m) are marched through the cell columns, blocked fraction b ->
    weight = smoothstep(B0, B1, b) (deep inside 1, doorways in between, awnings / overhangs 0);
  - ALL_INSIDE stages (s223 NEVEC base, s111 hive cave) are inside everywhere (one "all inside" entry).
Output (new files, never Capcom's):
  lpc\\<stage>\\env\\interior.bin        'LPCI' grid: per cell, entries (y_from, weight 0..250) sorted by y; the weight
                                       holds from y_from up to the next entry (camera height lookup).
  lpc\\<stage>\\env\\interior_filter.txt the interior tone curves (8 x / 8 y per channel, 0-1 display), from
                                       env_mod.LP1_LOOK_TUNE[stage]["curve"] with the input gain INTERIOR_GAIN[stage]
  --png: a top-down map per stage (interior weight of the lowest floor: red = inside, blue = outside, black = no floor)
"""
import argparse, math, os, struct, sys, time, zlib
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mtlib, lp1_geo, env_mod

SRC1 = os.path.join(mtlib.ROOT, "source-files", "LP1")
STAGES = ("s223", "s104", "s111")      # Missions 0 / 1 (the stages with an LP1_LOOK_TUNE curve)

CELL = 200.0          # cm
EYE = 160.0           # eye height above a floor
RANGE = 8000.0        # ray length (cm)
B0, B1 = 0.55, 0.90   # under a roof: blocked fraction of the tilted rays -> weight 0 .. 1
SKIP_MODELS = ("sora", "sky")
# Lumen3 2026-11-07: stages that are inside everywhere (checked against real LP1: s223 the NEVEC base, s111 the hive
# cave; both have no LP1 sky). Before, "no sky model in the stage archive" decided it, which is wrong for s102 (its sky
# is inside a scenery model) and unproven for fog-sky stages (s121, s123): those now get the ray grid like s104.
ALL_INSIDE = {"s223", "s111"}
# Interior input gain on the LP1 curve (y = curve(min(1, gain x))): the curves were fitted on the LP1-look exposure
# (s223 middle grey 0.62, s104 luminance 2.6, s111 3.1), today's outdoor exposure is lower (EXPOSURE_FIX: 0.45 x 3.0,
# 2.3, 2.0). The gain keeps the inside as bright as today's look (Chris: comfortable exposure), so the filter brings
# back LP1's colour and contrast, not its brightness. Mean luma over Lumen2's matched interior views ("nofilt" shots =
# today's look) with the curve applied offline (work\\scratch\\lumen3\\gains.py; the offline result matched the game:
# s104 a08 162 vs 159): s223 39.9 -> 41.4 at 1.5 (LP1 45.8), s104 54.0 -> 53.6 at 0.6 (LP1 85.8), s111 71.1 -> 71.8
# at 1.4 (LP1 60.9). 1.0 = the curve as fitted (s104 at 1.0: warehouse 1.6x brighter and blue, rejected).
INTERIOR_GAIN = {"s223": 1.5, "s104": 0.6, "s111": 1.4}


# ------------------------------------------------------------------ geometry
def sky_models(stage, lpc=os.path.join(mtlib.ROOT, "game", "LP2", "nativePC", "lpc")):
    """model base names stage_mod treats as sky (manifest_mod.json sky_mode: uModelSky / in_scenery), read only"""
    import json
    try:
        sm = json.load(open(os.path.join(lpc, stage, "manifest_mod.json"))).get("sky_mode") or {}
    except (OSError, ValueError):
        return set()
    names = list(sm.get("in_scenery") or []) + ([sm["uModelSky"]] if sm.get("uModelSky") else [])
    return {n.lower().rsplit("\\", 1)[-1] for n in names}


def stage_triangles(stage):
    """(surfaces, floors): surfaces = triangles of scenery + static bullet collision, floors = walkable atari faces"""
    a = mtlib.Arc(os.path.join(SRC1, stage + ".arc"))
    surf, floors, used = [], [], []
    sky = sky_models(stage)
    for e in a.entries:
        nm = e.name.lower()
        if e.type == mtlib.lp1_type_id("rModel") and nm.startswith("scr\\"):
            base = nm.rsplit("\\", 1)[-1]
            if any(k in base for k in SKIP_MODELS) or base in sky:
                used.append("sky " + e.name)      # Lumen3 2026-11-07: also a sky dome inside a scenery model (s102_2)
                continue
            m = lp1_geo.Lp1Model(e.data, absolute=True)   # Geo 2026-11-26: +14 / +24 vertex bases (s104 uwamono6 / 8 ...)
            bb = m.bbox
            if max(bb[3] - bb[0], bb[5] - bb[2]) > 100000.0 and base.startswith("enkei"):   # far backdrop (s104)
                continue
            n0 = len(surf)
            for me in m.meshes:
                if me["stride"] != 32 or not (me["lod"] & 1):
                    continue
                for i0, i1, i2 in m.triangles(me):
                    surf.append((m.vertex(i0)[0], m.vertex(i1)[0], m.vertex(i2)[0]))
            used.append("%s (%d)" % (e.name, len(surf) - n0))
        elif e.type == mtlib.lp1_type_id("rCollision") and ("tama" in nm or "atari" in nm):
            c = lp1_geo.Lp1Collision(e.data)
            n0 = len(surf)
            for k, (i0, i1, i2, attr) in enumerate(c.faces):
                if c.parts[c.face_part[k]]["part_id"] != -1:      # lifts / doors move: their own frame
                    continue
                t = (c.verts[i0], c.verts[i1], c.verts[i2])
                if "tama" in nm:
                    surf.append(t)
                else:
                    floors.append(t)
            used.append("%s (%d)" % (e.name, len(surf) - n0 if "tama" in nm else len(floors)))
    return surf, floors, used


def normal_y(t):
    (ax, ay, az), (bx, by, bz), (cx, cy, cz) = t
    ux, uy, uz = bx - ax, by - ay, bz - az
    vx, vy, vz = cx - ax, cy - ay, cz - az
    nx, ny, nz = uy * vz - uz * vy, uz * vx - ux * vz, ux * vy - uy * vx
    l = math.sqrt(nx * nx + ny * ny + nz * nz)
    return ny / l if l > 1e-9 else 0.0


class Grid:
    def __init__(self, x0, z0, nx, nz, cell):
        self.x0, self.z0, self.nx, self.nz, self.cell = x0, z0, nx, nz, cell
        self.iv = {}       # cell index -> list of [lo, hi]
        self.fl = {}       # cell index -> floor heights

    def idx(self, x, z):
        i, j = int((x - self.x0) // self.cell), int((z - self.z0) // self.cell)
        if 0 <= i < self.nx and 0 <= j < self.nz:
            return j * self.nx + i
        return -1

    def raster(self, t, out, mode):
        """mode "iv": surface intervals; "fl": floor heights (cell centres inside the triangle)"""
        (ax, ay, az), (bx, by, bz), (cx, cy, cz) = t
        c = self.cell
        i0 = max(0, int((min(ax, bx, cx) - self.x0) // c)); i1 = min(self.nx - 1, int((max(ax, bx, cx) - self.x0) // c))
        j0 = max(0, int((min(az, bz, cz) - self.z0) // c)); j1 = min(self.nz - 1, int((max(az, bz, cz) - self.z0) // c))
        if i0 > i1 or j0 > j1:
            return
        ny = abs(normal_y(t))
        if mode == "iv" and ny < 0.3:
            # steep: every cell its xz footprint touches, with the triangle's height range (walls block rays)
            lo, hi = min(ay, by, cy), max(ay, by, cy)
            pts = []
            for (px, pz), (qx, qz) in (((ax, az), (bx, bz)), ((bx, bz), (cx, cz)), ((cx, cz), (ax, az))):
                L = math.hypot(qx - px, qz - pz)
                n = max(1, int(L / (c * 0.5)) + 1)
                for k in range(n + 1):
                    pts.append(self.idx(px + (qx - px) * k / n, pz + (qz - pz) * k / n))
            for k in set(pts):
                if k >= 0:
                    out.setdefault(k, []).append((lo, hi))
            return
        d = (bz - cz) * (ax - cx) + (cx - bx) * (az - cz)
        if abs(d) < 1e-9:
            return
        hit = False
        for j in range(j0, j1 + 1):
            z = self.z0 + (j + 0.5) * c
            for i in range(i0, i1 + 1):
                x = self.x0 + (i + 0.5) * c
                l1 = ((bz - cz) * (x - cx) + (cx - bx) * (z - cz)) / d
                l2 = ((cz - az) * (x - cx) + (ax - cx) * (z - cz)) / d
                l3 = 1.0 - l1 - l2
                if l1 < -1e-6 or l2 < -1e-6 or l3 < -1e-6:
                    continue
                y = l1 * ay + l2 * by + l3 * cy
                k = j * self.nx + i
                if mode == "iv":
                    out.setdefault(k, []).append((y - 15.0, y + 15.0))
                else:
                    out.setdefault(k, []).append(y)
                hit = True
        if not hit and mode == "iv":     # smaller than a cell: its centroid's cell
            k = self.idx((ax + bx + cx) / 3, (az + bz + cz) / 3)
            if k >= 0:
                out.setdefault(k, []).append((min(ay, by, cy) - 15.0, max(ay, by, cy) + 15.0))


def merge(iv):
    iv.sort()
    out = [list(iv[0])]
    for lo, hi in iv[1:]:
        if lo <= out[-1][1] + 1.0:
            out[-1][1] = max(out[-1][1], hi)
        else:
            out.append([lo, hi])
    return out


RAYS = [(0.0, 0.0, 1.0, 2.0)]   # (dx, dz, tan(elevation) or vertical flag, weight); vertical = first
for el in (60.0, 35.0):
    for k in range(8):
        a = 2 * math.pi * k / 8
        RAYS.append((math.cos(a), math.sin(a), math.tan(math.radians(el)), 1.0))


# Geo 2026-11-26: a roof strip at most BEAM_CELLS cells wide with open sky on both opposite sides (x or z) is a beam /
# truss, not a roof: the cell counts as open sky. s104's open truss hall (uwamono6 / 8, x -14800..-7000) came out as
# 2 m stripes of inside / outside once lp1_geo read its meshes past the 62,405 vertex base (before, those meshes took
# other meshes' vertices and roofed the hall with stray triangles). 0 = the old rule (only the cell itself).
BEAM_CELLS = 2


def covered(g, k, y, walls=False):
    """something strictly above the eye in cell k (k < 0 = outside the grid = open); walls=True: anything reaching
    above the eye counts (a neighbour that is a wall is not open sky)"""
    if walls:
        return k >= 0 and any(hi > y + 30.0 and lo < y + RANGE for lo, hi in g.iv.get(k, ()))
    return k >= 0 and any(y + 30.0 < lo < y + RANGE for lo, hi in g.iv.get(k, ()))


def beam(g, x, y, z):
    if not BEAM_CELLS:
        return False
    c = g.cell
    for dx, dz in ((1, 0), (0, 1)):
        open_side = []
        for sgn in (1, -1):
            d = next((n for n in range(1, BEAM_CELLS + 1)
                      if not covered(g, g.idx(x + sgn * dx * n * c, z + sgn * dz * n * c), y, True)), None)
            open_side.append(d)
        if None not in open_side and open_side[0] + open_side[1] - 1 <= BEAM_CELLS:
            return True
    return False


def blocked(g, x, y, z, top):
    """0 when the sky is open straight above (outside, whatever the walls around), else the fraction of the 16 tilted
    rays that hit something (under a roof: 1 deep inside, lower near doorways, low under an awning)"""
    tot = hit = 0.0
    k0 = g.idx(x, z)
    if not covered(g, k0, y):
        return 0.0
    if beam(g, x, y, z):
        return 0.0
    for dx, dz, slope, w in RAYS[1:]:
        tot += w
        step = g.cell * 0.5
        hd = math.cos(math.atan(slope)) * RANGE
        n = int(hd / step)
        ya = y
        hitme = False
        for s in range(1, n + 1):
            yb = y + slope * step * s
            if ya > top:
                break
            k = g.idx(x + dx * step * s, z + dz * step * s)
            if k < 0:
                break
            if k == k0:                                    # own cell: its slopes / the floor itself
                ya = yb
                continue
            for lo, hi in g.iv.get(k, ()):
                if lo <= yb and hi >= ya:
                    hitme = True
                    break
            if hitme:
                break
            ya = yb
        if hitme:
            hit += w
    return hit / tot


def smooth(a, b, x):
    t = max(0.0, min(1.0, (x - a) / (b - a)))
    return t * t * (3 - 2 * t)


def build(stage, cell=CELL, log=print):
    """(grid, entries, outside weight)"""
    t0 = time.time()
    surf, floors, used = stage_triangles(stage)
    if stage in ALL_INSIDE:
        log("%s: inside everywhere (ALL_INSIDE)" % stage)
        return Grid(0.0, 0.0, 0, 0, cell), {}, 250
    log("%s: %d surface triangles, %d floor triangles from %s" % (stage, len(surf), len(floors), "; ".join(used)))
    xs = [v[0] for t in floors for v in t]
    zs = [v[2] for t in floors for v in t]
    pad = RANGE
    x0, z0 = math.floor((min(xs) - pad) / cell) * cell, math.floor((min(zs) - pad) / cell) * cell
    nx, nz = int((max(xs) + pad - x0) // cell) + 1, int((max(zs) + pad - z0) // cell) + 1
    g = Grid(x0, z0, nx, nz, cell)
    for t in surf:
        g.raster(t, g.iv, "iv")
    for t in floors:
        (ax, ay, az), (bx, by, bz), (cx, cy, cz) = t
        if abs((bx - ax) * (cz - az) - (cx - ax) * (bz - az)) > 2 * 15000.0 ** 2:
            continue                    # huge caps / under-plates (s104's lid at y -12350): not where anyone stands
        if abs(normal_y(t)) > 0.5:      # walkable (either winding)
            g.raster(t, g.fl, "fl")
    for k in g.iv:
        g.iv[k] = merge(g.iv[k])
    top = max(hi for v in g.iv.values() for lo, hi in v)
    log("%s: grid %d x %d (%g cm) from (%g, %g), %d cells with surfaces, %d with floors, top %.0f (%.0f s)" % (
        stage, nx, nz, cell, x0, z0, len(g.iv), len(g.fl), top, time.time() - t0))
    entries = {}
    nsamp = 0
    for k, fls in g.fl.items():
        fls = sorted(set(round(f / 20.0) * 20.0 for f in fls))
        # one floor per 1.2 m (stairs / double faces)
        keep = []
        for f in fls:
            if not keep or f - keep[-1] > 120.0:
                keep.append(f)
        i, j = k % nx, k // nx
        x, z = x0 + (i + 0.5) * cell, z0 + (j + 0.5) * cell
        ent = []
        for f in keep:
            b = blocked(g, x, f + EYE, z, top)
            nsamp += 1
            ent.append((f - 100.0, int(round(250 * smooth(B0, B1, b))), b))
        # above the highest surface of the cell: open sky
        iv = g.iv.get(k)
        if iv and iv[-1][1] > keep[-1] + EYE:
            ent.append((iv[-1][1] + 50.0, 0, -1.0))   # b -1: sky entry
        entries[k] = ent
    log("%s: %d floor samples (%.0f s)" % (stage, nsamp, time.time() - t0))
    return g, entries, 0


# ------------------------------------------------------------------ output
def write_bin(path, g, entries, outside=0):
    """'LPCI' u32 version 1, f32 cell, f32 x0, f32 z0, u32 nx, u32 nz, u32 nEntries, u32 outside weight (used off the
    grid and below a cell's first entry: 0, or 250 for a stage without sky), then u32 first[nx * nz + 1] (entry index
    of each cell, cells in z-major order), then entries: f32 y_from, u8 weight (0..250), 3 pad."""
    first, flat = [], []
    for k in range(g.nx * g.nz):
        first.append(len(flat))
        flat.extend(entries.get(k, ()))
    first.append(len(flat))
    out = bytearray(b"LPCI" + struct.pack("<IfffIIII", 1, g.cell, g.x0, g.z0, g.nx, g.nz, len(flat), outside))
    out += struct.pack("<%dI" % len(first), *first)
    for y, w, _ in flat:
        out += struct.pack("<fB3x", y, w)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    tmp = path + ".tmp"
    open(tmp, "wb").write(out)
    os.replace(tmp, path)
    return len(out)


def interior_curves(stage):
    t = env_mod.LP1_LOOK_TUNE[stage]["curve"]
    gain = INTERIOR_GAIN.get(stage, 1.0)
    out = []
    for c in range(3):
        pts = [(x / 255.0, y / 255.0) for x, y in t[c]]
        xs = [x for x, y in pts]          # the fitted curve's own points (LP2 draws a Hermite through them)
        def f(x):
            x = min(1.0, x * gain)
            for (a, b), (a2, b2) in zip(pts, pts[1:]):
                if a <= x <= a2:
                    return b + (b2 - b) * (x - a) / (a2 - a) if a2 > a else b
            return pts[-1][1]
        out.append((xs, [max(0.0, min(1.0, f(x))) for x in xs]))
    return out, gain


def write_filter(path, stage):
    curves, gain = interior_curves(stage)
    lines = ["# LP1 interior filter for %s (lp1_interior.py, Lumen3 2026-11-06): env_mod.LP1_LOOK_TUNE curve, input gain %g" % (stage, gain),
             "# curve <R|G|B> x0..x7 y0..y7 (0-1 display; the DLL blends it with the scheduler's curve by the interior weight)"]
    for c, (xs, ys) in zip("RGB", curves):
        lines.append("curve %s %s %s" % (c, " ".join("%.5f" % x for x in xs), " ".join("%.5f" % y for y in ys)))
    open(path, "w", newline="\r\n").write("\n".join(lines) + "\n")


def write_png(path, g, entries, scale=3, level=0):
    """level 0 = lowest floor of each cell, -1 = highest"""
    w, h = g.nx * scale, g.nz * scale
    rows = []
    for j in range(g.nz - 1, -1, -1):           # +z up
        r = bytearray([0])
        for i in range(g.nx):
            e = [x for x in entries.get(j * g.nx + i, ()) if x[2] >= 0.0]
            if not e:
                px = b"\x00\x00\x00"
            else:
                v = e[level][1] / 250.0
                px = bytes((int(40 + 215 * v), 40, int(40 + 215 * (1 - v))))
            r += px * scale
        rows.extend([bytes(r)] * scale)
    raw = b"".join(rows)
    def chunk(t, d):
        return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xFFFFFFFF)
    png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) + \
        chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b"")
    open(path, "wb").write(png)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--stage", nargs="*", default=list(STAGES))
    ap.add_argument("--out", default=os.path.join(mtlib.ROOT, "game", "LP2", "nativePC", "lpc"))
    ap.add_argument("--png", default=None, help="folder for top-down check maps")
    ap.add_argument("--cell", type=float, default=CELL)
    ap.add_argument("--filter-only", action="store_true", help="only rewrite interior_filter.txt (curves / gain)")
    a = ap.parse_args()
    for st in a.stage:
        env = os.path.join(a.out, st, "env")
        os.makedirs(env, exist_ok=True)
        if st in env_mod.LP1_LOOK_TUNE:   # Lumen3 2026-11-07: other stages get only the grid (lp1_look.py's zones)
            write_filter(os.path.join(env, "interior_filter.txt"), st)
        if a.filter_only:
            print("%s: interior_filter.txt" % st)
            continue
        g, ent, outside = build(st, a.cell)
        n = write_bin(os.path.join(env, "interior.bin"), g, ent, outside)
        inside = sum(1 for e in ent.values() for y, w, b in e if w >= 125)
        tot = sum(len(e) for e in ent.values())
        print("%s: interior.bin %d bytes, %d / %d floor samples inside" % (st, n, inside, tot))
        if a.png and g.nx:
            os.makedirs(a.png, exist_ok=True)
            write_png(os.path.join(a.png, "interior_%s.png" % st), g, ent)
            write_png(os.path.join(a.png, "interior_%s_top.png" % st), g, ent, level=-1)


if __name__ == "__main__":
    main()
