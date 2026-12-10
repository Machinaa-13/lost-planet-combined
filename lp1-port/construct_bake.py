r"""Construct's play-test bake (Forge2, 2026-12-08; notes\construct.md "Building blocks").

python lp1-port\construct_bake.py --job <job.json>       (Forge3: what the DLL runs on entering play-test)
python lp1-port\construct_bake.py --copy LP2d [--no-reload] [--slope 50]

--job: the DLL writes {native, map, tables, items, slope} and waits for <job>.result.json ({ok, hkx, stem, table,
pieces, seconds} or {ok: false, error}); it reloads the area itself. --copy (door mode) is the by-hand way.

Reads the running copy's layout through the door (construct status / list), then writes under
<copy>\nativePC\lpc\construct\bake\:
  <map>_<n>.lnv          the map's nav mesh rebuilt with lp1_lnv: the area's own walk collision (the rCollision
                         'atari' files its redirect tables name) with the floor under every piece cut out, plus the
                         pieces' own walkable tops / ramps / steps, linked across small steps. Partners and enemies
                         path over and around the pieces.
  <map>_<n>.hkx          one fixed Havok body of every piece (lp1_hkx), world space: grenades, debris and the editor's
                         cursor ray hit them (door: construct hkx <path>)
and lpc\construct_bake_<map>.txt: rAINavigationMeshList <the area's nav path> -> <map>_<n>, loaded in front of the map's
  own tables, so its line wins. It sits in lpc\ itself because Warp's ad-hoc table sets keep only file names (lpc\<name>);
  it isn't called redirect_*.txt so the level list doesn't show it.
then reloads the area with that table first (door: warp table ...), enters Play (pieces come back) and loads the Havok
body. New file names every bake: LP2 caches resources by path. Older bake files of the map are deleted.
Needs a map that loads through redirect tables (the dev room, Epitaph, LP1 stages): a plain LP2 chapter's nav and
collision live in Capcom's archives, and we don't write those.
"""
import argparse, json, math, os, subprocess, sys, time

HERE = os.path.dirname(os.path.abspath(__file__))
WORK = os.path.dirname(HERE)
sys.path.insert(0, os.path.join(WORK, "lp1-port"))
sys.path.insert(0, HERE)
import mtlib, lp1_lnv, lp1_sbc, lp1_hkx, stage_mod   # noqa: E402
import construct_kit as kit   # noqa: E402

ROOT = mtlib.ROOT
BAKE = "lpc\\construct\\bake"


class Door:
    def __init__(self, copy, agent):
        self.copy, self.agent = copy, agent

    def __call__(self, *a):
        r = subprocess.run([sys.executable, os.path.join(WORK, "door", "door.py"), "--instance", self.copy,
                            "--agent", self.agent] + [str(x) for x in a], capture_output=True, text=True)
        try:
            return json.loads(r.stdout)
        except ValueError:
            return {"ok": False, "error": (r.stdout + r.stderr).strip()[:300]}


# ------------------------------------------------------------------ redirect tables of the running map
def read_tables(native, tables):
    """[(cls, orig, new, scope)] in load order (first line of a key wins in the DLL)"""
    out = []
    for t in tables:
        p = os.path.join(native, t)
        if not os.path.exists(p):
            print("  table %s missing" % t)
            continue
        for line in open(p, encoding="latin1").read().splitlines():
            if not line.strip() or line.startswith("#"):
                continue
            c = line.split("\t")
            if len(c) >= 3:
                out.append((c[0], c[1], c[2], c[3] if len(c) > 3 else None))
    return out


# ------------------------------------------------------------------ pieces in world space
def rot(yaw, pitch=0.0, roll=0.0):
    """R = Ry(yaw) Rx(pitch) Rz(roll), rows; the DLL's construct_rot.h (Forge5): pitch > 0 lifts the front (+z) edge,
    roll > 0 the +x side"""
    cy, sy = math.cos(math.radians(yaw)), math.sin(math.radians(yaw))
    cp, sp = math.cos(math.radians(pitch)), math.sin(math.radians(pitch))
    cr, sr = math.cos(math.radians(roll)), math.sin(math.radians(roll))
    a = ((cy, 0, sy), (0, 1, 0), (-sy, 0, cy))
    b = ((1, 0, 0), (0, cp, sp), (0, -sp, cp))   # +pitch: +z goes up
    c = ((cr, -sr, 0), (sr, cr, 0), (0, 0, 1))
    mul = lambda x, y: tuple(tuple(sum(x[i][k] * y[k][j] for k in range(3)) for j in range(3)) for i in range(3))
    return mul(mul(a, b), c)


def turn(p, r):
    return tuple(r[i][0] * p[0] + r[i][1] * p[1] + r[i][2] * p[2] for i in range(3))


def hull_xz(pts):
    """convex hull of (x, z) points, counter-clockwise (monotone chain)"""
    pts = sorted(set((round(p[0], 3), round(p[1], 3)) for p in pts))
    if len(pts) < 3:
        return pts
    cross = lambda o, a, b: (a[0] - o[0]) * (b[1] - o[1]) - (a[1] - o[1]) * (b[0] - o[0])
    lo, hi = [], []
    for p in pts:
        while len(lo) >= 2 and cross(lo[-2], lo[-1], p) <= 0:
            lo.pop()
        lo.append(p)
    for p in reversed(pts):
        while len(hi) >= 2 and cross(hi[-2], hi[-1], p) <= 0:
            hi.pop()
        hi.append(p)
    return lo[:-1] + hi[:-1]


def piece_world(item):
    label, mat, spec = kit.PIECES[item["class"]]
    m = kit.build_piece(spec, mat)
    pos = item["pos"]
    r = rot(item.get("yaw", 0.0), item.get("pitch", 0.0), item.get("roll", 0.0))
    tris = [[tuple(a + b for a, b in zip(turn(p, r), pos)) for p in ps] for (ps, _, _, _, _) in m.tris]
    # footprint: the outline of the (turned, tilted) piece seen from above, counter-clockwise in (x, z); y span
    pts = [p for t in tris for p in t]
    quad = hull_xz([(p[0], p[2]) for p in pts])
    if area2(quad) < 0:
        quad.reverse()
    return dict(id=item["id"], name=item["class"], tris=tris, quad=quad,
                y0=min(p[1] for p in pts), y1=max(p[1] for p in pts))


def area2(q):
    pts = [(p[0], p[-1]) for p in q]
    return sum(pts[i][0] * pts[(i + 1) % len(pts)][1] - pts[(i + 1) % len(pts)][0] * pts[i][1] for i in range(len(pts)))


# ------------------------------------------------------------------ the floor cut
def side(a, b, p):
    return (b[0] - a[0]) * (p[2] - a[1]) - (b[1] - a[1]) * (p[0] - a[0])


def clip(poly, a, b, keep_inside):
    """poly: 3D points (planar); keep the part left of a->b in (x, z) (inside a CCW quad) or right of it"""
    out = []
    n = len(poly)
    for i in range(n):
        p, q = poly[i], poly[(i + 1) % n]
        sp, sq = side(a, b, p), side(a, b, q)
        if not keep_inside:
            sp, sq = -sp, -sq
        if sp >= 0:
            out.append(p)
        if (sp >= 0) != (sq >= 0):
            t = sp / (sp - sq)
            out.append(tuple(p[k] + (q[k] - p[k]) * t for k in range(3)))
    return out


def subtract(poly, quad):
    """poly minus a convex CCW polygon (a piece's footprint): a list of convex polygons"""
    parts, rest = [], poly
    for i in range(len(quad)):
        a, b = quad[i], quad[(i + 1) % len(quad)]
        out = clip(rest, a, b, False)
        if len(out) >= 3 and abs(area_xz(out)) > 1.0:
            parts.append(out)
        rest = clip(rest, a, b, True)
        if len(rest) < 3:
            break
    return parts


def area_xz(poly):
    return 0.5 * sum(poly[i][0] * poly[(i + 1) % len(poly)][2] - poly[(i + 1) % len(poly)][0] * poly[i][2] for i in range(len(poly)))


def overlaps(poly, quad):
    xs, zs = [p[0] for p in poly], [p[2] for p in poly]
    qx, qz = [q[0] for q in quad], [q[1] for q in quad]
    return min(xs) < max(qx) and max(xs) > min(qx) and min(zs) < max(qz) and max(zs) > min(qz)


def cut(polys, pieces, own=None):
    """drop the parts of walkable polygons covered by a piece standing over them (floor under a platform, the
    platform's top under a wall); a piece doesn't cut its own surfaces"""
    for pc in pieces:
        if pc["id"] == own:
            continue
        nxt = []
        for poly in polys:
            ys = [p[1] for p in poly]
            if max(ys) < pc["y1"] - 5.0 and min(ys) > pc["y0"] - 50.0 and overlaps(poly, pc["quad"]):
                nxt += subtract(poly, pc["quad"])
            else:
                nxt.append(poly)
        polys = nxt
    return polys


def nav_sources(native, tables):
    """(navs [(orig, new, scope)], walk SBC paths) from the map's redirect tables"""
    lines = read_tables(native, tables)
    navs, seen = [], set()
    for cls, orig, new, scope in lines:
        if cls.lower() == "rainavigationmeshlist" and orig.lower() not in seen:
            seen.add(orig.lower())
            navs.append((orig, new, scope))
    cols = [new for cls, orig, new, scope in lines if cls.lower() == "rcollision"]
    walk = [c for c in cols if "atari" in c.lower()] or [c for c in cols if "tama" not in c.lower()]
    return navs, list(dict.fromkeys(walk))


def compute(native, mp, tables, items, slope=50.0, log=print):
    """the bake itself: writes <map>_<hhmmss>.lnv / .hkx under lpc\\construct\\bake and lpc\\construct_bake_<map>.txt.
    items: the layout's pieces ({id, class, pos, yaw}). Returns {stem, hkx, table, pieces, components}"""
    t0 = time.time()
    navs, walk = nav_sources(native, tables)
    if not navs or not walk:
        raise RuntimeError("no rAINavigationMeshList / rCollision lines in the map's tables")
    tpl = lp1_lnv.read(open(os.path.join(native, navs[0][1] + ".lnv"), "rb").read())[0]

    pieces = [piece_world(i) for i in items if i["class"] in kit.PIECES]
    lim = math.cos(math.radians(slope))
    polys = []
    for w in walk:
        v, t = lp1_lnv.walkable_one(open(os.path.join(native, w + ".sbc"), "rb").read(), slope)
        polys += [[v[i] for i in tri] for tri in t]
    n_area = len(polys)
    polys = cut(polys, pieces)
    n_cut = len(polys)
    for pc in pieces:
        up = [tri for tri in pc["tris"] if lp1_sbc.normal(*tri)[1] >= lim]
        polys += cut(up, pieces, own=pc["id"])
    weld, verts, tris = {}, [], []
    for poly in polys:
        ids = []
        for p in poly:
            k = tuple(round(x * 10) for x in p)
            if k not in weld:
                weld[k] = len(verts)
                verts.append(tuple(lp1_lnv.f32(x) for x in p))
            ids.append(weld[k])
        for j in range(1, len(ids) - 1):   # fan: convex pieces
            t = (ids[0], ids[j], ids[j + 1])
            if len(set(t)) == 3:
                tris.append(t)
    mesh = lp1_lnv.build(verts, tris, tpl, steps=True)
    lnv = lp1_lnv.write([mesh])
    cl = lp1_lnv.components(mesh)
    comp_of = {pi: k for k, c in enumerate(cl) for pi in c}
    comps = [len(c) for c in cl[:6]]
    log("  nav: area %d walkable triangles -> %d pieces after the floor cut; + pieces -> %d polygons, components %s"
        % (n_area, n_cut, len(tris), comps))
    joined = {}
    for pc in pieces:   # which nav component each piece's walkable top joined (0 = the biggest: the map's floor)
        c = (sum(q[0] for q in pc["quad"]) / len(pc["quad"]), pc["y1"], sum(q[1] for q in pc["quad"]) / len(pc["quad"]))
        best = min(range(len(tris)), key=lambda i: sum((sum(verts[v][k] for v in tris[i]) / 3 - c[k]) ** 2 for k in range(3)))
        joined[pc["id"]] = comp_of[best]
        log("    #%d %-9s top %.0f cm: nav component %d (%d polygons)" % (pc["id"], pc["name"], pc["y1"], comp_of[best],
                                                                       len(cl[comp_of[best]])))

    seq = time.strftime("%H%M%S")
    stem = "%s\\%s_%s" % (BAKE, mp, seq)
    put = lambda rel, d: stage_mod.write(os.path.join(native, rel), d)
    put(stem + ".lnv", lnv)
    hk = None
    if pieces:
        hv, ht, hw = [], [], {}
        for pc in pieces:
            for tri in pc["tris"]:
                ids = []
                for p in tri:
                    k = tuple(round(x * 10) for x in p)
                    if k not in hw:
                        hw[k] = len(hv)
                        hv.append(p)
                    ids.append(hw[k])
                if len(set(ids)) == 3:
                    ht.append(tuple(ids))
        hkx, _ = lp1_hkx.build(ht, hv)
        lp1_hkx.check(hkx)   # raises on a broken object graph
        put(stem + ".hkx", hkx)
        hk = stem
        log("  havok: %d triangles" % len(ht))
    tab = ["# Construct play-test bake of %s (work\\lp1-port\\construct_bake.py, %s): %d pieces" % (mp, seq, len(pieces))]
    for orig, new, scope in navs:
        tab.append("rAINavigationMeshList\t%s\t%s%s" % (orig, stem, "\t" + scope if scope else ""))
    table = "lpc\\construct_bake_%s.txt" % mp
    put(table, ("\r\n".join(tab) + "\r\n").encode())
    log("  wrote %s.lnv%s, %s (%.1f s)" % (stem, " / .hkx" if hk else "", table, time.time() - t0))
    return dict(stem=stem, hkx=bool(hk), table=table, pieces=len(pieces), components=comps,
                joined={str(k): v for k, v in joined.items()}, seconds=round(time.time() - t0, 2))


def delete_older(native, mp, stem):
    """older bakes of this map: only once the area runs on the new files. The running area opens its nav file again
    later (crash 2026-12-08: a bake that deleted the loaded .lnv first -> "Failed open file", fatal)"""
    bdir = os.path.join(native, BAKE)
    for f in os.listdir(bdir):
        if f.startswith(mp + "_") and f.rsplit(".", 1)[-1] in ("lnv", "hkx") and not f.startswith(os.path.basename(stem) + "."):
            try:
                os.remove(os.path.join(bdir, f))
            except OSError:
                pass


def run_job(path):
    """--job: the DLL's automatic bake on entering play-test (Forge3, construct.cpp). The job file (JSON, written by
    the DLL): {native, map, tables: [...], items: [{id, class, pos, yaw}], slope}. Writes <job>.result.json (ok, stem,
    hkx, table, pieces, error); the DLL reloads the area, loads the Havok body and deletes older bake files itself."""
    res = {"ok": False}
    try:
        job = json.load(open(path, encoding="utf-8"))
        tables = [t for t in job.get("tables", []) if t and not t.lower().replace("/", "\\").split("\\")[-1].startswith("construct_bake_")]
        if not tables:
            raise RuntimeError("the map loads through no redirect table (only converted maps can be baked)")
        print("bake %s (job): %d pieces, tables %s" % (job["map"], len(job.get("items", [])), ";".join(tables)))
        res.update(compute(job["native"], job["map"], tables, job.get("items", []), float(job.get("slope", 50.0))))
        res["ok"] = True
    except Exception as e:   # the DLL shows the reason and plays without the bake
        import traceback
        traceback.print_exc()
        res["error"] = "%s: %s" % (type(e).__name__, e)
    out = path + ".result.json"
    with open(out + ".tmp", "w", encoding="utf-8") as f:
        json.dump(res, f)
    os.replace(out + ".tmp", out)
    return 0 if res["ok"] else 1


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--copy")
    ap.add_argument("--job", help="the DLL's bake job file (JSON); no door, no reload")
    ap.add_argument("--no-reload", action="store_true")
    ap.add_argument("--slope", type=float, default=50.0)
    ap.add_argument("--agent", default="construct-bake", help="door agent name (a scenario passes its own)")
    a = ap.parse_args()
    if a.job:
        sys.exit(run_job(a.job))
    if not a.copy:
        sys.exit("--copy <copy> (door mode) or --job <file> (the DLL's)")
    door = Door(a.copy, a.agent)
    native = os.path.join(ROOT, "game", a.copy, "nativePC")
    st = door("construct", "status")
    if not st.get("ok"):
        sys.exit("construct status: %s" % st.get("error"))
    mp = st["map"]
    tables = [t for t in (st.get("tables") or "").split(";") if t and not t.lower().replace("/", "\\").split("\\")[-1].startswith("construct_bake_")]
    if not tables:
        sys.exit("map '%s' loads through no redirect table: the bake needs a converted map (dev room, Epitaph, LP1)" % mp)
    items = [i for i in door("construct", "list")["items"] if i["type"] == "piece"]
    print("bake %s: %d pieces, tables %s" % (mp, len(items), ";".join(tables)))
    try:
        r = compute(native, mp, tables, items, a.slope)
    except RuntimeError as e:
        sys.exit(str(e))
    stem, hk, table = r["stem"], r["hkx"], r["table"]
    if a.no_reload:
        return
    w = door("warp", "table", ";".join([table] + tables))
    if not w.get("ok"):
        sys.exit("warp table: %s" % w.get("error"))
    sys.path.insert(0, os.path.join(WORK, "door"))
    import door as D
    w = D.wait_load(timeout=120, instance=a.copy, agent=a.agent)
    print("  reload: %s" % ({k: w.get(k) for k in ("ok", "warp", "scene", "elapsed_s")}))
    time.sleep(1.5)
    w = door("construct", "play", "nobake")
    print("  play: %s" % (w.get("new") or w.get("error")))
    if hk:
        time.sleep(0.5)
        w = door("construct", "hkx", stem)
        print("  havok: %s" % (w.get("new") or w.get("error")))
    delete_older(native, mp, stem)


if __name__ == "__main__":
    main()
