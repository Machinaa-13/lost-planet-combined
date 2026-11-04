"""LP1 -> LP2 coverage report (Sweep, 2026-11-03). Python 3 stdlib only.

  python coverage_report.py [--lpc <tree>] [--no-qa]

Reads what the pipeline made (default: convert_all.py's staging tree work\\scratch\\sweep\\stage\\nativePC\\lpc; --lpc
game\\LP2\\nativePC\\lpc for the live tree), the coverage tour (work\\scratch\\sweep\\tour\\<stage>\\tour.json), LP1's own
inventory (qa_inventory.py run in the sandbox into work\\scratch\\sweep\\qa), work\\structure\\lp1\\stage_special_code.csv
and the DLL sources (which LP1 code points our code names). Writes
  work\\lp1-port\\coverage.json                one record per stage: a cell per column (status + what) + the tour
  notes\\lp1-coverage.md                       generated tables (between the GENERATED markers; text outside them is kept)
  work\\scratch\\sweep\\coverage.html           the page for Chris (screenshots linked from work\\scratch\\sweep\\tour\\)
Cell status: ok / partial (works, pieces missing) / missing (data not converted) / code (needs code: which piece).
"""
import argparse, collections, csv, glob, html, json, os, re, subprocess, sys, time

HERE = os.path.dirname(os.path.abspath(__file__))
WORK = os.path.dirname(HERE)
ROOT = os.path.dirname(WORK)
sys.path.insert(0, HERE)
SWEEP = os.path.join(WORK, "scratch", "sweep")
TOUR = os.path.join(SWEEP, "tour")
QA = os.path.join(SWEEP, "qa")
STAGING = os.path.join(SWEEP, "stage", "nativePC", "lpc")
LIVE = os.path.join(ROOT, "game", "LP2", "nativePC", "lpc")
COLS = ["maps", "collision", "env", "objects", "enemies", "scripting", "sound", "voices", "characters", "cutscenes",
        "stage_code"]
COL_TITLES = {"maps": "Maps", "collision": "Collision", "env": "Lighting / env", "objects": "Objects",
              "enemies": "Enemies", "scripting": "Scripting", "sound": "Sound", "voices": "Voices",
              "characters": "Characters", "cutscenes": "Cutscenes", "stage_code": "Stage code"}
# LP1 cScr classes with their own update (notes\lp1-missions.md 1.) and boss-arena zones (SUCCESS 0x400)
SCR_UPDATE = {"s104": "cScr104 scenery groups by mission [5] bit 0 (0x009C4C70)",
              "s131": "cScr131 havok/scenery swap after the VS boss (0x009C52D0)",
              "s204": "cScr204 scenery parts by player height (0x009C5C50)",
              "s223": "cScr223 tutorial timers / flag checks (0x009C6190)",
              "s224": "cScr224 starts s224scr when the boss is down (0x009C60B0)",
              "s412": "cScr412 boss-arena effect sets (0x009C6B20)",
              "s603": "cScr603 boss-arena effect sets (0x009C7840)"}
LOGGED_ONLY_OPS = {3: "bindRecord", 4: "slot op", 5: "slot op", 6: "slot op", 7: "slot op", 8: "slot op", 9: "slot op",
                   0x13: "think script", 0x18: "effect", 0x1A: "player VS op"}
DOORS_DONE = {"s111", "s223"}


def jload(p, default=None):
    try:
        return json.load(open(p, encoding="utf-8"))
    except Exception:  # noqa
        return default


def cell(status, text, gaps=()):
    return dict(status=status, text=text, gaps=list(gaps))


# ------------------------------------------------------------------ inputs
def run_qa(lpc):
    """LP1-side inventory (lights, effects, mirrors, SceneBox, schedulers) with qa_inventory.py, sandboxed."""
    import convert_all as C
    os.makedirs(QA, exist_ok=True)

    class A:
        pass
    a = A()
    a.lp1, a.lp2, a.target, a.direct = os.path.join(ROOT, "game", "LP1ref"), os.path.join(ROOT, "game", "LP2"), LIVE, False
    cfg = C.sandbox_cfg(a, "qa", "all")
    if os.path.normcase(lpc) == os.path.normcase(LIVE):
        cfg["rules"] = [r for r in cfg["rules"] if r["kind"] != "lpc"]
    env = dict(os.environ, LPC_SANDBOX=json.dumps(cfg), PYTHONIOENCODING="utf-8")
    p = subprocess.run([sys.executable, "-I", os.path.join(HERE, "convert_all.py"), "--_step", "qa_inventory", "--out", QA],
                       cwd=HERE, env=env, capture_output=True, text=True, encoding="utf-8", errors="replace")
    if p.returncode:
        print("qa_inventory failed:", (p.stderr or p.stdout)[-600:])


def qa_rows():
    out = collections.defaultdict(list)
    p = os.path.join(QA, "missing_by_stage.csv")
    if not os.path.exists(p):
        return out
    for r in csv.DictReader(open(p, encoding="utf-8")):
        out[r["stage"]].append(r)
    return out


def special_code():
    rows = list(csv.DictReader(open(os.path.join(WORK, "structure", "lp1", "stage_special_code.csv"), encoding="utf-8")))
    src = ""
    for f in glob.glob(os.path.join(WORK, "dll", "src", "**", "*.cpp"), recursive=True) + \
            glob.glob(os.path.join(WORK, "dll", "src", "**", "*.h"), recursive=True):
        try:
            src += open(f, encoding="utf-8", errors="replace").read().lower() + "\n"
        except OSError:
            pass
    by = collections.defaultdict(list)
    for r in rows:
        named = r["address"].lower() in src or r["address"].lower().replace("0x00", "0x") in src
        for s in r["stages"].split():
            by[s].append(dict(addr=r["address"], size=int(r["size"]), owner=r["owner"], ours=named))
    return by


def flow():
    """[(stage, mission label, part, Mission row name)], demos before / after each mission row."""
    import batch_mod
    order = batch_mod.campaign_order()
    rows = list(csv.DictReader(open(os.path.join(WORK, "structure", "lp1", "mission_tables.csv"), encoding="utf-8")))
    camp = [r["name"] for r in rows if r["table"] == "campaign"]
    demos_before, demos_after = collections.defaultdict(list), collections.defaultdict(list)
    # between two Mission rows: d7xxxx and anything after the InterMission row = the next mission's intro; the rest
    # = the previous mission's ending (lp1-map-test.md: d71003 plays before Mission05, d20x00 after it)
    prev, pend, seen_im = None, [], False
    for n in camp + ["Mission_end"]:
        if n.startswith("Mission"):
            for d, im in pend:
                if prev is None or im or d.startswith("d7"):
                    demos_before[n].append(d)
                else:
                    demos_after[prev].append(d)
            prev, pend, seen_im = n, [], False
        elif n.startswith("InterMission"):
            seen_im = True
        elif re.fullmatch(r"d\d\dx?\d+", n):
            pend.append((n, seen_im))
    mis_rows = {}
    for r in rows:
        if r["table"].startswith("stages:"):
            mis_rows["s" + r["name"][len("Stage"):].lower()] = r["table"][len("stages:"):]
    return order, demos_before, demos_after, mis_rows


def event_support(ev, kind, no):
    """(problems, demos) of LP1 real-time event kind:no with our interpreter (src\\lp1\\lp1_events.cpp)."""
    rt = ev["rt"]
    tab = rt["tables"].get(str(kind), [])
    if no >= len(tab):
        return ["event %d:%d not in LP1's tables" % (kind, no)], []
    seen, todo, probs, demos = set(), [tab[no]], [], []
    code, missing = rt["code"], set(rt.get("missing", []))
    while todo:
        a = todo.pop()
        if a in seen:
            continue
        seen.add(a)
        if a in missing or a not in code:
            probs.append("reaches undecoded LP1 code %s" % a)
            continue
        ins = code[a]
        op = ins["op"]
        if op in LOGGED_ONLY_OPS:
            probs.append("%s op logged only" % LOGGED_ONLY_OPS[op])
        if op == 2:
            k = ins["args"][0]
            demos.append(rt["demos"][k].split("\\")[-1] if k < len(rt["demos"]) else "?%d" % k)
        if ins.get("next") and op not in (0, 0xB, 0xD):
            todo.append(ins["next"])
        for x in ins.get("args", []):
            h = "0x%08X" % x if isinstance(x, int) and 0x00C00000 <= x < 0x00E00000 else None
            if h and (h in code or h in missing):
                todo.append(h)
    return sorted(set(probs)), sorted(set(demos))


# ------------------------------------------------------------------ cells
def stage_cells(st, lpc, qa, code, ev, demos_built, voice_rows, tour, mission_demos, enemy_swaps):
    S = os.path.join(lpc, st)
    mm = jload(os.path.join(S, "manifest_mod.json"), {})
    wm = jload(os.path.join(S, "manifest.json"), {})
    er = jload(os.path.join(S, "env", "env_report.json"), {})
    om = jload(os.path.join(S, "objset_manifest.json"), {})
    sm = jload(os.path.join(S, "sound", "manifest_sound.json"), {})
    mj = jload(os.path.join(S, "mission.json"), {})
    rep = om.get("report", {})
    q = {(r["category"], r["item"]): r for r in qa.get(st, [])}

    def qn(cat, prefix):
        for (c, i), r in q.items():
            if c == cat and i.startswith(prefix):
                return int(r["lp1_count"] or 0), r
        return 0, None
    c = {}
    lg = (tour or {}).get("log", {})
    nf = [p for p in lg.get("not_found", []) if "\\pipe\\" not in p]
    # maps
    models = len(mm.get("models", []))
    gaps = []
    txt = "%d scenery models, %d textures" % (models, mm.get("textures_converted", 0))
    if mm.get("missing_textures"):
        gaps.append(("maps: textures missing", "%d textures missing" % len(mm["missing_textures"])))
    if mm.get("alternate_states_left_out"):
        gaps.append(("maps: alternate scenery states (cScr toggles)", "alternate states left out: %s" % ", ".join(
            str(x).split("\\")[-1] for x in mm["alternate_states_left_out"][:4])))
    nfm = [p for p in nf if "\\scr\\" in p.lower() or p.lower().endswith((".mod", ".tex"))]
    if nfm:
        gaps.append(("maps: files not found in game", "%d model/texture files not found in game" % len(nfm)))
    c["maps"] = cell("missing" if not models else ("partial" if gaps else "ok"), "; ".join([txt] + [g[1] for g in gaps]), gaps)
    # collision
    conv = wm.get("converted", [])
    sbc = [x for x in conv if x.get("kind") == "sbc"]
    hkx = [x for x in conv if x.get("kind") == "hkx"]
    lnv = [x for x in wm.get("staged", []) if x.get("kind") == "lnv"]
    gaps = []
    t = "%d SBC (%s), Havok %s bodies, nav %s" % (len(sbc), "/".join(x["path"].split("\\")[-1] for x in sbc),
                                                   hkx[0].get("bodies") if hkx else "no",
                                                   ("%d polys in %d pieces" % (lnv[0].get("polygons", 0), lnv[0].get("components", 0))) if lnv else "none")
    if not hkx:
        gaps.append(("collision: no Havok world (props fall through)", "no Havok world"))
    if not lnv:
        gaps.append(("collision: no nav mesh (partners can't follow)", "no nav mesh"))
    elif lnv[0].get("largest") and lnv[0]["largest"][0] < 0.5 * max(1, lnv[0].get("polygons", 1)):
        gaps.append(("collision: nav mesh split (largest walkable piece < half the mesh: partners lose you)",
                     "nav mesh split: largest piece %d of %d polys" % (lnv[0]["largest"][0], lnv[0]["polygons"])))
    msbc = glob.glob(os.path.join(S, "mission", "*.sbc"))
    if msbc:
        t += "; LP1 invisible walls solid only with [LP1Test] Mission=1"
    c["collision"] = cell("missing" if not sbc else ("partial" if gaps else "ok"), t, gaps)
    # lighting / env / effects
    gaps = []
    t = "fog/sun/hemi from LP1" if er.get("lp1", {}).get("fog") else "LP2 template lighting"
    pl = mm.get("point_lights_baked", {})
    if pl.get("of"):
        t += "; %d/%d point lights baked" % (pl.get("lights", 0), pl.get("of", 0))
    for item, key in (("spot lights", "lights: LP1 spot lights not converted"),
                      ("shadow-caster lights (capsule)", "lights: LP1 shadow-caster lights not converted"),
                      ("shadow-caster lights (point)", "lights: LP1 shadow-caster lights not converted")):
        n, _ = qn("lights", item)
        if n:
            gaps.append((key, "%d %s" % (n, item)))
    n, _ = qn("scenery", "mirror")
    if n:
        gaps.append(("env: mirror / reflection planes", "%d mirror planes" % n))
    n, r = qn("environment", "SceneBox")
    if n > 1:
        gaps.append(("env: SceneBox zones (fog/weather per zone; start zone only)", "%d SceneBox zones (start zone applied)" % n))
    ne = sum(qn("effects", p)[0] for p in ("scenery effect sets", "effect core"))
    nr, _ = qn("effects", "effect resources")
    if ne or nr:
        gaps.append(("effects: LP1 effects not converted (no ESL/EFA -> EFL/EAN converter)", "effects not converted (%d sets, %d resources)" % (ne, nr)))
    c["env"] = cell("partial" if gaps else "ok", "; ".join([t] + [g[1] for g in gaps]), gaps)
    # objects / enemies
    cnt = rep.get("counts", {})
    byc = rep.get("counts_by_class", {})
    skipped = rep.get("skipped", {})
    gaps = []
    t = "%d Om, %d Wp placed" % (cnt.get("Om", 0), cnt.get("Wp", 0))
    sk_om = {k: v for k, v in skipped.items() if k.startswith(("uOm", "uWp"))}
    doors = {k: v for k, v in sk_om.items() if k.startswith("uOm83")}
    other = {k: v for k, v in sk_om.items() if not k.startswith("uOm83")}
    if doors and st not in DOORS_DONE:
        gaps.append(("objects: LP1-only doors/gates uOm83xx (lp1_doors.py only covers s111 s223)",
                     "LP1-only doors %s (lp1_doors.py not run / not tested here)" % ", ".join("%s x%d" % kv for kv in doors.items())))
    elif doors:
        t += "; LP1 doors %s by lp1_doors ([LP1Test] Doors)" % ", ".join(doors)
    for k, v in other.items():
        gaps.append(("objects: LP1-only class %s skipped" % k, "%s x%d skipped (LP1-only class)" % (k, v)))
    if mj.get("destroy"):
        gaps.append(("scripting: destroy-flag objects not watched", "%d destroy-target objects not watched" % len(mj["destroy"])))
    c["objects"] = cell("missing" if not cnt and not om else ("partial" if gaps else "ok"), "; ".join([t] + [g[1] for g in gaps]), gaps)
    gaps = []
    t = "%d Ak, %d Hm, %d Vs placed" % (cnt.get("Ak", 0), cnt.get("Hm", 0), cnt.get("Vs", 0))
    sk_en = {k: v for k, v in skipped.items() if k.startswith(("uAk", "uHm", "uVs"))}
    for k, v in sk_en.items():
        special = (st == "s223" and k.split()[0] in ("uAk10", "uHm41", "uHm04"))
        if special:
            t += "; %s x%d by own code (%s)" % (k, v, "Ak10" if k == "uAk10" else "squad")
        else:
            gaps.append(("enemies: LP1-only class %s skipped" % k, "%s x%d skipped (LP1-only class)" % (k, v)))
    bosses = mj.get("bosses", [])
    if bosses:
        t += "; boss %s" % ", ".join("%s g%s" % (b.get("cls"), b.get("group")) for b in bosses)
        for b in bosses:
            if b.get("cls") in sk_en and not (st == "s223"):
                gaps.append(("enemies: boss is an LP1-only class (%s)" % b.get("cls"), "boss %s not placed (LP1-only class)" % b.get("cls")))
    c["enemies"] = cell("missing" if not om else ("partial" if gaps else "ok"), "; ".join([t] + [g[1] for g in gaps]), gaps)
    # scripting
    gaps = []
    hit, setz = mj.get("hit", []), mj.get("set", [])
    t = "%d trigger + %d spawn zones, %d checkpoints" % (len(hit), len(setz), len(mj.get("continues", [])))
    ev_demos = []
    for z in hit:
        e = z.get("event")
        if not e:
            continue
        kind, no = e["kind"], e["no"] & 0xFF                 # EVENT NO = kind << 8 | no
        probs, dms = event_support(ev, kind, no)
        ev_demos += dms
        for p in probs:
            key = "scripting: event ops logged only (%s)" % p.split(" op")[0] if "logged only" in p else "scripting: events reach undecoded LP1 code"
            gaps.append((key, "event %d:%d (zone h%d): %s" % (kind, no, z["index"], p)))
    if st in ev.get("rt", {}).get("stage_start", {}):
        t += "; stage-start event runs"
    for td in mj.get("todo", []):
        if "real-time event" in td:
            continue                                           # judged above against the interpreter
        if "puppet demo" in td:
            continue                                           # cut-scene column
        if "stage special" in td:
            gaps.append(("scripting: boss-arena stage special (SUCCESS 0x400)", td))
        elif "radio list" in td:
            gaps.append(("scripting: timed radio list not transcribed", td))
        elif "message kind" in td:
            gaps.append(("scripting: message kind not decoded", td))
        elif "destroy-flag" in td:
            pass                                               # objects column
        else:
            gaps.append(("scripting: " + td[:60], td))
    if not mj:
        c["scripting"] = cell("missing", "no mission.json", [("scripting: no mission.json", "no mission.json")])
    else:
        st_ = "code" if any(g[0].startswith(("scripting: boss", "scripting: events reach")) for g in gaps) else ("partial" if gaps else "ok")
        c["scripting"] = cell(st_, "; ".join([t] + sorted(set(g[1] for g in gaps))[:6]), gaps)
    # sound
    gaps = []
    mus = (sm.get("music") or {})
    amb = (sm.get("ambience") or {}).get("loops", [])
    z = sm.get("zones") or {}
    t = "music %s, %d ambience loops, %d seg zones" % (mus.get("autostart") or "none at start", len(amb), z.get("lp1", 0))
    for k, v in (z.get("not_converted") or {}).items():
        key = "sound: positional SEs (LP1 global SE files)" if k.startswith("SE") else "sound: " + k
        gaps.append((key, "%s x%d" % (k, v)))
    if sm.get("missing"):
        gaps.append(("sound: missing resources", "%d missing" % len(sm["missing"])))
    c["sound"] = cell("missing" if not sm else ("partial" if gaps else "ok"), "; ".join([t] + sorted(set(g[1] for g in gaps))), gaps)
    # voices
    msgs = sorted({int(v["index"]) for k, v in (mj.get("messages") or {}).items()
                   if isinstance(v, dict) and v.get("file") == 2 and "index" in v} |
                  {int(r["msg"]) for r in mj.get("radio", []) if "msg" in r})          # radio window = msg_eng_02
    mno = mj.get("mission")
    rows = [r for r in voice_rows if (r["stages"] == "*" or st in r["stages"].split()) and str(r["mission"]) == str(mno)]
    have = {int(r["message"]) for r in rows}
    gaps = []
    lacking = [m for m in msgs if m not in have]
    voiced = sum(1 for r in rows if r["voiced"] == "1")
    t = "%d radio lines in this mission part's table (%d voiced)" % (len(rows), voiced)
    if msgs:
        t += "; stage shows %d messages" % len(msgs)
    if lacking:
        gaps.append(("voices: messages without a voice-table row", "%d messages without a voice row (%s)" % (len(lacking), ", ".join(map(str, lacking[:6])))))
    c["voices"] = cell("missing" if msgs and not rows else ("partial" if gaps else "ok"), "; ".join([t] + [g[1] for g in gaps]), gaps)
    # characters
    gaps = []
    hm = byc.get("Hm", {}) if isinstance(byc.get("Hm"), dict) else {}
    t = "Wayne + LP1 partners ([LP1Test] Characters=1)"
    enemy_h = {k: v for k, v in hm.items() if k not in ("uHm41", "uHm04")}
    covered = {k: v for k, v in enemy_h.items() if k in enemy_swaps}
    rest = {k: v for k, v in enemy_h.items() if k not in enemy_swaps}
    if covered:
        gaps.append(("characters: LP1 enemy humans only via opt-in table (untested)", "LP1 look for %s only via opt-in redirect_lp1_enemies.txt (untested)" % ", ".join(covered)))
    if rest:
        gaps.append(("characters: LP1 humans drawn with LP2 models", "%s drawn with LP2 models" % ", ".join("%s x%d" % kv for kv in rest.items())))
    c["characters"] = cell("partial" if gaps else "ok", "; ".join([t] + [g[1] for g in gaps]), gaps)
    # cutscenes
    want = list(dict.fromkeys(mission_demos + ev_demos + [d.split("\\")[-1] for d in
                               (qn("cutscenes", "in-stage")[1] or {}).get("note", "").split()[:1] if d.startswith("event")]))
    want = [w for w in want if re.fullmatch(r"[dc]\d\d\w+", w)]
    built = [w for w in want if w in demos_built]
    miss = [w for w in want if w not in demos_built]
    gaps = [("cutscenes: %s not converted" % w, w) for w in miss]
    t = ("%d/%d converted" % (len(built), len(want)) + (" (%s)" % ", ".join(built) if built else "")) if want else "none in this stage"
    if miss:
        t += "; missing %s" % ", ".join(miss)
    c["cutscenes"] = cell("ok" if not miss else ("partial" if built else "missing"), t, gaps)
    # stage-specific code
    pts = code.get(st, [])
    ours = [p for p in pts if p["ours"]]
    gaps = []
    t = "%d LP1 code points (%d named in our DLL)" % (len(pts), len(ours))
    owners = collections.Counter(p["owner"] for p in pts if not p["ours"])
    if owners:
        gaps.append(("stage code: LP1 per-stage code not ported", "not ported: " + ", ".join("%s x%d" % kv for kv in owners.most_common(5))))
    if st in SCR_UPDATE and st != "s223":
        gaps.append(("stage code: cScr update (%s)" % st, SCR_UPDATE[st]))
    if st == "s223":
        t += "; cScr223 tutorial ported (stage_s223.cpp, lp1_s223_extra.cpp)"
    c["stage_code"] = cell("ok" if not gaps else ("partial" if ours else "code"), "; ".join([t] + [g[1] for g in gaps]), gaps)
    return c


# ------------------------------------------------------------------ output
SYM = {"ok": "OK", "partial": "partial", "missing": "missing", "code": "needs code"}


def tour_summary(t):
    if not t:
        return dict(toured=False)
    lg = t.get("log", {})
    ms = t.get("mission") or {}
    units = (t.get("units") or {}).get("units", "")
    en = {}
    for line in units.splitlines():
        n, _, rest = line.partition(": ")
        if n.strip() in ("23", "26"):
            for k, v in re.findall(r"(u(?:Ak|Hm|Vs)\w*) (\d+)", rest):
                en[k] = en.get(k, 0) + int(v)
    return dict(toured=True, crash=bool(t.get("crash")) or not t.get("alive", True), crash_files=t.get("crash", []),
                load_s=t.get("load_s"), wall_load_s=t.get("wall_load_s"), errors_last_60s=t.get("errors_last_60s"),
                not_found=[p for p in lg.get("not_found", []) if "\\pipe\\" not in p],
                redirect_failed=lg.get("redirect_failed", []), not_done=lg.get("not_done", []),
                unsupported=lg.get("unsupported", []), errors=lg.get("error", []),
                groups_awake=ms.get("groups_awake"), units_awake=en, fell=t.get("fell"), start_offset=t.get("start_offset"),
                shots=[s for s in t.get("shots", []) if s.get("file")])


def write_md(path, data, top, missions, inventory):
    gen = []
    gen.append("## Coverage table (generated %s from %s)" % (time.strftime("%Y-%m-%d %H:%M"), data["lpc"]))
    gen.append("")
    gen.append("Cells: **OK** / **partial** (works, pieces missing) / **missing** (not converted) / **needs code** (which piece). "
               "Tour = warp through the door in game\\%s: load seconds, crash, files not found." % data.get("copy", "LP2k"))
    gen.append("")
    gen.append("| Stage | Mission / part | " + " | ".join(COL_TITLES[c] for c in COLS) + " | Tour |")
    gen.append("|---|---|" + "---|" * (len(COLS) + 1))
    for s in data["stages"]:
        tr = s["tour"]
        tt = "not toured" if not tr.get("toured") else ("**CRASH** " + ",".join(tr["crash_files"]) if tr["crash"] else
                                                       "%.1f s, %d not found%s" % (tr.get("load_s") or 0, len(tr["not_found"]), ", FELL below start" if tr.get("fell") else ""))
        gen.append("| %s | %s %d | %s | %s |" % (s["stage"], s["mission"], s["part"],
                                              " | ".join("%s: %s" % (SYM[s["cells"][c]["status"]], s["cells"][c]["text"].replace("|", "/"))
                                                         if s["cells"][c]["status"] != "ok" else "OK: " + s["cells"][c]["text"].replace("|", "/")
                                                         for c in COLS), tt))
    gen.append("")
    gen.append("## Per mission")
    gen.append("")
    gen.append("| Mission | Stages | Ends with | OK cells | Blocking (needs code / missing) |")
    gen.append("|---|---|---|---|---|")
    for m in missions:
        gen.append("| %s | %s | %s | %d/%d | %s |" % (m["mission"], " ".join(m["stages"]), m["ends"], m["ok"], m["cells"],
                                                   "; ".join(m["blocking"][:5]) or "-"))
    gen.append("")
    gen.append("## Top gaps by how many stages they block")
    gen.append("")
    gen.append("| # | Gap | Stages | Which |")
    gen.append("|---|---|---|---|")
    for i, g in enumerate(top[:25], 1):
        gen.append("| %d | %s | %d | %s |" % (i, g["gap"], g["count"], " ".join(g["stages"][:12]) + (" ..." if g["count"] > 12 else "")))
    body = "\n".join(gen) + "\n"
    old = open(path, encoding="utf-8").read() if os.path.exists(path) else ""
    a, b = "<!-- GENERATED: coverage_report.py -->", "<!-- END GENERATED -->"
    if a in old and b in old:
        new = old[:old.index(a) + len(a)] + "\n" + body + old[old.index(b):]
    else:
        new = (old.rstrip() + "\n\n" if old else "") + a + "\n" + body + b + "\n"
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write(new)


def write_html(path, data, top, missions):
    css = """
:root{--bg:#f4f5f7;--fg:#16191d;--muted:#5d6670;--panel:#fff;--line:#d9dde2;--ok:#1f7a3f;--okbg:#e3f3e8;--part:#8a5a00;
--partbg:#fdf0d6;--miss:#a3271b;--missbg:#fbe2df;--code:#5b2a91;--codebg:#ece3f7;--acc:#d9661f}
@media (prefers-color-scheme:dark){:root:not([data-theme=light]){--bg:#121417;--fg:#e7eaee;--muted:#9aa3ad;--panel:#1b1e22;
--line:#2c3137;--ok:#7bd59a;--okbg:#17301f;--part:#f1c46b;--partbg:#33290f;--miss:#ff9b8f;--missbg:#3a1a17;--code:#c9a6f5;--codebg:#2a1f3a}}
:root[data-theme=dark]{--bg:#121417;--fg:#e7eaee;--muted:#9aa3ad;--panel:#1b1e22;--line:#2c3137;--ok:#7bd59a;--okbg:#17301f;
--part:#f1c46b;--partbg:#33290f;--miss:#ff9b8f;--missbg:#3a1a17;--code:#c9a6f5;--codebg:#2a1f3a}
body{margin:0;background:var(--bg);color:var(--fg);font:14px/1.45 system-ui,Segoe UI,sans-serif}
main{max-width:1500px;margin:0 auto;padding:16px}h1{font-size:22px;margin:4px 0}h2{font-size:17px;margin:22px 0 8px}
.muted{color:var(--muted)}.wrap{overflow-x:auto;border:1px solid var(--line);border-radius:8px;background:var(--panel)}
table{border-collapse:collapse;width:100%}th,td{border-bottom:1px solid var(--line);padding:6px 8px;text-align:left;vertical-align:top}
th{position:sticky;top:0;background:var(--panel);font-size:12px;color:var(--muted)}
td.c{font-size:12px;min-width:110px;max-width:240px}.ok{background:var(--okbg);color:var(--ok)}.partial{background:var(--partbg);color:var(--part)}
.missing{background:var(--missbg);color:var(--miss)}.code{background:var(--codebg);color:var(--code)}
.badge{font-weight:600;display:block}details{margin:2px 0}summary{cursor:pointer}
.shots{display:flex;gap:6px;flex-wrap:wrap}.shots a img{height:70px;border-radius:4px;border:1px solid var(--line)}
.kpi{display:flex;gap:12px;flex-wrap:wrap}.k{background:var(--panel);border:1px solid var(--line);border-radius:8px;padding:10px 14px}
.k b{font-size:20px;display:block}"""
    h = ["<!doctype html><html><head><meta charset=utf-8><meta name=viewport content='width=device-width,initial-scale=1'>",
         "<title>LP1 Coverage</title><style>%s</style></head><body><main>" % css,
         "<h1>LP1 in LP2: coverage</h1><p class=muted>Generated %s. Pipeline output: %s. Tour copy: game\\%s.</p>" % (
             time.strftime("%Y-%m-%d %H:%M"), html.escape(data["lpc"]), data.get("copy", "LP2k"))]
    tot = collections.Counter(s["cells"][c]["status"] for s in data["stages"] for c in COLS)
    toured = [s for s in data["stages"] if s["tour"].get("toured")]
    crashed = [s["stage"] for s in toured if s["tour"]["crash"]]
    h.append("<div class=kpi>" + "".join("<div class=k><b>%d</b>%s cells</div>" % (tot[k], SYM[k]) for k in ("ok", "partial", "missing", "code")) +
             "<div class=k><b>%d/%d</b>stages toured</div><div class=k><b>%d</b>crashed on load</div></div>" % (len(toured), len(data["stages"]), len(crashed)))
    h.append("<h2>Per stage</h2><div class=wrap><table><tr><th>Stage</th>" + "".join("<th>%s</th>" % COL_TITLES[c] for c in COLS) + "<th>Tour</th></tr>")
    for s in data["stages"]:
        tr = s["tour"]
        row = ["<tr><td><b>%s</b><br><span class=muted>%s %d</span></td>" % (s["stage"], html.escape(s["mission"]), s["part"])]
        for c in COLS:
            ce = s["cells"][c]
            row.append("<td class='c %s'><span class=badge>%s</span>%s</td>" % (ce["status"], SYM[ce["status"]], html.escape(ce["text"])))
        if tr.get("toured"):
            shots = "".join("<a href='tour/%s'><img loading=lazy src='tour/%s' alt='%s'></a>" % (
                x["file"].replace("\\", "/"), x["file"].replace("\\", "/"), x["tag"]) for x in tr["shots"])
            info = "CRASH %s" % ",".join(tr["crash_files"]) if tr["crash"] else "load %.1f s, %d not found, %d groups awake%s" % (
                tr.get("load_s") or 0, len(tr["not_found"]), len(tr.get("groups_awake") or []), ", FELL below start" if tr.get("fell") else "")
            row.append("<td class=c>%s<div class=shots>%s</div></td>" % (html.escape(info), shots))
        else:
            row.append("<td class=c>not toured</td>")
        h.append("".join(row) + "</tr>")
    h.append("</table></div><h2>Per mission</h2><div class=wrap><table><tr><th>Mission</th><th>Stages</th><th>Ends with</th><th>OK cells</th><th>Blocking</th></tr>")
    for m in missions:
        h.append("<tr><td>%s</td><td>%s</td><td>%s</td><td>%d/%d</td><td>%s</td></tr>" % (
            html.escape(m["mission"]), " ".join(m["stages"]), html.escape(m["ends"]), m["ok"], m["cells"], html.escape("; ".join(m["blocking"][:6]))))
    h.append("</table></div><h2>Top gaps</h2><div class=wrap><table><tr><th>#</th><th>Gap</th><th>Stages</th><th>Which</th></tr>")
    for i, g in enumerate(top[:30], 1):
        h.append("<tr><td>%d</td><td>%s</td><td>%d</td><td>%s</td></tr>" % (i, html.escape(g["gap"]), g["count"], " ".join(g["stages"])))
    h.append("</table></div></main></body></html>")
    with open(path, "w", encoding="utf-8") as f:
        f.write("\n".join(h))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--lpc", default=STAGING if os.path.isdir(STAGING) else LIVE)
    ap.add_argument("--copy", default="LP2k")
    ap.add_argument("--no-qa", action="store_true")
    a = ap.parse_args()
    lpc = os.path.abspath(a.lpc)
    if not a.no_qa:
        run_qa(lpc)
    qa = qa_rows()
    code = special_code()
    ev = jload(os.path.join(lpc, "lp1_events.json"), {"rt": {"tables": {}, "code": {}, "demos": [], "stage_start": {}}})
    demos_built = {d for d in os.listdir(os.path.join(lpc, "demo"))} if os.path.isdir(os.path.join(lpc, "demo")) else set()
    demos_built = {d for d in demos_built if glob.glob(os.path.join(lpc, "demo", d, "*.sdl"))}
    vrows = []
    vt = os.path.join(lpc, "voice", "voice_table.txt")
    if os.path.exists(vt):
        for line in open(vt, encoding="utf-8"):
            if line.startswith("#"):
                continue
            f = line.rstrip("\n").split("\t")
            if len(f) >= 8:
                vrows.append(dict(part=f[0], mission=f[1], stages=f[2], message=f[3], voiced=f[7]))
    swaps = set()
    ep = os.path.join(lpc, "char", "redirect_lp1_enemies.txt")
    if os.path.exists(ep):
        for line in open(ep, encoding="utf-8"):
            m = re.search(r"\((u\w+) -> hm", line)
        txt = open(ep, encoding="utf-8").read()
        swaps |= set(re.findall(r"uHm\w\w", txt))
    swaps |= {"uHm43", "uHm42", "uHm40"} if os.path.exists(ep) else set()
    order, dbefore, dafter, mis_rows = flow()
    seen, stages = set(), []
    by_mis = collections.OrderedDict()
    for st, mis, part in order:
        if st in seen:
            continue
        seen.add(st)
        row = mis_rows.get(st, "")
        by_mis.setdefault(row, []).append(st)
    for st, mis, part in order:
        if any(s["stage"] == st for s in stages):
            continue
        row = mis_rows.get(st, "")
        mstages = by_mis.get(row, [])
        md = (dbefore.get(row, []) if mstages and st == mstages[0] else []) + (dafter.get(row, []) if mstages and st == mstages[-1] else [])
        tour = jload(os.path.join(TOUR, st, "tour.json"))
        cells = stage_cells(st, lpc, qa, code, ev, demos_built, vrows, tour, md, swaps)
        mj = jload(os.path.join(lpc, st, "mission.json"), {})
        stages.append(dict(stage=st, mission=mis, part=part, row=row, cells=cells, tour=tour_summary(tour),
                           bosses=[b.get("cls") for b in mj.get("bosses", [])], todo=mj.get("todo", [])))
    gapc = collections.defaultdict(set)
    members = collections.defaultdict(set)
    fam = [(r"objects: LP1-only class (uOm8[26]\w+) skipped", "objects: LP1-only props / debris uOm82xx-86xx skipped (no LP2 class)"),
           (r"enemies: LP1-only class (.+) skipped", "enemies: LP1-only enemy / pilot classes skipped (no LP2 class)"),
           (r"cutscenes: (\w+) not converted", "cutscenes: LP1 demos not converted (only Mission 0's are)"),
           (r"stage code: cScr update \((\w+)\)", "stage code: LP1 cScr per-stage update not ported")]
    for s in stages:
        for cn in COLS:
            for k, _ in s["cells"][cn]["gaps"]:
                for rx, name in fam:
                    m = re.fullmatch(rx, k)
                    if m:
                        members[name].add(m.group(1))
                        k = name
                        break
                gapc[k].add(s["stage"])
        if s["tour"].get("crash"):
            gapc["tour: crashes on load"].add(s["stage"])
        if s["tour"].get("fell"):
            gapc["tour: player below the start after load (no floor / wrong start)"].add(s["stage"])
        if s["tour"].get("not_found"):
            gapc["tour: files not found on load"].add(s["stage"])
    top = sorted(({"gap": k + (" [%s]" % ", ".join(sorted(members[k])) if members.get(k) else ""), "count": len(v),
                   "stages": sorted(v, key=lambda x: [t[0] for t in order].index(x) if x in [t[0] for t in order] else 99)}
                  for k, v in gapc.items()), key=lambda g: (-g["count"], g["gap"]))
    missions = []
    for row, sts in by_mis.items():
        ss = [s for s in stages if s["stage"] in sts]
        okc = sum(1 for s in ss for c in COLS if s["cells"][c]["status"] == "ok")
        block = []
        for s in ss:
            for c in COLS:
                ce = s["cells"][c]
                if ce["status"] in ("code", "missing"):
                    block.append("%s %s: %s" % (s["stage"], COL_TITLES[c], ce["gaps"][0][1] if ce["gaps"] else ce["text"]))
            if s["tour"].get("crash"):
                block.insert(0, "%s crashes on load" % s["stage"])
        bosses = [b for s in ss for b in s["bosses"] if b]
        ends = ("boss " + ", ".join(dict.fromkeys(bosses))) if bosses else "clear zone / code"
        missions.append(dict(mission=ss[0]["mission"] if ss else row, row=row, stages=sts, ends=ends, ok=okc,
                             cells=len(ss) * len(COLS), blocking=block))
    data = dict(generated=time.strftime("%Y-%m-%d %H:%M:%S"), lpc=lpc, copy=a.copy, columns=COLS, stages=stages,
                missions=missions, top_gaps=top)
    with open(os.path.join(HERE, "coverage.json"), "w", encoding="utf-8", newline="\n") as f:
        json.dump(data, f, indent=1)
    write_md(os.path.join(ROOT, "notes", "lp1-coverage.md"), data, top, missions, None)
    write_html(os.path.join(SWEEP, "coverage.html"), data, top, missions)
    tot = collections.Counter(s["cells"][c]["status"] for s in stages for c in COLS)
    print("stages %d, cells %s; top gaps:" % (len(stages), dict(tot)))
    for g in top[:10]:
        print("  %3d  %s" % (g["count"], g["gap"]))
    return 0


if __name__ == "__main__":
    sys.exit(main())
