#!/usr/bin/env python3
r"""Mission inspector: LP1 placements and scripting against ours, on a top-down map (Inspect, 2026-11-25).

    python work\tools\inspector.py s223 [s104 s111 ...] [--out DIR] [--parity DIR]

Writes ONE self-contained HTML page per stage (inline JS/SVG, nothing downloaded) to
work\scratch\inspector\<stage>.html (gitignored: it carries game content; never commit it). Open it in any browser.

What the page shows (the viewing half of a map editor, made to find 1:1 gaps fast; no editing):
  * base map: the stage's generated walk nav mesh (lpc\<stage>\walk_aArea_1_08\Navi.lnv, lp1_lnv.py), shaded by height;
  * placements as switchable layers: LP1's ObjSet records of the stage (m<m>0_s<area>.arc in source-files\LP1, assigned
    to the stage by collision footprint exactly as lp1_osf.py does) and ours (lpc\<stage>\ObjSet_lp1.osf,
    squad\ObjSet_squad.osf, doors.txt). Each LP1 record is matched to ours (doors.txt by its rec=Om[i]; OSF records by
    kind + record id, else nearest of the same kind within 3 m) and marked: missing in ours, extra in ours, moved more
    than 1 m, wrong class (a known remap such as uWp05 -> uWp31 is shown as "remap", not as wrong), other group;
  * live units from Parity's latest compare run (work\scratch\parity\*\<stage>\lp1.json / ours.json, any snap);
  * scripting: LP1 AreaHit (h<n>) and AreaSet (s<n>) zones from lpc\<stage>\mission.json (lp1_mission.py), the
    stage-start real-time script from lpc\lp1_events.json (lp1_events.py), door flags from doors.txt. Click a zone,
    group, flag, record or door: the side panel shows its chain (zone -> flag it sets -> zones / doors / scripts that
    wait on that flag -> groups they wake -> units), each step marked with when Parity saw it in LP1 and in ours
    (seconds after the stage load, from timeline.py's event keys);
  * the Parity checklist rows (notes\lp1-m01-parity.md) of the stage; rows naming a position or a zone get a map pin.

Read-only on every source; needs only Python 3 and the project's own readers (lp1_osf, lp1_lnv, osf, timeline).
"""
import argparse
import glob
import html
import json
import math
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
WORK = os.path.dirname(HERE)
ROOT = os.path.dirname(WORK)
for p in (os.path.join(WORK, "lp1-port"), os.path.join(WORK, "lp1ref"), os.path.join(ROOT, "tools", "osf")):
    sys.path.insert(0, p)

import mtlib          # noqa: E402
import qa_inventory   # noqa: E402
import lp1_osf        # noqa: E402
import lp1_lnv        # noqa: E402
import osf            # noqa: E402

LPC = os.path.join(ROOT, "game", "LP2", "nativePC", "lpc")
OUT = os.path.join(ROOT, "work", "scratch", "inspector")     # main checkout's scratch (gitignored)
PARITY = os.path.join(ROOT, "work", "scratch", "parity")
CHECKLIST = os.path.join(ROOT, "notes", "lp1-m01-parity.md")
KINDS = ["Hm", "Vs", "Ak", "Om", "Wp"]
KIND_OF_LETTER = {"H": "Hm", "V": "Vs", "A": "Ak", "O": "Om", "W": "Wp"}
SQUAD_REMAP = {"uHm04": "uHm41",           # lp1_squad.py leader_remap
               "uAk10": "uAk20"}           # lp1_ak10.py: LP1's uAk10 hosted in LP2's uAk20
MOVED_CM = 100.0
MATCH_CM = 300.0


def r1(v):
    return round(float(v), 1)


def jload(p):
    with open(p, encoding="utf-8") as f:
        return json.load(f)


# ------------------------------------------------------------------ base map
def nav_mesh(stage):
    p = os.path.join(LPC, stage, "walk_aArea_1_08", "Navi.lnv")
    if not os.path.exists(p):
        return None
    m = lp1_lnv.read(open(p, "rb").read())[0]
    V = m["verts"]
    tris = []
    for q in m["polys"]:
        a, b, c = (V[k] for k in q["vi"][:3])
        tris.append([round(a[0]), round(a[2]), round(b[0]), round(b[2]), round(c[0]), round(c[2]),
                     round((a[1] + b[1] + c[1]) / 3.0)])
    return {"src": os.path.relpath(p, ROOT), "tris": tris}


# ------------------------------------------------------------------ LP1 placements
def lp1_records(stage):
    """Every LP1 ObjSet record of the stage's pack placed in this stage (lp1_osf.assign, the converter's own rule)."""
    import hashlib
    packs = qa_inventory.pack_names(stage)
    osfs, seen = [], set()
    for pk in packs:
        for e in mtlib.Arc(os.path.join(lp1_osf.SRC1, pk + ".arc")).entries:
            if e.type == mtlib.lp1_type_id("rObjSet"):
                h = hashlib.md5(e.data).hexdigest()
                if h not in seen:
                    seen.add(h)
                    osfs.append((pk, e.name, lp1_osf.read_lp1_osf(e.data)))
    if not osfs:
        return [], packs, None
    pk, name, lp1 = osfs[0]
    fps = lp1_osf.footprints(lp1_osf.pack_stages(packs[0]))
    out = []
    for k in KINDS:
        recs = lp1[k]
        mine = lp1_osf.assign(stage, [dict(r) for r in recs], lambda r: r["pos"], fps)
        for r in mine:
            d = {"side": "lp1", "k": k, "i": r["index"], "id": r["id"], "cls": lp1_osf.name_of(r["cls"]),
                 "grp": r["group"], "pos": [r1(v) for v in r["pos"]], "yaw": r1(r["angle"][1]),
                 "ud": r["userData"][:10], "think": "0x%08X" % r["think"] if r["think"] else "",
                 "variant": r["variant"]}
            if lp1_osf.is_template(r):
                d["note"] = "pilot template (never spawns by itself)"
                d["tmpl"] = True
            if r.get("_far"):
                d["note"] = "outside the footprint by %d cm" % r["_far"]
            if k in ("Hm", "Vs"):
                d["arms"] = [lp1_osf.name_of(c) for en, c, kd in r["arms"] if en and c]
            out.append(d)
    return out, packs, "%s.arc %s" % (pk, name)


# ------------------------------------------------------------------ ours
def _cls(v):
    return v if isinstance(v, str) else lp1_osf.name_of(v)


def ours_osf(path, src):
    if not os.path.exists(path):
        return []
    j = osf.to_json(open(path, "rb").read())
    out = []
    for k, recs in j["sets"].items():
        for r in recs:
            d = {"side": "ours", "src": src, "k": k, "i": r["#"], "id": r["id"], "cls": _cls(r["unit"]["class"]),
                 "grp": r["group"], "pos": [r1(v) for v in r["position"]], "yaw": r1(r["angle"][1]),
                 "ud": r["userData"][:10], "think": str(r["control"].get("think") or "")}
            if not r["control"].get("enable"):
                d["note"] = "controller off"
            out.append(d)
    return out


def ours_doors(stage):
    p = os.path.join(LPC, stage, "doors.txt")
    out, mirrors = [], []
    if not os.path.exists(p):
        return out, mirrors
    for line in open(p, encoding="utf-8", errors="replace"):
        t = line.split()
        if not t or t[0].startswith("#"):
            continue
        if t[0] == "mirror" and len(t) >= 3:
            mirrors.append(" ".join(t[1:]))
            continue
        if t[0] != "door":
            continue
        kv = dict(x.split("=", 1) for x in t[2:] if "=" in x)
        pos = [r1(v) for v in kv.get("pos", "0,0,0").split(",")[:3]]
        m = re.match(r"(\w+)\[(\d+)\]", kv.get("rec", ""))
        d = {"side": "ours", "src": "doors.txt", "k": "Om", "door": int(t[1]), "i": int(t[1]), "id": None,
             "cls": kv.get("cls", "?"), "grp": int(kv["grp"]) if kv.get("grp", "").lstrip("-").isdigit() else None,
             "pos": pos, "yaw": r1(kv.get("ang", "0,0,0").split(",")[1]), "dkind": kv.get("kind", ""),
             "what": kv.get("what", ""), "lp1rec": [m.group(1), int(m.group(2))] if m else None,
             "flags": {f: kv[f].replace(":", "/") for f in ("setflag", "breakflag", "flag") if f in kv}}
        if "breakzone" in kv:
            d["breakzone"] = kv["breakzone"]
        out.append(d)
    return out, mirrors


def match(lp1, ours, remaps):
    """Pair LP1 records with ours. Returns ours index per LP1 record (or None) and the diff status."""
    taken = set()
    pair = [None] * len(lp1)
    # 1. doors.txt names its LP1 record
    by_rec = {(r["k"], r["i"]): n for n, r in enumerate(lp1)}
    for j, o in enumerate(ours):
        if o.get("lp1rec"):
            n = by_rec.get(tuple(o["lp1rec"]))
            if n is not None and pair[n] is None:
                pair[n] = j
                taken.add(j)

    def d3(a, b):
        return math.dist(a["pos"], b["pos"])
    # 2. same kind + id, close enough to be the same record (ids repeat between the main set and the squad set)
    cand = []
    for n, a in enumerate(lp1):
        if pair[n] is not None:
            continue
        for j, b in enumerate(ours):
            if j in taken or b["k"] != a["k"]:
                continue
            dist = d3(a, b)
            same_cls = b["cls"] == a["cls"] or b["cls"] == remaps.get(a["cls"])
            if b.get("id") == a["id"] and dist < 2000:
                cand.append((0 if same_cls else 1, dist, n, j))
            elif dist < MATCH_CM:
                cand.append((2 if same_cls else 3, dist, n, j))
    for _, dist, n, j in sorted(cand):
        if pair[n] is None and j not in taken:
            pair[n] = j
            taken.add(j)
    for n, a in enumerate(lp1):
        j = pair[n]
        issues = []
        if j is None:
            a["diff"] = ["missing"]
            continue
        b = ours[j]
        a["ours"] = j
        b["lp1"] = n
        if b["cls"] != a["cls"]:
            issues.append("remap" if remaps.get(a["cls"]) == b["cls"] else "class")
        dist = d3(a, b)
        if dist > MOVED_CM:
            issues.append("moved")
            a["moved_cm"] = round(dist)
        if b.get("grp") is not None and b["grp"] != a["grp"]:
            if a.get("tmpl") and b["grp"] == 127:
                b["note"] = "pilot template: group %d -> 127 by design (lp1_osf.lp2_record)" % a["grp"]
            else:
                issues.append("group")
        a["diff"] = issues or ["same"]
        b["diff"] = a["diff"]
    for b in ours:
        if "lp1" not in b:
            b["diff"] = ["extra"]


# ------------------------------------------------------------------ live units (Parity)
RUN = None   # run selector (Retour 2026-11-26): a run folder name under base (or a path to one); None = the newest


def parity_run(stage, base):
    """The newest Parity compare run of the stage that has both sides with snaps (only the RUN folder when set)."""
    best = None
    if RUN:
        cands = [os.path.join(RUN if os.path.isabs(RUN) else os.path.join(base, RUN), stage)]
    else:
        cands = glob.glob(os.path.join(base, "*", stage)) + glob.glob(os.path.join(ROOT, "work", "scratch", "compare", stage))
    for d in cands:
        a, b = os.path.join(d, "lp1.json"), os.path.join(d, "ours.json")
        if not (os.path.exists(a) and os.path.exists(b)):
            continue
        try:
            ja, jb = jload(a), jload(b)
        except (OSError, ValueError):
            continue
        if not (ja.get("snaps") and jb.get("snaps")):
            continue
        t = max(os.path.getmtime(a), os.path.getmtime(b))
        if best is None or t > best[0]:
            best = (t, d, ja, jb)
    return best


def live_snaps(ja, jb, remaps):
    out = {}
    for name in ja["snaps"]:
        if name not in jb["snaps"]:
            continue
        sides = {}
        for side, j in (("lp1", ja), ("ours", jb)):
            sides[side] = [{"ref": u.get("ref"), "cls": u.get("lp1_class") or u.get("class"), "k": KIND_OF_LETTER.get(u.get("k"), u.get("k")),
                            "grp": u.get("group"), "pos": [r1(v) for v in u["pos"]], "life": u.get("life"),
                            "dormant": u.get("dormant")} for u in j["snaps"][name] if u.get("pos")]
        # greedy nearest of the same class within 3 m
        cand = []
        for n, a in enumerate(sides["lp1"]):
            for m, b in enumerate(sides["ours"]):
                if a["cls"] == b["cls"] or remaps.get(a["cls"]) == b["cls"]:
                    dd = math.dist(a["pos"], b["pos"])
                    if dd < MATCH_CM:
                        cand.append((dd, n, m))
        ua, ub = set(), set()
        for dd, n, m in sorted(cand):
            if n in ua or m in ub:
                continue
            ua.add(n)
            ub.add(m)
            sides["lp1"][n]["diff"] = "moved" if dd > MOVED_CM else "same"
            sides["ours"][m]["diff"] = sides["lp1"][n]["diff"]
        for u in sides["lp1"]:
            u.setdefault("diff", "missing")
        for u in sides["ours"]:
            u.setdefault("diff", "extra")
        out[name] = sides
    return out


def seen_events(stage, ja, jb):
    """{key: {"lp1": first seconds after the stage load, "ours": ...}} with timeline.py's keys (zone h30, flag 13/1=1,
    group 20, msg 2:4, voice 4, music, se, kill <class>)."""
    try:
        import timeline
    except Exception as e:      # noqa: BLE001
        return {}, "timeline.py not importable: %s" % e
    out = {}
    for side, j, norm in (("lp1", ja, timeline.norm_lp1), ("ours", jb, timeline.norm_ours)):
        try:
            ev = norm(j["events"], stage)
        except Exception as e:  # noqa: BLE001
            return out, "timeline.%s failed: %s" % (norm.__name__, e)
        t0 = None
        for t, cat, key, e in ev:
            if cat == "load" and key == stage:
                t0 = t
                break
        if t0 is None:
            t0 = ev[0][0] if ev else 0.0
        for t, cat, key, e in ev:
            if cat in ("tp", "load", "spawn") or t < t0:
                continue
            k = "%s %s" % (cat, key)
            out.setdefault(k, {}).setdefault(side, round(t - t0, 1))
    return out, None


# ------------------------------------------------------------------ scripting
def rt_script(code, start, limit=400):
    """Every instruction reachable from `start` (calls, branches, jumps followed), in address order."""
    todo, seen = [start], {}
    while todo and len(seen) < limit:
        a = todo.pop()
        while a in code and a not in seen:
            x = code[a]
            seen[a] = x
            for v in x["args"]:
                t = "0x%08X" % v
                if x["name"] in ("call", "branch", "jump", "startCtx") and t in code:
                    todo.append(t)
            if x["name"] in ("end", "ret", "jump"):
                break
            a = x["next"]
    out = []
    for a in sorted(seen, key=lambda s: int(s, 16)):
        x = seen[a]
        out.append({"a": a, "op": x["name"], "args": x["args"]})
    return out


def scripts(stage, mj):
    p = os.path.join(LPC, "lp1_events.json")
    if not os.path.exists(p):
        return []
    ev = jload(p)
    code, tables = ev["rt"]["code"], ev["rt"]["tables"]
    out = []
    try:
        import lp1_events
        starts = lp1_events.RT_STAGE_START.get(stage, [])
    except Exception:           # noqa: BLE001
        starts = []
    for a in starts:
        out.append({"id": "rt:start", "name": "stage start script 0x%08X (cScr%s load)" % (a, stage[1:]),
                    "code": rt_script(code, "0x%08X" % a)})
    for z in mj.get("hit", []) + mj.get("set", []):
        e = z.get("event")
        if not e:
            continue
        lst = tables.get(str(e["kind"]), [])
        if e["index"] < len(lst):
            out.append({"id": "rt:%d:%d" % (e["kind"], e["index"]),
                        "name": "real-time event %d/%d (%s)" % (e["kind"], e["index"], lst[e["index"]]),
                        "code": rt_script(code, lst[e["index"]])})
    return out


def zones(mj):
    out = []
    for src, pre in (("hit", "h"), ("set", "s")):
        for z in mj.get(src, []):
            d = {"id": "%s%d" % (pre, z["index"]), "src": src, "check": z.get("check", 0), "success": z.get("success", 0),
                 "shape": z.get("shape"), "y": r1(z.get("posY", 0)), "h": r1(z.get("height", 0)),
                 "r": r1(z.get("radius", 0)), "pts": [[r1(p[0]), r1(p[2])] for p in z.get("pts", [])],
                 "c": [r1(v) for v in z.get("centre", [0, 0, 0])]}
            for k in ("flag1", "flag2", "flagop", "trigger", "msg", "cont", "jump", "event", "puppet", "preload",
                      "objset", "filter"):
                if k in z:
                    d[k] = z[k]
            out.append(d)
    return out


# ------------------------------------------------------------------ Parity checklist
STATUS_RX = re.compile(r"\b(MATCH|GAP|UNKNOWN)\b[^|]*")
POS_RX = re.compile(r"\((-?\d+(?:\.\d+)?),\s*(-?\d+(?:\.\d+)?),\s*(-?\d+(?:\.\d+)?)\)")
ZONE_RX = re.compile(r"(?<![\w/])([hs]\d{1,2})(?![\w/])")


def checklist(stage):
    rows = []
    if not os.path.exists(CHECKLIST):
        return rows
    for line in open(CHECKLIST, encoding="utf-8"):
        if not line.startswith("|"):
            continue
        cells = [c.strip() for c in line.strip().strip("|").split("|")]
        if not cells or not re.match(r"\*?\*?%s-[A-Z]{2}\d+" % stage, cells[0]):
            continue
        rid = cells[0].strip("*")
        status = ""
        for c in cells[1:]:
            m = STATUS_RX.search(c)
            if m and c.startswith(("MATCH", "GAP", "UNKNOWN", "**MATCH", "**GAP", "**UNKNOWN")):
                status = c.strip("*")
                break
        text = " | ".join(cells[1:])
        pos = [[float(a), float(b), float(c)] for a, b, c in POS_RX.findall(text)]
        zs = sorted(set(ZONE_RX.findall(text)), key=lambda s: (s[0], int(s[1:])))
        rows.append({"id": rid, "status": status, "text": text, "pos": pos[:6], "zones": zs})
    return rows


# ------------------------------------------------------------------ page
# The ObjSet the game really loads: each layer is a superset of the one before and is put in front of the stage's
# tables by the DLL when its switch is on (both default on): [LP1Test] Ak10=1 (lp1_ak10.py: squad + the 3 uAk10 in
# uAk20 hosts), Squad=1 (lp1_squad.py: lp1_osf.py's set + Wayne's squad), else lp1_osf.py's own.
OBJSET_LAYERS = [("ak10", "ak10\\ObjSet_ak10.osf"), ("squad", "squad\\ObjSet_squad.osf"), ("lp1", "ObjSet_lp1.osf")]


def effective_objset(stage, want="auto"):
    for name, rel in OBJSET_LAYERS:
        if (want == "auto" or want == name) and os.path.exists(os.path.join(LPC, stage, rel)):
            return rel
    return "ObjSet_lp1.osf"


def build(stage, parity_base, objset="auto"):
    mj_path = os.path.join(LPC, stage, "mission.json")
    if not os.path.exists(mj_path):
        raise SystemExit("%s: no %s (run lp1_mission.py first)" % (stage, mj_path))
    mj = jload(mj_path)
    lp1, packs, lp1_src = lp1_records(stage)
    osf_rel = effective_objset(stage, objset)
    ours = ours_osf(os.path.join(LPC, stage, osf_rel), osf_rel)
    doors, mirrors = ours_doors(stage)
    ours += doors
    remaps = dict(lp1_osf.REMAP)
    remaps.update(lp1_osf.PICKUP_REMAP)
    remaps.update(SQUAD_REMAP)
    match(lp1, ours, remaps)
    skipped = {}
    try:
        man = jload(os.path.join(LPC, stage, "objset_manifest.json"))
        for k, v in man.get("report", {}).get("skipped", {}).items():
            skipped[k.split()[0]] = k
    except (OSError, ValueError):
        pass
    for a in lp1:
        if a["diff"] == ["missing"] and a["cls"] in skipped:
            a["why"] = "lp1_osf skipped: " + skipped[a["cls"]]
    run = parity_run(stage, parity_base)
    live, seen, seen_err, run_info = {}, {}, None, None
    if run:
        t, d, ja, jb = run
        live = live_snaps(ja, jb, remaps)
        seen, seen_err = seen_events(stage, ja, jb)
        run_info = {"dir": os.path.relpath(d, ROOT), "lp1": ja.get("started"), "ours": jb.get("started")}
    data = {
        "stage": stage, "mission": mj.get("mission_name"), "packs": packs, "lp1_src": lp1_src, "ours_src": osf_rel,
        "nav": nav_mesh(stage), "lp1": lp1, "ours": ours, "mirrors": mirrors,
        "zones": zones(mj), "scripts": scripts(stage, mj), "messages": mj.get("messages", {}),
        "start": mj.get("start"), "continues": mj.get("continues"), "next": mj.get("next"),
        "start_groups": sorted({0} | {int(g) for g in (mj.get("start_groups") or [])}),
        "live": live, "seen": seen, "seen_err": seen_err, "run": run_info,
        "checklist": checklist(stage),
        "audit": audit_verdicts(stage),
        "generated": __import__("time").strftime("%Y-%m-%d %H:%M"),
    }
    return data


def audit_verdicts(stage):
    """audit.py's verdicts for this stage (work\\scratch\\audit\\<stage>.json), if it has run: the page colours each
    difference by verdict and shows the reasoning on click (Auditor 2026-11-25)."""
    try:
        return jload(os.path.join(ROOT, "work", "scratch", "audit", stage + ".json")).get("page") or []
    except (OSError, ValueError):
        return []


def page(data):
    blob = json.dumps(data, separators=(",", ":")).replace("</", "<\\/")
    title = "Inspector %s" % data["stage"]
    return PAGE.replace("%%TITLE%%", html.escape(title)).replace("%%DATA%%", blob)


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("stages", nargs="+")
    ap.add_argument("--out", default=OUT)
    ap.add_argument("--parity", default=PARITY, help="folder with Parity's runs (<run>\\<stage>\\lp1.json, ours.json)")
    ap.add_argument("--objset", default="auto", choices=["auto", "ak10", "squad", "lp1"],
                    help="our ObjSet layer (auto = the one the game loads with the default switches)")
    a = ap.parse_args(argv)
    os.makedirs(a.out, exist_ok=True)
    for st in a.stages:
        d = build(st.lower(), a.parity, a.objset)
        p = os.path.join(a.out, "%s.html" % d["stage"])
        with open(p + ".tmp", "w", encoding="utf-8") as f:
            f.write(page(d))
        os.replace(p + ".tmp", p)
        n_diff = sum(1 for r in d["lp1"] if r["diff"] not in (["same"], ["remap"])) + sum(1 for r in d["ours"] if r["diff"] == ["extra"])
        n_remap = sum(1 for r in d["lp1"] if r["diff"] == ["remap"])
        print("%s: %d LP1 records, %d ours, %d differences (+%d known remaps), %d zones, %d checklist rows, live run %s -> %s" % (
            d["stage"], len(d["lp1"]), len(d["ours"]), n_diff, n_remap, len(d["zones"]), len(d["checklist"]),
            d["run"]["dir"] if d["run"] else "none", p))
        if d["seen_err"]:
            print("  note:", d["seen_err"])


PAGE = r"""<!doctype html>
<html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>%%TITLE%%</title>
<style>
:root{--bg:#12161b;--panel:#1b2128;--line:#2c343d;--text:#dfe7ee;--dim:#8796a5;--acc:#ff8a2a;--lp1:#5fb6ff;--ours:#ffd04a;
--miss:#ff4d5e;--extra:#c77dff;--moved:#ffa53a;--cls:#ff5fd2;--same:#5fd38a;--zoneh:#3ad7c8;--zones:#ff7a59}
*{box-sizing:border-box}html,body{margin:0;height:100%;background:var(--bg);color:var(--text);font:13px/1.35 system-ui,Segoe UI,sans-serif}
#app{display:grid;grid-template-columns:220px 1fr 420px;height:100vh}
#left,#right{background:var(--panel);overflow:auto;padding:8px 10px;border-color:var(--line)}
#left{border-right:1px solid var(--line)}#right{border-left:1px solid var(--line)}
#mapwrap{position:relative;overflow:hidden}svg{width:100%;height:100%;display:block;cursor:grab}
h1{font-size:15px;margin:2px 0 6px;color:var(--acc)}h2{font-size:12px;text-transform:uppercase;letter-spacing:.06em;color:var(--dim);margin:12px 0 4px}
label{display:block;cursor:pointer;white-space:nowrap}input[type=number]{width:70px;background:#0d1115;color:var(--text);border:1px solid var(--line)}
select{background:#0d1115;color:var(--text);border:1px solid var(--line);max-width:100%}
.sw{display:inline-block;width:10px;height:10px;border-radius:2px;margin-right:4px;vertical-align:-1px}
.tabs{display:flex;flex-wrap:wrap;gap:2px;margin-bottom:6px}.tabs button{background:#0d1115;color:var(--dim);border:1px solid var(--line);padding:3px 7px;cursor:pointer;font:inherit}
.tabs button.on{color:var(--text);border-color:var(--acc)}
.item{padding:3px 4px;border-bottom:1px solid var(--line);cursor:pointer}.item:hover{background:#252d36}
.tag{display:inline-block;padding:0 4px;border-radius:3px;font-size:11px;margin-left:3px;color:#111}
.t-missing{background:var(--miss)}.t-extra{background:var(--extra)}.t-moved{background:var(--moved)}.t-class{background:var(--cls)}
.t-remap{background:#9aa}.t-group{background:#e6e36a}.t-same{background:var(--same)}.t-MATCH{background:var(--same)}.t-GAP{background:var(--miss)}.t-UNKNOWN{background:#9aa}
.chain{margin:0;padding-left:16px}.chain li{margin:2px 0}.seen{font-size:11px;color:var(--dim)}.seen b.y{color:var(--same)}.seen b.n{color:var(--miss)}
a.lk{color:var(--acc);cursor:pointer;text-decoration:underline dotted}
code{font:11px Consolas,monospace;color:#b8c7d6}pre{white-space:pre-wrap;font:11px Consolas,monospace;margin:4px 0}
#tip{position:absolute;pointer-events:none;background:#000c;padding:3px 6px;border-radius:3px;font-size:12px;display:none;white-space:nowrap}
#hud{position:absolute;left:8px;bottom:6px;color:var(--dim);font-size:11px;pointer-events:none}
.small{font-size:11px;color:var(--dim)}
.v-GAP{background:#ff4d5e}.v-REMAP{background:#6fa8ff}.v-NOISE{background:#6b7682}.v-UNVERIFIED{background:#ffc94a}
.why{border-left:3px solid var(--acc);padding:2px 6px;margin:4px 0;background:#0d1115}
</style></head><body>
<div id="app">
<div id="left">
<h1 id="ttl"></h1><div class="small" id="sub"></div>
<h2>Layers</h2>
<label><input type="checkbox" id="L_nav" checked> nav mesh (walk)</label>
<label><input type="checkbox" id="L_lp1" checked><span class="sw" style="background:var(--lp1)"></span>LP1 placements</label>
<label><input type="checkbox" id="L_ours" checked><span class="sw" style="background:var(--ours)"></span>our placements</label>
<label><input type="checkbox" id="L_diff"> differences only</label>
<label><input type="checkbox" id="L_hit" checked><span class="sw" style="background:var(--zoneh)"></span>AreaHit zones (h)</label>
<label><input type="checkbox" id="L_set" checked><span class="sw" style="background:var(--zones)"></span>AreaSet zones (s)</label>
<label><input type="checkbox" id="L_live"> live units (Parity run)</label>
<label><input type="checkbox" id="L_dorm" checked> hide dormant / pooled (at 0,0)</label>
<label><input type="checkbox" id="L_pins" checked> checklist pins</label>
<label><input type="checkbox" id="L_lbl"> labels</label>
<h2>Live snap</h2><select id="snap"></select>
<h2>Kinds</h2><div id="kinds"></div>
<h2>Group</h2><select id="grp"><option value="">all</option></select>
<h2>Height (y, cm)</h2><input type="number" id="ymin" placeholder="min"> .. <input type="number" id="ymax" placeholder="max">
<h2>Legend</h2>
<div class="small"><span class="tag t-missing">missing</span> LP1 only<br><span class="tag t-extra">extra</span> ours only<br>
<span class="tag t-moved">moved</span> &gt; 1 m apart<br><span class="tag t-class">class</span> wrong class<br><span class="tag t-remap">remap</span> known class remap<br>
<span class="tag t-group">group</span> other group<br>circle = LP1, square = ours; ring colour = difference
<div id="vlegend"></div></div>
<h2>Keys</h2><div class="small">drag = pan, wheel = zoom, click = details, F = fit</div>
</div>
<div id="mapwrap"><svg id="map"><g id="vp"><g id="g_nav"></g><g id="g_zone"></g><g id="g_live"></g><g id="g_rec"></g><g id="g_pin"></g><g id="g_sel"></g></g></svg>
<div id="tip"></div><div id="hud"></div></div>
<div id="right">
<div class="tabs" id="tabs"></div>
<div id="pane"></div>
</div>
</div>
<script id="data" type="application/json">%%DATA%%</script>
<script>
"use strict";
const D=JSON.parse(document.getElementById('data').textContent);
const $=id=>document.getElementById(id);
const NS='http://www.w3.org/2000/svg';
const esc=s=>String(s).replace(/[&<>"]/g,c=>({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;'}[c]));
const KCOL={Hm:'#5fb6ff',Vs:'#8bd45f',Ak:'#ff6b6b',Om:'#c9b38a',Wp:'#e2e2e2'};
const DCOL={missing:'var(--miss)',extra:'var(--extra)',moved:'var(--moved)',class:'var(--cls)',group:'#e6e36a',remap:'#9aa',same:null};
$('ttl').textContent=D.stage+' — '+(D.mission||'');
const BS=String.fromCharCode(92);
$('sub').innerHTML=esc('LP1 '+(D.lp1_src||'')+' | ours lpc'+BS+D.stage+BS+D.ours_src+' + doors.txt | generated '+D.generated)+(D.run?'<br>live: '+esc(D.run.dir)+' (LP1 '+esc(D.run.lp1)+', ours '+esc(D.run.ours)+')':'<br>no Parity run');
// ---------- indexes
const kinds=['Hm','Vs','Ak','Om','Wp'];const kon={};kinds.forEach(k=>kon[k]=true);
$('kinds').innerHTML=kinds.map(k=>`<label><input type="checkbox" data-k="${k}" checked><span class="sw" style="background:${KCOL[k]}"></span>${k}</label>`).join('');
const groups=new Set();D.lp1.concat(D.ours).forEach(r=>{if(r.grp!=null)groups.add(r.grp)});
[...groups].sort((a,b)=>a-b).forEach(g=>{const o=document.createElement('option');o.value=g;o.textContent=g;$('grp').appendChild(o)});
Object.keys(D.live||{}).forEach(n=>{const o=document.createElement('option');o.value=n;o.textContent=n;$('snap').appendChild(o)});
if(D.live&&D.live.start_all)$('snap').value='start_all';
const zoneById={};D.zones.forEach(z=>zoneById[z.id]=z);
const fk=f=>f.kind+'/'+f.no;
// flag graph: producers / consumers
const flags={};const F=k=>flags[k]||(flags[k]={key:k,set:[],need:[]});
const CTRL_OP=['clear','set','toggle'];
D.zones.forEach(z=>{
 if(z.flagop)F(fk(z.flagop)).set.push({t:'zone',id:z.id,op:CTRL_OP[z.flagop.ctrl]||('ctrl '+z.flagop.ctrl)});
 ['flag1','flag2'].forEach(n=>{if(z[n])F(fk(z[n])).need.push({t:'zone',id:z.id,want:z[n].ctrl?'set':'clear'})});
});
D.scripts.forEach(s=>s.code.forEach(x=>{
 if(x.op==='flagOp')F(x.args[1]+'/'+x.args[2]).set.push({t:'script',id:s.id,op:CTRL_OP[x.args[0]]||('ctrl '+x.args[0]),a:x.a});
 if(x.op==='flagTest')F(x.args[1]+'/'+x.args[2]).need.push({t:'script',id:s.id,want:'test',a:x.a});
}));
D.ours.forEach((r,j)=>{if(!r.flags)return;
 if(r.flags.setflag)F(r.flags.setflag).set.push({t:'ours',id:j,op:'set (door opened)'});
 if(r.flags.breakflag)F(r.flags.breakflag).need.push({t:'ours',id:j,want:'breaks on it'});
 if(r.flags.flag)F(r.flags.flag).need.push({t:'ours',id:j,want:'opens on it'});
});
const groupWake={};D.zones.forEach(z=>{if(z.objset)z.objset.groups.forEach(g=>{(groupWake[g]=groupWake[g]||[]).push({id:z.id,ctrl:z.objset.ctrl})})});
D.scripts.forEach(s=>s.code.forEach(x=>{if(x.op==='killGroup')(groupWake[x.args[0]]=groupWake[x.args[0]]||[]).push({id:s.id,ctrl:'kill (script)',a:x.a})}));
// ---------- seen marks
// LP1's event hook logs only fire-once AreaHit zones (message 0x1, jump 0x2, checkpoint 0x200); ours logs every
// AreaHit zone; neither logs AreaSet zones (their group wake is logged instead). Unlogged = "n/a", not "not seen".
function logged(key,side){const m=key.match(/^zone ([hs])(\d+)$/);if(!m)return true;if(m[1]==='s')return false;
 const z=zoneById[m[1]+m[2]];return side==='ours'||(z&&(z.success&0x203));}
function seen(key){const s=D.seen&&D.seen[key];if(!D.run)return '';
 const f=(v,side)=>v!=null?'<b class="y">+'+v+' s</b>':logged(key,side)?'<b class="n">not seen</b>':'n/a';
 return ` <span class="seen">[LP1 ${f(s&&s.lp1,'lp1')}, ours ${f(s&&s.ours,'ours')}]</span>`;}
// ---------- map
const svg=$('map'),vp=$('vp');let view={x:0,y:0,w:1000,h:1000};
function bounds(){let xs=[],zs=[];
 if(D.nav)D.nav.tris.forEach(t=>{xs.push(t[0],t[2],t[4]);zs.push(t[1],t[3],t[5])});
 D.lp1.concat(D.ours).forEach(r=>{if(r.pos[0]||r.pos[2]){xs.push(r.pos[0]);zs.push(r.pos[2])}});
 D.zones.forEach(z=>{xs.push(z.c[0]);zs.push(z.c[2])});
 if(!xs.length)return {x:-1000,y:-1000,w:2000,h:2000};
 const x0=Math.min(...xs),x1=Math.max(...xs),z0=Math.min(...zs),z1=Math.max(...zs),m=1000;
 return {x:x0-m,y:z0-m,w:x1-x0+2*m,h:z1-z0+2*m};}
function fit(){const b=bounds(),r=svg.clientWidth/svg.clientHeight;let w=b.w,h=b.h;if(w/h<r)w=h*r;else h=w/r;
 view={x:b.x+(b.w-w)/2,y:b.y+(b.h-h)/2,w,h};apply();}
function apply(){svg.setAttribute('viewBox',`${view.x} ${view.y} ${view.w} ${view.h}`);
 const s=view.w/svg.clientWidth;document.documentElement.style.setProperty('--px',s);scaleMarks(s);
 $('hud').textContent=`x ${Math.round(view.x)}..${Math.round(view.x+view.w)}  z ${Math.round(view.y)}..${Math.round(view.y+view.h)}  (1 px = ${(s/100).toFixed(2)} m)`;}
function scaleMarks(s){document.querySelectorAll('[data-r]').forEach(e=>{const r=+e.dataset.r*s;
 if(e.tagName==='circle')e.setAttribute('r',r);else{e.setAttribute('width',2*r);e.setAttribute('height',2*r);e.setAttribute('x',+e.dataset.cx-r);e.setAttribute('y',+e.dataset.cy-r)}});
 document.querySelectorAll('[data-sw]').forEach(e=>e.setAttribute('stroke-width',+e.dataset.sw*s));
 document.querySelectorAll('text[data-fs]').forEach(e=>e.setAttribute('font-size',+e.dataset.fs*s));}
let drag=null;svg.addEventListener('mousedown',e=>{drag={x:e.clientX,y:e.clientY,v:{...view},moved:false};svg.style.cursor='grabbing'});
window.addEventListener('mouseup',()=>{svg.style.cursor='grab';setTimeout(()=>drag=null,0)});
window.addEventListener('mousemove',e=>{if(!drag||e.buttons!==1)return;const s=view.w/svg.clientWidth;
 const dx=e.clientX-drag.x,dy=e.clientY-drag.y;if(Math.abs(dx)+Math.abs(dy)>3)drag.moved=true;
 view.x=drag.v.x-dx*s;view.y=drag.v.y-dy*s;apply();});
svg.addEventListener('wheel',e=>{e.preventDefault();const r=svg.getBoundingClientRect(),s=view.w/svg.clientWidth;
 const wx=view.x+(e.clientX-r.left)*s,wy=view.y+(e.clientY-r.top)*s,f=e.deltaY>0?1.25:0.8;
 view.w*=f;view.h*=f;view.x=wx-(wx-view.x)*f;view.y=wy-(wy-view.y)*f;apply();},{passive:false});
window.addEventListener('keydown',e=>{if(e.key==='f'||e.key==='F')fit()});
window.addEventListener('resize',()=>{const r=svg.clientWidth/svg.clientHeight;view.h=view.w/r;apply()});
function el(tag,attrs,parent){const e=document.createElementNS(NS,tag);for(const k in attrs)e.setAttribute(k,attrs[k]);if(parent)parent.appendChild(e);return e;}
function center(x,z,zoomTo){if(zoomTo){const r=svg.clientWidth/svg.clientHeight;view.w=zoomTo;view.h=zoomTo/r;}
 view.x=x-view.w/2;view.y=z-view.h/2;apply();}
function tipOn(e,t){const tp=$('tip');tp.textContent=t;tp.style.display='block';const r=$('mapwrap').getBoundingClientRect();
 tp.style.left=(e.clientX-r.left+12)+'px';tp.style.top=(e.clientY-r.top+12)+'px';}
function tipOff(){$('tip').style.display='none'}
function clickable(e,fn,tip){e.style.cursor='pointer';e.addEventListener('click',ev=>{if(drag&&drag.moved)return;ev.stopPropagation();fn()});
 if(tip){e.addEventListener('mousemove',ev=>tipOn(ev,tip));e.addEventListener('mouseleave',tipOff)}}
function yok(y){const a=$('ymin').value,b=$('ymax').value;return (a===''||y>=+a)&&(b===''||y<=+b);}
function drawNav(){const g=$('g_nav');g.innerHTML='';if(!$('L_nav').checked||!D.nav)return;
 let ys=D.nav.tris.map(t=>t[6]);const y0=Math.min(...ys),y1=Math.max(...ys)||1;
 const buckets={};D.nav.tris.forEach(t=>{if(!yok(t[6]))return;const b=Math.round(8*(t[6]-y0)/Math.max(1,y1-y0));
  (buckets[b]=buckets[b]||[]).push(`M${t[0]} ${t[1]}L${t[2]} ${t[3]}L${t[4]} ${t[5]}Z`)});
 Object.keys(buckets).forEach(b=>{const l=22+b*5;el('path',{d:buckets[b].join(''),fill:`hsl(210,14%,${l}%)`,stroke:`hsl(210,14%,${l+6}%)`,'data-sw':0.5},g)});}
function recVisible(r){if(!kon[r.k])return false;const gv=$('grp').value;if(gv!==''&&String(r.grp)!==gv)return false;
 if(!yok(r.pos[1]))return false;if($('L_diff').checked&&r.diff&&r.diff[0]==='same')return false;return true;}
// ---------- audit.py verdicts (Auditor): ring colour = verdict when the audit has run
const VCOL={GAP:'#ff4d5e',REMAP:'#6fa8ff',NOISE:'#6b7682',UNVERIFIED:'#ffc94a'};
const AUD=D.audit||[];const audRec={};const audKey={};
AUD.forEach(a=>{if(a.link&&(a.link.t==='lp1'||a.link.t==='ours'))(audRec[a.link.t+':'+a.link.id]=audRec[a.link.t+':'+a.link.id]||[]).push(a);audKey[a.key]=a;});
if(AUD.length)$('vlegend').innerHTML='<br>ring = verdict (audit.py): '+Object.keys(VCOL).map(v=>`<span class="tag v-${v}">${v}</span>`).join(' ');
function recAudit(side,n){const l=audRec[side+':'+n];if(!l)return null;const o=['GAP','UNVERIFIED','REMAP','NOISE'];return l.slice().sort((a,b)=>o.indexOf(a.v)-o.indexOf(b.v))[0];}
function liveAudit(side,u){const parked=Math.abs(u.pos[0])+Math.abs(u.pos[2])<50||u.pos[1]<-10000;
 const why=parked?' (parked)':(side==='ours'&&u.dormant?' (dormant)':'');return audKey['live '+u.cls+' g'+u.grp+' '+side+' '+u.diff+why]||null;}
function audBlock(a){if(!a)return '';return `<div class="why"><span class="tag v-${a.v}">${a.v}</span> ${esc(a.why||'')}`+
 (a.cite&&a.cite.length?`<div class="small">source: ${esc(a.cite.join('; '))}</div>`:'')+(a.settle?`<div class="small">would settle it: ${esc(a.settle)}</div>`:'')+
 (a.owner?`<div class="small">owner: ${esc(a.owner)}</div>`:'')+(a.rows&&a.rows.length?'<div class="small">rows: '+a.rows.map(r=>{const n=D.checklist.findIndex(c=>c.id===r);return n>=0?L('row',n,r):esc(r)}).join(', ')+'</div>':'')+
 (a.ev&&a.ev.length?`<div class="small">evidence: ${esc(a.ev.join('; '))}</div>`:'')+'</div>';}
function diffCol(r){if(AUD.length&&r.diff&&r.diff[0]!=='same'){const a=recAudit(r.side,r.side==='lp1'?D.lp1.indexOf(r):D.ours.indexOf(r));if(a)return VCOL[a.v];}
 if(!r.diff)return null;for(const d of ['missing','extra','class','moved','group','remap'])if(r.diff.includes(d))return DCOL[d];return null;}
function recLabel(r){return (r.side==='lp1'?'LP1 ':'ours ')+r.k+'['+r.i+'] '+r.cls+' g'+r.grp+(r.diff?' — '+r.diff.join(', '):'');}
function drawRecs(){const g=$('g_rec');g.innerHTML='';
 const lb=$('L_lbl').checked;
 if($('L_lp1').checked)D.lp1.forEach((r,n)=>{if(!recVisible(r))return;const [x,,z]=r.pos;
  const dc=diffCol(r);if(r.ours!=null&&r.diff.includes('moved')){const o=D.ours[r.ours];el('line',{x1:x,y1:z,x2:o.pos[0],y2:o.pos[2],stroke:'var(--moved)','data-sw':1.5,'stroke-dasharray':'4 3'},g);}
  if(dc)el('circle',{cx:x,cy:z,'data-r':9,fill:'none',stroke:dc,'data-sw':2.5},g);
  const c=el('circle',{cx:x,cy:z,'data-r':5,fill:KCOL[r.k],stroke:'var(--lp1)','data-sw':1.5},g);
  clickable(c,()=>select({t:'lp1',id:n}),recLabel(r));
  if(lb)el('text',{x:x,y:z,'data-fs':10,fill:'var(--lp1)',dx:0},g).textContent=' '+r.cls+' g'+r.grp;});
 if($('L_ours').checked)D.ours.forEach((r,n)=>{if(!recVisible(r))return;const [x,,z]=r.pos;const dc=diffCol(r);
  if(dc&&r.diff.includes('extra'))el('rect',{'data-cx':x,'data-cy':z,'data-r':9,fill:'none',stroke:dc,'data-sw':2.5},g);
  const c=el('rect',{'data-cx':x,'data-cy':z,'data-r':4,fill:KCOL[r.k],stroke:'var(--ours)','data-sw':1.5,opacity:0.9},g);
  clickable(c,()=>select({t:'ours',id:n}),recLabel(r)+' ('+r.src+')');
  if(lb)el('text',{x:x,y:z,'data-fs':10,fill:'var(--ours)'},g).textContent=' '+r.cls;});}
function zoneShape(z,g,attrs){if(z.shape===2||!z.pts.length)return el('circle',Object.assign({cx:z.c[0],cy:z.c[2],r:z.r||100},attrs),g);
 return el('polygon',Object.assign({points:z.pts.map(p=>p[0]+','+p[1]).join(' ')},attrs),g);}
function zoneTip(z){const a=[];if(z.flagop)a.push(CTRL_OP[z.flagop.ctrl]+' '+fk(z.flagop));if(z.objset)a.push((z.objset.ctrl?'kill':'wake')+' g'+z.objset.groups.join(','));
 if(z.msg)a.push('msg '+z.msg.kind+':'+z.msg.no);if(z.cont)a.push('checkpoint');if(z.jump)a.push('jump '+z.jump.stage);if(z.event)a.push('event');
 const c=[];if(z.flag1)c.push((z.flag1.ctrl?'':'!')+fk(z.flag1));if(z.flag2)c.push((z.flag2.ctrl?'':'!')+fk(z.flag2));
 return z.id+(c.length?' [needs '+c.join(' & ')+']':'')+' → '+(a.join('; ')||'nothing');}
function drawZones(){const g=$('g_zone');g.innerHTML='';const lb=$('L_lbl').checked;
 D.zones.forEach(z=>{if(!$(z.src==='hit'?'L_hit':'L_set').checked)return;if(!yok(z.y)&&!yok(z.y+z.h))return;
  const col=z.src==='hit'?'var(--zoneh)':'var(--zones)';
  const s=zoneShape(z,g,{fill:col,'fill-opacity':0.12,stroke:col,'data-sw':1.5,'stroke-dasharray':z.src==='set'?'6 3':''});
  clickable(s,()=>select({t:'zone',id:z.id}),zoneTip(z));
  el('text',{x:z.c[0],y:z.c[2],'data-fs':11,fill:col,'text-anchor':'middle','pointer-events':'none'},g).textContent=z.id;});}
function drawLive(){const g=$('g_live');g.innerHTML='';if(!$('L_live').checked)return;const sn=D.live&&D.live[$('snap').value];if(!sn)return;
 ['lp1','ours'].forEach(side=>sn[side].forEach((u,n)=>{if(u.k&&kon[u.k]===false)return;if(!yok(u.pos[1]))return;
  if($('L_diff').checked&&u.diff==='same')return;if(liveHidden(u))return;
  const col=side==='lp1'?'var(--lp1)':'var(--ours)';const la=u.diff!=='same'?liveAudit(side,u):null;const dc=la?VCOL[la.v]:DCOL[u.diff];
  const e=el('path',{d:`M${u.pos[0]} ${u.pos[2]}`,stroke:dc||col,'data-sw':side==='lp1'?9:6,'stroke-linecap':side==='lp1'?'round':'square',opacity:0.8},g);
  clickable(e,()=>select({t:'live',side,id:n}),(side==='lp1'?'LP1 live ':'ours live ')+u.cls+' g'+u.grp+' — '+u.diff);}));}
function liveHidden(u){if($('L_dorm').checked&&(u.dormant||Math.abs(u.pos[0])+Math.abs(u.pos[2])<50))return true;const gv=$('grp').value;return gv!==''&&String(u.grp)!==gv;}
function liveDiffs(){const n=$('snap').value,sn=D.live&&D.live[n];if(!sn)return '';
 const rows=[];['lp1','ours'].forEach(side=>sn[side].forEach((u,i)=>{if(u.diff!=='same'&&!liveHidden(u))rows.push([side,u,i])}));
 const cnt={};rows.forEach(([,u])=>cnt[u.diff]=(cnt[u.diff]||0)+1);
 return `<h2>Live units, snap ${esc(n)} (Parity run)</h2><div class="small">LP1 ${sn.lp1.length} units, ours ${sn.ours.length}${$('L_dorm').checked?' (dormant and pooled units at 0,0 hidden)':''}; `+Object.entries(cnt).map(([k,v])=>`<span class="tag t-${k}">${k} ${v}</span>`).join('')+'</div>'+
  rows.map(([side,u,i])=>`<div class="item" data-t="live" data-side="${side}" data-id="${i}">${side==='lp1'?'LP1':'ours'} ${esc(u.cls)} g${u.grp} (${u.pos.map(Math.round).join(', ')}) <span class="tag t-${u.diff}">${u.diff}</span></div>`).join('');}
function drawPins(){const g=$('g_pin');g.innerHTML='';if(!$('L_pins').checked)return;
 D.checklist.forEach((r,n)=>{const pts=r.pos.map(p=>[p[0],p[2]]).concat(r.zones.filter(z=>zoneById[z]).map(z=>[zoneById[z].c[0],zoneById[z].c[2]]));
  pts.forEach(p=>{const col=r.status.startsWith('MATCH')?'var(--same)':r.status.startsWith('GAP')?'var(--miss)':'#9aa';
   const e=el('path',{d:`M${p[0]} ${p[1]}`,stroke:col,'data-sw':12,'stroke-linecap':'round',opacity:0.35},g);
   clickable(e,()=>select({t:'row',id:n}),r.id+' '+r.status);});});}
function drawSel(){const g=$('g_sel');g.innerHTML='';if(!SEL)return;
 const mark=(x,z)=>el('circle',{cx:x,cy:z,'data-r':16,fill:'none',stroke:'var(--acc)','data-sw':3},g);
 hiPts().forEach(p=>mark(p[0],p[1]));
 if(SEL.t==='zone'){const z=zoneById[SEL.id];zoneShape(z,g,{fill:'none',stroke:'var(--acc)','data-sw':3});}
 scaleMarks(view.w/svg.clientWidth);}
function redraw(){drawNav();drawZones();drawLive();drawRecs();drawPins();drawSel();scaleMarks(view.w/svg.clientWidth);}
['L_nav','L_lp1','L_ours','L_diff','L_hit','L_set','L_live','L_dorm','L_pins','L_lbl','grp','snap','ymin','ymax'].forEach(id=>$(id).addEventListener('change',()=>{redraw();if(TAB!=='detail')showTab(TAB)}));
document.querySelectorAll('#kinds input').forEach(i=>i.addEventListener('change',()=>{kon[i.dataset.k]=i.checked;redraw()}));
// ---------- selection + chains
let SEL=null;
function hiPts(){if(!SEL)return [];const t=SEL.t;
 if(t==='lp1'){const r=D.lp1[SEL.id];const p=[[r.pos[0],r.pos[2]]];if(r.ours!=null)p.push([D.ours[r.ours].pos[0],D.ours[r.ours].pos[2]]);return p;}
 if(t==='ours'){const r=D.ours[SEL.id];return [[r.pos[0],r.pos[2]]];}
 if(t==='group')return D.lp1.concat(D.ours).filter(r=>r.grp===SEL.id).map(r=>[r.pos[0],r.pos[2]]);
 if(t==='live'){const u=D.live[$('snap').value][SEL.side][SEL.id];return [[u.pos[0],u.pos[2]]];}
 if(t==='row'){const r=D.checklist[SEL.id];return r.pos.map(p=>[p[0],p[2]]);}
 if(t==='flag'){const f=flags[SEL.id];if(!f)return [];return f.set.concat(f.need).map(n=>n.t==='zone'?[zoneById[n.id].c[0],zoneById[n.id].c[2]]:n.t==='ours'?[D.ours[n.id].pos[0],D.ours[n.id].pos[2]]:null).filter(Boolean);}
 return [];}
function select(s,go){SEL=s;drawSel();showTab('detail');if(go){const p=hiPts();if(SEL.t==='zone'){const z=zoneById[SEL.id];
  const xs=z.pts.map(q=>q[0]),zs=z.pts.map(q=>q[1]);const sz=xs.length?Math.max(Math.max(...xs)-Math.min(...xs),Math.max(...zs)-Math.min(...zs)):2*z.r;
  center(z.c[0],z.c[2],Math.max(4000,sz*3));}else if(p.length)center(p[0][0],p[0][1]);}}
function L(t,id,txt){return `<a class="lk" data-t="${t}" data-id="${esc(id)}">${esc(txt)}</a>`;}
document.addEventListener('click',e=>{const a=e.target.closest('a.lk');if(!a)return;let id=a.dataset.id;const t=a.dataset.t;
 if(t==='lp1'||t==='ours'||t==='group'||t==='row')id=+id;select({t,id},true);});
function grpLink(g){return L('group',g,'group '+g);}
function msgText(m){const k=m.kind+':'+m.no;const t=D.messages[k];return esc(k)+(t?' “'+esc(t.pages.map(p=>p.text).join(' / ').replace(/\n/g,' '))+'”':'');}
function zoneActions(z,depth,visited){let h='';
 if(z.flagop){const k=fk(z.flagop);h+=`<li>${CTRL_OP[z.flagop.ctrl]||z.flagop.ctrl} flag ${L('flag',k,k)}${seen('flag '+k+'='+(z.flagop.ctrl===0?0:1))}${depth<3?flagWaiters(k,depth+1,visited):''}</li>`;}
 if(z.objset){z.objset.groups.forEach(g=>{h+=`<li>${z.objset.ctrl?'kills':'wakes'} ${grpLink(g)}${z.objset.ctrl?'':seen('group '+g)} — ${groupSummary(g)}</li>`;});}
 if(z.msg)h+=`<li>message ${msgText(z.msg)}${seen('msg '+z.msg.kind+':'+z.msg.no)}</li>`;
 if(z.cont)h+=`<li>checkpoint at (${z.cont.pos.map(Math.round).join(', ')})</li>`;
 if(z.jump)h+=`<li>jump to ${esc(z.jump.stage)}</li>`;
 if(z.preload)h+=`<li>preload ${esc(z.preload.stage)}</li>`;
 if(z.event){h+=`<li>real-time event ${z.event.kind}/${z.event.index} (${L('script','rt:'+z.event.kind+':'+z.event.index,'script')})</li>`;}
 if(z.filter)h+=`<li>filter ${z.filter.join(', ')}</li>`;
 return h?'<ul class="chain">'+h+'</ul>':'';}
function flagWaiters(k,depth,visited){visited=visited||new Set();if(visited.has(k))return ' <span class="small">(loop)</span>';visited.add(k);
 const f=flags[k];if(!f||!f.need.length)return ' <span class="small">(nothing in the stage data waits on it)</span>';let h='';
 f.need.forEach(n=>{if(n.t==='zone'){const z=zoneById[n.id];h+=n.want==='set'?`<li>arms zone ${L('zone',z.id,z.id)} (needs it set)${seen('zone '+z.id)}${zoneActions(z,depth,visited)}</li>`
   :`<li>disarms zone ${L('zone',z.id,z.id)} (needs it clear) <span class="small">${esc(zoneTip(z).slice(z.id.length))}</span></li>`;}
  else if(n.t==='ours'){const r=D.ours[n.id];h+=`<li>door ${L('ours',n.id,'#'+r.door+' '+r.cls)} ${esc(r.what||r.dkind)} ${esc(n.want)}</li>`;}
  else h+=`<li>${L('script',n.id,n.id)} tests it at ${esc(n.a)}</li>`;});
 return '<ul class="chain">'+h+'</ul>';}
function groupSummary(g){const a=D.lp1.filter(r=>r.grp===g),b=D.ours.filter(r=>r.grp===g);
 const cnt=l=>{const c={};l.forEach(r=>c[r.cls]=(c[r.cls]||0)+1);return Object.entries(c).map(([k,v])=>v>1?k+'×'+v:k).join(' ')||'none';};
 return `LP1: ${esc(cnt(a))} | ours: ${esc(cnt(b))}`;}
function recDetail(r,n){let h=`<h2>${r.side==='lp1'?'LP1':'ours'} ${esc(r.k)}[${r.i}] ${esc(r.cls)}</h2>`;
 h+=audBlock(recAudit(r.side,r.side==='lp1'?D.lp1.indexOf(r):D.ours.indexOf(r)));
 h+=(r.diff||[]).map(d=>`<span class="tag t-${d}">${d}</span>`).join('')+(r.moved_cm?` ${(r.moved_cm/100).toFixed(1)} m`:'');
 h+=`<div>group ${grpLink(r.grp)} · id ${r.id} · pos (${r.pos.map(Math.round).join(', ')}) · yaw ${r.yaw}</div>`;
 if(r.src)h+=`<div class="small">from ${esc(r.src)}</div>`;
 if(r.think)h+=`<div class="small">think ${esc(r.think)}</div>`;
 if(r.arms&&r.arms.length)h+=`<div class="small">arms ${esc(r.arms.join(', '))}</div>`;
 if(r.ud)h+=`<div class="small">userData ${esc(r.ud.join(' '))}</div>`;
 if(r.note)h+=`<div class="small">${esc(r.note)}</div>`;if(r.why)h+=`<div class="small">${esc(r.why)}</div>`;
 if(r.dkind)h+=`<div>door kind ${esc(r.dkind)} ${esc(r.what)} ${r.breakzone?'breakzone '+esc(r.breakzone):''}</div>`;
 if(r.flags)Object.entries(r.flags).forEach(([k,v])=>h+=`<div>${esc(k)} ${L('flag',v,v)}</div>`);
 if(r.side==='lp1'&&r.ours!=null){const o=D.ours[r.ours];h+=`<div>ours: ${L('ours',r.ours,o.k+'['+o.i+'] '+o.cls)} (${esc(o.src)}) at (${o.pos.map(Math.round).join(', ')}), group ${o.grp}</div>`;}
 if(r.side==='ours'&&r.lp1!=null){const o=D.lp1[r.lp1];h+=`<div>LP1: ${L('lp1',r.lp1,o.k+'['+o.i+'] '+o.cls)} at (${o.pos.map(Math.round).join(', ')}), group ${o.grp}</div>`;}
 h+='<h2>How it appears</h2>'+groupWho(r.grp);
 if(r.side==='lp1')h+='<div class="small">killed in Parity run: '+seen('kill '+r.cls)+'</div>';
 return h;}
function groupWho(g){const st=(D.start_groups||[0]).includes(g);let h='<ul class="chain">';
 if(st)h+='<li>group '+g+' spawns at the stage start'+seen('group '+g)+'</li>';
 (groupWake[g]||[]).forEach(w=>{const z=zoneById[w.id];
  if(z)h+=`<li>${w.ctrl?'killed':'woken'} by zone ${L('zone',w.id,w.id)}${seen('zone '+w.id)}${z.flag1||z.flag2?' when '+[z.flag1,z.flag2].filter(Boolean).map(f=>L('flag',fk(f),fk(f))+(f.ctrl?' set':' clear')).join(' and '):''}${zoneSetters(z)}</li>`;
  else h+=`<li>${esc(w.ctrl)} in ${L('script',w.id,w.id)} at ${esc(w.a)}</li>`;});
 if(!st&&!(groupWake[g]||[]).length)h+='<li class="small">no zone or stage script wakes it (an NPC / boss script may: not decoded here)</li>';
 return h+'</ul>'+(D.run?'<div>group wake seen: '+seen('group '+g)+'</div>':'');}
function zoneSetters(z){let h='';[z.flag1,z.flag2].filter(f=>f&&f.ctrl).forEach(f=>{const k=fk(f),s=flags[k];
 if(s&&s.set.length)h+=`<div class="small">${esc(k)} set by: `+s.set.map(n=>n.t==='zone'?L('zone',n.id,n.id):n.t==='script'?L('script',n.id,n.id):L('ours',n.id,'door #'+D.ours[n.id].door)).join(', ')+'</div>';});return h;}
function evAudits(t,id){return AUD.filter(a=>a.link&&a.link.t===t&&String(a.link.id)===String(id));}
function evBlock(t,id){const l=evAudits(t,id);return l.length?'<h2>Audit</h2>'+l.map(a=>`<div><b>${esc(a.key)}</b>: ${esc(a.title)}</div>`+audBlock(a)).join(''):'';}
function zoneDetail(z){let h=`<h2>zone ${esc(z.id)} (${z.src==='hit'?'AreaHit':'AreaSet'})</h2>`+evBlock('zone',z.id);
 h+=`<div class="small">CHECK 0x${z.check.toString(16)} SUCCESS 0x${z.success.toString(16)} · y ${z.y}..${Math.round(z.y+z.h)} · centre (${z.c.map(Math.round).join(', ')})</div>`;
 const need=[];if(z.flag1)need.push(L('flag',fk(z.flag1),fk(z.flag1))+(z.flag1.ctrl?' set':' clear'));if(z.flag2)need.push(L('flag',fk(z.flag2),fk(z.flag2))+(z.flag2.ctrl?' set':' clear'));
 if(z.check&2)need.push('action button');if(z.check&0x10)need.push('player in a VS');
 h+=`<div>fires when the player is inside${need.length?' and '+need.join(' and '):''}${seen('zone '+z.id)}</div>`+zoneSetters(z);
 h+='<h2>Chain</h2>'+(zoneActions(z,0,new Set())||'<div class="small">no action</div>');
 const rows=D.checklist.map((r,n)=>[r,n]).filter(([r])=>r.zones.includes(z.id));
 if(rows.length)h+='<h2>Checklist rows</h2>'+rows.map(([r,n])=>`<div>${L('row',n,r.id)} <span class="tag t-${r.status.split(' ')[0]}">${esc(r.status.split(' ')[0])}</span></div>`).join('');
 return h;}
function flagDetail(k){const f=flags[k]||{set:[],need:[]};let h=`<h2>flag ${esc(k)}</h2>`+evBlock('flag',k)+`<div class="small">LP1 (KIND, NO): 0..7 global words, 8..15 mission words [0..7]</div>`;
 h+=`<div>seen set: ${seen('flag '+k+'=1')}</div>`;
 h+='<h2>Set by</h2><ul class="chain">'+(f.set.map(n=>n.t==='zone'?`<li>${esc(n.op)} by zone ${L('zone',n.id,n.id)}${seen('zone '+n.id)}<div class="small">${esc(zoneTip(zoneById[n.id]))}</div></li>`:n.t==='script'?`<li>${esc(n.op)} by ${L('script',n.id,n.id)} at ${esc(n.a)}</li>`:`<li>${esc(n.op)} by ${L('ours',n.id,'door #'+D.ours[n.id].door+' '+D.ours[n.id].cls)}</li>`).join('')||'<li class="small">nothing in the stage data (NPC / boss scripts or the C++ stage code may)</li>')+'</ul>';
 h+='<h2>Waiting on it</h2>'+flagWaiters(k,1,new Set());return h;}
function scriptDetail(id){const s=D.scripts.find(x=>x.id===id);if(!s)return '<div>unknown script</div>';
 let h=`<h2>${esc(s.name)}</h2><pre>`;s.code.forEach(x=>{let a=x.args.map(v=>'0x'+v.toString(16));
  let note='';if(x.op==='flagOp')note='  ; '+(CTRL_OP[x.args[0]]||x.args[0])+' '+x.args[1]+'/'+x.args[2];
  if(x.op==='flagTest')note='  ; test '+x.args[1]+'/'+x.args[2];if(x.op==='killGroup')note='  ; group '+x.args[0];
  if(x.op==='teleportPlayer')note='  ; ('+x.args.slice(0,3).map(v=>v>0x7fffffff?v-0x100000000:v).join(', ')+')';
  h+=esc(x.a+'  '+x.op.padEnd(14)+a.join(' ')+note)+'\n';});
 return h+'</pre>';}
function groupDetail(g){let h=`<h2>group ${g}</h2>`+evBlock('group',g)+groupWho(g)+'<h2>Members</h2>';
 const rows=D.lp1.map((r,n)=>['lp1',r,n]).concat(D.ours.map((r,n)=>['ours',r,n]).filter(([,r])=>r.lp1==null)).filter(([,r])=>r.grp===g);
 h+=rows.map(([s,r,n])=>`<div class="item" data-t="${s}" data-id="${n}">${s==='lp1'?'LP1':'ours'} ${esc(r.k)}[${r.i}] ${esc(r.cls)} ${(r.diff||[]).map(d=>`<span class="tag t-${d}">${d}</span>`).join('')}</div>`).join('');
 return h;}
function liveDetail(s){const u=D.live[$('snap').value][s.side][s.id];return `<h2>${s.side==='lp1'?'LP1':'ours'} live unit (snap ${esc($('snap').value)})</h2>`+audBlock(u.diff!=='same'?liveAudit(s.side,u):null)+`<div>${esc(u.cls)} ${esc(u.ref||'')} group ${u.grp} life ${u.life} <span class="tag t-${u.diff}">${u.diff}</span></div><div>pos (${u.pos.map(Math.round).join(', ')})${u.dormant?' dormant':''}</div>`;}
function rowDetail(n){const r=D.checklist[n];return `<h2>${esc(r.id)} <span class="tag t-${r.status.split(' ')[0]}">${esc(r.status)}</span></h2><div>${esc(r.text)}</div>`+(r.zones.length?'<div>zones: '+r.zones.map(z=>zoneById[z]?L('zone',z,z):esc(z)).join(', ')+'</div>':'');}
// ---------- side panel
const TABS=[['detail','Details'],['audit','Audit'],['diffs','Differences'],['zones','Zones'],['groups','Groups'],['flags','Flags'],['scripts','Scripts'],['rows','Checklist']];
let TAB='diffs';
$('tabs').innerHTML=TABS.map(([k,n])=>`<button data-tab="${k}">${n}</button>`).join('');
$('tabs').addEventListener('click',e=>{const b=e.target.closest('button');if(b)showTab(b.dataset.tab)});
$('pane').addEventListener('click',e=>{const it=e.target.closest('.item');if(!it||e.target.closest('a.lk'))return;let id=it.dataset.id;const t=it.dataset.t;
 if(t==='aud'){const a=AUD[+id],k=a.link;if(k&&k.t==='live'){$('snap').value=k.snap;$('L_live').checked=true;redraw();SEL={t:'live',side:k.side,id:k.id};}
  else if(k)SEL={t:k.t,id:k.id};if(k){drawSel();const p=hiPts();if(p.length)center(p[0][0],p[0][1]);}
  SEL={t:'aud',id:+id};drawSel();showTab('detail');return;}
 if(t==='lp1'||t==='ours'||t==='group'||t==='row'||t==='live')id=+id;const s={t,id};if(t==='live'){s.side=it.dataset.side;$('L_live').checked=true;redraw();}select(s,true);});
function showTab(t){TAB=t;document.querySelectorAll('#tabs button').forEach(b=>b.classList.toggle('on',b.dataset.tab===t));$('pane').innerHTML=render(t);}
function render(t){
 if(t==='detail'){if(!SEL)return '<div class="small">Click something on the map or in a list.</div>';
  const s=SEL;if(s.t==='lp1')return recDetail(D.lp1[s.id]);if(s.t==='ours')return recDetail(D.ours[s.id]);if(s.t==='zone')return zoneDetail(zoneById[s.id]);
  if(s.t==='aud'){const a=AUD[s.id];return `<h2>${esc(a.key)}</h2><div>${esc(a.title)}</div>`+audBlock(a);}
  if(s.t==='flag')return flagDetail(s.id);if(s.t==='group')return groupDetail(s.id);if(s.t==='script')return scriptDetail(s.id);if(s.t==='live')return liveDetail(s);if(s.t==='row')return rowDetail(s.id);return '';}
 if(t==='audit'){if(!AUD.length)return '<div class="small">No audit yet: run python work\\tools\\audit.py '+esc(D.stage)+' (it rewrites this page with a verdict for every difference).</div>';
  const cnt={};AUD.forEach(a=>cnt[a.v]=(cnt[a.v]||0)+1);
  let h='<div class="small">audit.py verdicts: '+Object.keys(VCOL).map(v=>`<span class="tag v-${v}">${v} ${cnt[v]||0}</span>`).join('')+'</div>';
  ['GAP','UNVERIFIED','REMAP','NOISE'].forEach(v=>{const l=AUD.map((a,i)=>[a,i]).filter(([a])=>a.v===v).sort((x,y)=>y[0].vis-x[0].vis);if(!l.length)return;
   h+=`<h2>${v} (${l.length})</h2>`+l.map(([a,i])=>`<div class="item" data-t="aud" data-id="${i}"><span class="tag v-${a.v}">${a.v}</span> ${esc(a.title)}<div class="small">${esc(a.why||'')}${a.owner?' · '+esc(a.owner):''}</div></div>`).join('');});
  return h;}
 if(t==='diffs'){const RANK={missing:0,extra:1,class:2,moved:3,group:4,remap:5};
  const a=D.lp1.map((r,n)=>['lp1',r,n]).filter(([,r])=>r.diff[0]!=='same').concat(D.ours.map((r,n)=>['ours',r,n]).filter(([,r])=>r.diff[0]==='extra'))
   .sort((x,y)=>Math.min(...x[1].diff.map(d=>RANK[d]??9))-Math.min(...y[1].diff.map(d=>RANK[d]??9)));
  const cnt={};a.forEach(([,r])=>r.diff.forEach(d=>cnt[d]=(cnt[d]||0)+1));
  let h=`<div class="small">${D.lp1.length} LP1 records, ${D.ours.length} ours; `+Object.entries(cnt).map(([k,v])=>`<span class="tag t-${k}">${k} ${v}</span>`).join('')+'</div>';
  h+='<h2>Placements (ObjSet + doors.txt)</h2>';
  return h+a.map(([s,r,n])=>`<div class="item" data-t="${s}" data-id="${n}">${s==='lp1'?'LP1':'ours'} ${esc(r.k)}[${r.i}] ${esc(r.cls)} g${r.grp} ${r.diff.map(d=>`<span class="tag t-${d}">${d}</span>`).join('')}${(()=>{const a=recAudit(s,n);return a?` <span class="tag v-${a.v}">${a.v}</span>`:''})()}${r.why?'<div class="small">'+esc(r.why)+'</div>':''}</div>`).join('')+liveDiffs();}
 if(t==='zones')return D.zones.map(z=>`<div class="item" data-t="zone" data-id="${z.id}"><b>${z.id}</b> ${esc(zoneTip(z).slice(z.id.length))}${seen('zone '+z.id)}</div>`).join('');
 if(t==='groups'){const gs=[...groups].sort((a,b)=>a-b);return gs.map(g=>`<div class="item" data-t="group" data-id="${g}"><b>group ${g}</b> ${groupSummary(g)}${seen('group '+g)}</div>`).join('');}
 if(t==='flags')return Object.keys(flags).sort((a,b)=>{const[x1,y1]=a.split('/').map(Number),[x2,y2]=b.split('/').map(Number);return x1-x2||y1-y2}).map(k=>`<div class="item" data-t="flag" data-id="${k}"><b>${k}</b> set by ${flags[k].set.length}, waited on by ${flags[k].need.length}${seen('flag '+k+'=1')}</div>`).join('');
 if(t==='scripts')return (D.scripts.map(s=>`<div class="item" data-t="script" data-id="${s.id}">${esc(s.name)} (${s.code.length} instructions)</div>`).join('')||'<div class="small">no real-time scripts for this stage</div>')+(D.mirrors.length?'<h2>Door flag mirrors</h2><pre>'+esc(D.mirrors.join('\n'))+'</pre>':'');
 if(t==='rows')return D.checklist.map((r,n)=>`<div class="item" data-t="row" data-id="${n}"><b>${esc(r.id)}</b> <span class="tag t-${r.status.split(' ')[0]}">${esc(r.status.split(' ')[0]||'?')}</span>${r.pos.length||r.zones.length?' ⌖':''}<div class="small">${esc(r.text.slice(0,180))}</div></div>`).join('');
 return '';}
fit();redraw();showTab('diffs');
// #zone=h22, #flag=13/16, #group=20, #lp1=12, #ours=3, #script=rt:start, #row=4 selects on load
(function(){const m=location.hash.match(/^#(zone|flag|group|lp1|ours|script|row)=(.+)$/);if(!m)return;let id=decodeURIComponent(m[2]);
 if(['group','lp1','ours','row'].includes(m[1]))id=+id;select({t:m[1],id},true);})();
</script></body></html>
"""

if __name__ == "__main__":
    main()
