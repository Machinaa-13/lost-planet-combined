"""LP1 enemy / object placement (rObjSet 'OSF' v0x20060626) -> LP2 (OSF v0x20090728), per LP1 stage (Thermal, job 07).

python lp1_osf.py [stage ...] [--out <game>\\nativePC\\lpc] [--dry] [--no-arc] [--keep-lp1-only]

Per stage it writes (all new files under game\\LP2\\nativePC\\lpc\\<stage>\\, nothing of Capcom's is touched):
  ObjSet_lp1.osf        LP2 rObjSet: the LP1 records placed in this stage whose unit class LP2 can load
  AreaSet_lp1.asl       LP2 rAreaSetLayout: LP1's spawn zones of this stage (rAreaSetLayout + the obj-set zones of
                        its rAreaHitLayout), built on aArea_1_08's own AreaSet as the template
  lp1_units.arc         ARC v8 with LP2's OWN resources for those units: every entry of
                        Steam LP2 nativePC\\arcLp2Xml\\autoArc\\<unit class>.arc (read in place, never written) plus
                        1-08's event_lp2\\arcList\\aArea_1_08 (the ScrList mType 39 entry it replaces)
  objset_manifest.json  for Permafrost's build_stage.py (schema in its objset_manifest()): which ScrList rows to
                        add / replace, plus a report (kept, skipped and why, groups, resources)
Self-check: every OSF is parsed back with tools\\osf\\osf.py and rebuilt byte for byte; the ASL round-trips through xfs8.

What LP1's OSF is (decoded for this job; see notes\\lp1-enemies.md):
  header 0x30 like LP2's (u16 counts Hm/Vs/Ak/Om/Wp, u16 poolWords, u16 unitCount), records Hm 0xA0, Vs 0xB0,
  Ak/Om/Wp 0x90, then the group table and the unit list. A record is LP2's in a shorter form:
    +00 kind  +04 group  +08 controlStatus  +0C ctrl enable, ctrl kind  +10 think (explicit ID, same IDs as LP2)
    +14 boss  +18 unit enable, class (3 bytes)  +1C variant  +20 pos (vec4, w = garbage)  +30 angle (deg, vec4)
    +40 userData[16] (same meaning as LP2's: uOm7100 [1000,..], uOm860f [50,..], uAk0D [0,8,8,..])  +80 id (slot)
    +84..8F unused (stale editor memory)
    Hm +90: rightArm, leftArm, reserve (5 bytes each), crossNo  = LP2 Hm +120..12F exactly
    Vs +90: rightArm, leftArm, rightShoulder, leftShoulder, +A4 riderParam (index into the file's Hm list: the
            pilot template, an Hm at the origin in group 98/99), +A8.. unused  = LP2 Vs +120..13B (akRider = -1)
  No parent / outline / scale / userPos in LP1: written as LP2's neutral values (off, 1,1,1, zero).

How LP2 loads unit resources (LP2DX11 0x007D4420, called for aAreaEpisodeBase from 0x007D50D0):
  a hard-coded per-area table at 0x01730FE0 (ep, ch -> list of names) is walked and each name is loaded as
  arcLp2Xml\\autoArc\\<name>.arc, except the 55 classes of the global list at 0x017315B8 (uOm7100, uWp41/43/44,
  uOm860e, uOm8639, uWp08 ...: their resources are always resident, from arcXmlTmpPC\\aPowerOn). The OSF unit list
  is NOT used for loading. So a borrowed 1-08 only has 1-08's units; we load ours through ScrList mType 39
  (handler 0x0087E290 case 0x27: getResource(rArchive, path, 1), held by the area until it unloads).
"""
import argparse, collections, copy, hashlib, json, os, struct, sys
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import lpcio
import mtlib, qa_inventory
sys.path.insert(0, os.path.join(mtlib.ROOT, "tools", "osf"))
sys.path.insert(0, os.path.join(mtlib.ROOT, "tools", "xfs"))
import osf, xfs8

SRC1 = os.path.join(mtlib.ROOT, "source-files", "LP1")
SRC2 = os.path.join(mtlib.ROOT, "source-files", "LP2")
STEAM2 = r"D:\Steam\steamapps\common\Lost Planet 2\nativePC"          # read only
EXE2 = os.path.join(SRC2, "LP2DX11.exe.unpacked.exe")
GAME_LPC = os.path.join(mtlib.ROOT, "game", "LP2", "nativePC", "lpc")
CACHE = os.path.join(mtlib.WORK, "scratch", "thermal", "osf_cache")
KINDS = osf.KINDS
B = chr(92)
LP1_RSIZE = {"Hm": 0xA0, "Vs": 0xB0, "Ak": 0x90, "Om": 0x90, "Wp": 0x90}
AREA = "aArea_1_08"
# global (always resident) unit classes that LP2 itself never places anywhere: no resources to be had
# Kin2 2026-11-07: uAk31 removed. It is LP1's invisible Akrid spawner (s102 groups 2 / 3 release uAk89: userData[6] =
# 0x0389000n = kind 3 / class 0x89 / variant n, counts from userData[4] = total * 100 + alive at once). LP2 has the class
# (0x00A859A0, spawn 0x00A85D80) and its think cThinkEmAk31, and it is in LP2's global list: nothing to load.
NO_RESOURCES = set()   # lower case
# Unit classes LP2 has (with resources) but that must not be placed as they are, mapped to LP2's own equivalent.
# uWp05 (LP1 shotgun): as a pickup the area never finishes loading (tested in game on s104, 2026-10-31: 5 records
# alone hang it, with or without lp1_units.arc). LP2 never places uWp05 anywhere; all its resources are present
# and held (see notes\lp1-enemies.md section 10). LP2's shotgun uWp31 is global (always resident), placed 241x as a
# pickup in LP2's own sets, and its effect provider carries LP1's wp05 muzzle effect: it is LP2's version of it.
REMAP = {"uWp05": "uWp31"}
# LP1 hand-weapon PICKUPS (Wp records only; Armory, 2026-11-02). LP2's Wp spawner (0x00F82BD0) rewrites old model
# numbers 1..0xF in place to its uWp10..uWp14 classes (1/9->10, 2/7->12, 3/6->14, 4/0xE->13, 5/0xD/0xF->11). Those are
# not resident (only areas that list them load their autoArc), so in a borrowed 1-08 the pickup never appears
# (uWp11 even hangs the load: that was the uWp05 hang). LP2's resident hand weapons uWp30..uWp34 are the same guns
# (model wp30\wp10, wp31\wp11, wp32\wp12, wp33\wp13, wp34\wp14, same sounds). Weapons that Hm/VS HOLD are not
# remapped here: LP2's Hm spawner (0x00F81980) already maps held 1/3->uWp30, 2/6->uWp32, 4->uWp33, 5->uWp31.
# LP1 names from LP1's HM_WP debug list: 01 Machine Gun, 02 Rifle, 03 Energy Gun, 04 Rocket Launcher, 05 Shotgun,
# 06 Plasma Gun. See notes\engine\weapons.md "LP1 weapons in LP2".
PICKUP_REMAP = {"uWp01": "uWp30",   # Machine Gun -> LP2 machine gun: same weapon
                "uWp02": "uWp32",   # Rifle -> LP2 rifle: same weapon
                # uWp03 Energy Gun: NOT remapped any more (Wp03 2026-12-02). LP2's exe still has Capcom's own port of
                # LP1's energy gun (class uWp03 + homing shell uShell04; autoArc uWp03.arc: model, collision,
                # vibration, effect provider). LP2's spawnWp remap 3 -> 0x14 is patched out by lp1\lp1_wp03.cpp.
                # --energy-gun-standin puts the old stand-in (LP2's plasma gun) back.
                "uWp04": "uWp33",   # Rocket Launcher -> LP2 rocket launcher: same weapon
                "uWp06": "uWp32"}   # Plasma Gun -> LP2 plasma gun = uWp32 variant 2 (EnemyGuns 2026-12-24; uWp34 is LP2's Shield)
PLASMA_VARIANT = 2                  # unit.kind of those pickups; lp1_match.cpp PlasmaGun does the same at the spawn
REMAP_USERDATA_ZERO = {"uWp30", "uWp31", "uWp32", "uWp33", "uWp34"}   # LP2's own pickups of these use userData 0
ENERGY_GUN_STANDIN = {"uWp03": "uWp32"}   # --energy-gun-standin: LP2's plasma gun (variant 2), as before Wp03 2026-12-02
ENERGY_STANDIN = False


# ------------------------------------------------------------------ LP1 OSF
def read_lp1_osf(d):
    if d[:4] != b"OSF\0" or struct.unpack_from("<I", d, 4)[0] != 0x20060626:
        raise ValueError("not an LP1 OSF")
    counts = struct.unpack_from("<5H", d, 8)
    o, out = 0x30, {k: [] for k in KINDS}
    for ki, k in enumerate(KINDS):
        for i in range(counts[ki]):
            r = d[o:o + LP1_RSIZE[k]]
            o += LP1_RSIZE[k]
            if struct.unpack_from("<I", r, 0)[0] != ki:
                raise ValueError("%s[%d]: kind field %d" % (k, i, struct.unpack_from("<I", r, 0)[0]))
            rec = dict(kind=k, index=i, raw=r,
                       group=struct.unpack_from("<i", r, 4)[0],
                       controlStatus=struct.unpack_from("<I", r, 8)[0],
                       ctrl_enable=r[0x0C], ctrl=r[0x0D],
                       think=struct.unpack_from("<I", r, 0x10)[0],
                       boss=r[0x14],
                       unit_enable=r[0x18], cls=(r[0x19] << 24) | (r[0x1A] << 16) | (r[0x1B] << 8), variant=r[0x1C],
                       pos=list(struct.unpack_from("<3f", r, 0x20)), angle=list(struct.unpack_from("<3f", r, 0x30)),
                       userData=list(struct.unpack_from("<16I", r, 0x40)),
                       id=struct.unpack_from("<I", r, 0x80)[0])
            if k in ("Hm", "Vs"):
                n = 3 if k == "Hm" else 4
                rec["arms"] = [(r[0x90 + 5 * j], (r[0x91 + 5 * j] << 24) | (r[0x92 + 5 * j] << 16) | (r[0x93 + 5 * j] << 8),
                                r[0x94 + 5 * j]) for j in range(n)]
                if k == "Hm":
                    rec["crossNo"] = r[0x9F]
                else:
                    rec["riderParam"] = struct.unpack_from("<i", r, 0xA4)[0]
            out[k].append(rec)
    return out


def name_of(cid):
    n = qa_inventory.class_names().get(cid)
    if n is None:
        n = osf._ID2NAME.get(cid, "0x%08X" % cid)     # LP2-only classes (remap targets such as uWp31)
    return n


# ------------------------------------------------------------------ what LP2 can load
_avail = None


def lp2_availability():
    """{class name lower: ('autoArc', path) | ('global', None)} for unit classes LP2 can load, from the Steam LP2
    install (autoArc folder listing) and the exe's global list at 0x017315B8."""
    global _avail
    if _avail is not None:
        return _avail
    _avail = {}
    pe = mtlib.PE(EXE2)
    glob_list = {pe.cstr(pe.u32(0x017315B8 + 4 * i)).lower() for i in range(0xDC // 4)}
    d = os.path.join(STEAM2, "arcLp2Xml", "autoArc")
    for f in os.listdir(d):
        n = f[:-4].lower()
        if not (n.startswith("u") and f.lower().endswith(".arc")) or n in NO_RESOURCES:
            continue
        p = os.path.join(d, f)
        if os.path.getsize(p) > 8:
            _avail[n] = ("autoArc", p)
        elif n in glob_list:            # empty placeholder archive: resources are global (aPowerOn)
            _avail[n] = ("global", None)
    for n in glob_list - NO_RESOURCES:
        _avail.setdefault(n, ("global", None))
    return _avail


_defaults = None


def lp2_defaults():
    """Most common (think, ctrl) per unit class in LP2's own 243 campaign OSFs (source-files/LP2), as class ID ->
    dict(think, ctrl). Used only when LP1's think ID doesn't exist in LP2."""
    global _defaults
    if _defaults is None:
        import glob
        cnt = collections.defaultdict(collections.Counter)
        for f in glob.glob(os.path.join(SRC2, "**", "*.711BD05E"), recursive=True):
            p = osf.parse(open(f, "rb").read())
            for k in KINDS:
                for r in p["sets"][k]:
                    c = r.get("control", {})
                    if c.get("enable"):
                        cnt[osf.id_from_json(r["unit"]["class"])][(osf.id_from_json(c["think"]), c["ctrl"])] += 1
        _defaults = {}
        for cid, c in cnt.items():
            (th, ctrl), n = c.most_common(1)[0]
            _defaults[cid] = dict(think=th, ctrl=(osf.id_from_json(ctrl) >> 16) & 0xFF if not isinstance(ctrl, int) else ctrl)
    return _defaults


def lp2_known(cid):
    """Class ID exists in LP2's exe (explicit-ID table used by osf.py)."""
    return cid in osf._ID2NAME


def area_table_units(area_ep=1, area_ch=8):
    """LP2's own preload list for an area (exe table 0x01730FE0), for the report."""
    pe = mtlib.PE(EXE2)
    va = 0x01730FE0
    while pe.u32(va):
        ep, ch = pe.raw(va + 4, 2)
        if (ep, ch) == (area_ep, area_ch):
            q, out = pe.u32(va), []
            while pe.u32(q):
                out.append(pe.cstr(pe.u32(q)))
                q += 8
            return out
        va += 8
    return []


# ------------------------------------------------------------------ stage assignment
def footprints(stages):
    os.makedirs(CACHE, exist_ok=True)
    out = {}
    for s in stages:
        cp = os.path.join(CACHE, "fp_%s.json" % s)
        inv = os.path.join(mtlib.WORK, "scratch", "thermal", "inv_cache", s + ".json")
        f = qa_inventory.Footprint.__new__(qa_inventory.Footprint)
        f.cell = 400.0
        if os.path.exists(inv):
            cells = json.load(open(inv, encoding="utf-8"))["footprint"]
        elif os.path.exists(cp):
            cells = json.load(open(cp, encoding="utf-8"))
        else:
            fp = qa_inventory.Footprint(mtlib.Arc(os.path.join(SRC1, s + ".arc")))
            cells = {"%d,%d" % k: v for k, v in fp.cells.items()}
            json.dump(cells, open(cp, "w", encoding="utf-8"))
        f.cells = {tuple(int(x) for x in k.split(",")): tuple(v) for k, v in cells.items()}
        out[s] = f
    return out


def pack_stages(pack):
    return [s for s, _ in qa_inventory.stage_list() if qa_inventory.pack_names(s)[0] == pack]


def is_template(rec):
    """LP1 pilot templates: Hm at the origin, referenced by VS riderParam. Usually in a group no zone uses (98/99),
    but s223's (uHm41, id 15) is in group 0, so the group is not checked (Drift 2026-11-02); lp2_record moves
    templates to group 127 so they never spawn on their own."""
    return rec["kind"] == "Hm" and rec["pos"] == [0.0, 0.0, 0.0]


_CTRL_NPC = None


def npc_without_think(rec):
    """LP1 friendly NPCs (ctrl uCtrlNpc) whose think LP2 doesn't have (s223's 13 uHm41, Wayne's squad: think
    0x19014100) and LP2 has no default for. With the controller off they crash LP2 at spawn
    (uTeamAI::vfunc_15+0x1C6, null read; Drift 2026-11-02, LP2i), so they are skipped."""
    global _CTRL_NPC
    if _CTRL_NPC is None:
        _CTRL_NPC = (osf.id_from_json("uCtrlNpc") >> 16) & 0xFF
    if rec["kind"] != "Hm" or rec["ctrl"] != _CTRL_NPC or not rec["think"] or lp2_known(rec["think"]):
        return False
    d = lp2_defaults().get(rec["cls"])
    return not (d and d["think"])


def assign(stage, items, posf, fps, slack=3000.0, overlap=False):
    """Items whose position falls in `stage`'s collision footprint (best of the pack's stages).

    overlap=True (Fence 2026-11-07): also every item inside this stage's footprint (score 0) when another stage of the
    pack covers the same place. LP1 places a mission pack's whole ObjSet and runs all of its AreaSet zones whatever
    stage is loaded; the stages of a pack share coordinates and overlap a lot (m20_s100: 15 Hm in both s102 and s106).
    Picking one stage per item (ties went to the pack's first stage) left s106's bridge zones (groups 21 / 32) in s102
    and s123's boss wake zone (group 20) in s124 only. An item can now be in several stages' files; only one stage is
    loaded at a time, and LP1's zone flag gates keep a group from waking twice in one play."""
    mine = []
    for it in items:
        p = posf(it)
        sc = {s: f.score(p) for s, f in fps.items()}
        best = min(sc, key=sc.get)
        if overlap and best != stage and sc.get(stage, 1e9) <= 0:
            mine.append(it)
        elif best == stage and (len(fps) == 1 or sc[best] <= slack):
            mine.append(it)
        elif best == stage:
            it["_far"] = round(sc[best])
            mine.append(it)
    return mine


# ------------------------------------------------------------------ LP2 records
def lp2_record(rec, rider_index=None, avail=None, log=None):
    k = rec["kind"]
    g = rec["group"]
    if not 0 <= g < 128:          # LP1 has 255 (and other values) on a few records; LP2 allows 0..127
        log.append("%s[%d] %s: group %d -> 127 (never triggered)" % (k, rec["index"], name_of(rec["cls"]), g))
        g = 127
    elif is_template(rec) and g < 90:   # a pilot template must never spawn on its own (s223's is in group 0)
        log.append("%s[%d] %s: pilot template group %d -> 127" % (k, rec["index"], name_of(rec["cls"]), g))
        g = 127
    r = {
        "group": g,
        "controlStatus": rec["controlStatus"],
        "control": {"enable": rec["ctrl_enable"], "ctrl": rec["ctrl"], "think": rec["think"], "boss": rec["boss"]},
        "unit": {"enable": rec["unit_enable"], "class": rec["cls"], "kind": rec["variant"]},
        "parent": {"enable": 0, "objSetId": 0, "setNo": 0, "jntNo": -1},
        "outline": {"enable": 0, "setType": 0, "setCkNum": 0, "clrType": 0, "clrCkNum": 0},
        "position": [float(x) for x in rec["pos"]],
        "angle": [float(x) for x in rec["angle"]],
        "scale": [1.0, 1.0, 1.0],
        "setSplit": 0, "setPS3": 0,
        "userData": rec["userData"],
        "userPos": [[0.0, 0.0, 0.0]] * 5,
        "id": rec["id"],
    }
    if not lp2_known(rec["think"]) and rec["think"]:
        d = lp2_defaults().get(rec["cls"])
        if d and d["think"]:
            log.append("%s[%d] %s: think 0x%08X unknown to LP2 -> LP2's own %s" % (
                k, rec["index"], name_of(rec["cls"]), rec["think"], name_of(d["think"])))
            r["control"].update(think=d["think"], ctrl=d["ctrl"], enable=1)
        else:
            log.append("%s[%d] %s: think 0x%08X unknown to LP2 -> controller off" % (k, rec["index"], name_of(rec["cls"]), rec["think"]))
            r["control"].update(enable=0, think=0)
    if k in ("Hm", "Vs"):
        names = ["rightArm", "leftArm", "reserve"] if k == "Hm" else ["rightArm", "leftArm", "rightShoulder", "leftShoulder"]
        for nm, (en, cid, kind) in zip(names, rec["arms"]):
            if en and cid and avail is not None and name_of(cid).lower() not in avail:
                log.append("%s[%d] %s: %s %s has no LP2 resources -> disabled" % (k, rec["index"], name_of(rec["cls"]), nm, name_of(cid)))
                en = 0
            r[nm] = {"enable": en, "class": cid, "kind": kind}
        if k == "Hm":
            r["crossNo"] = rec["crossNo"]
        else:
            r["riderParam"] = -1 if rider_index is None else rider_index
            r["akRiderParam"] = 0xFFFFFFFF
    return r


def arm_classes(rec):
    return [cid for en, cid, kind in rec.get("arms", []) if cid]


# ------------------------------------------------------------------ LP2 meaning of shared fields (job 07 follow-up)
_lp2_kinds = None


def lp2_kinds():
    """unit.kind values LP2's own 243 OSFs use per unit class (class ID -> Counter)."""
    global _lp2_kinds
    if _lp2_kinds is None:
        import glob
        _lp2_kinds = collections.defaultdict(collections.Counter)
        for f in glob.glob(os.path.join(SRC2, "**", "*.711BD05E"), recursive=True):
            p = osf.parse(open(f, "rb").read())
            for k in KINDS:
                for r in p["sets"][k]:
                    _lp2_kinds[osf.id_from_json(r["unit"]["class"])][r["unit"]["kind"]] += 1
    return _lp2_kinds


def lp1_continue_points(stage):
    """LP1 respawn points of a stage: AreaHit CONTINUE POS (bit 0x200) and the start position."""
    arc = mtlib.Arc(os.path.join(SRC1, stage + ".arc"))
    pts = []
    for z in lp1_zones(arc, "rAreaHitLayout"):
        if z["SUCCESS"] & 0x200 and any(z.get("CONTINUE POS  ", [0, 0, 0])[:3]):
            pts.append([float(x) for x in z["CONTINUE POS  "][:3]])
    for e in arc.entries:
        if e.type == mtlib.lp1_type_id("rScrList"):
            for r in xfs8.XFS(e.data).root["mpArray"]:
                if r and r.get("mType") == 5:
                    pts.append([float(r["mPara1"]), float(r["mPara2"]), float(r["mPara3"])])
    return pts


_ground = {}


def ground_grid(stage, cell=500.0):
    """Up-facing LP1 collision faces of a stage in a 2D grid (for burial checks)."""
    if stage not in _ground:
        import qa_render
        g = collections.defaultdict(list)
        for t in qa_render.floor_tris(stage, 1):
            xs = [q[0] for q in t]; zs = [q[2] for q in t]
            for gx in range(int(min(xs) // cell), int(max(xs) // cell) + 1):
                for gz in range(int(min(zs) // cell), int(max(zs) // cell) + 1):
                    g[(gx, gz)].append(t)
        _ground[stage] = (cell, g)
    return _ground[stage]


def surfaces_at(stage, x, z):
    cell, g = ground_grid(stage)
    out = []
    for A, B, C in g.get((int(x // cell), int(z // cell)), []):
        d = (B[2] - C[2]) * (A[0] - C[0]) + (C[0] - B[0]) * (A[2] - C[2])
        if abs(d) < 1e-9:
            continue
        l1 = ((B[2] - C[2]) * (x - C[0]) + (C[0] - B[0]) * (z - C[2])) / d
        l2 = ((C[2] - A[2]) * (x - C[0]) + (A[0] - C[0]) * (z - C[2])) / d
        l3 = 1 - l1 - l2
        if min(l1, l2, l3) < -1e-4:
            continue
        out.append(l1 * A[1] + l2 * B[1] + l3 * C[1])
    return out


# Lift rule (job 07 follow-up 3): LP1 places many props 0.3-2.5 m *below* the walkable surface (uOm8607 cars: median
# 94 cm, 35 of 50; uOm860c 71 cm; uOm863a 94 cm; uOm8649 67 cm ...). In LP2 they then show only their roof frames
# through the snow (Chris, s104, 2026-11-01). Placements with nothing to stand on within 50 cm below and a walkable
# surface 30-250 cm above are lifted onto that surface (tilt kept). Om, Vs and Wp records only.
LIFT_MIN, LIFT_MAX, REST_TOL = 30.0, 250.0, 50.0
# --lift (job 07 follow-up 4): 'interactive' (default) lifts only what the player must reach: weapon pickups (Wp),
# VS and data posts (uOm7100). Props and wrecks stay where LP1 put them (half-buried cars are probably LP1's intended
# look). 'all' = every Om/Vs/Wp record (the follow-up 3 behaviour); 'none' = no lifting.
LIFT_MODE = "interactive"
LIFT_INTERACTIVE_OM = {"uOm7100"}
OSF_ONLY = False
SNOW_SINK = True   # SnowCover 2026-11-28: objects in a lowered drift go down with it (lp2_fixups; --no-snow-sink)
SNOW_SINK_CLASSES = {"uOm7003", "uVsE3"}   # target marks (static); measured against LP1 on s104. Paint1 2026-12-22: uVsE3 =
#   the VS wrecks (36 / 40 cm: LP1 keeps them at the record, 33 cm deep in its drift; ours stood on top, engine pod out)
CAR_SETTLE = True   # SnowCover2 2026-11-28: wrecks settle onto the walk surface like LP1's Havok bodies (--no-car-settle)
CAR_SETTLE_CLASSES = {"uOm8613", "uOm8602", "uOm8614", "uOm8615", "uOm8644"}
# Fence 2026-11-07: records / AreaSet zones go to every stage of the pack whose footprint contains them (assign(),
# overlap=True); --no-pack-overlap = the old one-stage-per-item assignment
PACK_OVERLAP = True
# Kin2 2026-11-07: an Akrid spawn group's records stay in one stage's file (the stage holding most of them);
# --no-group-whole
GROUP_WHOLE = True
# Squad7 2026-12-24: empty zone groups take their records from the pack's neighbour stages (convert_stage); --no-zone-groups
ZONE_GROUPS = True
ZONE_GROUP_SLACK = 1200.0   # cm outside the footprint (3 cells of 4 m)
# --dig-piles (Cache, 2026-11-02): LP1's buried pickups become LP2 dig piles again. Both games read userData[3] as
# mItemDigCnt (LP2 uWeapon::vfunc_05 0x00C83A00 / uVitalSuit::vfunc_05 0x00B3D3E0; LP1 0x00842D80 / 0x007BC880, the
# same code): non-zero = the item starts buried and a snow mound uOm81XX (class 6/0x81, variant from userData[2]:
# 0 uOm8100, 1 uOm8103, 2 uOm8104; VS only with controlStatus 0) is spawned on it with life = [3] (number of digs).
# Weapon only: [4] lowers the mound (cm), [5] its y scale (x0.1, 0 = 1.0), [7] keeps it hidden until a flag.
# 'on' (default): Wp and Vs records keep LP1's [3] (and a valid [2]); 'weapons': only Wp; 'off': cleared (Drift's
# behaviour: everything lies on the ground). notes\lp1-enemies.md "Dig piles (Cache, 2026-11-02)".
DIG_PILES = "on"


def dig_kinds():
    return {"on": ("Wp", "Vs"), "weapons": ("Wp",), "off": ()}[DIG_PILES]


def lift_candidate(kind, cls_name):
    if LIFT_MODE == "none":
        return False
    if LIFT_MODE == "all":
        return True
    return kind in ("Wp", "Vs") or cls_name in LIFT_INTERACTIVE_OM
_bbox = None


def lp1_model_bboxes():
    """LP1 object / VS / weapon model bounding boxes by model name (from the mission packs), cached. Models that
    reach more than 30 cm below their origin (hanging signs, lying poles: uOm8601, 862e, 863c ...) are not lifted."""
    global _bbox
    if _bbox is None:
        import glob, lp1_geo
        cp = os.path.join(CACHE, "lp1_model_bbox.json")
        if os.path.exists(cp):
            _bbox = json.load(open(cp, encoding="utf-8"))
        else:
            _bbox = {}
            for f in sorted(glob.glob(os.path.join(SRC1, "m*.arc"))):
                for e in mtlib.Arc(f).entries:
                    if e.type == mtlib.lp1_type_id("rModel") and e.name.lower().startswith(("model" + B + "om", "model" + B + "vs", "model" + B + "wp")):
                        n = e.name.lower().split(B)[-1]
                        if n not in _bbox:
                            try:
                                _bbox[n] = [round(v) for v in lp1_geo.Lp1Model(e.data).bbox]
                            except Exception:
                                pass
            os.makedirs(CACHE, exist_ok=True)
            json.dump(_bbox, open(cp, "w", encoding="utf-8"))
    return _bbox


# Squad7 2026-12-23 (job "routemarks"): the soldier / pirate classes on uHm40 keep LP1's unit.kind. It is no look: LP2's
# cThinkEmHm40 reads it exactly as LP1's cThinkEmHm43 / 42 / 40 do (unit +0x1C, LP1 +0xB88): start vfunc_134 0x0096C3C0
# (0x10 act (0, 4), 0x20 / 0x30 / 0x40 / 0x70 think scripts 0x01785370 / 0x01785458 / 0x017854D0 / 0x017854F8; 0x30's
# is LP1's 0x00C83198 byte for byte), 0x50 act 0xD, 0x60 act (2, 0xC9), else the default; idle
# vfunc_135 / 136 / 137 (3 / 4: the stand-still idles, no 0x7200 patrol), think mode vfunc_05 0x0096BED0 (< 0x10 0x86,
# else 0x81), uHm40::vfunc_52 (9 asleep). Before, uHm43's 0x3 / 0x4 / 0x10 / 0x20 / 0x30 / 0x40 became LP2's common 5
# (default start, patrol idle) and uHm40 / uHm42's >= 0x10 lost their high nibble: no pirate or soldier ran its LP1
# start (0x30 = the run to the route node marked 0x200000, lp1_routenodes.py). LP1 kinds seen: 0, 3, 4, 5, 0x10..0x50.
HM40_KINDS_KEPT = {"uHm40", "uHm42", "uHm43"}


def lp2_fixups(stage, j, log):
    """Fields whose meaning differs between LP1 and LP2 although the class name is the same.
      userData[15]: LP2 reads it as 'appear later' for data posts (uOm7100::vfunc_52 0x00CFFF50: mUserWork_15 != 0
        -> button action asleep, model scaled down to a small canister until a script raises it) and leaves it 0
        on every other record of its 243 sets. LP1 uses it for other things (7 on 73 of its 79 posts; 1/2/4/8 on
        uOm7003; 3..12 on Akrid and VS). Cleared everywhere.
      uOm7100 (data post): userData[1] post number, [2] respawn index (mRespornIdx, indexes the respawn table via
        0x007E2130), [7] = [2] in LP2's sets; numbered 0..n-1 per stage (LP1 has e.g. 34 there). userPos[0] =
        where players respawn after taking the post: the nearest LP1 continue point (AreaHit 0x200) or start.
      unit.kind: uHm40 / 42 / 43 keep LP1's (HM40_KINDS_KEPT, their start / idle). Others: kept when LP2 uses that
        kind for the class; else LP2's most common kind for the class. Classes LP2
        never places keep LP1's kind (no LP2 reference), except Hm kinds >= 16 (LP1 bit flags) -> kind & 0x0F."""
    out = collections.Counter()
    kinds = lp2_kinds()
    posts = j["sets"]["Om"]
    pts = None
    pi = 0
    for k in KINDS:
        for r in j["sets"][k]:
            cid = osf.id_from_json(r["unit"]["class"])
            name = name_of(cid)
            if r["userData"][15]:
                # Match 2026-11-07: LP1's userData[15] on non-post records is its difficulty mask (LP1 spawn test
                # 0x009AB110: bit 1 << level, 0 Easy .. 3 Extreme; 0 = every level). LP2 reads the field on data posts,
                # so it stays cleared there, and the mask moves to the record's spare byte +0xB4 (_padB4, zero in every
                # LP2 set), where src\lp1\lp1_match.cpp's spawner hooks read it.
                m = r["userData"][15]
                if 0 < m <= 0xF:
                    r["_padB4"] = "%02x" % m + "00" * 11
                    out["difficulty mask %X -> +0xB4" % m] += 1
                r["userData"] = list(r["userData"])
                r["userData"][15] = 0
                out["userData[15] cleared"] += 1
            if k == "Wp" and (r["userData"][2] or r["userData"][3]):
                # userData[3] = mItemDigCnt, [2] = mound variant (see DIG_PILES). LP2's own buried pickups:
                # uWp30/31/32 [2,3] = 1..2 / 8..20 (big mounds uOm8103/8104), uWp33/41..46/19/22/63 [2] 0, [3] 3..5,
                # [5] 0 or 13..25; [0] [1] [4] [6] [7] always 0. LP1's: 11 Wp records, [2] 0, [3] 2..5 (s104 uWp04 #11
                # = Chris's mound, s131 7, s102 1, s201 1, s205 1): the same feature (LP1 has the same code).
                r["userData"] = list(r["userData"])
                if "Wp" in dig_kinds() and r["userData"][3]:
                    if r["userData"][2] not in (0, 1, 2):
                        r["userData"][2] = 0
                        out["Wp dig pile: invalid mound variant -> 0"] += 1
                    out["Wp dig pile (buried, %d digs)" % r["userData"][3]] += 1
                else:
                    # Drift 2026-11-02 (--dig-piles off): cleared, the weapon lies on the ground.
                    r["userData"][2] = r["userData"][3] = 0
                    out["Wp userData[2,3] cleared (no LP2 burial mound)"] += 1
            if name == "uOm8613" and r["userData"][1]:
                # Drift 2026-11-02: LP1's Akrid nest (LP2 never places uOm8613). Nests with userData[1] = 1 (s104's 4 by
                # the warehouse) spawn uAk0B with kind 1 (type 030B0001); a dead kind-1 uAk0B renders as a flat white
                # silhouette in LP2 (Chris's "white floating soldier", shot 20261102-155145; reproduced in LP2i by
                # spawning a kind-1 uAk0B and killing it: white; kind 0: normal corpse). Cleared -> kind 0.
                r["userData"] = list(r["userData"])
                r["userData"][1] = 0
                out["uOm8613 userData[1] cleared (kind-1 uAk0B dies white)"] += 1
            if k == "Vs" and r["userData"][3]:
                # VS: [3] buries it the same way (LP2's own uVsA5 [3] = 6, x3; LP1's s151 uVs00 10, uVs32 2/3, s204
                # uVs01 6). The mound variant comes from [2] only when controlStatus is 0; LP1/LP2 use [2] on VS for
                # something else (LP2 1200..6000, LP1 2000..20000), which gives variant 0 (uOm8100). [2] stays.
                r["userData"] = list(r["userData"])
                if "Vs" in dig_kinds():
                    out["Vs dig pile (buried, %d digs)" % r["userData"][3]] += 1
                else:
                    r["userData"][3] = 0
                    out["Vs userData[3] cleared (no LP2 burial mound)"] += 1
            kd = r["unit"]["kind"]
            lk = kinds.get(cid)
            if name in HM40_KINDS_KEPT:   # Squad7 2026-12-23: LP1's start / idle kind, LP2's cThinkEmHm40 reads it the same
                out["%s kind %d kept (start / idle)" % (name, kd)] += 1
            elif name == "uWp32" and kd == PLASMA_VARIANT:
                pass   # the plasma gun: LP2 has it, but none of its own sets place one
            elif lk:
                if kd not in lk:
                    new = lk.most_common(1)[0][0]
                    out["%s kind %d -> %d" % (name, kd, new)] += 1
                    r["unit"] = dict(r["unit"], kind=new)
            elif k == "Hm" and kd >= 16:
                out["%s kind %d -> %d" % (name, kd, kd & 0x0F)] += 1
                r["unit"] = dict(r["unit"], kind=kd & 0x0F)
            if name == "uOm7100":
                if pts is None:
                    pts = lp1_continue_points(stage)
                ud = list(r["userData"])
                ud[1], ud[2], ud[7] = pi, pi, pi
                r["userData"] = ud
                pos = r["position"][:3]
                best = min(pts, key=lambda q: sum((a - b) ** 2 for a, b in zip(q, pos))) if pts else pos
                r["userPos"] = [list(best)] + [[0.0, 0.0, 0.0]] * 4
                out["uOm7100 numbered / respawn point set"] += 1
                pi += 1
    lifted = []
    lifted_ids = set()
    for k in ("Om", "Vs", "Wp"):
        for r in j["sets"][k]:
            if not lift_candidate(k, name_of(osf.id_from_json(r["unit"]["class"]))):
                continue
            x, y, z = [float(v) for v in r["position"][:3]]
            bb = lp1_model_bboxes().get(name_of(osf.id_from_json(r["unit"]["class"]))[1:].lower())
            if bb and bb[1] < -30:
                continue                       # model hangs below its origin: placed by its top
            hs = surfaces_at(stage, x, z)
            if any(y - REST_TOL <= h <= y + LIFT_MIN for h in hs):
                continue                       # resting on something (or nearly)
            above = [h for h in hs if y + LIFT_MIN < h <= y + LIFT_MAX]
            if above:
                h = min(above)
                r["position"] = [x, round(h, 1), z]
                lifted.append((name_of(osf.id_from_json(r["unit"]["class"])), round(h - y)))
                lifted_ids.add(id(r))   # SnowCover 2026-11-28: not sunk below
    for c, n in collections.Counter(c for c, _ in lifted).most_common():
        out["lifted onto LP1 ground: %s" % c] += n
    # SnowCover 2026-11-28: on stages whose drawn drift stage_mod lowers (lp1_deepsnow, DEEPSNOW_STAGES) the static
    # objects in the drift go down by the same amount, so they stay as deep in the snow as LP1 draws them (s104's target
    # marks half buried). Only SNOW_SINK_CLASSES: LP1's wrecks / drums are Havok bodies that settle onto the walk face
    # (sunk with the drift they went too deep: k3 / k5 to the windows), and LP2 puts pickups 35 cm over their record
    # anyway (a sunk dig pile showed as a hole). --no-snow-sink = off.
    # SnowCover2 2026-11-28: LP1's wrecks settle (Havok) onto the walk surface near their record at the start; LP2's
    # stay at the record (lp1_deepsnow.settle_height, measured on all 11 s104 cars). Settled first, then sunk with the
    # drift like the marks (both keep LP1's height against LP1's drawn snow). --no-car-settle = off.
    import lp1_deepsnow
    settled = set()
    if CAR_SETTLE:
        n_set = collections.Counter()
        for r in j["sets"]["Om"]:
            name = name_of(osf.id_from_json(r["unit"]["class"]))
            if name not in CAR_SETTLE_CLASSES:
                continue
            x, y, z = [float(v) for v in r["position"][:3]]
            h = lp1_deepsnow.settle_height(stage, x, y, z)
            settled.add(id(r))
            if h is not None and abs(h - y) >= 1.0:
                r["position"] = [x, round(h, 1), z]
                n_set[name] += 1
        for c, n in n_set.most_common():
            out["settled onto LP1 ground (Havok wreck): %s" % c] += n
    if SNOW_SINK:
        import stage_mod
        if stage.lower() in stage_mod.DEEPSNOW_STAGES:
            sunk = collections.Counter()
            for k in ("Om", "Vs"):
                for r in j["sets"][k]:
                    name = name_of(osf.id_from_json(r["unit"]["class"]))
                    if (name not in SNOW_SINK_CLASSES and id(r) not in settled) or id(r) in lifted_ids:
                        continue
                    x, y, z = [float(v) for v in r["position"][:3]]
                    d = lp1_deepsnow.object_sink(stage, x, y, z)
                    if d >= 1.0:
                        r["position"] = [x, round(y - d, 1), z]
                        sunk[name] += 1
            for c, n in sunk.most_common():
                out["sunk with the lowered drift snow: %s" % c] += n
    for key, n in sorted(out.items()):
        log.append("fixup: %s x%d" % (key, n))
    return dict(out)


# ------------------------------------------------------------------ AreaSet
_asl_tpl = None


def lp2_asl_template():
    global _asl_tpl
    if _asl_tpl is None:
        a = mtlib.Arc(os.path.join(SRC2, "arcXmlTmpPC", AREA + ".arc"))
        e = next(e for e in a.entries if e.type == mtlib.type_id("rAreaSetLayout"))
        _asl_tpl = (xfs8.to_json(xfs8.XFS(e.data)), e.data)
    return _asl_tpl


def lp1_zones(arc, cls):
    out = []
    for e in arc.entries:
        if e.type == mtlib.lp1_type_id(cls):
            for o in qa_inventory.X(e.data).root["mpLayoutInfoList"]:
                if o:
                    out.append(o)
    return out


def build_asl(zones):
    """LP2 rAreaSetLayout from LP1 zones (AreaSet + AreaHit obj-set zones). Only the spawn part is kept: SUCCESS
    = 0x80 (obj set), LP1's flag checks are cleared (LP1 mission flags mean nothing to LP2), shape / angles /
    height / corners / OBJ SET NO.. are copied."""
    j, raw = lp2_asl_template()
    j = copy.deepcopy(j)
    lst = j["root"]["mpLayoutInfoList"]
    tpl = next(z for z in lst if z)
    out = []
    for i, z in enumerate(zones):
        n = copy.deepcopy(tpl)
        for key in n:
            if key.startswith("_"):
                continue
            v = n[key]
            if isinstance(v, list):
                n[key] = [0.0] * len(v)
            elif isinstance(v, float):
                n[key] = 0.0
            elif isinstance(v, int):
                n[key] = 0
        for key in ("SHAPE", "CHECK TARGET ANGLE", "CHECK RANGE  ANGLE", "p->mPosY", "p->mHeight", "p->mRadius",
                    "p->mSetPos0", "p->mSetPos1", "p->mSetPos2", "p->mSetPos3", "OBJ SET NO", "OBJ SET CTRL"):
            if key in z:
                n[key] = z[key]
        for key in ("OBJ SET NO2", "OBJ SET NO3", "OBJ SET NO4"):
            n[key] = z.get(key, -1)
        n["SUCCESS"] = 0x80
        n["CHECK"] = 0
        n["_inst"] = i + 1
        out.append(n)
    j["root"]["mpLayoutInfoList"] = out
    data = xfs8.from_json(j)
    back = xfs8.XFS(data).root["mpLayoutInfoList"]
    assert len(back) == len(out)
    return data


# ------------------------------------------------------------------ unit archive
def build_units_arc(classes, avail, report):
    arc = mtlib.Arc()
    arc.version = 8
    seen = set()
    total = 0
    # 1-08's own mType 39 archive first (we replace that ScrList entry)
    a108 = mtlib.Arc(os.path.join(SRC2, "arcXmlTmpPC", AREA + ".arc"))
    e39 = next(e for e in a108.entries if e.name.lower() == ("event_lp2\\arclist\\" + AREA).lower())
    # it is an 'ARCS' reference list (u16 8, u16 n, n x (path hash, type)) that keeps 1-08's event resources
    # resident; it goes in as an entry of its own, so loading our ARC still creates it
    arc.add(e39.name, e39.type, e39.data, e39.flags)
    seen.add((e39.name.lower(), e39.type))
    report["arcList_from_1_08"] = "%s (ARCS, %d refs) kept as an entry" % (e39.name, struct.unpack_from("<H", e39.data, 6)[0])
    per = {}
    for c in sorted(classes, key=str.lower):
        src = avail.get(c.lower())
        if not src or src[0] != "autoArc":
            continue
        a = mtlib.Arc(src[1])
        n = 0
        for e in a.entries:
            key = (e.name.lower(), e.type)
            if key in seen:
                continue
            seen.add(key)
            arc.add(e.name, e.type, e.data, e.flags)
            n += 1
            total += len(e.data)
        per[c] = dict(entries=len(a.entries), added=n)
    report["unit_archives"] = per
    report["units_arc_entries"] = len(arc.entries)
    report["units_arc_uncompressed_mb"] = round(total / 1048576, 1)
    return arc


# ------------------------------------------------------------------ one stage
def qa_inventory_id(name):
    """Explicit class ID from a class name (LP2's table, same IDs as LP1)."""
    return osf.id_from_json(name)


def convert_stage(stage, out_root, dry=False, no_arc=False, keep_lp1_only=False, remap_extra=None, probe=None):
    avail = lp2_availability()
    rep = dict(stage=stage, area=AREA, packs=qa_inventory.pack_names(stage))
    log = []
    # LP1 placement of the whole mission area (boss packs repeat it byte for byte)
    osfs, seen = [], set()
    for p in rep["packs"]:
        for e in mtlib.Arc(os.path.join(SRC1, p + ".arc")).entries:
            if e.type == mtlib.lp1_type_id("rObjSet"):
                h = hashlib.md5(e.data).hexdigest()
                if h not in seen:
                    seen.add(h)
                    osfs.append((p, e.name, read_lp1_osf(e.data)))
    if len(osfs) != 1:
        raise ValueError("%s: %d distinct ObjSets in its packs" % (stage, len(osfs)))
    pack, osf_name, lp1 = osfs[0]
    rep["lp1_objset"] = "%s.arc %s" % (pack, osf_name)
    stages = pack_stages(rep["packs"][0])
    fps = footprints(stages)
    rep["pack_stages"] = stages
    # records of this stage
    picked = {}
    for k in KINDS:
        recs = [r for r in lp1[k] if not is_template(r)]
        picked[k] = assign(stage, recs, lambda r: r["pos"], fps, overlap=PACK_OVERLAP)   # Fence 2026-11-07
    # Kin2 2026-11-07: a spawn group stays whole. A record on a footprint border went to the neighbour stage while the
    # rest of its group (and the zone that wakes it) is here: s102 group 16 = 3 uAk0D generators (4 + 4 + 10 = LP1's
    # 18 uAk01), the third (id 43 at (-7253, -17037, -2332)) was placed in s105 only, so ours made 8. Groups whose
    # records lie mostly in this stage take the group's other records too (group 0, the always-there set, excepted).
    if GROUP_WHOLE:
        best = {}
        for k in KINDS:
            for r in lp1[k]:
                if is_template(r) or not 0 < r["group"] < 128:
                    continue
                sc = {s: f.score(r["pos"]) for s, f in fps.items()}
                best[id(r)] = min(sc, key=sc.get)
        per = collections.defaultdict(collections.Counter)
        for k in KINDS:
            for r in lp1[k]:
                if id(r) in best:
                    per[r["group"]][best[id(r)]] += 1
        mine_groups = {g for g, c in per.items() if c.most_common(1)[0][0] == stage}
        for k in ("Ak",):   # Akrid groups only (generators / nests and their spawns); Hm placement is Fence's pack overlap
            have = {id(r) for r in picked[k]}
            extra = [r for r in lp1[k] if id(r) in best and r["group"] in mine_groups and id(r) not in have]
            if extra:
                picked[k] = picked[k] + extra
                log.append("group whole: %s +%d record(s) of groups %s from the pack's other stages" % (
                    k, len(extra), sorted({r["group"] for r in extra})))
    # Squad7 2026-12-24: a group that a spawn zone of this stage wakes (OBJ SET CTRL 0) but that has no record here takes
    # its records from the pack's other stages when they lie within ZONE_GROUP_SLACK cm of this stage's footprint and
    # this stage's LP1 floor is under them (the record 30 cm under .. 250 cm over a surface; humans on the neighbour
    # stage's roofs don't count, nor s102's group-50 uAk00 79 cm under s102's floor: it fell through the world). LP1 places the whole pack, so the zone wakes them wherever you stand;
    # ours woke an empty group: s102 zone 19 wakes group 12, whose one uAk80 at (-3647, -17195, -1023) lies one 4 m cell
    # outside s102's footprint (s105 only), so s102 had no uAk80 there (Mirror's / Mods1's Mission 2 survey: LP1 1,
    # ours 0). --no-zone-groups = before.
    if ZONE_GROUPS:
        zpack = lp1_zones(mtlib.Arc(os.path.join(SRC1, rep["packs"][0] + ".arc")), "rAreaSetLayout")
        zcen = lambda z: (sum(z["p->mSetPos%d" % i][0] for i in range(4)) / 4, z["p->mPosY"] + 50,
                          sum(z["p->mSetPos%d" % i][2] for i in range(4)) / 4)
        woken = set()
        for z in assign(stage, zpack, zcen, fps, overlap=PACK_OVERLAP):
            if z["SUCCESS"] & 0x80 and z.get("OBJ SET CTRL", 0) == 0:
                for key in ("OBJ SET NO", "OBJ SET NO2", "OBJ SET NO3", "OBJ SET NO4"):
                    if 0 < z.get(key, -1) < 127:
                        woken.add(z[key])
        here = {r["group"] for k in KINDS for r in picked[k]}
        added = collections.Counter()
        for k in KINDS:
            have = {id(r) for r in picked[k]}
            extra = [r for r in lp1[k] if not is_template(r) and r["group"] in woken - here and id(r) not in have
                     and fps[stage].score(r["pos"]) <= ZONE_GROUP_SLACK
                     and any(-30.0 <= r["pos"][1] - y <= 250.0 for y in surfaces_at(stage, r["pos"][0], r["pos"][2]))]
            for r in extra:
                added[r["group"]] += 1
            picked[k] = picked[k] + extra
        if added:
            log.append("zone groups: +%d record(s) of groups %s that a zone here wakes (none of theirs here before)" % (
                sum(added.values()), dict(sorted(added.items()))))
            rep["zone_groups_added"] = {str(g): n for g, n in sorted(added.items())}
    # remaps (unit class and the weapons Hm/VS hold)
    remap = {qa_inventory_id(a): qa_inventory_id(b) for a, b in (remap_extra or REMAP).items()}
    pr = dict(PICKUP_REMAP, **(ENERGY_GUN_STANDIN if ENERGY_STANDIN else {}))
    pickup_remap = {} if remap_extra else {qa_inventory_id(a): qa_inventory_id(b) for a, b in pr.items()}
    remapped = collections.Counter()
    for k in KINDS:
        for r in picked[k] + (lp1["Hm"] if k == "Hm" else []):
            if r.get("_remapped"):
                continue
            r["_remapped"] = True
            rm = {**remap, **pickup_remap} if k == "Wp" else remap
            if r["cls"] in rm:
                remapped["%s -> %s" % (name_of(r["cls"]), name_of(rm[r["cls"]]))] += 1
                if k == "Wp" and name_of(r["cls"]) in ("uWp06", "uWp03"):
                    r["variant"] = PLASMA_VARIANT
                r["cls"] = rm[r["cls"]]
                if name_of(r["cls"]) in REMAP_USERDATA_ZERO:
                    dig = r["userData"][2:4]
                    r["userData"] = [0] * 16
                    if k in dig_kinds() and dig[1]:
                        r["userData"][2:4] = dig    # Cache: a buried pickup stays buried (dig piles)
            if "arms" in r:
                arms = []
                for en, cid, kind in r["arms"]:
                    if cid in remap:
                        remapped["%s -> %s (held)" % (name_of(cid), name_of(remap[cid]))] += 1
                        cid = remap[cid]
                    arms.append((en, cid, kind))
                r["arms"] = arms
    rep["remapped"] = dict(remapped)
    # availability filter
    kept, skipped = {k: [] for k in KINDS}, collections.Counter()
    for k in KINDS:
        for r in picked[k]:
            nm = name_of(r["cls"])
            ok = lp2_known(r["cls"]) and nm.lower() in avail
            if npc_without_think(r) and not keep_lp1_only:
                skipped[nm + " (NPC, no LP2 think)"] += 1
                continue
            if ok or keep_lp1_only:
                kept[k].append(r)
            else:
                skipped[nm] += 1
    # Kin2 2026-11-07: uAk31 spawns the class in its userData[6] (kind << 24 | class << 16 | variant, LP2 0x00A85D80);
    # keep it only when that class can load here (its resources join the unit archive below)
    ak31_children = set()
    for r in list(kept["Ak"]):
        if name_of(r["cls"]).lower() != "uak31":
            continue
        ud6 = r["userData"][6]
        cid = ud6 & 0xFFFFFF00                     # kind, class, sub-class bytes (record +0x19..+0x1B)
        child = name_of(cid)
        if lp2_known(cid) and child.lower() in avail:
            ak31_children.add(child)
        elif not keep_lp1_only:
            kept["Ak"].remove(r)
            skipped["uAk31 (its child %s can't load)" % child] += 1
    # pilot templates referenced by kept VS
    templates = {}
    for r in kept["Vs"]:
        rp = r["riderParam"]
        if 0 <= rp < len(lp1["Hm"]):
            t = lp1["Hm"][rp]
            nm = name_of(t["cls"])
            if lp2_known(t["cls"]) and nm.lower() in avail and not npc_without_think(t):
                templates[rp] = t
            else:
                skipped[nm + " (pilot)"] += 1
    hm = sorted(kept["Hm"] + [t for i, t in templates.items() if t not in kept["Hm"]], key=lambda r: r["index"])
    hm_index = {r["index"]: i for i, r in enumerate(hm)}
    j = {"version": "0x20090728", "sets": {}}
    for k in KINDS:
        lst = hm if k == "Hm" else kept[k]
        rows = []
        for r in lst:
            ri = hm_index.get(r.get("riderParam", -1)) if k == "Vs" else None
            rows.append(lp2_record(r, ri, avail, log))
        j["sets"][k] = rows
    rep["fixups"] = lp2_fixups(stage, j, log)
    # Cache 2026-11-02: where the dig piles are (for notes / for-chris and the door's `dig list`)
    rep["dig_piles"] = [dict(kind=k, index=i, cls=str(osf.id_to_json(osf.id_from_json(r["unit"]["class"]))),
                             digs=r["userData"][3], variant=r["userData"][2] if k == "Wp" else 0,
                             pos=[round(float(v)) for v in r["position"][:3]], group=r["group"])
                        for k in ("Wp", "Vs") for i, r in enumerate(j["sets"][k]) if r["userData"][3]]
    data = osf.build(j)
    if probe and not dry:
        # bisect helpers: one OSF per class (no pilots: VS riderParam -1), lpc/<stage>/probe/ObjSet_<class>.osf
        pdir = os.path.join(out_root, stage, "probe")
        made = []
        classes = sorted({str(osf.id_to_json(osf.id_from_json(r["unit"]["class"]))) for k in KINDS for r in j["sets"][k]})
        for c in classes:
            if probe != "all" and c.lower() not in probe:
                continue
            pj = {"version": j["version"], "sets": {}}
            for k in KINDS:
                rows = [dict(r) for r in j["sets"][k] if str(osf.id_to_json(osf.id_from_json(r["unit"]["class"]))) == c]
                if k == "Vs":
                    for r in rows:
                        r["riderParam"] = -1
                pj["sets"][k] = rows
            if sum(len(v) for v in pj["sets"].values()):
                qa_write(os.path.join(pdir, "ObjSet_%s.osf" % c), osf.build(pj))
                made.append(c)
        rep["probe_files"] = [B.join(("lpc", stage, "probe", "ObjSet_" + c)) for c in made]
    # self-check: osf.py reads it back and rebuilds it byte for byte
    back = osf.to_json(data)
    assert osf.from_json(back) == data
    # spawn zones of this stage: LP1 AreaSet zones + AreaHit zones with the obj-set bit
    arc1 = mtlib.Arc(os.path.join(SRC1, stage + ".arc"))
    pz = []
    for p in rep["packs"][:1]:
        pz = lp1_zones(mtlib.Arc(os.path.join(SRC1, p + ".arc")), "rAreaSetLayout")
    centre = lambda z: (sum(z["p->mSetPos%d" % i][0] for i in range(4)) / 4, z["p->mPosY"] + 50,
                        sum(z["p->mSetPos%d" % i][2] for i in range(4)) / 4)
    zs = assign(stage, pz, centre, fps, overlap=PACK_OVERLAP)   # Fence 2026-11-07
    hit = [z for z in lp1_zones(arc1, "rAreaHitLayout") if z["SUCCESS"] & 0x80]
    zones = [z for z in zs if z["SUCCESS"] & 0x80] + hit
    asl = build_asl(zones)
    # groups: which spawn at start (0), which by a zone, which by nothing we carry (LP1 code / events)
    groups = collections.Counter(r["group"] for k in KINDS for r in kept[k] if r["ctrl_enable"] or k in ("Om", "Wp", "Vs"))
    zgroups = set()
    for z in zones:
        for key in ("OBJ SET NO", "OBJ SET NO2", "OBJ SET NO3", "OBJ SET NO4"):
            if z.get(key, -1) >= 0:
                zgroups.add(z[key])
    rep["groups"] = dict(at_start=groups.get(0, 0),
                         by_zone={str(g): n for g, n in sorted(groups.items()) if g and g in zgroups},
                         never=({str(g): n for g, n in sorted(groups.items()) if g and g not in zgroups}))
    rep["zones"] = dict(areaset=len(zs), areaset_spawning=len([z for z in zs if z["SUCCESS"] & 0x80]), areahit_objset=len(hit))
    # unit classes (and weapons they hold) to load
    need = set()
    for k in KINDS:
        for r in (hm if k == "Hm" else kept[k]):
            need.add(name_of(r["cls"]))
            for cid in arm_classes(r):
                if name_of(cid).lower() in avail:
                    need.add(name_of(cid))
    need |= ak31_children   # Kin2 2026-11-07: what the uAk31 spawners release
    rep["classes"] = {c: avail.get(c.lower(), ("missing",))[0] for c in sorted(need, key=str.lower)}
    rep["already_preloaded_by_1_08"] = sorted(c for c in need if c.lower() in {u.lower() for u in area_table_units()})
    rep["counts"] = {k: len(j["sets"][k]) for k in KINDS}
    rep["counts_by_class"] = {k: dict(collections.Counter(name_of(r["cls"]) for r in (hm if k == "Hm" else kept[k]))) for k in KINDS}
    rep["pilot_templates"] = len(templates)
    rep["skipped"] = dict(skipped)
    rep["far_records"] = sum(1 for k in KINDS for r in kept[k] if "_far" in r)
    rep["log"] = log
    sub = "lpc\\%s" % stage
    files = []
    if OSF_ONLY and not dry:
        # --osf-only: rewrite ObjSet_lp1.osf and nothing else (AreaSet, unit archive, manifest, probes untouched)
        qa_write(os.path.join(out_root, stage, "ObjSet_lp1.osf"), data)
        return rep, data
    if not dry:
        d = os.path.join(out_root, stage)
        os.makedirs(d, exist_ok=True)
        qa_write(os.path.join(d, "ObjSet_lp1.osf"), data)
        qa_write(os.path.join(d, "AreaSet_lp1.asl"), asl)
        files.append(dict(path=sub + "\\ObjSet_lp1", mType=12, **{"class": "rObjSet"}))
        manifest = dict(
            generated_by="work\\lp1-port\\lp1_osf.py (Thermal)",
            stage=stage, area=AREA,
            files=files,
            replace={"14": sub + "\\AreaSet_lp1"},
            resources=[],
            report=rep)
        if not no_arc:
            arc = build_units_arc(need, avail, rep)
            arcp = os.path.join(d, "lp1_units.arc")
            arc.save(arcp, version=8)
            rep["units_arc_mb"] = round(os.path.getsize(arcp) / 1048576, 1)
            manifest["replace"]["39"] = sub + "\\lp1_units"
        manifest["notes"] = [
            "files: add as ScrList mType 12 (1-08's own 12/25 ObjSets are dropped by the keep_notrig_hk_nav recipe).",
            "replace 14: 1-08's AreaSet would spawn our LP1 group numbers at 1-08's zone positions; ours has LP1's zones.",
            "replace 39: 1-08's event_lp2\\arcList archive -> ours = its entries + LP2's own autoArc unit archives "
            "for the classes placed here (LP2 preloads units from a per-area exe table, not from the OSF).",
            "mType 30 (waypoints) / 31 (area AI) stay 1-08's; LP1 route nodes are not converted yet.",
        ]
        qa_write(os.path.join(d, "objset_manifest.json"), json.dumps(manifest, indent=1).encode())
    return rep, data


def qa_write(path, data):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with lpcio.open(path, "wb") as f:
        f.write(data)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("stages", nargs="*")
    ap.add_argument("--out", default=GAME_LPC)
    ap.add_argument("--dry", action="store_true", help="convert and check in memory, write nothing")
    ap.add_argument("--no-arc", action="store_true", help="skip the unit archive")
    ap.add_argument("--keep-lp1-only", action="store_true", help="keep classes LP2 can't load (for experiments)")
    ap.add_argument("--no-pack-overlap", action="store_true",   # Fence 2026-11-07
                    help="one stage per record / zone (the best footprint; before 2026-11-07) instead of every stage that covers it")
    ap.add_argument("--no-zone-groups", action="store_true",   # Squad7 2026-12-24
                    help="a group a zone here wakes but with no record here stays empty (before 2026-12-24)")
    ap.add_argument("--no-group-whole", action="store_true",   # Kin2 2026-11-07
                    help="don't pull a spawn group's border records into the stage holding most of the group")
    ap.add_argument("--osf-only", action="store_true", help="write only lpc/<stage>/ObjSet_lp1.osf (no AreaSet, archive, manifest, probes)")
    ap.add_argument("--lift", choices=("interactive", "all", "none"), default="interactive",
                    help="lift buried placements onto LP1 ground: interactive = pickups, VS, data posts (default)")
    ap.add_argument("--probe", help="also write one OSF per class to lpc/<stage>/probe/ (comma list of classes, or all)")
    ap.add_argument("--remap", action="append", default=[], metavar="FROM=TO",
                    help="unit class remap, replaces the default table (uWp05=uWp31) when given, e.g. --remap uWp05=uWp31 --remap uWp02=uWp32")
    ap.add_argument("--dig-piles", choices=("on", "weapons", "off"), default="on",
                    help="LP1's buried pickups (userData[3] = dig count) become LP2 snow mounds to dig: on = weapons and "
                         "VS (default), weapons = weapons only, off = they lie on the ground")
    ap.add_argument("--no-snow-sink", action="store_true",   # SnowCover 2026-11-28
                    help="don't lower objects / pickups in a lowered deep-snow drift (lp1_deepsnow.object_sink)")
    ap.add_argument("--no-car-settle", action="store_true",   # SnowCover2 2026-11-28
                    help="leave wrecks at their LP1 record (LP1 settles them onto the walk surface)")
    ap.add_argument("--energy-gun-standin", action="store_true",   # Wp03 2026-12-02
                    help="place LP1's energy gun pickups as LP2's plasma gun (the stand-in before Wp03's port)")
    a = ap.parse_args()
    stages = a.stages or [s for s, _ in qa_inventory.stage_list()]
    global ENERGY_STANDIN
    ENERGY_STANDIN = a.energy_gun_standin
    summary = {}
    global LIFT_MODE, OSF_ONLY, DIG_PILES, PACK_OVERLAP, GROUP_WHOLE, SNOW_SINK, CAR_SETTLE, ZONE_GROUPS
    GROUP_WHOLE = not a.no_group_whole   # Kin2 2026-11-07
    ZONE_GROUPS = not a.no_zone_groups   # Squad7 2026-12-24
    SNOW_SINK = not a.no_snow_sink       # SnowCover 2026-11-28
    CAR_SETTLE = not a.no_car_settle     # SnowCover2 2026-11-28
    LIFT_MODE = a.lift
    DIG_PILES = a.dig_piles
    OSF_ONLY = a.osf_only
    PACK_OVERLAP = not a.no_pack_overlap   # Fence 2026-11-07
    for s in stages:
        if os.path.exists(os.path.join(mtlib.WORK, "STOP")):
            print("STOP file found; stopping before", s)
            break
        rep, data = convert_stage(s, a.out, a.dry, a.no_arc, a.keep_lp1_only, dict(x.split('=') for x in a.remap) or None,
                                 ("all" if a.probe == "all" else {c.strip().lower() for c in a.probe.split(',')}) if a.probe else None)
        summary[s] = {k: rep[k] for k in ("counts", "skipped", "groups", "zones", "pilot_templates", "far_records")}
        summary[s]["units_arc_mb"] = rep.get("units_arc_mb")
        summary[s]["dig_piles"] = rep.get("dig_piles", [])
        if rep.get("dig_piles"):
            print("%s: dig piles %s" % (s, ["%s %d digs at %s" % (d["cls"], d["digs"], d["pos"]) for d in rep["dig_piles"]]))
        print("%s: remapped %s" % (s, rep["remapped"]))
        print("%s: %s skipped %s | start %d, by zone %s, never %s | zones %s | arc %s MB" % (
            s, rep["counts"], rep["skipped"], rep["groups"]["at_start"], sum(rep["groups"]["by_zone"].values()),
            rep["groups"]["never"], rep["zones"], rep.get("units_arc_mb")))
        for line in rep["log"][:10]:
            print("   ", line)
    os.makedirs(CACHE, exist_ok=True)
    json.dump(summary, open(os.path.join(CACHE, "summary%s.json" % ("_dry" if a.dry else "")), "w"), indent=1)


if __name__ == "__main__":
    main()
