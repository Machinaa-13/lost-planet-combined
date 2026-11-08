"""LP1 deep snow: draw the drift where people stand in it (Match, 2026-11-08). Python 3 stdlib only.

python lp1_deepsnow.py [stage ...] [--out <game>\\nativePC\\lpc] [--dry] [--max-drop 60]

Chris (2026-11-08, s104): "the snow is still high in the entrance to the parking lot". Measured:
  - walk heights are LP1's (player settles at y -17044 in LP1 and -17043 in ours at (-6900, 1500));
  - LP1's bullet SBC (tamas) has two layers over a drift: the deep-snow face (attribute 0x80000200, Havok material 1,
    the surface people stand on) and, 30-40 cm above it, a 0x80000100 face (bullets only, not in Havok). The scenery
    snow mesh (Fyuki01 materials) sits on that upper layer (s104 uwamono8 meshes at -17008);
  - real LP1 (LP1 door, same free-camera pose 2.5 m from Wayne) shows his boots on the snow, the drift under the
    overpass lower than ours; ours had him knee-deep. Lowering s104's two drift meshes 36 cm in a test copy gave
    LP1's picture (shots work\\scratch\\match\\shots\\match_wade_drift.png / ours_before_ / ours_test36_).
How LP1 draws it lower is not found (no deep-snow vertex offset in the mesh data or flags); this reproduces the result:
every converted scenery vertex that lies on a 0x80000100 face (within 8 cm) with a 0x80000200 deep-snow face below it
(10 cm .. --max-drop) is moved down onto that face. Nothing else moves; collision is untouched.

Per stage it rewrites the stage's converted scenery models in place (lpc\\scr\\stageN\\<stage>\\*.mod, temp + replace,
so a hard-linked game copy keeps the old file) and writes lpc\\<stage>\\deepsnow_report.json. Run after stage_mod.py
(stage_mod rewrites the models from LP1; run this again after it). Stages without a 0x80000200 layer are left alone.
"""
# Match 2026-11-08: new file (LP1 deep-snow drift drawn at the deep-snow walk height)
import argparse, json, math, os, struct, sys
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mtlib, lp1_geo, lp1_mod

SRC1 = os.path.join(mtlib.ROOT, "source-files", "LP1")
GAME_LPC = os.path.join(mtlib.ROOT, "game", "LP2", "nativePC", "lpc")
DEEP, FLUFF = 0x80000200, 0x80000100
CELL = 200.0
ON_FLUFF = 8.0          # a vertex is "on" the fluff layer within this distance (cm)
MIN_DROP = 10.0
SKIP = ("sora", "enkei", "lpc_backdrop", "lpc_ocean")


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


def scr_dir(out_root, stage):
    for n in range(1, 7):
        d = os.path.join(out_root, "scr", "stage%d" % n, stage)
        if os.path.isdir(d):
            return d
    return None


def convert_stage(stage, out_root, dry=False, max_drop=60.0):
    col = tamas(stage)
    rep = dict(stage=stage, models={}, moved=0)
    if col is None:
        rep["skipped"] = "no tamas collision"
        return rep
    deep = [tuple(col.verts[f[k]] for k in range(3)) for f in col.faces if len(f) > 3 and f[3] == DEEP]
    fluff = [tuple(col.verts[f[k]] for k in range(3)) for f in col.faces if len(f) > 3 and f[3] == FLUFF]
    rep.update(deep_faces=len(deep), fluff_faces=len(fluff))
    if not deep or not fluff:
        rep["skipped"] = "no deep-snow / fluff layers"
        return rep
    gd, gf = Grid(deep), Grid(fluff)
    d = scr_dir(out_root, stage)
    if d is None:
        rep["skipped"] = "no converted scenery folder"
        return rep
    for fn in sorted(os.listdir(d)):
        if not fn.endswith(".mod") or os.path.splitext(fn)[0].lower() in SKIP:
            continue
        p = os.path.join(d, fn)
        data = open(p, "rb").read()
        try:
            m = lp1_mod.Lp2Model(data)
        except Exception as ex:
            rep["models"][fn] = "unreadable: %s" % ex
            continue
        vb = bytearray(m.vb)
        moved, seen = 0, set()
        for me in m.meshes:
            st, base = me["stride"], me.get("voff", 0)
            for k in range(me["vstart"], me["vstart"] + me["vcount"]):
                o = base + k * st
                if o in seen or o + 12 > len(vb):
                    continue
                seen.add(o)
                x, y, z = struct.unpack_from("<3f", vb, o)
                if not any(abs(h - y) <= ON_FLUFF for h in gf.heights(x, z)):
                    continue
                below = [h for h in gd.heights(x, z) if MIN_DROP <= y - h <= max_drop]
                if not below:
                    continue
                struct.pack_into("<f", vb, o + 4, max(below))
                moved += 1
        if moved:
            rep["models"][fn] = moved
            rep["moved"] += moved
            if not dry:
                m.vb = bytes(vb)
                tmp = p + ".tmp"
                with open(tmp, "wb") as f:
                    f.write(m.encode())
                os.replace(tmp, p)
    if not dry:
        rp = os.path.join(out_root, stage, "deepsnow_report.json")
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
    a = ap.parse_args()
    stages = a.stages or ["s104"]
    for s in stages:
        if os.path.exists(os.path.join(mtlib.WORK, "STOP")):
            print("STOP file found; stopping before", s)
            break
        r = convert_stage(s, a.out, a.dry, a.max_drop)
        print(s, {k: v for k, v in r.items() if k != "models"}, r.get("models"))


if __name__ == "__main__":
    main()
