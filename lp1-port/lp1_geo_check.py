"""Check lp1_geo's LP1 strip decode against an independent reference decode (Geo, 2026-11-26). Python 3 stdlib only.

    python lp1_geo_check.py [--stage s223 s104 s111] [--all] [--json <file>] [--verbose]

For every LP1 rModel a stage loads (scenery = the stage archive's scr\\..., objects and characters = model\\... in the
stage archive, its mission pack and core.arc) every mesh is decoded three ways:
  ref  this file's own decode, from the raw mesh record: D3D10 triangle strip rules (winding alternates from the
       strip start and restarts even after a 0xFFFF cut; triangles with a repeated vertex are degenerate stitches),
       vertex number = index + mesh +0x14 / stride + mesh +0x24 (the base past 65,536 vertices), checked against the
       mesh's own range (base + vertexStart .. + vertexCount) and the model's vertex count.
  old  lp1_geo.triangles(me) used as buffer vertex numbers, as the readers that don't add the base did before
       (lp1_interior, lp1_vs08, lp1_char's 8-weight scan; lp1_mod / lp1_demo / lp1_ak10_model / lp1_akrid add it).
  new  lp1_geo.triangles(me, absolute=True).
Counts per mesh against ref: same, flipped (same three vertices, other winding), wrong (other vertices), missing /
extra; plus ref's degenerate and out-of-range triangles, 0xFFFF cuts, and how many ref triangles face the way their
vertex normals do ("agree", a check that strips decode with the right parity at all). Exit code 1 if `new` differs
from ref anywhere or ref finds an out-of-range triangle.
"""
import argparse, collections, glob, json, os, struct, sys
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mtlib, lp1_geo

SRC1 = os.path.join(mtlib.ROOT, "source-files", "LP1")
PACKS = {"s223": ["m00_s220.arc"], "s104": ["m10_s100.arc"], "s111": ["m10_s110.arc"]}
T_MODEL = mtlib.lp1_type_id("rModel")
CHAR_DIRS = ("model\\hm\\", "model\\ak\\", "model\\vs\\", "model\\em\\")


def kind_of(name):
    n = name.lower()
    if n.startswith("scr\\"):
        return "scenery"
    if n.startswith(CHAR_DIRS):
        return "character"
    return "object"


def ref_decode(d):
    """-> per mesh dict(tris=[(a, b, c) buffer numbers], degenerate, out_of_range, cuts, base, lo, hi) from raw bytes"""
    nvert, = struct.unpack_from("<I", d, 0x0C)
    nmesh, = struct.unpack_from("<H", d, 0x08)
    o_mesh, = struct.unpack_from("<I", d, 0x38)
    o_ib, = struct.unpack_from("<I", d, 0x44)
    out = []
    for n in range(nmesh):
        o = o_mesh + 0x34 * n
        stride = d[o + 8]
        vcount, = struct.unpack_from("<H", d, o + 0x0C)
        vstart, voff = struct.unpack_from("<II", d, o + 0x10)
        istart, icount = struct.unpack_from("<II", d, o + 0x1C)
        base = voff // max(1, stride) + struct.unpack_from("<I", d, o + 0x24)[0]
        lo, hi = base + vstart, base + vstart + vcount
        idx = struct.unpack_from("<%dH" % icount, d, o_ib + 2 * istart)
        tris, deg, oor, cuts = [], 0, 0, idx.count(0xFFFF)
        strip = []
        for i in idx:
            if i == 0xFFFF:
                strip = []
                continue
            strip.append(i)
            if len(strip) < 3:
                continue
            k = len(strip) - 3
            a, b, c = strip[-3:]
            if a == b or b == c or a == c:
                deg += 1
                continue
            t = tuple(x + base for x in ((a, b, c) if k % 2 == 0 else (b, a, c)))
            if not all(lo <= x < hi and x < nvert for x in t):
                oor += 1
                continue
            tris.append(t)
        out.append(dict(tris=tris, degenerate=deg, out_of_range=oor, cuts=cuts, base=base, lo=lo, hi=hi,
                        stride=stride, prim=d[o + 0x28]))
    return out


def compare(ref, got):
    """same / flipped / wrong / missing / extra, position by position (both keep strip order)"""
    c = collections.Counter()
    for k in range(max(len(ref), len(got))):
        if k >= len(got):
            c["missing"] += 1
        elif k >= len(ref):
            c["extra"] += 1
        elif ref[k] == got[k]:
            c["same"] += 1
        elif sorted(ref[k]) == sorted(got[k]):
            rot = {got[k], got[k][1:] + got[k][:1], got[k][2:] + got[k][:2]}
            c["same" if ref[k] in rot else "flipped"] += 1
        else:
            c["wrong"] += 1
    return c


def positions_normals(d, m):
    """vertex number -> (position, normal) readers for the 32-byte layouts (scenery f32 / skinned s16 quantised)"""
    ob = m.o_vb
    if m.bones:
        mn, mx = struct.unpack_from("<3f", d, 0x60), struct.unpack_from("<3f", d, 0x70)

        def pn(k):
            q = struct.unpack_from("<3h", d, ob + 32 * k)
            return (tuple(mn[a] + q[a] / 32767.0 * (mx[a] - mn[a]) for a in range(3)),
                    tuple((b - 127) / 127.0 for b in d[ob + 32 * k + 16:ob + 32 * k + 19]))
    else:
        def pn(k):
            return (struct.unpack_from("<3f", d, ob + 32 * k),
                    tuple((b - 127) / 127.0 for b in d[ob + 32 * k + 12:ob + 32 * k + 15]))
    return pn


def agree(d, m, tris):
    pn = positions_normals(d, m)
    good = n = 0
    for t in tris:
        (p0, n0), (p1, n1), (p2, n2) = pn(t[0]), pn(t[1]), pn(t[2])
        e1 = [p1[a] - p0[a] for a in range(3)]
        e2 = [p2[a] - p0[a] for a in range(3)]
        fn = (e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0])
        vn = [n0[a] + n1[a] + n2[a] for a in range(3)]
        dot = sum(fn[a] * vn[a] for a in range(3))
        if dot:
            n += 1
            good += dot > 0
    return good, n


def stage_models(stage):
    seen = {}
    arcs = [stage + ".arc"] + PACKS.get(stage, []) + ["core.arc"]
    for an in arcs:
        p = os.path.join(SRC1, an)
        if not os.path.exists(p):
            continue
        for e in mtlib.Arc(p).entries:
            if e.type != T_MODEL or e.name.lower() in seen:
                continue
            if an == stage + ".arc" or not e.name.lower().startswith("scr\\"):
                seen[e.name.lower()] = (an, e)
    return [v for k, v in sorted(seen.items())]


def check_model(an, e, verbose=False):
    d = e.data
    m = lp1_geo.Lp1Model(d)
    ref = ref_decode(d)
    tot = collections.Counter()
    meshes = []
    for n, me in enumerate(m.meshes):
        r = ref[n]
        old = compare(r["tris"], m.triangles(me))
        new = compare(r["tris"], m.triangles(me, absolute=True))
        g, k = agree(d, m, r["tris"])
        row = dict(mesh=n, prim=r["prim"], base=r["base"], tris=len(r["tris"]), degenerate=r["degenerate"],
                   out_of_range=r["out_of_range"], cuts=r["cuts"], agree=g, faced=k,
                   old={x: v for x, v in old.items() if x != "same"}, new={x: v for x, v in new.items() if x != "same"})
        tot.update(tris=len(r["tris"]), degenerate=r["degenerate"], out_of_range=r["out_of_range"], cuts=r["cuts"],
                   agree=g, faced=k, based_meshes=bool(r["base"]))
        for x, v in old.items():
            if x != "same":
                tot["old_" + x] += v
        for x, v in new.items():
            if x != "same":
                tot["new_" + x] += v
        if row["old"] or row["new"] or r["out_of_range"] or r["cuts"] or verbose:
            meshes.append(row)
    return dict(model=e.name, pack=an, kind=kind_of(e.name), vertices=m.nvert, meshes=len(m.meshes),
                totals=dict(tot), changed_meshes=meshes)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--stage", nargs="+", default=["s223", "s104", "s111"])
    ap.add_argument("--all", action="store_true", help="every rModel in every LP1 archive (one pass, no stage split)")
    ap.add_argument("--json")
    ap.add_argument("--verbose", action="store_true")
    a = ap.parse_args()
    report, bad = {}, 0
    groups = {}
    if a.all:
        seen = {}
        for p in sorted(glob.glob(os.path.join(SRC1, "*.arc"))):
            for e in mtlib.Arc(p).entries:
                if e.type == T_MODEL and e.name.lower() not in seen:
                    seen[e.name.lower()] = (os.path.basename(p), e)
        groups["all"] = list(seen.values())
    else:
        for st in a.stage:
            groups[st] = stage_models(st)
    for st, models in groups.items():
        rows = [check_model(an, e, a.verbose) for an, e in models]
        report[st] = rows
        print("== %s: %d models" % (st, len(rows)))
        by = collections.defaultdict(collections.Counter)
        for r in rows:
            by[r["kind"]].update(r["totals"])
            by[r["kind"]]["models"] += 1
        for kind in ("scenery", "object", "character"):
            t = by.get(kind)
            if not t:
                continue
            print("  %-9s models %3d  triangles %7d  degenerate %6d  out-of-range %d  0xFFFF cuts %d  faces agree with "
                  "normals %.3f | old: flipped %d wrong %d missing %d extra %d | new: flipped %d wrong %d"
                  % (kind, t["models"], t["tris"], t["degenerate"], t["out_of_range"], t["cuts"],
                     t["agree"] / max(1, t["faced"]), t["old_flipped"], t["old_wrong"], t["old_missing"],
                     t["old_extra"], t["new_flipped"], t["new_wrong"]))
        for r in rows:
            t = r["totals"]
            if t.get("old_wrong") or t.get("old_flipped") or t.get("new_wrong") or t.get("new_flipped") \
                    or t.get("out_of_range") or t.get("cuts"):
                print("    %-44s %-8s %-9s v=%6d  meshes past a base %3d: old wrong %6d flipped %d | new wrong %d "
                      "flipped %d | out-of-range %d cuts %d"
                      % (r["model"], r["pack"][:-4], r["kind"], r["vertices"], t.get("based_meshes", 0),
                         t.get("old_wrong", 0), t.get("old_flipped", 0), t.get("new_wrong", 0),
                         t.get("new_flipped", 0), t.get("out_of_range", 0), t.get("cuts", 0)))
                if a.verbose:
                    for row in r["changed_meshes"]:
                        print("        mesh %3d base %6d tris %5d old %s new %s" % (row["mesh"], row["base"], row["tris"],
                                                                                 row["old"], row["new"]))
            bad += t.get("new_wrong", 0) + t.get("new_flipped", 0) + t.get("out_of_range", 0) \
                + t.get("new_missing", 0) + t.get("new_extra", 0)
    if a.json:
        tmp = a.json + ".tmp"
        with open(tmp, "w") as f:
            json.dump(report, f, indent=1)
        os.replace(tmp, a.json)
    print("RESULT", "OK: lp1_geo (absolute) = reference everywhere" if not bad else "MISMATCH %d" % bad)
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
