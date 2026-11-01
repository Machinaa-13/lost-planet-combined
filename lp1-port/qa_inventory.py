"""QA (Thermal, 2026-10-31): what LP1 places per stage that our conversion does not carry yet. Read-only.

python qa_inventory.py [stage ...] [--out work\\scratch\\thermal]

Reads source-files\\LP1\\<stage>.arc, the mission packs m<m>0_s<area>.arc (and boss packs), and the generated
game\\LP2\\nativePC\\lpc\\<stage>\\manifest_mod.json / env\\env_report.json (what we carry). Writes
  missing_by_stage.csv     one row per (stage, category, item): LP1 count, carried count, status, work kind
  inventory.json           the raw per-stage data (records with positions, zones, script-list entries)
Resumable: per-stage cache in <out>\\inv_cache\\<stage>.json; stops between stages when work\\STOP exists.

LP1 formats read here (all confirmed against the files; meanings marked 'guess' are not confirmed in code):
  rScrList (XFS v4) mType: 1 scenery model, 2 collision, 3 effect core, 4 scenery effect set (mPara1 = draw
    distance?, mPara2 = 30), 5/6 start pos/angle, 9 sound (package / sequence / BGM / reverb), 11 PDA map texture.
  rObjSet = 'OSF\\0' v0x20060626: header 0x30 (u16 counts Hm, Vs, Ak, Om, Wp; u16 poolWords; u16 unitCount), records
    Hm 0xA0, Vs 0xB0, Ak/Om/Wp 0x90 (sizes solved from all 21 packs), then group table and unit list like LP2's.
    Record: +0 kind, +4 group, +8 controlStatus, +0C u8 ctrl enable, u8 ctrl kind, +10 u32 think,
    +14 u8 boss?, +18 u8 unit enable, +19..1B class bytes (explicit ID = b19<<24|b1A<<16|b1B<<8), +1C kind byte,
    +20 f32 pos[3], +30 f32 rot[3] (degrees). Same field order as LP2's 0x120-byte record, minus LP2's extras.
  rAreaHitLayout / rAreaSetLayout (XFS v4) zones: SUCCESS bit order follows the field order (guess, except 0x80
    obj set and 0x100 filter, which match their fields in every zone): 1 message, 2 area jump, 4 stage change,
    8 event, 0x10 puppet demo, 0x20 item, 0x40 flag, 0x80 obj set, 0x100 filter, 0x200 continue (checkpoint).
  Schedulers: SDL v9 (env_mod.Sdl9). rRouteNode, rSceneBoxLayout: XFS v4.
"""
import argparse, collections, csv, hashlib, json, os, struct, sys
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mtlib, env_mod, lp1_geo
sys.path.insert(0, os.path.join(mtlib.ROOT, "tools", "xfs"))
import xfs8

SRC1 = os.path.join(mtlib.ROOT, "source-files", "LP1")
GAME_LPC = os.path.join(mtlib.ROOT, "game", "LP2", "nativePC", "lpc")
T = mtlib.lp1_type_id
KINDS = ("Hm", "Vs", "Ak", "Om", "Wp")
RSIZE = {0: 0xA0, 1: 0xB0, 2: 0x90, 3: 0x90, 4: 0x90}
# Om families. Roles from LP2's reflected fields of the same-numbered LP2 classes (work\structure\class_fields.csv):
# uOm7100 mNowOccupiesLevel / mRendaCnt / mRespornIdx = data post; uOm7000/7004 mIsGetEnable, scale timers = pickup;
# uOm8331 mDoorArea, uOm8335 mLiftMotionSPD = doors / lifts; uOm868a mBreakParts, uOm86a1 mWoodBoadLife = breakables;
# uOm8201 mBoundNum / mGravity = bouncing debris; uOm4012/4013 joints / parts = destructible pieces. LP1's meaning
# per family is a guess by analogy (LP2 kept LP1's numbering; uOm7100 exists in both).
OM_FAMILY = {"uOm00xx": "misc (hatches, doors)", "uOm40xx": "destructible scenery parts", "uOm70xx": "pickups (T-ENG / items)",
             "uOm71xx": "data posts (7100) and post gimmicks", "uOm81xx": "debris", "uOm82xx": "debris / thrown objects",
             "uOm83xx": "doors, gates, lifts, moving parts", "uOm86xx": "props: breakables, barrels, crates"}
BITS = [(1, "message"), (2, "area_jump"), (4, "stage_change"), (8, "event"), (0x10, "puppet_demo"), (0x20, "item"),
        (0x40, "flag"), (0x80, "obj_set"), (0x100, "filter"), (0x200, "continue")]


class X(xfs8.XFS):
    """xfs8 reader that tolerates the colour types 15 / 21 (raw bytes), as env_mod.lp1_weather does."""
    def _val(self, pr):
        if pr["type"] in (15, 21):
            v = self.d[self.pos:self.pos + pr["size"]]
            self.pos += pr["size"]
            return v.hex()
        return xfs8.XFS._val(self, pr)


_names = None


def class_names():
    """LP1 explicit / hashed type ID -> class name (dti.csv type_id for explicit classes)."""
    global _names
    if _names is None:
        _names = {}
        for r in csv.DictReader(open(os.path.join(mtlib.WORK, "structure", "lp1", "dti.csv"), encoding="utf-8")):
            if r["id_source"] == "explicit":
                _names[int(r["type_id"], 16)] = r["name"]
        for r in csv.DictReader(open(os.path.join(HERE, "lp1_type_ids.csv"), encoding="utf-8")):
            _names.setdefault(int(r["lp1_id"], 16), r["cls"])
    return _names


def read_osf(d):
    if d[:4] != b"OSF\0" or struct.unpack_from("<I", d, 4)[0] != 0x20060626:
        raise ValueError("not an LP1 OSF")
    counts = struct.unpack_from("<5H", d, 8)
    o, out = 0x30, []
    for k in range(5):
        for i in range(counts[k]):
            kind, group, status = struct.unpack_from("<Iii", d, o)
            ctrl_en, ctrl = d[o + 0x0C], d[o + 0x0D]
            think = struct.unpack_from("<I", d, o + 0x10)[0]
            boss = d[o + 0x14]
            uen = d[o + 0x18]
            cid = (d[o + 0x19] << 24) | (d[o + 0x1A] << 16) | (d[o + 0x1B] << 8)
            pos = struct.unpack_from("<3f", d, o + 0x20)
            rot = struct.unpack_from("<3f", d, o + 0x30)
            assert kind == k, (kind, k, hex(o))
            out.append(dict(kind=KINDS[k], index=i, group=group, status=status, ctrl=ctrl if ctrl_en else 0,
                            think=think, boss=boss, enable=uen, cls=class_names().get(cid, "0x%08x" % cid),
                            variant=d[o + 0x1C], pos=[round(x, 1) for x in pos], rot=[round(x, 1) for x in rot]))
            o += RSIZE[k]
    return out


def sdl_objects(d):
    """[(class name, object name, animated?)] of an LP1 SDL v9 scheduler. Animated = some field has > 1 key with
    different values."""
    s = env_mod.Sdl9(d)
    names = class_names()
    out, cur = [], None
    for r in s.recs:
        if r[0] == 2:
            cur = [names.get(r[3], "0x%08x" % r[3]), s.name(r), False]
            out.append(cur)
        elif cur and r[0] not in (1, 2, 3) and (r[0] >> 16) > 1 and (r[0] & 0xFF) in s.SIZES:
            n, t = r[0] >> 16, r[0] & 0xFF
            sz = s.SIZES[t]
            vals = {s.d[r[5] + sz * i:r[5] + sz * (i + 1)] for i in range(n)}
            if len(vals) > 1:
                cur[2] = True
    return out


def zones(d):
    root = X(d).root
    out = []
    for o in root["mpLayoutInfoList"]:
        if not o:
            continue
        poly = [(o["p->mSetPos%d" % k][0], o["p->mSetPos%d" % k][2]) for k in range(4)]
        z = dict(success=o.get("SUCCESS", 0), y=o["p->mPosY"], h=o["p->mHeight"], poly=[[round(a, 1), round(b, 1)] for a, b in poly])
        for k in ("SUCCESS MESSAGE NO", "SUCCESS AREA JUMP NO", "SUCCESS STAGE NO", "SUCCESS EVENT NO", "SUCCESS PUPPET NO",
                  "SUCCESS ITEM KIND", "OBJ SET NO", "FILETR SET1", "FILETR SET2", "CONTINUE POS  ", "SUCCESS AREA JUMP POS  ",
                  "PRIORITY", "SUCCESS WEATHER TYPE GENERATOR", "SUCCESS WEATHER TYPE SCROLL"):
            if k in o:
                z[k.strip().lower().replace(" ", "_")] = o[k]
        out.append(z)
    return out


class Footprint:
    """Coarse 2D footprint (cells of `cell` units, with y range per cell) of a stage's LP1 collision, to tell which
    stage of a shared mission pack a position belongs to."""
    def __init__(self, arc, cell=400.0):
        self.cell, self.cells = cell, {}
        for e in arc.entries:
            if e.type == T("rCollision"):
                c = lp1_geo.Lp1Collision(e.data)
                for v in c.verts:
                    k = (int(v[0] // cell), int(v[2] // cell))
                    lo, hi = self.cells.get(k, (v[1], v[1]))
                    self.cells[k] = (min(lo, v[1]), max(hi, v[1]))
                for a, b, cc, _ in c.faces[::4]:   # face centres fill big triangles
                    A, B, C = c.verts[a], c.verts[b], c.verts[cc]
                    m = [(A[i] + B[i] + C[i]) / 3 for i in range(3)]
                    k = (int(m[0] // cell), int(m[2] // cell))
                    lo, hi = self.cells.get(k, (m[1], m[1]))
                    self.cells[k] = (min(lo, m[1]), max(hi, m[1]))

    def score(self, p, slack=1500.0):
        """0 = inside the footprint (cell hit and y within the cell's range +- slack); else a distance-like number."""
        k = (int(p[0] // self.cell), int(p[2] // self.cell))
        best = None
        for dx in (-1, 0, 1):
            for dz in (-1, 0, 1):
                r = self.cells.get((k[0] + dx, k[1] + dz))
                if r:
                    dy = max(0.0, r[0] - slack - p[1], p[1] - r[1] - slack)
                    s = dy + (0 if dx == dz == 0 else self.cell)
                    best = s if best is None else min(best, s)
        return 1e9 if best is None else best


def stage_list():
    rows = []
    for r in csv.DictReader(open(os.path.join(mtlib.WORK, "structure", "lp1", "mission_tables.csv"), encoding="utf-8")):
        if r["table"].startswith("stages:"):
            rows.append(("s" + r["name"][5:].lower(), r["table"][7:]))
    return rows


def pack_names(stage):
    st = int(stage[1:], 16)
    mis = env_mod.stage_mission(stage)
    base = "m%x0_s%03x" % (mis, st & 0xFF0)
    out = [base]
    for f in os.listdir(SRC1):
        if f.startswith(base) and f.endswith(".arc") and f[:-4] != base:
            out.append(f[:-4])   # boss packs (m90_s412boss, ma0_s603boss)
    return out


def stage_data(stage):
    arc = mtlib.Arc(os.path.join(SRC1, stage + ".arc"))
    out = dict(stage=stage, scrlist=[], schedulers={}, areahit=[], scenebox=[], route_nodes=0, effects={}, sounds={},
               models=[], other=collections.Counter())
    for e in arc.entries:
        cls = class_names().get(e.type, "%08x" % e.type)
        if e.type == T("rScrList"):
            for r in xfs8.XFS(e.data).root["mpArray"]:
                if r and r.get("mType"):
                    out["scrlist"].append([r["mType"], r["mListName"], r["mPara1"], r["mPara2"], r["mPara3"], r["mPara4"]])
        elif e.type == T("rScheduler"):
            out["schedulers"][e.name] = sdl_objects(e.data)
        elif e.type == T("rAreaHitLayout"):
            out["areahit"] += zones(e.data)
        elif e.type == T("rSceneBoxLayout"):
            out["scenebox"] += zones(e.data)
        elif e.type == T("rRouteNode"):
            root = X(e.data).root
            arr = next((v for v in root.values() if isinstance(v, list)), [])
            out["route_nodes"] += len([x for x in arr if x])
            out["route_file"] = e.name
        elif cls.startswith("rEffect"):
            out["effects"][cls] = out["effects"].get(cls, 0) + 1
        elif cls.startswith("rSound") or cls == "rReverb":
            out["sounds"].setdefault(cls, []).append(e.name)
        elif e.type == T("rModel"):
            out["models"].append(e.name)
        else:
            out["other"][cls] += 1
    out["other"] = dict(out["other"])
    return out, arc


def pack_data(pack, cache):
    if pack in cache:
        return cache[pack]
    p = os.path.join(SRC1, pack + ".arc")
    res = dict(objset=[], areaset=[], schedulers={}, objset_hash=None, types=collections.Counter())
    for e in mtlib.Arc(p).entries:
        cls = class_names().get(e.type, "%08x" % e.type)
        res["types"][cls] += 1
        if e.type == T("rObjSet"):
            res["objset"] = read_osf(e.data)
            res["objset_hash"] = hashlib.md5(e.data).hexdigest()
        elif e.type == T("rAreaSetLayout"):
            res["areaset"] = zones(e.data)
        elif e.type == T("rScheduler"):
            res["schedulers"][e.name] = sdl_objects(e.data)
    res["types"] = dict(res["types"])
    cache[pack] = res
    return res


def carried(stage):
    """What our conversion carries for this stage (from the generated manifests)."""
    c = dict(models=0, sky=False, point_lights=0, effect_hemi=False, env=False, walk=False, full=False, nav=False, havok=False)
    m = os.path.join(GAME_LPC, stage, "manifest_mod.json")
    if os.path.exists(m):
        j = json.load(open(m, encoding="utf-8"))
        c["models"] = len(j.get("models", []))
        c["sky"] = any(f.endswith("sky.mod") for f in j.get("files", [])) or any("sky" in (x.get("lp1") or "") for x in j.get("models", []))
    r = os.path.join(GAME_LPC, stage, "env", "env_report.json")
    if os.path.exists(r):
        j = json.load(open(r, encoding="utf-8"))
        c["env"] = True
        sl = j.get("lp1_stage_lights", {})
        pts = sl.get("points", 0)
        c["point_lights"] = pts if isinstance(pts, int) else len(pts)
        c["effect_hemi"] = bool(sl.get("effect_hemi"))
        c["weather_kept"] = bool(j.get("weather"))
        c["frame"] = j.get("lp1", {}).get("frame")
    pre = "redirect_" if stage == "s112" else "redirect_%s_" % stage
    c["walk"] = os.path.exists(os.path.join(GAME_LPC, (pre + "walk_keep_notrig_hk_nav.txt")))
    c["full"] = os.path.exists(os.path.join(GAME_LPC, "redirect_env_full%s.txt" % ("" if stage == "s112" else "_" + stage)))
    c["nav"] = c["walk"]
    c["havok"] = c["walk"]
    return c


def assign(packs_by_stage, fps):
    """Record / zone -> stage: the stage whose collision footprint contains the position (best score). Stages that
    are alone in their pack get everything in it."""
    pass


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("stages", nargs="*")
    ap.add_argument("--out", default=os.path.join(mtlib.WORK, "scratch", "thermal"))
    a = ap.parse_args()
    os.makedirs(os.path.join(a.out, "inv_cache"), exist_ok=True)
    all_stages = stage_list()
    want = set(a.stages) if a.stages else {s for s, _ in all_stages}
    # 1. per-stage data (cached)
    per = {}
    for s, mission in all_stages:
        cp = os.path.join(a.out, "inv_cache", s + ".json")
        if os.path.exists(cp):
            per[s] = json.load(open(cp, encoding="utf-8"))
            continue
        if os.path.exists(os.path.join(mtlib.WORK, "STOP")):
            print("STOP file found; stopping before", s)
            return
        d, arc = stage_data(s)
        d["mission"] = mission
        d["packs"] = pack_names(s)
        fp = Footprint(arc)
        d["footprint"] = {"%d,%d" % k: v for k, v in fp.cells.items()}
        d["carried"] = carried(s)
        json.dump(d, open(cp + ".tmp", "w", encoding="utf-8"))
        os.replace(cp + ".tmp", cp)
        per[s] = d
        print("stage", s, "scrlist", len(d["scrlist"]), "areahit", len(d["areahit"]), "scenebox", len(d["scenebox"]))
    # 2. packs and assignment of records / spawn zones to stages
    pcache_p = os.path.join(a.out, "inv_cache", "_packs.json")
    pcache = json.load(open(pcache_p, encoding="utf-8")) if os.path.exists(pcache_p) else {}
    for s in per:
        for p in per[s]["packs"]:
            pack_data(p, pcache)
    json.dump(pcache, open(pcache_p, "w", encoding="utf-8"))
    fps = {}
    for s, d in per.items():
        f = Footprint.__new__(Footprint)
        f.cell = 400.0
        f.cells = {tuple(int(x) for x in k.split(",")): tuple(v) for k, v in d["footprint"].items()}
        fps[s] = f
    by_pack = collections.defaultdict(list)
    for s, d in per.items():
        by_pack[d["packs"][0]].append(s)
    placed = collections.defaultdict(lambda: dict(records=[], areaset=[]))
    unplaced = collections.Counter()
    seen_hash = {}
    for pack, stages in by_pack.items():
        packs = [pack] + [p for p in per[stages[0]]["packs"][1:]]
        for p in packs:
            pd = pcache[p]
            if pd["objset_hash"] in seen_hash and seen_hash[pd["objset_hash"]] != p:
                continue      # boss packs repeat the area's ObjSet byte for byte
            seen_hash[pd["objset_hash"]] = p
            for key, items in (("records", pd["objset"]), ("areaset", pd["areaset"])):
                for it in items:
                    pos = it["pos"] if key == "records" else (sum(q[0] for q in it["poly"]) / 4, it["y"] + 50, sum(q[1] for q in it["poly"]) / 4)
                    if len(stages) == 1:
                        sc = {stages[0]: fps[stages[0]].score(pos)}
                    else:
                        sc = {s: fps[s].score(pos) for s in stages}
                    best = min(sc, key=sc.get)
                    if sc[best] > 3000 and len(stages) > 1:
                        unplaced[(pack, key)] += 1
                        it = dict(it, unplaced=True)
                    it = dict(it, pack=p, fit=round(sc[best], 1))
                    placed[best][key].append(it)
    # 3. rows
    rows = []
    def row(s, cat, item, lp1_type, n, carried_n, status, work, note=""):
        rows.append(dict(stage=s, mission=per[s]["mission"], category=cat, item=item, lp1_type=lp1_type, lp1_count=n,
                         carried=carried_n, status=status, work=work, note=note))
    for s, mission in all_stages:
        if s not in want:
            continue
        d, c = per[s], per[s]["carried"]
        st = collections.Counter(e[0] for e in d["scrlist"])
        names = collections.defaultdict(list)
        for e in d["scrlist"]:
            names[e[0]].append(e[1])
        # --- world (carried)
        row(s, "scenery", "static models (ScrList 1) + scr uModel + sky", "rModel", st[1], c["models"], "carried" if c["models"] else "missing", "data")
        row(s, "collision", "walk / bullet collision (ScrList 2)", "rCollision", st[2], st[2] if c["walk"] else 0, "carried" if c["walk"] else "missing", "data")
        row(s, "start", "start position / angle (ScrList 5/6)", "-", 1, 1 if c["walk"] else 0, "carried" if c["walk"] else "missing", "data")
        # --- records from the mission pack
        recs = placed[s]["records"]
        rk = collections.Counter(r["kind"] for r in recs)
        def cls_list(rs):
            return "; ".join("%s x%d" % kv for kv in collections.Counter(r["cls"] for r in rs).most_common())
        hm = [r for r in recs if r["kind"] == "Hm"]
        ak = [r for r in recs if r["kind"] == "Ak"]
        vs = [r for r in recs if r["kind"] == "Vs"]
        om = [r for r in recs if r["kind"] == "Om"]
        wp = [r for r in recs if r["kind"] == "Wp"]
        boss = [r for r in recs if r["boss"]]
        row(s, "enemies", "Akrid (Ak)", "rObjSet", len(ak), 0, "missing", "data+code", cls_list(ak))
        row(s, "enemies", "humans: snow pirates / NEVEC / NPC (Hm)", "rObjSet", len(hm), 0, "missing", "data+code", cls_list(hm))
        vs_ai = [r for r in vs if r["ctrl"]]
        vs_empty = [r for r in vs if not r["ctrl"]]
        row(s, "enemies", "VS with a controller (enemy / NPC VS)", "rObjSet", len(vs_ai), 0, "missing", "data+code", cls_list(vs_ai))
        row(s, "objects", "empty VS to board", "rObjSet", len(vs_empty), 0, "missing", "data", cls_list(vs_empty))
        row(s, "enemies", "boss-flagged records", "rObjSet", len(boss), 0, "missing", "code", cls_list(boss))
        fam = collections.defaultdict(list)
        for r in om:
            n = r["cls"]
            f = n[:5] + "xx" if n.startswith("uOm") and len(n) >= 7 and n[3:5].isdigit() else n
            fam[f].append(r)
        for f in sorted(fam):
            row(s, "objects", "objects %s: %s" % (f, OM_FAMILY.get(f, "other")), "rObjSet", len(fam[f]), 0, "missing", "data+code", cls_list(fam[f]))
        row(s, "pickups", "weapon / item pickups (Wp)", "rObjSet", len(wp), 0, "missing", "data", cls_list(wp))
        groups = collections.Counter(r["group"] for r in recs)
        row(s, "spawn", "ObjSet groups used (group 0 = at start?)", "rObjSet", len(groups), 0, "missing", "data",
            "group0 %d recs, triggered groups %d" % (groups.get(0, 0), len([g for g in groups if g])))
        az = placed[s]["areaset"]
        row(s, "spawn", "spawn trigger zones (AreaSet)", "rAreaSetLayout", len(az), 0, "missing", "data")
        # --- triggers (stage arc)
        bits = collections.Counter()
        for z in d["areahit"]:
            for b, nm in BITS:
                if z["success"] & b:
                    bits[nm] += 1
        row(s, "triggers", "AreaHit zones (all)", "rAreaHitLayout", len(d["areahit"]), 0, "missing", "data+code",
            ", ".join("%s %d" % kv for kv in bits.most_common()))
        for b, nm in BITS:
            if bits[nm]:
                stat = "partial" if nm == "filter" else "missing"
                work = {"message": "code", "area_jump": "data", "stage_change": "code", "event": "code", "puppet_demo": "code",
                        "item": "data", "flag": "code", "obj_set": "data", "filter": "data", "continue": "code"}[nm]
                row(s, "triggers", "AreaHit %s" % nm, "rAreaHitLayout", bits[nm], 1 if nm == "filter" else 0, stat, work,
                    "start zone's filter frame only" if nm == "filter" else "")
        ev = sorted({z.get("success_event_no") for z in d["areahit"] if z["success"] & 8})
        if ev:
            row(s, "cutscenes", "event (cutscene) numbers triggered in-stage", "rAreaHitLayout", len(ev), 0, "missing", "code", " ".join(map(str, ev)))
        # --- environment zones
        wz = sum(1 for z in d["scenebox"] if z.get("success_weather_type_generator") or z.get("success_weather_type_scroll"))
        row(s, "environment", "SceneBox zones (fog / weather / particle colour)", "rSceneBoxLayout", len(d["scenebox"]), 1 if c["env"] else 0,
            "partial" if c["env"] else "missing", "data", "%d with weather; we apply the start zone only" % wz)
        # --- lights / scheduler objects
        objc, anim_models, scr_models = collections.Counter(), 0, 0
        events = []
        for nm, objs in d["schedulers"].items():
            if nm.lower().startswith("event\\") or any(o[0] == "uActorModel" for o in objs):
                events.append((nm, len(objs), sum(1 for o in objs if o[0] == "uActorModel")))
                continue
            for cl, on, an in objs:
                objc[cl] += 1
                if cl == "uModel":
                    scr_models += 1
                    anim_models += an
        row(s, "lights", "point lights", "uPointLight", objc["uPointLight"], c["point_lights"],
            "carried" if objc["uPointLight"] and c["point_lights"] >= objc["uPointLight"] else ("partial" if c["point_lights"] else ("n/a" if not objc["uPointLight"] else "missing")), "data")
        for cl, what in (("uSpotLight", "spot lights"), ("uCapsuleShadowLight", "shadow-caster lights (capsule)"),
                         ("uCuboidShadowLight", "shadow-caster lights (cuboid)"), ("uPointShadowLight", "shadow-caster lights (point)")):
            if objc[cl]:
                row(s, "lights", what, cl, objc[cl], 0, "missing", "data")
        if objc["uMirror"]:
            row(s, "scenery", "mirror / reflection planes", "uMirror", objc["uMirror"], 0, "missing", "data+dll")
        if events:
            row(s, "cutscenes", "in-stage event schedulers (real-time cutscene in the stage archive)", "rScheduler", len(events), 0, "missing", "code",
                "; ".join("%s (%d objects, %d actors)" % e for e in events))
        known = ("uPointLight", "uSpotLight", "uCapsuleShadowLight", "uCuboidShadowLight", "uPointShadowLight", "uMirror",
                 "uModel", "uModelSky", "uHemiSphereLight", "uInfiniteLight", "uShadow")
        other_objs = {k: v for k, v in objc.items() if k not in known}
        if other_objs:
            row(s, "scheduler", "other stage-scheduler objects", "rScheduler", sum(other_objs.values()), 0, "missing", "data",
                "; ".join("%s x%d" % kv for kv in sorted(other_objs.items())))
        row(s, "animated scenery", "scr uModel objects with animated tracks", "rScheduler", anim_models, 0,
            "missing" if anim_models else "n/a", "data", "%d scr uModel objects, placed static" % scr_models)
        # --- effects
        row(s, "effects", "scenery effect sets placed by ScrList (type 4)", "rEffectSetDataList", st[4], 0, "missing", "data",
            " ".join(sorted({n.split("\\")[-1] for n in names[4]})))
        row(s, "effects", "effect core / shared sets (type 3)", "rEffectSetDataList", st[3], 0, "missing", "data", " ".join(names[3]))
        row(s, "effects", "effect resources in stage archive", "rEffect*", sum(d["effects"].values()), 0, "missing", "data",
            ", ".join("%s %d" % kv for kv in sorted(d["effects"].items())))
        # --- sound
        snd = names[9]
        amb = [n for n in snd if "SEQ_BGS" in n.upper() or n.upper().startswith("EF")]
        mat = [n for n in snd if n.upper().startswith("MT")]
        bgm = [n for n in snd if n.upper().startswith("BGM")]
        rev = [n for n in snd if n.upper().startswith("REV")]
        row(s, "sound", "ambience sequences / emitters", "rSoundSeq / rSoundPackage", len(amb), 0, "missing", "data+code", " ".join(amb))
        row(s, "sound", "surface (footstep / impact) material banks", "rSoundPackage", len(mat), 0, "missing", "data", " ".join(mat))
        row(s, "sound", "music", "rSoundStreamRequest", len(bgm), 0, "missing", "data+code", " ".join(bgm))
        row(s, "sound", "reverb", "rReverb", len(rev), 0, "missing", "data", " ".join(rev))
        # --- misc
        row(s, "hud", "PDA / radar map (ScrList 11)", "rTexture", st[11], 0, "missing", "data+dll", " ".join(names[11]))
        row(s, "ai", "enemy route nodes", "rRouteNode", d["route_nodes"], 0, "missing", "data", d.get("route_file", ""))
        row(s, "ai", "partner nav mesh (generated from collision)", "-", 1, 1 if c["nav"] else 0, "carried" if c["nav"] else "missing", "data")
        row(s, "mission", "mission flow (cStage<area> code + AreaHit / AreaSet + pack game schedulers)", "code", 1, 0, "missing", "code",
            "cStage%03x" % (int(s[1:], 16) & 0xFF0))
        if st[10]:
            row(s, "environment", "ScrList type 10 (an RGBA colour; role unknown)", "rScrList", st[10], 0, "missing", "?",
                " ".join(str(e[2:]) for e in d["scrlist"] if e[0] == 10))
        extra = sorted(set(st) - {1, 2, 3, 4, 5, 6, 9, 10, 11})
        if extra:
            row(s, "scrlist", "other ScrList types", "rScrList", sum(st[t] for t in extra), 0, "missing", "?", " ".join("type%d x%d" % (t, st[t]) for t in extra))
    with open(os.path.join(a.out, "missing_by_stage.csv"), "w", newline="", encoding="utf-8") as f:
        w = csv.DictWriter(f, fieldnames=list(rows[0].keys()))
        w.writeheader()
        w.writerows(rows)
    inv = {s: dict(mission=per[s]["mission"], packs=per[s]["packs"], scrlist=per[s]["scrlist"], areahit=per[s]["areahit"],
                   records=placed[s]["records"], areaset=placed[s]["areaset"], carried=per[s]["carried"],
                   scheduler_objects={k: v for k, v in per[s]["schedulers"].items()}) for s in per}
    json.dump(dict(stages=inv, unplaced={"%s/%s" % k: v for k, v in unplaced.items()},
                   pack_schedulers={p: v["schedulers"] for p, v in pcache.items()}),
              open(os.path.join(a.out, "inventory.json"), "w", encoding="utf-8"), indent=0)
    print("rows", len(rows), "unplaced", dict(unplaced))


if __name__ == "__main__":
    main()
