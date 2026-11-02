"""LP1 mission logic survey (Quill, 2026-11-02): per stage, what LP1's mission data does.
Python 3 stdlib only. Reads source-files\\LP1 (read only), writes lp1_mission_survey.json next to this file.

python lp1_mission_survey.py [--zones]      (--zones also prints every non-empty zone, compact)

What LP1's mission logic is made of (see notes\\lp1-missions.md):
  rAreaHitLayout   tool\\mission<m>0\\s<stage>   in s<stage>.arc        trigger zones (messages, checkpoints, stage
                                                                       jumps, preload, events, flags, filter)
  rAreaSetLayout   tool\\mission<m>0\\s<area>    in m<m>0_s<area>.arc   spawn / despawn zones (ObjSet groups, flags)
  rObjSet          same pack                                          boss records (+0x14) and objects with a
                                                                       destroy flag (Om userData[9])
  code             work\\structure\\lp1\\stage_special_code.csv          functions comparing the current stage code
Zone semantics (LP1 sAreaHit 0x00656E00 / 0x00656980 / 0x00656C60; sAreaSet 0x0065BB40 / 0x0065BAF0):
  SUCCESS bits  1 message, 2 area jump (stage change), 4 preload stage, 8 real-time event, 0x10 puppet demo,
                0x40 flag op (CTRL 0 clear / 1 set / 2 toggle), 0x80 ObjSet (AreaSet), 0x100 filter set,
                0x200 continue point, 0x400 stage special (s412 / s603 / s612)
  CHECK bits    2 action button, 4 flag1, 8 flag2 (CTRL 1 = must be set, 0 = must be clear), 0x10 riding a VS
  flag KIND     0..7 global event words, 8..15 mission event words [0..7] (15/31 = mission clear),
                0x18 system, 0x19 status, 0x1A stop move, 0x1B stop trans, 0x23 data box; bit = 0x80000000 >> NO
"""
import argparse, collections, csv, json, os, sys
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mtlib, lp1_osf
sys.path.insert(0, os.path.join(mtlib.ROOT, "tools", "xfs"))
import xfs8

SRC1 = os.path.join(mtlib.ROOT, "source-files", "LP1")
GEOM = ("p->", "CHECK TARGET ANGLE", "CHECK RANGE  ANGLE", "_class", "_inst", "SHAPE")
SUCC = ((1, "msg"), (2, "jump"), (4, "preload"), (8, "event"), (0x10, "puppet"), (0x40, "flagop"),
        (0x100, "filter"), (0x200, "continue"), (0x400, "special"))
_CL = None


def classes():
    global _CL
    if _CL is None:
        _CL = mtlib.lp1_classes()
    return _CL


def layout(arcfile, clsname):
    """Zone list (dicts, XFS field names) of the first resource of class clsname in an LP1 archive."""
    p = os.path.join(SRC1, arcfile)
    if not os.path.exists(p):
        return []
    for e in mtlib.Arc(p).entries:
        if classes().get(e.type, {}).get("name") == clsname:
            return [z for z in xfs8.XFS(e.data).root["mpLayoutInfoList"] if z]
    return []


def objset(pack):
    p = os.path.join(SRC1, pack + ".arc")
    if not os.path.exists(p):
        return {}
    for e in mtlib.Arc(p).entries:
        if classes().get(e.type, {}).get("name") == "rObjSet":
            return lp1_osf.read_lp1_osf(e.data)
    return {}


def compact(z):
    out = {}
    for k, v in z.items():
        if any(k.startswith(g) for g in GEOM) or v in (0, 0.0, None) or v == [0.0, 0.0, 0.0, 0.0]:
            continue
        if k.startswith("OBJ SET NO") and k != "OBJ SET NO" and v == -1:
            continue
        out[k.strip()] = v
    return out


def stage_list():
    rows = csv.DictReader(open(os.path.join(mtlib.WORK, "structure", "lp1", "mission_tables.csv"), encoding="utf-8"))
    return [("s" + r["name"][5:].lower(), r["table"][7:]) for r in rows if r["table"].startswith("stages:")]


def pack_of(stage, mission):
    m = int(mission[7:9])
    for c in ("m%x0_%sboss" % (m, stage), "m%x0_%s0" % (m, stage[:3])):
        if os.path.exists(os.path.join(SRC1, c + ".arc")):
            return c
    return None


def special_code():
    out = collections.defaultdict(list)
    p = os.path.join(mtlib.WORK, "structure", "lp1", "stage_special_code.csv")
    for r in csv.DictReader(open(p, encoding="utf-8")):
        for s in r["stages"].split():
            out[s].append("%s %s %sB" % (r["address"], r["owner"], r["size"]))
    return out


def survey(print_zones=False):
    spec = special_code()
    res = {}
    for s, mission in stage_list():
        hit = layout(s + ".arc", "rAreaHitLayout")
        c = collections.Counter()
        for z in hit:
            S, C = z["SUCCESS"], z["CHECK"]
            for bit, n in SUCC:
                if S & bit:
                    c[n] += 1
            if C & 0xC:
                c["flagcheck"] += 1
            if C & 0x10:
                c["vs_only"] += 1
            if C & 2:
                c["button"] += 1
            if S & 0x40 and z["SUCCESS FLAG1 KIND"] == 15 and z["SUCCESS FLAG1 NO"] == 31:
                c["clear_zone"] += 1
        pack = pack_of(s, mission)
        aset = layout(pack + ".arc", "rAreaSetLayout") if pack else []
        a = collections.Counter()
        for z in aset:
            if z["SUCCESS"] & 0x80:
                a["spawn" if z["OBJ SET CTRL"] == 0 else "despawn"] += 1
                if z["CHECK"] & 0xC:
                    a["flag_gated"] += 1
            if z["SUCCESS"] & 0x40:
                a["flagop"] += 1
        bosses, destroy, posts = [], 0, 0
        for k, recs in objset(pack).items() if pack else []:
            for r in recs:
                n = lp1_osf.name_of(r["cls"])
                if r["boss"]:
                    bosses.append("%s g%d" % (n, r["group"]))
                if k == "Om" and r["userData"][9]:
                    destroy += 1
                if n == "uOm7100":
                    posts += 1
        res[s] = dict(mission=mission, pack=pack, areahit_zones=len(hit), areahit=dict(c), areaset_zones_in_pack=len(aset),
                      areaset=dict(a), bosses=bosses, destroy_flag_objects=destroy, data_posts_in_pack=posts,
                      special_code=spec.get(s, []))
        if print_zones:
            print("==", s, mission, pack)
            for i, z in enumerate(hit):
                print("  hit %2d %s" % (i, json.dumps(compact(z))))
    return res


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("--zones", action="store_true")
    a = ap.parse_args()
    r = survey(a.zones)
    out = os.path.join(HERE, "lp1_mission_survey.json")
    with open(out, "w", encoding="utf-8", newline="") as f:
        json.dump(r, f, indent=1)
    print("wrote", out, len(r), "stages")
