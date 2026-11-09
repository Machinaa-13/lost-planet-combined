#!/usr/bin/env python3
r"""Walking routes per LP1 stage, for walk.py (Walker 2026-11-08).

    python work\lp1ref\walkroute.py s104 [s111 ...]        -> work\lp1ref\routes\<stage>.json (overwrites)
    python work\lp1ref\walkroute.py all                     the stages with a mission.json (Missions 0-2 by default)
    python work\lp1ref\walkroute.py s104 --info             graph numbers only, nothing written

A route is the mission's real path walked on foot:
  - points: the stage start, every checkpoint (continue point), every AreaSet spawn zone (ctrl 0) and every AreaHit
    zone that does something (message, real-time event, flag op, continue, filter), then the exit: the jump zone to
    the next stage of the mission, else (the mission's last stage) the boss / the last checkpoint;
  - order: start first, exit last, the rest by progress along the walk start -> exit (walk distance from the start
    over walk distance start + to exit), then 2-opt on walk distances;
  - between consecutive points: the shortest walkable path on the stage's generated nav mesh
    (lpc\<stage>\walk_aArea_1_08\Navi.lnv, from LP1's walk collision), plus links the generator leaves out: small
    steps (lp1_lnv.step_links, 60 cm), one-way drops off rims (0.6-4 m), and grapple spots (Squad2's lp1_grapple.py
    find_spots: rim 2-10 m above a floor, wire line checked against LP1's collision) as a "grapple" action;
  - the polyline is pulled straight where the straight line stays on the walkable surface (sampled every 50 cm);
  - legs with no walkable path are kept as a straight line marked "nav": "none" (walk.py still walks them: if both
    games stop there it's the route, if only ours does it's ours).
Plus hand-added "known trouble spots" (SPOTS below: Chris's s104 parking passage + warehouse doorway, the s111 hive
entrance, the s223 grapple ledges), each its own leg with its own start.

Route JSON: {stage, generated_by, start, start_yaw, legs: [{name, kind: route|spot, start?, points: [[x,y,z]...],
actions: [{at: point index, do: jump|roll|grapple, aim: [x,y,z]}], nav: path|partial|none, len_cm, why}]}.
"""
import collections
import heapq
import json
import math
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
WORK = os.path.dirname(HERE)
ROOT = os.path.dirname(WORK)
sys.path.insert(0, os.path.join(WORK, "lp1-port"))
import lp1_lnv  # noqa: E402

LPC = os.path.join(ROOT, "game", "LP2", "nativePC", "lpc")
OUT = os.path.join(HERE, "routes")
MISSION_STAGES = ["s223", "s104", "s111", "s102", "s105", "s106", "s121", "s124", "s123"]   # Missions 0, 1, 2

# Known trouble spots (Chris's reports and teammates' findings): (stage, name, start, [targets...], actions)
# actions: {"at": target index, "do": "grapple"|"jump"|"roll", "aim": point}
SPOTS = [
    ("s104", "parking passage (Chris 11-06, LP1 VS-only wall)", (-6379, -17952, 2148), [(-7100, -17900, 1700)], []),
    ("s104", "warehouse doorway (Chris 11-06, LP1 VS-only wall)", (-13950, -17170, -13294), [(-14238, -17170, -13378)], []),
    ("s104", "parking lot drift to the mound (deep snow, Chris 11-08)", (-6379, -17952, 2148), [(-6379, -17952, 2148), (-7200, -16900, 6700)], []),
    ("s111", "hive entrance (start to the nests)", (590, -120, -13832), [(475, 130, -14668), (400, 300, -18500), (1100, 380, -19300)], []),
    ("s111", "hive hall (nests to the boss hall)", (1100, 380, -19300), [(-1000, 1300, -30500)], []),
    # s223: LP1's leader grapples from 7 m out of the walkway rim (Squad2's lp1_leader run): foot (17133, 70, -48420),
    # wire at (16468, 882, -48450); then the walkway to the platform (16709, 1226, -50115) / (17335, 1487, -50168)
    ("s223", "start pit grapple to the walkway (LP1 leader's spot)", (17133, 70, -48420),
     [(16468, 882, -48450), (16709, 1226, -50115)], [{"at": 0, "do": "grapple", "aim": (16468, 882, -48450)}]),
    ("s223", "walkway to the platform", (16240, 983, -48377), [(16709, 1226, -50115), (17335, 1487, -50168)], []),
]


def mission(stage):
    return json.load(open(os.path.join(LPC, stage, "mission.json")))


def stage_order():
    """{stage: next stage in its mission} from LP1's campaign tables"""
    import csv
    lists = collections.defaultdict(list)
    with open(os.path.join(WORK, "structure", "lp1", "mission_tables.csv")) as f:
        for r in csv.DictReader(f):
            if r["table"].startswith("stages:"):
                lists[r["table"][7:]].append(r["name"].replace("Stage", "s").lower())
    nxt = {}
    for sts in lists.values():
        for a, b in zip(sts, sts[1:]):
            nxt[a] = b
    return nxt


# ---------------------------------------------------------------- the walk graph
class Grid:
    def __init__(self, V, tris, cell=500.0):
        self.V, self.tris, self.cell = V, tris, cell
        self.g = collections.defaultdict(list)
        for i, t in enumerate(tris):
            xs = [V[k][0] for k in t]
            zs = [V[k][2] for k in t]
            for cx in range(int(min(xs) // cell), int(max(xs) // cell) + 1):
                for cz in range(int(min(zs) // cell), int(max(zs) // cell) + 1):
                    self.g[(cx, cz)].append(i)

    def at(self, x, z):
        """[(surface y, tri)] of every triangle over (x, z)"""
        out = []
        for i in self.g.get((int(x // self.cell), int(z // self.cell)), ()):
            a, b, c = (self.V[k] for k in self.tris[i])
            d = (b[2] - c[2]) * (a[0] - c[0]) + (c[0] - b[0]) * (a[2] - c[2])
            if abs(d) < 1e-9:
                continue
            l1 = ((b[2] - c[2]) * (x - c[0]) + (c[0] - b[0]) * (z - c[2])) / d
            l2 = ((c[2] - a[2]) * (x - c[0]) + (a[0] - c[0]) * (z - c[2])) / d
            l3 = 1 - l1 - l2
            if min(l1, l2, l3) >= -1e-4:
                out.append((l1 * a[1] + l2 * b[1] + l3 * c[1], i))
        return out

    def surface(self, x, y, z, up=120.0, down=400.0):
        """the triangle under (x, y, z): the highest surface at most `up` above and `down` below y"""
        c = [(h, i) for h, i in self.at(x, z) if y - down <= h <= y + up]
        return max(c) if c else None


class Graph:
    def __init__(self, stage, log=print):
        p = os.path.join(LPC, stage, "walk_aArea_1_08", "Navi.lnv")
        m = lp1_lnv.read(open(p, "rb").read())[0]
        self.m = m
        V = self.V = [tuple(v) for v in m["verts"]]
        tris = self.tris = [tuple(q["vi"]) for q in m["polys"]]
        self.cen = [tuple(sum(V[k][a] for k in t) / 3.0 for a in range(3)) for t in tris]
        self.grid = Grid(V, tris)
        self.adj = collections.defaultdict(dict)    # tri -> {tri: (cost, kind, extra)}
        n_mesh = 0
        for i, q in enumerate(m["polys"]):
            for nb, _, _, dist in q["edges"]:
                self.link(i, nb, "walk")
                n_mesh += 1
        edges = collections.defaultdict(list)
        for pi, t in enumerate(tris):
            for e in range(3):
                edges[frozenset((t[e], t[(e + 1) % 3]))].append((pi, e))
        n_step = 0
        for (pi, e), nbs in lp1_lnv.step_links(V, tris, edges, h_tol=40.0, v_max=60.0, min_overlap=20.0).items():
            for pj in nbs:
                self.link(pi, pj, "walk")
                self.link(pj, pi, "walk")
                n_step += 1
        n_drop = self.drop_links(edges)
        n_grap = self.grapple_links(stage, log)
        self.comp = self.components()
        log("%s graph: %d tris, %d mesh links, %d step links, %d drops, %d grapple spots, %d islands (largest %s)"
            % (stage, len(tris), n_mesh, n_step, n_drop, n_grap, len(set(self.comp)),
               sorted(collections.Counter(self.comp).values(), reverse=True)[:4]))

    def link(self, a, b, kind, extra=None, cost=None):
        if a == b:
            return
        c = cost if cost is not None else math.dist(self.cen[a], self.cen[b])
        old = self.adj[a].get(b)
        if old is None or c < old[0]:
            self.adj[a][b] = (c, kind, extra)

    def drop_links(self, edges):
        """one-way links from a rim (boundary edge) down to a surface 60 cm out and 0.6-4 m below"""
        n = 0
        for pi, t in enumerate(self.tris):
            for e in range(3):
                if len(edges[frozenset((t[e], t[(e + 1) % 3]))]) != 1:
                    continue
                a, b = self.V[t[e]], self.V[t[(e + 1) % 3]]
                mx, my, mz = (a[0] + b[0]) / 2, (a[1] + b[1]) / 2, (a[2] + b[2]) / 2
                dx, dz = b[0] - a[0], b[2] - a[2]
                L = math.hypot(dx, dz)
                if L < 30:
                    continue
                nx, nz = dz / L, -dx / L
                c = self.cen[pi]
                if nx * (mx - c[0]) + nz * (mz - c[2]) < 0:
                    nx, nz = -nx, -nz
                for out in (60.0, 120.0):
                    hit = [(h, j) for h, j in self.grid.at(mx + nx * out, mz + nz * out) if my - 400 <= h <= my - 60]
                    if hit:
                        h, j = max(hit)
                        self.link(pi, j, "drop", (mx, my, mz), cost=math.dist(c, self.cen[j]) + 200.0)
                        n += 1
                        break
        return n

    def grapple_links(self, stage, log):
        """Squad2's grapple spots (lp1_grapple.find_spots), if that converter is around: foot -> rim, action grapple"""
        mod = None
        for d in (os.path.join(WORK, "lp1-port"), os.path.join(ROOT, "work", "lp1-port")):
            if os.path.exists(os.path.join(d, "lp1_grapple.py")):
                sys.path.insert(0, d)
                try:
                    import lp1_grapple as mod  # noqa: F401
                except Exception as e:  # noqa: BLE001
                    log("lp1_grapple not usable: %s" % e)
                    mod = None
                sys.path.pop(0)
                break
        if mod is None:
            return 0
        try:
            col = mod.load_collision(stage)
            spots, _ = mod.find_spots(self.m, col, log=lambda *a: None)
        except Exception as e:  # noqa: BLE001
            log("grapple spots for %s failed: %s" % (stage, e))
            return 0
        n = 0
        for s in spots:
            foot = self.grid.surface(*s["foot"])
            top = s["rim"]["poly"]
            if foot is None:
                continue
            self.link(foot[1], top, "grapple", tuple(s["r"]), cost=math.dist(s["foot"], s["r"]) + 800.0)
            n += 1
        self.spots = spots
        return n

    def components(self):
        """islands joined both ways (walk / step links only)"""
        comp = [-1] * len(self.tris)
        k = 0
        for s in range(len(self.tris)):
            if comp[s] >= 0:
                continue
            st = [s]
            comp[s] = k
            while st:
                x = st.pop()
                for y, (c, kind, _) in self.adj[x].items():
                    if kind == "walk" and comp[y] < 0:
                        comp[y] = k
                        st.append(y)
            k += 1
        return comp

    def snap(self, p, radius=1500.0):
        """the triangle for a point: under it (1.2 m up / 4 m down), else the nearest centroid within radius"""
        s = self.grid.surface(p[0], p[1], p[2])
        if s:
            return s[1]
        best = None
        for i, c in enumerate(self.cen):
            d = math.dist(c, p)
            if d < radius and (best is None or d < best[0]):
                best = (d, i)
        return best[1] if best else None

    def dijkstra(self, src, limit=None):
        dist = {src: 0.0}
        prev = {}
        pq = [(0.0, src)]
        while pq:
            d, x = heapq.heappop(pq)
            if d > dist.get(x, 1e18):
                continue
            if limit is not None and d > limit:
                break
            for y, (c, kind, extra) in self.adj[x].items():
                nd = d + c
                if nd < dist.get(y, 1e18):
                    dist[y] = nd
                    prev[y] = (x, kind, extra)
                    heapq.heappush(pq, (nd, y))
        return dist, prev

    def path(self, a, b):
        """[(point, action)] from point a to point b over the graph; None when there is no path"""
        ta, tb = self.snap(a), self.snap(b)
        if ta is None or tb is None:
            return None
        if ta == tb:
            return [(tuple(a), None), (tuple(b), None)]
        # A*
        h = lambda i: math.dist(self.cen[i], self.cen[tb])  # noqa: E731
        g = {ta: 0.0}
        prev = {}
        pq = [(h(ta), ta)]
        done = set()
        while pq:
            _, x = heapq.heappop(pq)
            if x in done:
                continue
            if x == tb:
                break
            done.add(x)
            for y, (c, kind, extra) in self.adj[x].items():
                nd = g[x] + c
                if nd < g.get(y, 1e18):
                    g[y] = nd
                    prev[y] = (x, kind, extra)
                    heapq.heappush(pq, (nd + h(y), y))
        if tb not in g:
            return None
        chain = [tb]
        while chain[-1] != ta:
            chain.append(prev[chain[-1]][0])
        chain.reverse()
        pts = [(tuple(a), None)]
        for x, y in zip(chain, chain[1:]):
            _, kind, extra = prev[y]
            if kind == "walk":
                pts.append((self.portal(x, y), None))
            elif kind == "drop":
                pts.append((extra, None))
                pts.append((self.cen[y], "drop"))
            elif kind == "grapple":
                pts.append((self.cen[x], "grapple:%.0f,%.0f,%.0f" % extra))
                pts.append((extra, None))
        pts.append((tuple(b), None))
        return pts

    def portal(self, x, y):
        """the middle of the edge two triangles share, else the middle of their centroids"""
        sx, sy = set(self.tris[x]), set(self.tris[y])
        sh = list(sx & sy)
        if len(sh) == 2:
            a, b = self.V[sh[0]], self.V[sh[1]]
            return tuple((a[k] + b[k]) / 2 for k in range(3))
        a, b = self.cen[x], self.cen[y]
        return tuple((a[k] + b[k]) / 2 for k in range(3))

    def on_surface(self, p, q, step=50.0, climb=70.0):
        """the straight line p -> q stays over walkable triangles (no gap, no step over `climb` cm)"""
        L = math.hypot(q[0] - p[0], q[2] - p[2])
        n = max(1, int(L // step))
        y = p[1]
        for i in range(1, n + 1):
            t = i / n
            x, z = p[0] + (q[0] - p[0]) * t, p[2] + (q[2] - p[2]) * t
            s = [h for h, _ in self.grid.at(x, z) if y - climb <= h <= y + climb]
            if not s:
                return False
            y = min(s, key=lambda h: abs(h - y))
        return True

    def pull(self, pts):
        """string pulling: drop points while the straight line to a later one stays on the surface; action points
        (drops, grapples) stay"""
        out = [pts[0]]
        i = 0
        while i < len(pts) - 1:
            j = len(pts) - 1
            while j > i + 1:
                if all(pts[k][1] is None for k in range(i + 1, j)) and self.on_surface(pts[i][0], pts[j][0]):
                    break
                j -= 1
            out.append(pts[j])
            i = j
        return out


def plen(pts):
    return sum(math.dist(a, b) for a, b in zip(pts, pts[1:]))


def leg(g, name, kind, pts_in, extra_actions=(), start=None):
    """one leg through the given points (first = where it starts)"""
    pts, acts, nav, why = [], [], "path", []
    for a, b in zip(pts_in, pts_in[1:]):
        p = g.path(a, b)
        if p is None:
            nav = "partial" if nav != "none" else "none"
            why.append("no walkable path %s -> %s" % ([round(v) for v in a], [round(v) for v in b]))
            p = [(tuple(a), None), (tuple(b), None)]
        else:
            p = g.pull(p)
        if pts:
            p = p[1:]
        for q, act in p:
            if act and act.startswith("grapple:"):
                acts.append({"at": len(pts), "do": "grapple", "aim": [float(v) for v in act[8:].split(",")]})
            elif act == "drop":
                acts.append({"at": len(pts), "do": "drop"})
            pts.append([round(v, 1) for v in q])
    if len(pts_in) > 1 and why and len(why) == len(pts_in) - 1:
        nav = "none"
    for a in extra_actions:
        if any(b["do"] == a["do"] and abs(b["at"] - a["at"]) <= 2 for b in acts):
            continue   # the path found the same grapple itself
        acts.append({"at": a["at"], "do": a["do"], **({"aim": list(a["aim"])} if "aim" in a else {})})
    d = {"name": name, "kind": kind, "points": pts, "actions": sorted(acts, key=lambda x: x["at"]), "nav": nav,
         "len_cm": round(plen(pts))}
    if start is not None:
        d["start"] = list(start)
    if why:
        d["why"] = why
    return d


def required_points(stage, mj, nxt):
    """(name, point) of every place the mission walks through, plus the exit"""
    pts = []
    for i, c in enumerate(c for c in mj.get("continues", []) if isinstance(c, dict) and any(c["pos"])):
        if math.dist(c["pos"], mj["start"]) > 300:
            pts.append(("checkpoint %d" % (i + 1), c["pos"]))
    for z in mj.get("set", []):
        if (z.get("objset") or {}).get("ctrl", 0) == 0:
            pts.append(("spawn zone s%d (groups %s)" % (z["index"], (z.get("objset") or {}).get("groups")), z.get("stand") or z["centre"]))
    for z in mj.get("hit", []):
        if "jump" in z:
            continue
        what = [k for k in ("msg", "event", "flagop", "cont", "filter") if z.get(k)]
        if what:
            pts.append(("zone h%d (%s)" % (z["index"], ",".join(what)), z.get("stand") or z["centre"]))
    exit_ = None
    for z in mj.get("hit", []):
        if "jump" in z and z["jump"]["stage"] == nxt.get(stage):
            exit_ = ("exit: jump zone h%d to %s" % (z["index"], z["jump"]["stage"]), z["centre"])
    if exit_ is None and mj.get("bosses"):
        b = mj["bosses"][0]
        exit_ = ("exit: boss %s" % b["cls"], b["pos"])
    if exit_ is None:
        conts = [c for c in mj.get("continues", []) if isinstance(c, dict) and any(c["pos"])]
        far = max(conts, key=lambda c: math.dist(c["pos"], mj["start"])) if conts else None
        if far and math.dist(far["pos"], mj["start"]) > 300:
            exit_ = ("exit: last checkpoint", far["pos"])
            pts = [p for p in pts if p[1] != far["pos"]]
    return pts, exit_


def ground(g, p):
    """a zone's stand point can hang in the air (s102's zones: 50 m up): put it on the highest surface under it"""
    under = [(h, i) for h, i in g.grid.at(p[0], p[2]) if h <= p[1] + 120]
    if under:
        return [p[0], max(under)[0], p[2]]
    return list(p)


def order(g, start, pts, exit_):
    """start first, exit last; by progress along start -> exit, then 2-opt on walk distances"""
    allp = [("start", start)] + pts + ([exit_] if exit_ else [])
    tri = [g.snap(p) for _, p in allp]
    dmat = {}
    for i, t in enumerate(tri):
        if t is None:
            continue
        dist, _ = g.dijkstra(t)
        for j, u in enumerate(tri):
            dmat[(i, j)] = dist.get(u)

    def D(i, j):
        v = dmat.get((i, j))
        if v is None:   # no walk (or one-way): straight line, heavily weighted
            return math.dist(allp[i][1], allp[j][1]) * 3 + 5000
        return v
    last = len(allp) - 1 if exit_ else None
    mid = [i for i in range(1, len(allp)) if i != last]
    if last is not None:
        mid.sort(key=lambda i: D(0, i) / max(1.0, D(0, i) + D(i, last)))
    else:
        mid.sort(key=lambda i: D(0, i))
    seq = [0] + mid + ([last] if last is not None else [])
    def total(s):
        return sum(D(a, b) for a, b in zip(s, s[1:]))
    best = total(seq)
    improved, rounds = True, 0
    while improved and rounds < 50:   # 2-opt on the whole tour cost (D is asymmetric: one-way drops)
        improved, rounds = False, rounds + 1
        for i in range(1, len(seq) - 2):
            for j in range(i + 1, len(seq) - (1 if last is not None else 0)):
                cand = seq[:i] + seq[i:j + 1][::-1] + seq[j + 1:]
                c = total(cand)
                if c + 1 < best:
                    seq, best, improved = cand, c, True
    return [allp[i] for i in seq]


def make(stage, info=False, log=print):
    mj = mission(stage)
    g = Graph(stage, log)
    if info:
        return None
    nxt = stage_order()
    pts, exit_ = required_points(stage, mj, nxt)
    pts = [(n, ground(g, p)) for n, p in pts]
    if exit_:
        exit_ = (exit_[0], ground(g, exit_[1]))
    seq = order(g, mj["start"], pts, exit_)
    legs = []
    for (n1, p1), (n2, p2) in zip(seq, seq[1:]):
        legs.append(leg(g, "%s -> %s" % (n1, n2), "route", [p1, p2]))
    for st, name, start, targets, acts in SPOTS:
        if st == stage:
            legs.append(leg(g, name, "spot", [start] + list(targets), acts, start=start))
    yaw = 0.0
    conts = [c for c in mj.get("continues", []) if isinstance(c, dict) and any(c["pos"])]
    if conts:
        yaw = min(conts, key=lambda c: math.dist(c["pos"], mj["start"])).get("angle", 0.0)
    route = {"stage": stage, "generated_by": "work\\lp1ref\\walkroute.py (Walker 2026-11-08)",
             "start": mj["start"], "start_yaw": yaw, "order": [n for n, _ in seq],
             "graph": {"tris": len(g.tris), "islands": len(set(g.comp))}, "legs": legs}
    os.makedirs(OUT, exist_ok=True)
    p = os.path.join(OUT, "%s.json" % stage)
    with open(p, "w") as f:
        json.dump(route, f, indent=1)
    tot = sum(lg["len_cm"] for lg in legs if lg["kind"] == "route")
    log("%s: %d legs (%d spots), route %.0f m, no path on %d legs, %d grapples, %d drops -> %s" % (
        stage, len(legs), sum(lg["kind"] == "spot" for lg in legs), tot / 100,
        sum(lg["nav"] != "path" for lg in legs), sum(a["do"] == "grapple" for lg in legs for a in lg["actions"]),
        sum(a["do"] == "drop" for lg in legs for a in lg["actions"]), p))
    return route


def main(argv):
    info = "--info" in argv
    sts = [a for a in argv if not a.startswith("--")]
    if not sts or sts == ["all"]:
        sts = MISSION_STAGES
    for s in sts:
        make(s, info)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
