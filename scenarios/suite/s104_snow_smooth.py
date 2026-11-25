"""Drift2 (2026-11-08, notes/lp1-missions.md "s104 snow: blocky drifts and the hill at the parking passage").
Chris (s104, 18:21): "the snow textures ... are blocky" and "the hill is still not gone from the entrance".

Checks the s104 scenery models this copy actually loads (game\\<copy>\\nativePC\\lpc\\scr\\stage1\\s104) against
LP1's own data, plus the player's height in game:
  - smooth: compared with a fresh conversion of the same LP1 models (lp1_mod.convert, in memory), no snow / ground
    triangle is torn by the deep-snow lowering (its corners moved > 20 cm and > 1/4 of its size apart; Match's first
    lp1_deepsnow snapped single vertices: ~8,700 torn triangles in zimen / zimen2 / uwamono8);
  - drift height (Match's spots on the parking drift): the drawn snow surface under the player is within 15 cm of his
    feet (LP1: boots on the snow; without the lowering it was 35 cm above them, knee-deep);
  - the hill: in front of the parking passage no drawn snow lies more than 1 m from every LP1 collision face (LP1's
    far-LOD snow, zimen2 mesh 8, bulged up to 2.8 m over the near snow there; LP1 draws it only from far away);
  - evidence shots: the passage (Eye's a_parking_passage pose) and Chris's warehouse-door view.
"""
import math
import os
import struct
import sys

from lib import ROOT, WORK

NAME = "s104: drift snow smooth, at LP1's height, no hill in front of the parking passage"
NEEDS = "lp1 104"
TAGS = ("lp1", "look", "data")

sys.path.insert(0, os.path.join(WORK, "lp1-port"))
SPOTS = [("drift", (-6900, 1500)), ("drift2", (-7100, 1100))]
HILL_BOX = (-7600, -5800, 1000, 3000)          # x0 x1 z0 z1: in front of the parking passage
SHOTS = [("passage", (-5900, -17500, 2700, -7100, -17900, 1700)),
         ("chris_door", (-14450, -16900, -9700, -14600, -17150, -8000))]


def _models(copy):
    import lp1_mod
    d = os.path.join(ROOT, "game", copy, "nativePC", "lpc", "scr", "stage1", "s104")
    return {f[:-4]: lp1_mod.Lp2Model(open(os.path.join(d, f), "rb").read()) for f in os.listdir(d) if f.endswith(".mod")}


def _snow_meshes(m):
    for me in m.meshes:
        w = m.materials[(me["packed"] >> 12) & 0xFFF]
        if w[3] and "fyuki" in m.textures[w[3] - 1].lower():
            yield me


def _tris(m, me):
    idx = m.indices[me["istart"]:me["istart"] + me["icount"]]
    for t in range(0, len(idx) - 2, 3):
        a, b, c = idx[t:t + 3]
        if a == b == c:
            continue        # culled (lp1_lodcull: degenerate)
        yield [me["voff"] + me["stride"] * k for k in (a, b, c)]


def torn_triangles(models):
    """triangles of zimen / zimen2 / uwamono8 whose corners moved (vs a fresh conversion) > 20 cm and > size/4 apart"""
    import mtlib, lp1_mod
    arc = mtlib.Arc(os.path.join(ROOT, "source-files", "LP1", "s104.arc"))
    torn, compared = 0, []
    for e in arc.entries:
        name = e.name.lower().split("\\")[-1]
        if e.type != mtlib.lp1_type_id("rModel") or name not in ("zimen", "zimen2", "uwamono8") or name not in models:
            continue
        f = lp1_mod.Lp2Model(lp1_mod.convert(e.data, "lpc\\")[0])
        m = models[name]
        if len(f.vb) != len(m.vb):
            continue
        compared.append(name)
        for me in m.meshes:
            for os3 in _tris(m, me):
                y0 = [struct.unpack_from("<f", f.vb, o + 4)[0] for o in os3]
                y1 = [struct.unpack_from("<f", m.vb, o + 4)[0] for o in os3]
                d = [a - b for a, b in zip(y0, y1)]
                dd = max(d) - min(d)
                if dd <= 20:
                    continue
                xz = [struct.unpack_from("<f", f.vb, o)[0] for o in os3], [struct.unpack_from("<f", f.vb, o + 8)[0] for o in os3]
                size = max(math.hypot(xz[0][i] - xz[0][j], xz[1][i] - xz[1][j]) for i, j in ((0, 1), (1, 2), (2, 0)))
                if max(y0) - min(y0) > size:
                    continue        # upright (wall / fence foot following the snow)
                if dd > 0.25 * size:
                    torn += 1
    return torn, compared


def snow_height(models, x, z, near_y, reach=80.0):
    """drawn snow surface height at (x, z) nearest to near_y (within reach), or None"""
    best = None
    for m in models.values():
        for me in _snow_meshes(m):
            for os3 in _tris(m, me):
                P = [struct.unpack_from("<3f", m.vb, o) for o in os3]
                if not (min(p[0] for p in P) <= x <= max(p[0] for p in P) and min(p[2] for p in P) <= z <= max(p[2] for p in P)):
                    continue
                (ax, ay, az), (bx, by, bz), (cx, cy, cz) = P
                den = (bz - cz) * (ax - cx) + (cx - bx) * (az - cz)
                if abs(den) < 1e-6:
                    continue
                u = ((bz - cz) * (x - cx) + (cx - bx) * (z - cz)) / den
                v = ((cz - az) * (x - cx) + (ax - cx) * (z - cz)) / den
                if u < -1e-4 or v < -1e-4 or u + v > 1 + 1e-4:
                    continue
                y = u * ay + v * by + (1 - u - v) * cy
                if abs(y - near_y) <= reach and (best is None or abs(y - near_y) < abs(best - near_y)):
                    best = y
    return best


def far_lod(copy):
    """{model: set(mesh numbers)} of meshes converted from LP1 far-LOD meshes (LP1 mesh +5 = 0xFE)"""
    import json, mtlib, lp1_geo
    man = json.load(open(os.path.join(ROOT, "game", copy, "nativePC", "lpc", "s104", "manifest_mod.json")))
    arc = {e.name.lower(): e for e in mtlib.Arc(os.path.join(ROOT, "source-files", "LP1", "s104.arc")).entries
           if e.type == mtlib.lp1_type_id("rModel")}
    out = {}
    for mm in man.get("models", []):
        e = arc.get(mm.get("lp1", "").lower())
        if e is None or "meshes" not in mm:
            continue
        L = lp1_geo.Lp1Model(e.data)
        out[mm["lp2"].split("\\")[-1]] = {i for i, x in enumerate(mm["meshes"]) if L.d[L.o_mesh + 0x34 * x["lp1"] + 5] == 0xFE}
    return out


def hill_vertices(models, far):
    """drawn snow vertices in front of the parking passage farther than 1 m from every LP1 collision face:
    (from LP1 far-LOD meshes, from near meshes (LP1 draws those too), worst far distance)"""
    import lp1_deepsnow as DS
    col = DS.tamas("s104")
    G = DS.Grid([tuple(col.verts[f[k]] for k in range(3)) for f in col.faces])
    x0, x1, z0, z1 = HILL_BOX
    nfar, nnear, worst, seen = 0, 0, 0.0, set()
    for name, m in models.items():
        for mi, me in enumerate(m.meshes):
            if me not in list(_snow_meshes(m)):
                continue
            for os3 in _tris(m, me):
                for o in os3:
                    if (name, o) in seen:
                        continue
                    seen.add((name, o))
                    x, y, z = struct.unpack_from("<3f", m.vb, o)
                    if not (x0 <= x <= x1 and z0 <= z <= z1):
                        continue
                    d = min((abs(h - y) for h in G.heights(x, z)), default=None)
                    if d is not None and d > 100:
                        if mi in far.get(name, ()):
                            nfar += 1
                            worst = max(worst, d)
                        else:
                            nnear += 1
    return nfar, nnear, worst


def run(s):
    models = _models(s.copy)
    torn, compared = torn_triangles(models)
    s.number("torn_triangles", torn)
    s.check("snow not torn by the deep-snow lowering (zimen / zimen2 / uwamono8)", compared and torn < 100,
            torn=torn, compared=compared, want="< 100 (Match's snap: ~8,700)")
    nfar, nnear, worst = hill_vertices(models, far_lod(s.copy))
    s.number("hill_far_lod_vertices", nfar)
    s.number("hill_far_lod_worst_cm", round(worst), " cm")
    s.number("near_lod_vertices_over_1m", nnear)
    s.check("no snow hill in front of the parking passage (no drawn LP1 far-LOD snow > 1 m off LP1's collision)",
            nfar == 0, far_lod_vertices=nfar, worst_cm=round(worst), near_lod_vertices=nnear,
            want="0 (LP1's far-LOD snow drawn up close: 85, up to 7.7 m off the collision)")
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    for name, (x, z) in SPOTS:
        s.teleport(x, -17000, z, settle=2.5)
        p = s.pos()
        h = snow_height(models, p[0], p[2], p[1])
        d = None if h is None else h - p[1]
        s.number(name + "_snow_above_feet_cm", None if d is None else round(d, 1), " cm")
        s.check("%s: snow surface at the boots (LP1: boots on the snow)" % name, d is not None and -15 <= d <= 15,
                player=[round(v) for v in p], snow=None if h is None else round(h, 1), want="-15..15 cm (unlowered: +35)")
    s.call("fx", "off")
    s.cleanups.append(lambda: s.call("fx", "on"))
    for name, pose in SHOTS:
        s.call("freecam", "on")
        s.call("freecam", "pose", *pose, 50)
        s.sleep(1.5)
        f = s.shot()
        s.log("shot %s: %s" % (name, f))
    s.call("freecam", "off")
