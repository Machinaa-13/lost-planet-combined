"""Check the generated walk side of LP1 stages (job 06): start on the ground, start inside the nav mesh's largest
pieces, Havok broadphase vs stage size, area min/max, table present. python check_walk.py s223 s104 ..."""
import json, os, struct, sys
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(HERE)), "tools", "xfs"))
import xfs8, lp1_hkx, lp1_lnv
LPC = os.path.join(os.path.dirname(os.path.dirname(HERE)), "game", "LP2", "nativePC", "lpc")


def nav_piece_at(m, x, z, y):
    comps = lp1_lnv.components(m)
    rank = {p: k for k, c in enumerate(comps) for p in c}
    V = m["verts"]
    best = None
    for pi, q in enumerate(m["polys"]):
        A, B, C = [V[i] for i in q["vi"]]
        d = (B[2] - C[2]) * (A[0] - C[0]) + (C[0] - B[0]) * (A[2] - C[2])
        if abs(d) < 1e-9:
            continue
        l1 = ((B[2] - C[2]) * (x - C[0]) + (C[0] - B[0]) * (z - C[2])) / d
        l2 = ((C[2] - A[2]) * (x - C[0]) + (A[0] - C[0]) * (z - C[2])) / d
        l3 = 1 - l1 - l2
        if min(l1, l2, l3) < 0:
            continue
        h = l1 * A[1] + l2 * B[1] + l3 * C[1]
        if abs(h - y) < 300 and (best is None or abs(h - y) < best[0]):
            best = (abs(h - y), rank[pi], len(comps[rank[pi]]))
    return best


import safeargs  # noqa: E402
safeargs.check(__doc__)
for st in [("s" + s.lstrip("s")) for s in sys.argv[1:]]:
    w = os.path.join(LPC, st, "walk_aArea_1_08")
    T = "redirect_walk_keep_notrig_hk_nav_visible.txt" if st == "s112" else \
        "redirect_%s_walk_keep_notrig_hk_nav_visible.txt" % st
    T2 = T.replace("_visible", "")
    ips = xfs8.to_json(xfs8.XFS(open(os.path.join(w, "InitPos.ips"), "rb").read()))
    p0 = ips["root"]["mInitPosSet"]["mpArray"][0]["Pos"]
    m = lp1_lnv.read(open(os.path.join(w, "Navi.lnv"), "rb").read())[0]
    piece = nav_piece_at(m, p0[0], p0[2], p0[1] - 10)
    h = open(os.path.join(LPC, "havokdata", "hav%s.hkx" % st), "rb").read()
    dd = lp1_hkx.Packfile(h).data()
    bp = struct.unpack_from("<f", dd, 0x80 + 0x40)[0]
    hv = [v for v in lp1_hkx.triangles_of(open(os.path.join(LPC, *(json.load(open(os.path.join(LPC, st, "manifest.json")))
                                                                   ["converted"][-1]["path"].split("\\")[1:])) + ".sbc", "rb").read())[1]] \
        if False else None
    r = xfs8.XFS(open(os.path.join(w, "keep_notrig_hk_nav", "ScrList.rsl"), "rb").read()).root
    mm = {x["mType"]: x["mPara2"] for x in r["mpArray"] if x and x.get("mType") in (7, 8)}
    ncol = sum(1 for x in r["mpArray"] if x and x.get("mType") == 2)
    print("%s spawn %s | nav piece at spawn: %s | havok broadphase +-%.0f m | area y %s..%s | collisions %d | "
          "tables: %s %s" % (st, [round(v) for v in p0[:3]],
                             "rank %d (%d polys)" % piece[1:] if piece else "NONE",
                             bp, mm.get(7), mm.get(8), ncol - 1,
                             "walk ok" if os.path.exists(os.path.join(LPC, T2)) else "walk MISSING",
                             "visible ok" if os.path.exists(os.path.join(LPC, T)) else "(no visible yet)"))
