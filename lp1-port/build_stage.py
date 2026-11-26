"""Assemble the LP2-side files for one LP1 stage (phase 1: what can be converted today).

python build_stage.py [--stage s112] [--template aArea_1_01] [--out <game>\\nativePC\\lpc]

Reads (never writes) source-files\\LP1\\<stage>.arc and LP2 templates in source-files\\LP2, writes under
game\\LP2\\nativePC\\lpc\\ (a new folder; no Capcom file in game\\LP2 is touched):

  lpc\\<LP1 path>.tex                 every LP1 texture of the stage, converted to LP2 TEX v0x87 (loose files; the
                                      engine loads nativePC\\<path>.<ext> when a resource isn't in a loaded archive)
  lpc\\<stage>\\ScrList.rsl            LP2 rScrList for the stage (from the LP2 template area): LP1 start position,
                                      LP1 collision paths, no enemies / objects / mission FSM            [staged]
  lpc\\<stage>\\InitPos.ips            LP2 rInitPosSet with the LP1 start position                       [staged]
  lpc\\redirect_texture_test.txt      DLL redirect table: LP2 area textures -> LP1 textures (in-game test now)
  lpc\\redirect_stage.txt             DLL redirect table for the full stage on 1-01 (needs the MOD too)  [staged]
  lpc\\<LP1 path>.sbc                 LP1 collision converted to LP2 SBC (lp1_sbc.py)
  lpc\\<stage>\\walk_<area>\\          walk test on --walk-area (default aArea_1_08, the prologue's playable part):
                                      ScrList.rsl (LP1 collision + start + spawn only), InitPos.ips (spawns on the
                                      LP1 ground), Scr_empty.sdl (hides the area's scenery models)
  lpc\\redirect_walk.txt              walk test table (job 05 track A); redirect_walk_min.txt = fallback;
                                      redirect_walk_visible.txt = walk + track B's redirect_visible.txt
  lpc\\<stage>\\manifest.json          what was converted, what is still missing and why

Resumable/idempotent: re-running rewrites the same outputs. Python 3 stdlib only.
"""
import argparse, json, os, struct, sys
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mtlib, lp1_tex, lp1_geo
sys.path.insert(0, os.path.join(mtlib.ROOT, "tools", "xfs"))
import xfs8  # our LP2 XFS v8 reader/writer

SRC1 = os.path.join(mtlib.ROOT, "source-files", "LP1")
SRC2 = os.path.join(mtlib.ROOT, "source-files", "LP2")
GAME_LPC = os.path.join(mtlib.ROOT, "game", "LP2", "nativePC", "lpc")


def lp2_template(area, cls):
    """Find one resource of LP2 class `cls` in the area's arcXmlTmpPC archive (copy in source-files)."""
    p = os.path.join(SRC2, "arcXmlTmpPC", area + ".arc")
    for e in mtlib.Arc(p).entries:
        if e.type == mtlib.type_id(cls):
            return e
    raise FileNotFoundError("%s not in %s" % (cls, p))


def T(a, name):
    """Redirect-table file name for this stage: s112 keeps the job-05 names (redirect_walk_keep.txt ...), other
    stages get the stage after 'redirect_' (redirect_s211_walk_keep.txt ...)."""
    return name if a.stage == "s112" else name.replace("redirect_", "redirect_%s_" % a.stage, 1)


def other_table(a, base):
    """A table written by another tool for this stage (track B): s112 -> redirect_<base>.txt, other stages ->
    redirect_<stage>_<base>.txt or redirect_<base>_<stage>.txt, whichever exists. None if missing."""
    names = ["redirect_%s.txt" % base] if a.stage == "s112" else \
        ["redirect_%s_%s.txt" % (a.stage, base), "redirect_%s_%s.txt" % (base, a.stage)]
    for n in names:
        if os.path.exists(os.path.join(a.out, n)):
            return os.path.join(a.out, n)
    return None


def write(path, data):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    tmp = path + ".tmp"
    with open(tmp, "wb") as f:
        f.write(data)
    os.replace(tmp, path)


def lp1_start(arc):
    """LP1 rScrList entries mType 5 / 6 hold the start position / angle (same meaning as LP2's types 5 / 6)."""
    for e in arc.entries:
        if e.type == mtlib.lp1_type_id("rScrList"):
            root = xfs8.XFS(e.data).root
            pos = ang = None
            for r in root["mpArray"]:
                if r and r.get("mType") == 5:
                    pos = (r["mPara1"], r["mPara2"], r["mPara3"])
                if r and r.get("mType") == 6:
                    ang = (r["mPara1"], r["mPara2"], r["mPara3"])
            return pos, ang
    return None, None


def build_scrlist(template, stage, pos, ang, collisions, initpos=None, keep=(23, 35, 26, 22), bounds_y=None):
    """LP2 rScrList from an LP2 area's list. Handler: aAreaEpisodeBase::vfunc_06 0x00887840 -> 0x0087e290
    (reads at most 256 entries; unknown / 0 types are skipped). mType 2 = collision: mPara1 = slot (0..),
    mPara2 = 1 walk (atari) / 2 bullet (tama) / 3 both, mPara3 != 0 = start disabled. mType 24 = rInitPosSet,
    which is where the players are placed. bounds_y: keep the template's 7/8 (min/max) entries with this y range."""
    j = xfs8.to_json(xfs8.XFS(template.data))
    # keep from the LP2 template: 23 global scheduler, 35 draw distances, 26 flag present in every area,
    # 22 SceneBox (weather / fog zones; LP1 positions fall outside them, so defaults apply).
    # Dropped: 12/25 ObjSet (enemies, objects), 13/14 AreaHit/AreaSet, 15 Havok, 16/19 effects, 29-31 AI,
    # 32 area FSM, 33/38 effect providers, 39 event list.
    keep = set(keep)
    out = []
    for r in j["root"]["mpArray"]:
        if r and r.get("mType") in keep:
            out.append(r)
        if r and bounds_y and r.get("mType") in (7, 8):
            r = dict(r)
            r["mPara2"] = bounds_y[0] if r["mType"] == 7 else bounds_y[1]
            out.append(r)
    proto = next(r for r in j["root"]["mpArray"] if r)

    def entry(t, name="", p=(0, 0, 0, 0)):
        e = dict(proto)
        e.update(mType=t, mListName=name, mPara1=p[0], mPara2=p[1], mPara3=p[2], mPara4=p[3])
        return e
    for name, para in collisions:
        out.append(entry(2, name, para))
    out.append(entry(5, "", (pos[0], pos[1], pos[2], 0)))
    out.append(entry(6, "", (ang[0], ang[1], ang[2], 0) if ang else (0, 0, 0, 0)))
    out.append(entry(24, initpos or "lpc\\%s\\InitPos" % stage))   # player spawn set (type 24)
    # keep the array length the template had (the loader may expect a fixed table); pad with empty rows
    n = len(j["root"]["mpArray"])
    out += [entry(0)] * (n - len(out))
    for i, r in enumerate(out):
        r["_inst"] = i + 1
    j["root"]["mpArray"] = out
    return xfs8.from_json(j)


def ground_y(col, x, z, below):
    """Height of the highest upward-facing LP1 collision face under (x, z) that is at or below `below`
    (vertical ray through the LP1 walk collision); None if there is none."""
    best = None
    for a, b, c, _ in col.faces:
        A, B, C = col.verts[a], col.verts[b], col.verts[c]
        d = (B[2] - C[2]) * (A[0] - C[0]) + (C[0] - B[0]) * (A[2] - C[2])
        if abs(d) < 1e-9:
            continue
        l1 = ((B[2] - C[2]) * (x - C[0]) + (C[0] - B[0]) * (z - C[2])) / d
        l2 = ((C[2] - A[2]) * (x - C[0]) + (A[0] - C[0]) * (z - C[2])) / d
        l3 = 1 - l1 - l2
        if min(l1, l2, l3) < 0:
            continue
        ny = (B[2] - A[2]) * (C[0] - A[0]) - (B[0] - A[0]) * (C[2] - A[2])   # y of cross(B - A, C - A)
        y = l1 * A[1] + l2 * B[1] + l3 * C[1]
        if ny > 0 and y <= below and (best is None or y > best):
            best = y
    return best


def build_initpos(template, pos, col=None):
    """All spawn points of the template moved next to the LP1 start (150 cm apart). With the LP1 walk collision
    `col`, each point is put 10 cm above the ground under it (the LP1 ground slopes, so a flat y would put some
    players inside the hill)."""
    j = xfs8.to_json(xfs8.XFS(template.data))
    n = 0

    def walk(o):
        nonlocal n
        if isinstance(o, dict):
            if "Pos" in o and isinstance(o["Pos"], list) and len(o["Pos"]) >= 3:
                # spread the 4 players 150 cm apart around the LP1 start
                x, z = pos[0] + 150 * (n % 2), pos[2] + 150 * (n // 2 % 2)
                y = pos[1]
                if col is not None:
                    g = ground_y(col, x, z, pos[1] + 200)
                    if g is not None:
                        y = round(g + 10, 1)
                o["Pos"] = [x, y, z] + list(o["Pos"][3:])
                n += 1
            for v in o.values():
                walk(v)
        elif isinstance(o, list):
            for v in o:
                walk(v)
    walk(j["root"])
    return xfs8.from_json(j), n


def edit_scrlist(template, pos, swap, drop_types=(), drop_names=(), initpos=None, need_y=None, add=()):
    """The LP2 area's own script list with only these edits, everything else byte-for-byte the template's
    entries in their original slots: mType 2 entries named in `swap` get the new path (same slot / kind),
    entries whose mType is in drop_types or whose name is in drop_names become empty (mType 0) rows,
    mType 5 (start) = pos, mType 24 (spawn set) -> initpos."""
    j = xfs8.to_json(xfs8.XFS(template.data))
    swap = {k.lower(): v for k, v in swap.items()}
    drop_names = {n.lower() for n in drop_names}
    for r in j["root"]["mpArray"]:
        if not r or not r.get("mType"):
            continue
        t, name = r["mType"], (r.get("mListName") or "")
        if t in drop_types or name.lower() in drop_names:
            r.update(mType=0, mListName="", mPara1=0, mPara2=0, mPara3=0, mPara4=0)
        elif name.lower() in swap:
            r["mListName"] = swap[name.lower()]
        elif t == 5:
            r.update(mPara1=pos[0], mPara2=pos[1], mPara3=pos[2])
        elif t == 24 and initpos:
            r["mListName"] = initpos
        elif t in (7, 8) and need_y:
            # area min (7) / max (8); only widened, so s112's tables stay byte-identical
            if t == 7 and r["mPara2"] > need_y[0]:
                r["mPara2"] = int(need_y[0]) - 5000
            if t == 8 and r["mPara2"] < need_y[1]:
                r["mPara2"] = int(need_y[1]) + 5000
    # extra entries (more LP1 collision files) go into the first empty rows; the handler reads rows 0..255
    rows = j["root"]["mpArray"]
    for x in add:
        k = next(i for i, r in enumerate(rows[:256]) if r and not r.get("mType"))
        rows[k].update(x)
    return xfs8.from_json(j)


def areahit_off(area):
    """The area's own rAreaHitLayout (trigger zones: 'SUCCESS AREA JUMP NO' etc.; 1-08 zone 0 jumps to 1-14)
    with every zone moved 10 km away horizontally and 10 km down, so the FSM keeps running but no zone can be
    entered. Zones are a quad (mSetPos0..3, x/z) between mPosY and mPosY + mHeight."""
    p = os.path.join(SRC2, area + "_v.arc")
    e = next(e for e in mtlib.Arc(p).entries if e.type == mtlib.type_id("rAreaHitLayout"))
    j = xfs8.to_json(xfs8.XFS(e.data))
    n = 0
    for z in j["root"]["mpLayoutInfoList"]:
        if not z:
            continue
        n += 1
        z["p->mPosY"] = z["p->mPosY"] - 1000000.0
        for k in ("p->mSetPos0", "p->mSetPos1", "p->mSetPos2", "p->mSetPos3"):
            v = z[k]
            z[k] = [v[0] + 1000000.0, v[1] - 1000000.0, v[2] + 1000000.0] + list(v[3:])
    return e.name, xfs8.from_json(j), n


def areahit_clear(area):
    """Test helper (job 06 D.1a): the area's rAreaHitLayout with zone 0 (1-08: 'area jump to 14', the one that
    clears 1-08) blown up to cover the whole world (x/z +-10 km, y -10 km .. +10 km) and its flag condition removed,
    so the area clears the moment the player is in control. Every other zone is moved out of reach."""
    p = os.path.join(SRC2, area + "_v.arc")
    e = next(e for e in mtlib.Arc(p).entries if e.type == mtlib.type_id("rAreaHitLayout"))
    j = xfs8.to_json(xfs8.XFS(e.data))
    zones = [z for z in j["root"]["mpLayoutInfoList"] if z]
    big = 1000000.0
    for i, z in enumerate(zones):
        if i == 0:
            z["p->mPosY"] = -big
            z["p->mHeight"] = 2 * big
            for k, (x, zz) in zip(("p->mSetPos0", "p->mSetPos1", "p->mSetPos2", "p->mSetPos3"),
                                  ((-big, -big), (-big, big), (big, big), (big, -big))):
                z[k] = [x, -big, zz] + list(z[k][3:])
            z["CHECK FLAG1 CTRL"] = 0
            z["CHECK FLAG1 KIND"] = 0
        else:
            z["p->mPosY"] = z["p->mPosY"] - big
            for k in ("p->mSetPos0", "p->mSetPos1", "p->mSetPos2", "p->mSetPos3"):
                v = z[k]
                z[k] = [v[0] + big, v[1] - big, v[2] + big] + list(v[3:])
    return e.name, xfs8.from_json(j), zones[0].get("SUCCESS AREA JUMP NO")


def empty_scheduler():
    """An LP2 rScheduler (SDL v0x14) with only the 'Root' track and nothing scheduled: the same 53-byte shape
    as LP2's own empty schedulers (e.g. tool\\scheduler\\Obj\\aArea_1_08_Obj_windows). Used to stop the borrowed
    area's Scr scheduler from placing its scenery models."""
    out = bytearray(b"SDL\0")
    out += struct.pack("<HHII", 0x14, 1, 0xE51C20F4, 1000)   # version, track count, type hash, frames
    out += struct.pack("<III", 0, 0x30, 1)                    # ?, string table offset, root flags
    out = out.ljust(0x30, b"\0")
    out += b"Root\0"
    return bytes(out)


class MergedCollision:
    """Several LP1 collision files as one (faces with global vertex numbers, verts, bbox)."""

    def __init__(self, cols):
        self.faces, self.verts = [], []
        for c in cols:
            base = len(self.verts)
            self.verts += c.verts
            self.faces += [(x + base, y + base, z + base, at) for x, y, z, at in c.faces]
        self.bbox = tuple(min(c.bbox[k] for c in cols) for k in range(3)) + \
            tuple(max(c.bbox[k + 3] for c in cols) for k in range(3))


def lp1_collisions(arc):
    """[(our path, LP1 slot, kind 1 walk / 2 bullet, entry)] from the stage's own rScrList (mType 2), in list order;
    falls back to the names (atari* = walk, tama* = bullet) when the list doesn't name a collision."""
    by = {e.name.lower(): e for e in arc.entries if e.type == mtlib.lp1_type_id("rCollision")}
    out = []
    for e in arc.entries:
        if e.type == mtlib.lp1_type_id("rScrList"):
            for r in xfs8.XFS(e.data).root["mpArray"]:
                if r and r.get("mType") == 2 and (r.get("mListName") or "").lower() in by:
                    out.append(("lpc\\" + by[r["mListName"].lower()].name, r["mPara1"], r["mPara2"],
                                by[r["mListName"].lower()]))
    if not out:
        for i, e in enumerate(by.values()):
            out.append(("lpc\\" + e.name, i, 2 if "tama" in e.name.lower() else 1, e))
    return out


CLASS_FOR_MTYPE = {12: "rObjSet", 25: "rObjSet", 30: "rAIWayPoint", 31: "rIntelligenceBox", 29: "rAINavigationMeshList",
                   36: "rArchive", 39: "rArchive", 13: "rAreaHitLayout", 14: "rAreaSetLayout"}


def objset_manifest(a):
    """Thermal's LP1 objects for this stage (lpc\\<stage>\\objset_manifest.json, written by lp1_osf.py), as
    (script-list rows to add, area entries to replace {mType: path}, extra redirect lines). Accepted keys:
      "files" / "scrlist": [{"path" or "mListName", "mType", "mPara1".."mPara4", "class"}]
      "replace": {"<mType>": "<path>"}   e.g. LP1 route nodes for 30 instead of 1-08's
      "resources": [{"class", "path"}]   other things to make loadable (identity redirect lines)
    Missing file -> ([], {}, [])."""
    f = os.path.join(a.out, a.stage, "objset_manifest.json")
    if not os.path.exists(f):
        return [], {}, [], None
    m = json.load(open(f, encoding="utf-8"))
    rows, repl, lines = [], {}, []
    for e in (m.get("files") or []) + (m.get("scrlist") or []):
        path = e.get("mListName") or e.get("path")
        mt = int(e.get("mType", 0))
        if not path or not mt:
            continue
        if e.get("replace"):
            repl[mt] = path
        else:
            rows.append(dict(mType=mt, mListName=path, mPara1=e.get("mPara1", 0), mPara2=e.get("mPara2", 0),
                             mPara3=e.get("mPara3", 0), mPara4=e.get("mPara4", 0)))
        cls = e.get("class") or CLASS_FOR_MTYPE.get(mt)
        if cls:
            lines.append("%s\t%s\t%s" % (cls, path, path))
    for k, v in (m.get("replace") or {}).items():
        repl[int(k)] = v
        cls = CLASS_FOR_MTYPE.get(int(k))
        if cls:
            lines.append("%s\t%s\t%s" % (cls, v, v))
    for r in m.get("resources") or []:
        if r.get("class") and r.get("path"):
            lines.append("%s\t%s\t%s" % (r["class"], r["path"], r["path"]))
    return rows, repl, lines, f


def build_walk(a, arc, pos, ang, man, area="aArea_1_08"):
    """Walk test on the area a fresh profile reaches (prologue playable part aArea_1_08, map scr\\Area6\\a601).
    Everything is in lpc\\<stage>\\walk_<area>\\ plus lpc\\redirect_walk.txt (and redirect_walk_min.txt)."""
    sub = "lpc\\%s\\walk_%s" % (a.stage, area)
    outdir = os.path.join(a.out, a.stage, "walk_" + area)
    lc = lp1_collisions(arc)
    walk_e = [e for _, _, kind, e in lc if kind == 1]
    bullet_e = [e for _, _, kind, e in lc if kind == 2]
    prim = [next(x for x in lc if x[2] == 1), next(x for x in lc if x[2] == 2)]
    # 1-08 uses slots 0 (walk), 1 (bullet) and 15 (the VS); extra LP1 collisions get 2, 3, ... (never 15)
    free = iter(s for s in range(2, 15))
    extra_cols = [(path, (next(free), kind, 0, 0)) for path, slot, kind, e in lc if (path, slot, kind, e) not in prim]
    cols = [(prim[0][0], (0, 1, 0, 0)), (prim[1][0], (1, 2, 0, 0))] + extra_cols
    walk_col = MergedCollision([lp1_geo.Lp1Collision(e.data) for e in walk_e])
    walk_bbox = walk_col.bbox
    # 26 (area flag) and 22 (SceneBox: fog / light zones) from the template; 7/8 (area min/max) with a y range
    # that covers LP1 s112 (-4261 .. 12114; the template's is -10000 .. 10000).
    rsl = build_scrlist(lp2_template(area, "rScrList"), a.stage, pos, ang, cols, initpos=sub + "\\InitPos",
                        keep=(26, 22), bounds_y=(-30000, 30000))
    write(os.path.join(outdir, "ScrList.rsl"), rsl)
    ips, nips = build_initpos(lp2_template(area, "rInitPosSet"), pos, walk_col)
    write(os.path.join(outdir, "InitPos.ips"), ips)
    write(os.path.join(outdir, "Scr_empty.sdl"), empty_scheduler())
    man["staged"] += [dict(path=sub + "\\ScrList", kind="rsl", area=area),
                      dict(path=sub + "\\InitPos", kind="ips", positions=nips),
                      dict(path=sub + "\\Scr_empty", kind="sdl", why="hides the borrowed area's scenery models")]
    lines = [
        "# LP1 %s walk test on %s (prologue playable part; map scr\\Area6\\a601). Generated by build_stage.py." % (a.stage, area),
        "# The script list is the only thing that registers the area's collision (mType 2 -> sPlanetCollision),",
        "# Havok world (mType 15), objects and enemies (ObjSet), triggers and the area FSM. Ours lists only LP1's",
        "# walk + bullet collision, the LP1 start and the spawn set, so LP2's a601 collision is never registered.",
        "rScrList\tTool\\ScrList\\%s\t%s\\ScrList" % (area, sub),
        "# Optional: hide a601's scenery models (they have no collision; walking ignores them). Remove to see them.",
        "rScheduler\ttool\\scheduler\\Scr\\%s_Scr_windows\t%s\\Scr_empty" % (area, sub),
        "# Identity lines: the files below are named by our script list; listing them here only makes LPC.log say",
        "# 'lp1: ... ok' or 'FAILED (null)' for each one.",
    ] + ["rCollision\t%s\t%s" % (c[0], c[0]) for c in cols] + [
        "rInitPosSet\t%s\\InitPos\t%s\\InitPos" % (sub, sub),
    ]
    write(os.path.join(a.out, T(a, "redirect_walk.txt")), ("\r\n".join(lines) + "\r\n").encode())
    # Fallback if the script-list redirect misbehaves: keep LP2's list, swap only what it loads.
    # Objects / enemies / triggers of 1-08 stay (at LP2 positions), so this is not a clean test.
    lines_min = [
        "# FALLBACK walk test on %s: LP2's own script list, with its collision / spawn / Havok swapped." % area,
        "# The Havok target doesn't exist: the loader (0x0084BD60) accepts null and registers no Havok world.",
        "# Model\\Vs\\vscc\\vscc stays: it is the prologue VS's own collision (slot 15), moved with the VS.",
        "rCollision\tscr\\Area6\\a601\\ataria601\t%s" % cols[0][0],
        "rCollision\tscr\\area6\\a601\\tamaa601\t%s" % cols[1][0],
        "rHkCollision\thavokdata\\hava601\tlpc\\none\\hava601",
        "rInitPosSet\ttool\\InitPos\\%s\t%s\\InitPos" % (area, sub),
        "rScheduler\ttool\\scheduler\\Scr\\%s_Scr_windows\t%s\\Scr_empty" % (area, sub),
    ]
    write(os.path.join(a.out, T(a, "redirect_walk_min.txt")), ("\r\n".join(lines_min) + "\r\n").encode())
    vis = other_table(a, "visible")
    vlines = [l for l in open(vis, encoding="latin1").read().splitlines() if l and not l.startswith("#")] \
        if vis else []
    ident = [l for l in lines[7:] if not l.startswith("#")]
    # Walk + visible: our script list plus track B's scenery table (its Scr scheduler replaces our empty one).
    # NOTE (main session, 2026-10-30 20:02): this one crashed on 1-08's next vfunc_06 (free of a garbage pointer
    # in MtObject::dtor). The reduced list is suspected; the 'keep' variants below keep 1-08's own entries.
    if vlines:
        both = ["# Walk + visible: LP1 collision / spawn (build_stage.py) + LP1 scenery (track B's redirect_visible.txt,",
                "# copied when build_stage.py ran; re-run build_stage.py after stage_mod.py changes it).",
                "# CRASHED in-game 2026-10-30 (reduced script list). Use redirect_walk_keep*_visible.txt.",
                lines[4]] + ident + vlines
        write(os.path.join(a.out, T(a, "redirect_walk_visible.txt")), ("\r\n".join(both) + "\r\n").encode())

    # 'keep' variants: 1-08's own script list, entry for entry, with only the edits listed (see edit_scrlist).
    # Ordered from closest-to-LP2 (most likely to run) to cleanest test; run them in this order.
    tpl = lp2_template(area, "rScrList")
    swap = {"scr\\Area6\\a601\\ataria601": cols[0][0], "scr\\area6\\a601\\tamaa601": cols[1][0]}
    add_rows = [dict(mType=2, mListName=path, mPara1=pp[0], mPara2=pp[1], mPara3=0, mPara4=0) for path, pp in extra_cols]
    ah_name, ah_data, ah_n = areahit_off(area)
    write(os.path.join(outdir, "AreaHit_off.ahl"), ah_data)
    man["staged"].append(dict(path=sub + "\\AreaHit_off", kind="ahl", zones=ah_n,
                              why="1-08's trigger zones moved 10 km away (zone 0 = area jump to 1-14)"))
    notrig = dict(swap, **{ah_name: sub + "\\AreaHit_off"})
    hk = "lpc\\havokdata\\hav%s" % a.stage
    notrig_hk = dict(notrig, **{"havokdata\\hava601": hk})
    # partner-AI navigation mesh from the LP1 walk collision (lp1_lnv.py), replacing 1-08's (ScrList mType 29)
    import lp1_lnv
    lnv_name, lnv_tpl = lp1_lnv.template()
    nv, nt = lp1_lnv.walkable([e.data for e in walk_e], 50.0)
    nmesh = lp1_lnv.build(nv, nt, lp1_lnv.read(lnv_tpl)[0], steps=a.stage != "s112")  # s112: tested mesh kept
    lnv = lp1_lnv.write([nmesh])
    write(os.path.join(outdir, "Navi.lnv"), lnv)
    comps = [len(c) for c in lp1_lnv.components(nmesh)]
    man["staged"].append(dict(path=sub + "\\Navi", kind="lnv", polygons=len(nt), vertices=len(nv),
                              components=len(comps), largest=comps[:5],
                              why="nav mesh for partner AI from LP1 walk collision (slope <= 50 deg)"))
    nav = dict(notrig_hk, **{lnv_name: sub + "\\Navi"})
    nav_nohk = dict(notrig, **{lnv_name: sub + "\\Navi"})
    # job 06: LP1 stages lose 1-08's own enemies, objects, VS and pickups (ObjSets 12/25 and the VS collision), and
    # get Thermal's LP1 objects instead when lpc\\<stage>\\objset_manifest.json exists
    mrows, mrepl, mlines, mfile = objset_manifest(a)
    tplr = xfs8.XFS(tpl.data).root["mpArray"]
    for mt, path in mrepl.items():
        for r in tplr:
            if r and r.get("mType") == mt and r.get("mListName"):
                nav[r["mListName"]] = path
    if mfile:
        man["staged"].append(dict(path=mfile, kind="objset", rows=len(mrows), replaced=sorted(mrepl)))
    variants = [
        ("keep", "a601 collision -> LP1 (same slots), Havok world (15) removed, start + spawn set -> LP1. "
                 "Everything else of 1-08 stays: objects, enemies, VS, triggers, FSM, AI (at LP2 positions).",
         dict(drop_types=(15,))),
        ("keep_noobj", "as 'keep', and the two ObjSets (12 event objects, 25 difficulty pickups) removed: "
                       "no LP2 objects / enemies / VS, so the only collision is LP1's.",
         dict(drop_types=(15, 12, 25), drop_names=("Model\\Vs\\vscc\\vscc",))),
        ("keep_notrig", "as 'keep', and the trigger zones (13, rAreaHitLayout) replaced by AreaHit_off: the same "
                        "zones moved 10 km away, so walking can't clear the area (1-08 zone 0 jumps to 1-14).",
         dict(drop_types=(15,), swap=notrig)),
        ("keep_notrig_hk", "as 'keep_notrig', and the Havok world (15) -> our generated %s.hkx (LP1 bullet "
                           "collision as fixed Havok bodies, no MOPP), so grenades and physics props have a floor." % hk,
         dict(drop_types=(), swap=notrig_hk)),
        ("keep_notrig_hk_nonav", "as 'keep_notrig_hk', and 1-08's navigation mesh list (29, rAINavigationMeshList, "
                                 "at LP2 positions) removed: experiment, does partner AI follow by direct steering "
                                 "when there is no nav mesh at all?",
         dict(drop_types=(29,), swap=notrig_hk)),
        ("keep_notrig_hk_nav_lp2obj", "as 'keep_notrig_hk', and the navigation mesh list (29) -> our Navi.lnv "
                                      "(the job-05 s112 recipe; 1-08's own enemies/objects stay, at LP2 positions)",
         dict(drop_types=(), swap=dict(nav))),
        ("keep_notrig_hk_nav", "LP1 recipe (job 06): as 'keep_notrig_hk_nav_lp2obj' without 1-08's enemies, objects, "
                               "VS and pickups (ObjSets 12/25, VS collision); plus the LP1 objects from "
                               "objset_manifest.json when it exists",
         dict(drop_types=(12, 25), drop_names=("Model\\Vs\\vscc\\vscc",), swap=nav, more=mrows)),
        ("keep_notrig_nav", "as 'keep_notrig_hk_nav' without any area Havok world (15 removed): test variant "
                            "(job 06 D.1a) to separate Havok problems from the rest of the LP1 walk side",
         dict(drop_types=(15,), swap=nav_nohk)),
    ]
    for tag, why, kw in variants:
        d = os.path.join(outdir, tag)
        sw = kw.pop("swap", swap)
        more = kw.pop("more", [])
        write(os.path.join(d, "ScrList.rsl"), edit_scrlist(tpl, pos, sw, initpos=sub + "\\InitPos", add=add_rows + more,
                                                           need_y=None if a.stage == "s112" else (walk_bbox[1], walk_bbox[4]), **kw))
        extra = ["rAreaHitLayout\t%s\\AreaHit_off\t%s\\AreaHit_off" % (sub, sub),
                 "# in case anything else asks for 1-08's trigger zones by their own name:",
                 "rAreaHitLayout\t%s\t%s\\AreaHit_off" % (ah_name, sub)] if "notrig" in tag else []
        if "_hk" in tag:
            extra.append("rHkCollision\t%s\t%s" % (hk, hk))
        if tag.endswith("_nav") or tag.endswith("_nav_lp2obj"):
            extra.append("rAINavigationMeshList\t%s\\Navi\t%s\\Navi" % (sub, sub))
        if more:
            extra += ["# LP1 objects (Thermal's lp1_osf.py, objset_manifest.json):"] + mlines
        man["staged"].append(dict(path="%s\\%s\\ScrList" % (sub, tag), kind="rsl", why=why))
        head = ["# LP1 %s walk test on %s, variant '%s' (build_stage.py): %s" % (a.stage, area, tag, why),
                "rScrList\tTool\\ScrList\\%s\t%s\\%s\\ScrList" % (area, sub, tag)] + ident + extra
        write(os.path.join(a.out, T(a, "redirect_walk_%s.txt" % tag)),
              ("\r\n".join(head + [lines[6]]) + "\r\n").encode())
        if vlines:
            write(os.path.join(a.out, T(a, "redirect_walk_%s_visible.txt" % tag)),
                  ("\r\n".join(head + ["# + track B's redirect_visible.txt (copied when build_stage.py ran)"] + vlines)
                   + "\r\n").encode())

    # Job 06 D.1a: three-way test of the 1-14 CreateInputLayout crash. Each table makes 1-08 clear at once (zone 0 =
    # area jump to 1-14 covers the world), with (1) no LP1 content, (2) the LP1 walk side only, (3) the full table.
    cname, cdata, jump = areahit_clear(area)
    write(os.path.join(outdir, "AreaHit_clear.ahl"), cdata)
    clear = sub + "\\AreaHit_clear"
    hdr = ("# Job 06 D.1a three-way test: 1-08 clears as soon as you are in control (zone 0 = area jump to %s, "
           "made to cover the whole world)." % jump)
    t1 = [hdr, "# (1) vanilla 1-08: no LP1 content at all, only the trigger zone change.",
          "rAreaHitLayout\t%s\t%s" % (cname, clear)]
    write(os.path.join(a.out, T(a, "redirect_clear_vanilla.txt")), ("\r\n".join(t1) + "\r\n").encode())
    def to_clear(l):
        # keep the requested name (our script list asks for ...\AreaHit_off), send it to the clearing zones
        c = l.split("\t")
        return "\t".join(c[:2] + [clear]) if len(c) == 3 and c[0] == "rAreaHitLayout" else l
    walk = open(os.path.join(a.out, T(a, "redirect_walk_keep_notrig_hk_nav.txt")), encoding="latin1").read().splitlines()
    walk = [l for l in walk if l and not l.startswith("#") and not l.lower().startswith("rscheduler\t")]
    t2 = [hdr, "# (2) LP1 walk side only: s112 collision, spawn, Havok floor, nav mesh; LP2 scenery, sky and lights."]
    t2 += [to_clear(l) for l in walk]
    write(os.path.join(a.out, T(a, "redirect_clear_walk.txt")), ("\r\n".join(t2) + "\r\n").encode())
    walk = open(os.path.join(a.out, T(a, "redirect_walk_keep_notrig_nav.txt")), encoding="latin1").read().splitlines()
    walk = [l for l in walk if l and not l.startswith("#") and not l.lower().startswith("rscheduler\t")]
    t4 = [hdr, "# (2b) as (2) without any area Havok world: s112 collision, spawn, nav mesh; LP2 scenery, sky and lights."]
    t4 += [to_clear(l) for l in walk]
    write(os.path.join(a.out, T(a, "redirect_clear_walk_nohk.txt")), ("\r\n".join(t4) + "\r\n").encode())
    env = other_table(a, "env_full")
    if env:
        full = [l for l in open(env, encoding="latin1").read().splitlines() if l and not l.startswith("#")]
        t3 = [hdr, "# (3) the full table (redirect_env_full.txt as it was when build_stage.py ran): walk + scenery + env."]
        t3 += [to_clear(l) for l in full]
        write(os.path.join(a.out, T(a, "redirect_clear_full.txt")), ("\r\n".join(t3) + "\r\n").encode())


def convert_collision(a, arc, man):
    import lp1_sbc
    tamas = [x for x in arc.entries if x.type == mtlib.lp1_type_id("rCollision") and "tama" in x.name.lower()]
    tama_last = tamas[-1] if tamas else None
    for e in arc.entries:
        if e.type != mtlib.lp1_type_id("rCollision"):
            continue
        kind = "tama" if "tama" in e.name.lower() else "atari"
        s, info = lp1_sbc.from_lp1(e.data, kind)
        out = s.write(keep_garbage=False)
        probs = lp1_sbc.verify(lp1_sbc.Sbc.read(out))
        if probs:
            raise RuntimeError("%s: %s" % (e.name, probs[:3]))
        write(os.path.join(a.out, e.name + ".sbc"), out)
        man["converted"].append(dict(path="lpc\\" + e.name, kind="sbc", bytes=len(out), **info))
        if kind == "tama" and e is tama_last:
            # area Havok world for grenades / physics props, from all bullet collision files (lp1_hkx.py)
            import lp1_hkx
            tris, verts = lp1_hkx.triangles_of([x.data for x in tamas])
            hkx, st = lp1_hkx.build(tris, verts, broadphase_for=verts)
            if getattr(a, "hkx_lp1", False):   # Map 2026-11-25: LP1's own havokdata mesh + MOPP, one body (lp1_mopp.py)
                import lp1_mopp
                hkx, (hv, ht, _, code) = lp1_mopp.from_hav(lp1_mopp.lp1_hav(a.stage))
                st = dict(bodies=1, triangles=len(ht), vertices=len(hv), mopp_bytes=len(code), from_lp1_hav=True)
            chk = lp1_hkx.check(hkx)
            if chk["bad"]:
                raise RuntimeError("hkx: %s" % chk["bad"][:3])
            write(os.path.join(a.out, "havokdata", "hav%s.hkx" % a.stage), hkx)
            man["converted"].append(dict(path="lpc\\havokdata\\hav%s" % a.stage, kind="hkx", bytes=len(hkx),
                                         source="lpc\\" + e.name, **st))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--stage", default="s112")
    ap.add_argument("--template", default="aArea_1_01")
    ap.add_argument("--walk-area", default="aArea_1_08", help="area for the walk test ('' = skip)")
    ap.add_argument("--out", default=GAME_LPC)
    # Lead 2026-11-26: LP1's own Havok floor is the default (grenade bounce / rest match LP1; Chris's 1:1 standing order)
    ap.add_argument("--hkx-lp1", dest="hkx_lp1", action="store_true", default=True,
                    help="Havok floor from LP1's own havokdata/havNNN (one body + LP1's MOPP, lp1_mopp.py); the default")
    ap.add_argument("--hkx-sbc", dest="hkx_lp1", action="store_false",
                    help="old floor: lp1_hkx's chunked bodies from the bullet SBC (Map 2026-11-25 A/B)")
    a = ap.parse_args()
    arc = mtlib.Arc(os.path.join(SRC1, a.stage + ".arc"))
    man = dict(stage=a.stage, template=a.template, converted=[], staged=[], missing=[])

    # 1. textures
    lp1_bm, lp1_nm = [], []
    for e in arc.entries:
        if e.type != mtlib.lp1_type_id("rTexture"):
            continue
        out, info = lp1_tex.convert(e.data, e.name)
        chk = lp1_tex.parse_lp2(out)
        assert (chk["w"], chk["h"], chk["mips"]) == (info["w"], info["h"], info["mips_out"]), e.name
        if info["lp2_format"] == lp1_tex.FMT_BGRA8:
            # same as stage_mod.py (job 06): BGRA8 -> BC1. stage_mod writes these same paths; without this a later
            # build_stage.py run put the BGRA8 version back (s211's sky, the LP1 system\filter textures). Drift 11-02.
            import stage_mod
            out = stage_mod.bgra_to_bc1(out)
        rel = "lpc\\" + e.name
        dst = os.path.join(a.out, e.name + ".tex")
        if not (os.path.exists(dst) and open(dst, "rb").read() == out):
            write(dst, out)
        man["converted"].append(dict(path=rel, kind="tex", **{k: info[k] for k in ("w", "h", "fourcc", "lp2_format", "mips_out", "scale_lost")}))
        base = e.name.split("\\")[-1].upper()
        if base.startswith(("S1", "S2")) and "_BM" in base and info["w"] >= 256:
            lp1_bm.append(rel)
        if "_NM" in base:
            lp1_nm.append(rel)

    # 2. stage XFS from LP2 templates (staged: they point at collision files that don't exist yet)
    pos, ang = lp1_start(arc)
    man["lp1_start"] = dict(pos=pos, angle=ang)
    cols = []
    for e in arc.entries:
        if e.type == mtlib.lp1_type_id("rCollision"):
            c = lp1_geo.Lp1Collision(e.data)
            tama = "tama" in e.name.lower()
            cols.append(("lpc\\" + e.name, (1, 2, 0, 0) if tama else (0, 1, 0, 0)))
        elif e.type == mtlib.lp1_type_id("rModel"):
            m = lp1_geo.Lp1Model(e.data)
            man["missing"].append(dict(path="lpc\\" + e.name + ".mod", kind="mod",
                                       why="MOD v0x99 -> v0xC5 writer not built yet (materials/vertex formats)",
                                       meshes=m.nmesh, vertices=m.nvert, triangles=m.unk14))
        elif e.type == mtlib.lp1_type_id("rHkCollision"):
            man["missing"].append(dict(path="lpc\\" + e.name + ".hkx", kind="hkx",
                                       why="Havok packfile v2 (LP1) vs Havok 6.6.0 (LP2); not needed to walk (characters "
                                           "use sCollision / SBC via cScrAdj); only physics bodies use the area Havok world"))
    convert_collision(a, arc, man)
    rsl = build_scrlist(lp2_template(a.template, "rScrList"), a.stage, pos, ang, cols)
    write(os.path.join(a.out, a.stage, "ScrList.rsl"), rsl)
    ips, nips = build_initpos(lp2_template(a.template, "rInitPosSet"), pos)
    write(os.path.join(a.out, a.stage, "InitPos.ips"), ips)
    man["staged"] += [dict(path="lpc\\%s\\ScrList" % a.stage, kind="rsl"),
                      dict(path="lpc\\%s\\InitPos" % a.stage, kind="ips", positions=nips)]

    # 3. redirect tables for the DLL draft (work\lp1-port\dll\lp1_redirect.cpp)
    lp2_scr = os.path.join(SRC2, "nativePC", "arcLp2Xml", "autoArc", a.template + "_scr.arc")
    tex_lines = ["# LPC resource redirects: <class> <TAB> <LP2 path> <TAB> <new path>  (no extensions; case-insensitive)",
                 "# Texture test: %s scenery textures -> LP1 %s textures. Generated by build_stage.py." % (a.template, a.stage)]
    if os.path.exists(lp2_scr):
        bm_i = nm_i = 0
        for e in mtlib.Arc(lp2_scr).entries:
            if e.type != mtlib.type_id("rTexture"):
                continue
            n = e.name.split("\\")[-1].upper()
            if "_BM-" in n and lp1_bm:
                tex_lines.append("rTexture\t%s\t%s" % (e.name, lp1_bm[bm_i % len(lp1_bm)])); bm_i += 1
            elif "_NM-" in n and lp1_nm:
                tex_lines.append("rTexture\t%s\t%s" % (e.name, lp1_nm[nm_i % len(lp1_nm)])); nm_i += 1
    write(os.path.join(a.out, T(a, "redirect_texture_test.txt")), ("\r\n".join(tex_lines) + "\r\n").encode())
    num = int(a.template.split("_")[1]), int(a.template.split("_")[2])
    stage_lines = [
        "# Full-stage redirect for %s -> LP1 %s. Enable only when lpc\\...\\%s.mod and the .sbc files exist." % (a.template, a.stage, a.stage),
        "rScrList\tTool\\ScrList\\%s\tlpc\\%s\\ScrList" % (a.template, a.stage),
        "rScheduler\ttool\\scheduler\\Scr\\%s_Scr_windows\tlpc\\%s\\Scr_windows" % (a.template, a.stage),
        "# (Light / Filter / Effect / Obj / Sound schedulers stay LP2's for the first test)",
    ]
    write(os.path.join(a.out, T(a, "redirect_stage.txt")), ("\r\n".join(stage_lines) + "\r\n").encode())
    man["missing"].append(dict(path="lpc\\%s\\Scr_windows.sdl" % a.stage, kind="sdl",
                               why="LP2 Scr scheduler that places the converted model: patch the template's model paths once the .mod exists"))
    if a.walk_area:
        build_walk(a, arc, pos, ang, man, a.walk_area)
    write(os.path.join(a.out, a.stage, "manifest.json"), json.dumps(man, indent=1).encode())
    print("textures converted:", len(man["converted"]), "| staged:", [s["path"] for s in man["staged"]],
          "| missing:", [m["kind"] for m in man["missing"]], "| start", pos, ang,
          "| texture redirects:", len(tex_lines) - 2)


if __name__ == "__main__":
    main()
