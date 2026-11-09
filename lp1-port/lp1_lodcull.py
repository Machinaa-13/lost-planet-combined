"""LP1 far-LOD scenery that sticks out of the near geometry (Drift2, 2026-11-08). Python 3 stdlib only.

python lp1_lodcull.py [stage ...] [--out <game>\\nativePC\\lpc] [--dry] [--reach 600]

Chris (s104, 2026-11-06 and 11-08): "the snow is still high in the entrance to the parking lot", "the hill is still not
gone from the entrance". Real LP1 at the same free-camera pose (Eye's a_parking_passage view) shows a level drift in
front of the parking passage; ours had a snow hill up to 2.8 m high there, which you walk *through* (the collision is
LP1's and has no hill: from inside it shows as dark slabs over your head).

Cause: LP1 scenery meshes carry a LOD byte (mesh +5): 0x01 = near detail, 0xFE = the coarse far version, 0xFF both.
LP1 draws one set by distance; we draw both, because LP2 can't switch scenery LODs by distance at our settings and
stage_mod keeps both sets for s104 / s102 / s121 (LP1_LOD_MODELS: "far-only geometry"). s104's far snow (zimen2 mesh 8,
LP1 mesh 8, Fyuki01) bulges up to 2.8 m above the near snow in front of the passage: the hill. Measured over all of
s104 (work\\scratch\\drift2\\lodscan.py): every far triangle lies within 6 m of near geometry, i.e. there is no far-only
geometry in s104; the "far-only" finding came from far surfaces that deviate from the near ones.

Fix (per triangle, so genuinely far-only pieces stay): a far triangle whose three corners and centre each lie within
--reach of near / both-LOD geometry (any of the stage's converted models) is made degenerate (all three indices = its
first one: nothing is drawn, no counts or offsets change). Far triangles farther from near geometry stay drawn.
Idempotent. Per stage it rewrites lpc\\scr\\stageN\\<stage>\\*.mod (temp + replace) and writes
lpc\\<stage>\\lodcull_report.json. Needs the stage's lpc\\<stage>\\manifest_mod.json (stage_mod output: which LP1 mesh
each LP2 mesh came from) and source-files\\LP1\\<stage>.arc (the LOD bytes). stage_mod.py runs it for LODCULL_STAGES.
"""
# Drift2 2026-11-08: new file (s104's hill in front of the parking passage = LP1's far-LOD snow drawn up close)
import argparse, json, math, os, struct, sys
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mtlib, lp1_geo, lp1_mod

SRC1 = os.path.join(mtlib.ROOT, "source-files", "LP1")
GAME_LPC = os.path.join(mtlib.ROOT, "game", "LP2", "nativePC", "lpc")
FAR = 0xFE
SKIP = ("sora", "enkei", "lpc_backdrop", "lpc_ocean")   # sky, distant ring, sea, backdrop: not near geometry
REACH = 600.0


SAMPLE = 100.0          # near triangles are sampled so that no point of them is farther than ~SAMPLE/2 from a sample


def _samples(a, b, c):
    """points covering triangle abc (barycentric lattice with spacing <= SAMPLE along every edge)"""
    e = max(math.dist(a, b), math.dist(b, c), math.dist(c, a))
    n = min(64, max(1, int(math.ceil(e / SAMPLE))))   # (sky / sea / backdrop models are left out anyway)
    out = []
    for i in range(n + 1):
        for j in range(n + 1 - i):
            k = n - i - j
            out.append(tuple((a[q] * i + b[q] * j + c[q] * k) / n for q in range(3)))
    return out


class NearPoints:
    """3D hash of sample points of the near geometry: 'is any of it within reach of p?' (sample-based: a point can
    be up to ~SAMPLE/2 closer to the real surface than to the nearest sample, so this culls slightly less)"""
    def __init__(self, tris, reach):
        self.reach, self.cells = reach, {}
        for a, b, c in tris:
            for q in _samples(a, b, c):
                key = (int(math.floor(q[0] / reach)), int(math.floor(q[1] / reach)), int(math.floor(q[2] / reach)))
                self.cells.setdefault(key, set()).add((round(q[0]), round(q[1]), round(q[2])))
        self.npoints = sum(len(v) for v in self.cells.values())

    def near(self, p):
        r2 = self.reach * self.reach
        cx, cy, cz = (int(math.floor(p[k] / self.reach)) for k in range(3))
        for dx in (-1, 0, 1):
            for dy in (-1, 0, 1):
                for dz in (-1, 0, 1):
                    for q in self.cells.get((cx + dx, cy + dy, cz + dz), ()):
                        if (q[0] - p[0]) ** 2 + (q[1] - p[1]) ** 2 + (q[2] - p[2]) ** 2 <= r2:
                            return True
        return False


def scr_dir(out_root, stage):
    for n in range(1, 7):
        d = os.path.join(out_root, "scr", "stage%d" % n, stage)
        if os.path.isdir(d):
            return d
    return None


def _tris(m, me):
    idx = m.indices[me["istart"]:me["istart"] + me["icount"]]
    P = lambda k: struct.unpack_from("<3f", m.vb, me["voff"] + me["stride"] * k)
    return [(t, (P(idx[t]), P(idx[t + 1]), P(idx[t + 2]))) for t in range(0, len(idx) - 2, 3)
            if not (idx[t] == idx[t + 1] == idx[t + 2])]


def cull_stage(stage, out_root, dry=False, reach=REACH):
    rep = dict(stage=stage, reach=reach, models={}, culled=0, kept_far=0)
    man_p = os.path.join(out_root, stage, "manifest_mod.json")
    arc_p = os.path.join(SRC1, stage + ".arc")
    d = scr_dir(out_root, stage)
    if not (os.path.exists(man_p) and os.path.exists(arc_p) and d):
        rep["skipped"] = "no manifest_mod.json / LP1 archive / scenery folder"
        return rep
    man = json.load(open(man_p))
    lp1 = {e.name.lower(): e for e in mtlib.Arc(arc_p).entries if e.type == mtlib.lp1_type_id("rModel")}
    models = []          # (file, Lp2Model, [lod byte per mesh])
    for mm in man.get("models", []):
        e = lp1.get(mm.get("lp1", "").lower())
        lp2 = mm.get("lp2", "")
        if e is None or not lp2.lower().startswith("lpc\\") or "meshes" not in mm:
            continue
        if lp2.split("\\")[-1].lower() in SKIP:
            continue
        p = os.path.join(out_root, lp2[4:] + ".mod")
        if not os.path.exists(p):
            continue
        m = lp1_mod.Lp2Model(open(p, "rb").read())
        L = lp1_geo.Lp1Model(e.data)
        if len(m.meshes) != len(mm["meshes"]):
            rep["models"][os.path.basename(p)] = "mesh count differs from the manifest: left alone"
            continue
        lods = [L.d[L.o_mesh + 0x34 * x["lp1"] + 5] for x in mm["meshes"]]
        models.append((p, m, lods))
    if not any(FAR in lods for _, _, lods in models):
        rep["skipped"] = "no far-LOD meshes"
        return rep
    near = [t for _, m, lods in models for me, l in zip(m.meshes, lods) if l != FAR for _, t in _tris(m, me)]
    G = NearPoints(near, reach)
    rep["near_samples"] = G.npoints
    for p, m, lods in models:
        if FAR not in lods:
            continue
        idx = list(m.indices)
        culled = kept = 0
        for me, l in zip(m.meshes, lods):
            if l != FAR:
                continue
            for t, (a, b, c) in _tris(m, me):
                cen = tuple((a[k] + b[k] + c[k]) / 3.0 for k in range(3))
                if all(G.near(q) for q in (cen, a, b, c)):
                    o = me["istart"] + t
                    idx[o + 1] = idx[o + 2] = idx[o]
                    culled += 1
                else:
                    kept += 1
        rep["models"][os.path.basename(p)] = dict(culled=culled, kept_far=kept)
        rep["culled"] += culled
        rep["kept_far"] += kept
        if culled and not dry:
            m.indices = idx
            tmp = p + ".tmp"
            with open(tmp, "wb") as f:
                f.write(m.encode())
            os.replace(tmp, p)
    if not dry:
        rp = os.path.join(out_root, stage, "lodcull_report.json")
        with open(rp + ".tmp", "w") as f:
            json.dump(rep, f, indent=1)
        os.replace(rp + ".tmp", rp)
    return rep


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("stages", nargs="*")
    ap.add_argument("--out", default=GAME_LPC)
    ap.add_argument("--dry", action="store_true")
    ap.add_argument("--reach", type=float, default=REACH, help="far triangles within this of near geometry are culled (cm)")
    a = ap.parse_args()
    for s in a.stages or ["s104"]:
        if any(os.path.exists(os.path.join(w, "STOP")) for w in (mtlib.WORK, os.path.join(mtlib.ROOT, "work"))):
            print("STOP file found; stopping before", s)
            break
        r = cull_stage(s, a.out, a.dry, a.reach)
        print(s, {k: v for k, v in r.items() if k != "models"}, r.get("models"))


if __name__ == "__main__":
    main()
