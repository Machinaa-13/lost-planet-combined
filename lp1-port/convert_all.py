"""Convert all of LP1 into LP2's formats with one command (Sweep, 2026-11-03). Python 3 stdlib only.

  python convert_all.py                       generate everything into the staging tree, then compare it with the
                                              live tree (game\\LP2\\nativePC\\lpc); the game is not touched
  python convert_all.py --install             ... and copy what changed / is new into the live tree (old files
                                              backed up first; files someone regenerated meanwhile are left alone)
  python convert_all.py --direct --target <lpc>   write straight into <lpc> (the shell's first launch on a fresh
                                              folder; no staging, no compare)
  options: --lp1 <LP1 folder>   an LP1 install (LostPlanetDX10.exe + nativePC\\ZZPack1 ...) or a flat folder like
                                source-files\\LP1 (default: game\\LP1ref, Chris's full copy; read only)
           --lp2 <LP2 folder>   the LP2 install whose files the converters use as templates (default: game\\LP2;
                                stands in for every D:\\Steam fallback, so Steam is never read)
           --stage s104[,s111]  only these stages (global steps that don't cover them are skipped)
           --only osf,walk      only these steps (they are redone)      --skip demo,char
           --redo               ignore the progress file                --hold s223   never install s223's files
           --dry-run            print the plan (and what is done / pending), run nothing
           --list               print the steps with what each reads and writes
Resumable: progress in work\\scratch\\sweep\\convert\\progress_<staging|direct>.json, one entry per (step, stage); stops
cleanly between two entries when work\\STOP exists (exit code 3). Logs: work\\scratch\\sweep\\convert\\logs\\<step>\\
<stage>.log + convert_all.log (one line per entry with its time).

How a converter runs: `python -I convert_all.py --_step <module> <args>` in its own process with lpc_sandbox.py
installed (path rules: lpc -> output tree, source-files\\LP1 -> --lp1, Steam -> --lp2 / --lp1, teammates' scratch
caches -> our side scratch). No converter is edited; they write the same bytes they write in a normal run.

Steps in dependency order (notes\\lp1-coverage.md has the inventory table):
  osf        lp1_osf.py <stage>                    objects / enemies: ObjSet_lp1.osf, AreaSet_lp1.asl, lp1_units.arc,
                                                   objset_manifest.json (needed by walk)
  walk       build_stage.py --stage <stage>        textures, SBC collision, Havok world, nav mesh, ScrList / InitPos,
                                                   walk tables (needs osf's objset_manifest.json)
  scenery    stage_mod.py --stage <s> --area aArea_1_08   scenery MOD, baked lightmaps, Scr scheduler, visible tables
                                                   (needs walk's textures)
  walk2      build_stage.py --stage <stage>        again: copies scenery's visible table into the walk+visible tables
  env        env_mod.py --stage <s> --area aArea_1_08     fog / lights / weather schedulers, redirect_env_full_<s>
                                                   (= walk + visible + env: the table Warp loads)
  sound      lp1_sound.py <stage> --force          music, ambience, seg zones, redirect_sound_<s>
  stages     batch_mod.write_stage_list()          stages.txt (Warp's stage list; needs env, sound; mission reads it)
  mission    lp1_mission.py <stage>                mission.json, AreaSet_none.asl, mission SBC, redirect_mission_<s>
  doors      lp1_doors.py <stages>                 LP1-only doors (owner's set: s111 s223)
  squad      lp1_squad.py <stages>                 Wayne's squad (owner's set: stages with uCtrlNpc humans = s223)
  events     lp1_events.py                         lp1_events.json (real-time events, NPC scripts)
  voice      lp1_voice.py --force                  radio voices, SE banks, cues, voice_table.txt (needs sound, mission)
  ak10_model lp1_ak10_model.py build               uAk10 model + motions
  ak10       lp1_ak10.py                           s223 uAk10 ObjSets (needs squad, osf, ak10_model)
  demo       lp1_demo.py build                     cut-scenes (owner's default: Mission 0's demos)
  char       lp1_char.py build                     LP1 character models on LP2's skeleton
  snowmound  snow_mound.py                         snow-coloured dig mound texture
  compare    (here)                                staging vs live: same / same-but-volatile / differ / new / live-only
  install    (here, --install only)                differing + new files -> live, with backups
"""
import argparse, json, os, shutil, subprocess, sys, time

HERE = os.path.dirname(os.path.abspath(__file__))
WORK = os.path.dirname(HERE)
ROOT = os.path.dirname(WORK)
LIVE_LPC = os.path.join(ROOT, "game", "LP2", "nativePC", "lpc")
SWEEP = os.path.join(WORK, "scratch", "sweep")
CONV = os.path.join(SWEEP, "convert")
STAGING = os.path.join(SWEEP, "stage", "nativePC", "lpc")
SIDE = os.path.join(SWEEP, "side")
STOP = os.path.join(WORK, "STOP")
AREA = "aArea_1_08"
# LP1 campaign order (work\structure\lp1\mission_tables.csv), s223 last (teammates test it; run it after the rest)
ORDER = ("104 111 102 105 106 121 124 123 131 201 202 204 205 211 112 113 221 222 224 132 151 141 "
         "401 402 501 502 413 411 412 601 602 603 611 612 621 622 223").split()
STAGES = ["s" + s for s in ORDER]
DOORS = ["s111", "s223"]        # lp1_doors.DEFAULT_STAGES (Hatch: s112 / s113 / s412 come with their missions)
SQUAD = ["s223"]                # lp1_squad.npc_stages() today
AK10 = ["s223"]
NOARGS = {"ak10"}               # set steps whose tool takes no stage list (lp1_ak10.py is s223-only)

# name, scope, module[:function], args (stage scope: function of the stage), reads, writes
STEPS = [
    ("osf", "stage", "lp1_osf", lambda s: [s, "--probe", "all"], "s<s>.arc + m<m>0_s<area>.arc ObjSet/AreaSet, LP2 autoArc unit archives",
     "lpc\\<s>\\ObjSet_lp1.osf, AreaSet_lp1.asl, lp1_units.arc, objset_manifest.json"),
    ("walk", "stage", "build_stage", lambda s: ["--stage", s], "s<s>.arc (tex, SBC1, rsl), LP2 1-01/1-08 templates, objset_manifest",
     "lpc\\scr\\... textures + .sbc, havokdata, lpc\\<s>\\ScrList/InitPos/walk_aArea_1_08, redirect_<s>_walk*.txt"),
    ("scenery", "stage", "stage_mod", lambda s: ["--stage", s, "--area", AREA], "s<s>.arc MOD v0x99, walk's textures, 1-08 _scr.arc",
     "lpc\\scr\\stage1\\<s>\\<s>.mod, *_lpcbake.tex, lpc\\<s>\\Scr_aArea_1_08_windows.sdl, redirect_visible*_<s>.txt"),
    ("walk2", "stage", "build_stage", lambda s: ["--stage", s], "the same + scenery's redirect_visible_<s>.txt",
     "redirect_<s>_walk*_visible.txt (build_stage copies the visible table in: walk -> scenery -> walk again)"),
    ("env", "stage", "env_mod", lambda s: ["--stage", s, "--area", AREA], "m<m>0_s<area>.arc env schedulers, AreaHit FILETR, 1-08 schedulers",
     "lpc\\<s>\\env\\*.sdl, redirect_env*_<s>.txt (incl. redirect_env_full_<s>.txt)"),
    ("sound", "stage", "lp1_sound", lambda s: [s, "--force"], "s<s>.arc / packs sound resources, 1-08/1-01 templates",
     "lpc\\<s>\\sound\\*, redirect_sound_<s>.txt"),
    ("stages", "always", "batch_mod:write_stage_list", [], "redirect_env_full_<s>, redirect_sound_<s>", "lpc\\stages.txt"),
    ("mission", "stage", "lp1_mission", lambda s: [s], "AreaHit/AreaSet/ObjSet, message\\mes_usa MSG1, SBC",
     "lpc\\<s>\\mission.json, mission\\AreaSet_none.asl (+ .sbc), redirect_mission_<s>.txt"),
    ("doors", "set", "lp1_doors", DOORS, "uOm83xx records + models", "lpc\\<s>\\doors.txt, doors\\, lpc\\doors\\<model>\\"),
    ("squad", "set", "lp1_squad", SQUAD, "uCtrlNpc records (runs lp1_osf)", "lpc\\<s>\\squad\\*, redirect_squad_<s>.txt"),
    ("events", "global", "lp1_events", [], "LostPlanetDX10.exe tables, m00_s220 ObjSet", "lpc\\lp1_events.json"),
    ("voice", "global", "lp1_voice", ["--force"], "core_eng.arc RV banks, exe tables, 1-08 RV template, sound manifests",
     "lpc\\voice\\*"),
    ("ak10_model", "global", "lp1_ak10_model", ["build"], "m00_s220.arc uAk10 model / LMT", "lpc\\ak10\\*"),
    ("ak10", "set", "lp1_ak10", AK10, "exe cThinkEmAk10, m00_s220 ObjSet, squad / osf outputs, LP2 uAk20 autoArc",
     "lpc\\s223\\ak10\\*, redirect_ak10*_s223.txt"),
    ("demo", "global", "lp1_demo", ["build"], "ZZPack2\\dNNxNN.arc (LP1ref) / s223.arc", "lpc\\demo\\<name>\\*"),
    ("char", "global", "lp1_char", ["build"], "LP1 character MODs, LP2 hmf8 skeleton", "lpc\\char\\*"),
    ("snowmound", "global", "snow_mound", [], "LP2 aPowerOn.arc", "lpc\\snowmound\\*"),
    ("compare", "local", None, [], "staging tree, live tree", "work\\scratch\\sweep\\convert\\compare.json/.txt"),
    ("install", "local", None, [], "compare.json", "live lpc tree (+ backup)"),
]
STEP_NAMES = [s[0] for s in STEPS]
VOLATILE = {"time", "built", "date", "started", "done", "finished", "stamp", "timestamp", "elapsed", "when", "generated",
            "generated_at", "seconds", "stage_seconds", "env_seconds", "build_seconds"}   # run-time keys, not data


# ------------------------------------------------------------------ the step process
def run_step(argv):
    sys.path.insert(0, HERE)
    import safeargs
    safeargs.check(__doc__, options="", argv=argv[:1])   # what follows is the step's own
    cfg = json.loads(os.environ["LPC_SANDBOX"])
    import lpc_sandbox
    lpc_sandbox.install(cfg)
    mod, _, fn = argv[0].partition(":")
    sys.argv = [os.path.join(HERE, mod + ".py")] + argv[1:]
    m = __import__(mod)
    f = getattr(m, fn or "main")
    import inspect
    try:
        npar = len([p for p in inspect.signature(f).parameters.values() if p.default is p.empty])
        r = f(argv[1:]) if npar and not fn else f()
    except SystemExit as e:
        r = e.code
    if fn:
        print("%s() -> %r" % (fn, r))
        r = 0
    sys.exit(r if isinstance(r, int) else (0 if r is None else 1))


# ------------------------------------------------------------------ LP1 / LP2 roots
def lp1_layout(root):
    """('flat', dir) for a source-files style folder, ('install', root, native) for an LP1 install."""
    root = os.path.abspath(root)
    if os.path.exists(os.path.join(root, "s223.arc")):
        return ("flat", root)
    for base in (root, os.path.dirname(root)):
        nat = os.path.join(base, "nativePC")
        if os.path.isdir(os.path.join(nat, "ZZPack1")):
            return ("install", base, nat)
    if os.path.isdir(os.path.join(root, "ZZPack1")):
        return ("install", os.path.dirname(root), root)
    sys.exit("--lp1 %s: not an LP1 install (no nativePC\\ZZPack1) and not a flat folder (no s223.arc)" % root)


def lp1_flat_view(root, nat):
    """The flat LP1 folder the converters were written against (= source-files\\LP1: every stage and mission pack
    of ZZPack1, core / core_eng / d71003 of ZZPack2, the exe, message\\), as {name: real path} in an install.
    Only these: other archives of the install (ZZPack1\\benchmark.arc, ZZPack2\\s810..s830 multiplayer maps ...)
    change what the converters scan (lp1_sound's stages_all() lists every sNNN.arc; s8x0 don't decompress)."""
    import re
    out = {}
    z1 = os.path.join(nat, "ZZPack1")
    for n in sorted(os.listdir(z1)) if os.path.isdir(z1) else []:
        if re.fullmatch(r"(s\d{3}|m[0-9a-b]0_s\d{3}(boss)?)\.arc", n, re.I):
            out[n] = os.path.join(z1, n)
    for n in ("core.arc", "core_eng.arc", "d71003.arc"):
        out[n] = os.path.join(nat, "ZZPack2", n)
    out["LostPlanetDX10.exe"] = os.path.join(root, "LostPlanetDX10.exe")
    out["message"] = os.path.join(nat, "message")
    return out


def check_lp1(lay):
    """Name exactly what is missing (for the shell)."""
    need = ["s%s.arc" % s for s in ORDER] + ["m00_s220.arc", "m10_s100.arc", "m10_s110.arc", "core.arc", "core_eng.arc",
                                             "LostPlanetDX10.exe"]
    miss = []
    if lay[0] == "flat":
        miss = [n for n in need if not os.path.exists(os.path.join(lay[1], n))]
        if not os.path.isdir(os.path.join(lay[1], "message", "mes_usa")):
            miss.append("message\\mes_usa")
    else:
        root, nat = lay[1], lay[2]
        for n in need:
            if n.endswith(".exe"):
                p = os.path.join(root, n)
            elif n.startswith("core"):
                p = os.path.join(nat, "ZZPack2", n)
            else:
                p = os.path.join(nat, "ZZPack1", n)
            if not os.path.exists(p):
                miss.append(os.path.relpath(p, root))
        if not os.path.isdir(os.path.join(nat, "message", "mes_usa")):
            miss.append("nativePC\\message\\mes_usa")
    return miss


def sandbox_cfg(a, step, stage):
    lay = lp1_layout(a.lp1)
    out = a.target if a.direct else a.staging
    # one side scratch per output tree: stage_mod's bake_cache.json is read-modify-written by every scenery step, and
    # two runs sharing it corrupt it (JSONDecodeError, seen 19:50 with two staging runs side by side)
    side = SIDE if a.direct or os.path.normcase(a.staging) == os.path.normcase(STAGING) else         os.path.join(os.path.dirname(os.path.dirname(a.staging)), "side")
    rules = [dict(kind="keep", **{"from": SWEEP, "to": SWEEP}),
             dict(kind="scratch", **{"from": os.path.join(WORK, "scratch"), "to": side}),
             dict(kind="steam", **{"from": r"D:\Steam\steamapps\common\Lost Planet 2", "to": a.lp2}),
             dict(kind="block", **{"from": r"D:\Steam"})]
    if os.path.normcase(os.path.abspath(out)) != os.path.normcase(LIVE_LPC):
        rules.append(dict(kind="lpc", **{"from": LIVE_LPC, "to": out}))
    if os.path.normcase(os.path.abspath(a.lp2)) != os.path.normcase(os.path.join(ROOT, "game", "LP2")):
        rules.append(dict(kind="lp2", **{"from": os.path.join(ROOT, "game", "LP2", "nativePC"),
                                         "to": os.path.join(a.lp2, "nativePC")}))
        rules.append(dict(kind="lpc", **{"from": os.path.join(a.lp2, "nativePC", "lpc"), "to": out}))
    src1 = os.path.join(ROOT, "source-files", "LP1")
    vflat = None
    if lay[0] == "flat":
        if os.path.normcase(lay[1]) != os.path.normcase(src1):
            rules.append(dict(kind="lp1src", **{"from": src1, "to": lay[1]}))
        lp1_root = lay[1]
    else:
        root, nat = lay[1], lay[2]
        rules.append(dict(kind="vflat", **{"from": src1}))
        vflat = dict(root=root, dirs=[], extra=lp1_flat_view(root, nat))
        ref = os.path.join(ROOT, "game", "LP1ref", "nativePC")
        if os.path.normcase(nat) != os.path.normcase(ref):
            rules.append(dict(kind="lp1ref", **{"from": ref, "to": nat}))
        lp1_root = root
    rules.append(dict(kind="steam", **{"from": r"D:\Steam\steamapps\common\lost planet extreme condition",
                                       "to": lp1_root}))
    logs = "logs" if a.direct or a.staging == STAGING else "logs_" + os.path.basename(os.path.dirname(os.path.dirname(a.staging)))
    rep = os.path.join(CONV, logs, step, (stage or "all") + ".sandbox.json")
    return dict(rules=rules, vflat=vflat, write_ok=[out, side, SWEEP], live_lpc=LIVE_LPC if not a.direct else None,
                report=rep)


# ------------------------------------------------------------------ plan / progress
def plan(a):
    stages = [s for s in STAGES if not a.stage or s in a.stage]
    out = []
    for name, scope, mod, args, _, _ in STEPS:
        if a.only and name not in a.only:
            continue
        if name in a.skip:
            continue
        if name == "install" and not a.install:
            continue
        if name == "compare" and a.direct:
            continue
        if scope == "stage":
            out += [(name, s, [mod] + args(s)) for s in stages]
        elif scope == "set":
            ss = [s for s in args if s in stages]
            if ss:
                out.append((name, ",".join(ss), [mod] + ([] if name in NOARGS else ss)))
        elif scope == "global":
            if not a.stage or a.only and name in a.only:
                out.append((name, "", [mod] + args))
        elif scope == "always":
            out.append((name, "", [mod] + args))
        else:
            out.append((name, "", None))
    return out


def load_progress(path):
    try:
        return json.load(open(path, encoding="utf-8"))
    except Exception:  # noqa
        return {}


def save_progress(path, prog):
    tmp = path + ".tmp"
    with open(tmp, "w", encoding="utf-8") as f:
        json.dump(prog, f, indent=1)
    os.replace(tmp, path)


def log_line(text):
    os.makedirs(CONV, exist_ok=True)
    line = time.strftime("%Y-%m-%d %H:%M:%S ") + text
    print(line, flush=True)
    with open(os.path.join(CONV, "convert_all.log"), "a", encoding="utf-8") as f:
        f.write(line + "\n")


# ------------------------------------------------------------------ compare / install
def _volatile_free(o, dropped):
    if isinstance(o, dict):
        r = {}
        for k, v in o.items():
            if k.lower() in VOLATILE:
                dropped.add(k)
                continue
            r[k] = _volatile_free(v, dropped)
        return r
    if isinstance(o, list):
        return [_volatile_free(v, dropped) for v in o]
    return o


def same_bytes(p, q):
    if os.path.getsize(p) != os.path.getsize(q):
        return False
    with open(p, "rb") as f, open(q, "rb") as g:
        while True:
            a, b = f.read(1 << 20), g.read(1 << 20)
            if a != b:
                return False
            if not a:
                return True


def classify(p, q):
    if same_bytes(p, q):
        return "same", None
    if p.lower().endswith(".json"):
        try:
            d1, d2 = set(), set()
            if _volatile_free(json.load(open(p, encoding="utf-8")), d1) == _volatile_free(json.load(open(q, encoding="utf-8")), d2):
                return "volatile", sorted(d1 | d2)
        except Exception:  # noqa
            pass
    return "differ", None


def compare(a):
    t0 = time.time()
    res = {"same": [], "volatile": {}, "differ": [], "new": [], "live_only": []}
    gen = set()
    for dp, _, fs in os.walk(a.staging):
        for f in fs:
            if f.endswith(".tmp"):
                continue
            rel = os.path.relpath(os.path.join(dp, f), a.staging)
            gen.add(rel.lower())
            q = os.path.join(a.target, rel)
            if not os.path.exists(q):
                res["new"].append(rel)
                continue
            k, why = classify(os.path.join(dp, f), q)
            if k == "volatile":
                res["volatile"][rel] = why
            else:
                res[k].append(rel)
    for dp, _, fs in os.walk(a.target):
        for f in fs:
            rel = os.path.relpath(os.path.join(dp, f), a.target)
            if rel.lower() not in gen:
                res["live_only"].append(rel)
    for k in ("same", "differ", "new", "live_only"):
        res[k].sort()
    summ = {k: len(v) for k, v in res.items()}
    res["summary"] = summ
    res["seconds"] = round(time.time() - t0, 1)
    with open(os.path.join(CONV, "compare.json"), "w", encoding="utf-8") as f:
        json.dump(res, f, indent=1)
    lines = ["staging %s vs live %s: %s" % (a.staging, a.target, summ)]
    for k in ("differ", "new"):
        lines.append("\n== %s (%d)" % (k, len(res[k])))
        lines += res[k]
    lines.append("\n== volatile (identical after dropping time-like JSON keys) (%d)" % len(res["volatile"]))
    lines += ["%s  %s" % (r, ",".join(v)) for r, v in sorted(res["volatile"].items())]
    lines.append("\n== live_only, by pattern (%d)" % len(res["live_only"]))
    import re, collections
    c = collections.Counter(re.sub(r"s\d{3}", "sNNN", r) for r in res["live_only"])
    lines += ["%5d  %s" % (n, p) for p, n in sorted(c.items())]
    with open(os.path.join(CONV, "compare.txt"), "w", encoding="utf-8") as f:
        f.write("\n".join(lines) + "\n")
    return 0, "compare: %s in %.0f s" % (summ, res["seconds"])


def install(a, started):
    """started: when this generation began (epoch s); a live file modified after it is left alone."""
    import re
    cmp = json.load(open(os.path.join(CONV, "compare.json"), encoding="utf-8"))
    stamp = time.strftime("%Y%m%d-%H%M%S")
    bdir = os.path.join(SWEEP, "backup", stamp)
    done, skipped = [], []
    for kind in ("differ", "new"):
        for rel in cmp[kind]:
            words = set(re.split(r"[\_.]", rel.lower()))
            if any(h in words for h in a.hold):
                skipped.append((rel, "held"))
                continue
            src, dst = os.path.join(a.staging, rel), os.path.join(a.target, rel)
            if not os.path.abspath(dst).lower().startswith(os.path.abspath(a.target).lower() + os.sep):
                skipped.append((rel, "outside target"))
                continue
            if os.path.exists(dst) and started and os.path.getmtime(dst) > started:
                skipped.append((rel, "newer in live (someone regenerated it)"))
                continue
            if os.path.exists(dst):
                b = os.path.join(bdir, rel)
                os.makedirs(os.path.dirname(b), exist_ok=True)
                shutil.copy2(dst, b)
            os.makedirs(os.path.dirname(dst), exist_ok=True)
            shutil.copyfile(src, dst + ".sweep.tmp")
            os.replace(dst + ".sweep.tmp", dst)
            done.append((kind, rel))
    rep = dict(installed=done, skipped=skipped, backup=bdir)
    with open(os.path.join(CONV, "install_%s.json" % stamp), "w", encoding="utf-8") as f:
        json.dump(rep, f, indent=1)
    return 0, "install: %d files (%d new), %d skipped, backup %s (run work\\scratch\\drift\\relink.py <copy> for copies)" % (
        len(done), sum(1 for k, _ in done if k == "new"), len(skipped), bdir)


def code_hash():
    """md5 over every converter source in this folder (+ tools/osf, tools/xfs): equal hashes = same code."""
    import glob, hashlib
    h = hashlib.md5()
    for f in sorted(glob.glob(os.path.join(HERE, "*.py")) + glob.glob(os.path.join(ROOT, "tools", "osf", "*.py")) +
                    glob.glob(os.path.join(ROOT, "tools", "xfs", "*.py"))):
        if os.path.basename(f) in ("convert_all.py", "coverage_tour.py", "coverage_report.py"):
            continue
        with open(f, "rb") as fh:
            h.update(os.path.basename(f).encode() + fh.read())
    return h.hexdigest()[:12]


# ------------------------------------------------------------------ main
def main():
    if len(sys.argv) > 1 and sys.argv[1] == "--_step":
        return run_step(sys.argv[2:])
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--lp1", default=os.path.join(ROOT, "game", "LP1ref"))
    ap.add_argument("--lp2", default=os.path.join(ROOT, "game", "LP2"))
    ap.add_argument("--target", default=LIVE_LPC)
    ap.add_argument("--direct", action="store_true")
    ap.add_argument("--staging", default=STAGING, help="staging tree (must end in nativePC\\lpc)")
    ap.add_argument("--install", action="store_true")
    ap.add_argument("--stage", default="")
    ap.add_argument("--only", default="")
    ap.add_argument("--skip", default="")
    ap.add_argument("--hold", default="")
    ap.add_argument("--redo", action="store_true")
    ap.add_argument("--dry-run", action="store_true")
    ap.add_argument("--list", action="store_true")
    a = ap.parse_args()
    a.stage = ["s" + s.strip().lstrip("sS") for s in a.stage.split(",") if s.strip()]
    a.only = [s for s in a.only.split(",") if s]
    a.skip = [s for s in a.skip.split(",") if s]
    a.hold = [s.lower() for s in a.hold.split(",") if s]
    a.target, a.lp1, a.lp2 = os.path.abspath(a.target), os.path.abspath(a.lp1), os.path.abspath(a.lp2)
    a.staging = os.path.abspath(a.staging)
    if not a.staging.lower().endswith(os.sep + "nativepc" + os.sep + "lpc") or not a.staging.lower().startswith(SWEEP.lower()):
        sys.exit("--staging must be a ...\\nativePC\\lpc folder under %s" % SWEEP)
    for s in a.only + a.skip:
        if s not in STEP_NAMES:
            sys.exit("unknown step %s (steps: %s)" % (s, " ".join(STEP_NAMES)))
    if a.list:
        for name, scope, mod, args, rd, wr in STEPS:
            print("%-10s %-6s %-28s reads: %s\n%50s writes: %s" % (name, scope, mod or "(convert_all)", rd, "", wr))
        return 0
    if os.path.basename(a.target).lower() != "lpc":
        sys.exit("--target must be a ...\\nativePC\\lpc folder (got %s)" % a.target)
    if "\\steam\\" in a.target.lower() or "\\steam\\" in a.lp2.lower() or "\\steam\\" in a.lp1.lower():
        sys.exit("refusing a path under Steam: copy the game folders out of Steam first (copy, never move)")
    lay = lp1_layout(a.lp1)
    miss = check_lp1(lay)
    if miss:
        sys.exit("LP1 files missing in %s:\n  %s" % (a.lp1, "\n  ".join(miss)))
    os.makedirs(CONV, exist_ok=True)
    tag = "direct" if a.direct else ("staging" if a.staging == STAGING else "staging_" + os.path.basename(
        os.path.dirname(os.path.dirname(a.staging))))
    prog_path = os.path.join(CONV, "progress_%s.json" % tag)
    prog = {} if a.redo else load_progress(prog_path)
    steps = plan(a)
    if a.dry_run:
        print("LP1 %s (%s), LP2 templates %s, output %s" % (a.lp1, lay[0], a.lp2, a.target if a.direct else a.staging))
        for name, st, cmd in steps:
            k = "%s|%s" % (name, st)
            done = prog.get(k, {}).get("rc") == 0 and not (a.only and name in a.only)
            print("%-8s %-10s %-12s %s" % ("done" if done else "pending", name, st or "-", " ".join(cmd) if cmd else "(convert_all)"))
        return 0
    log_line("convert_all start: lp1=%s (%s) lp2=%s out=%s steps=%d" % (a.lp1, lay[0], a.lp2,
                                                                          a.target if a.direct else a.staging, len(steps)))
    t_all = time.time()
    failed = []
    for name, st, cmd in steps:
        key = "%s|%s" % (name, st)
        if prog.get(key, {}).get("rc") == 0 and not (a.only and name in a.only) and name not in ("compare", "install", "stages"):
            continue
        if os.path.exists(STOP):
            log_line("work\\STOP present: stopping before %s %s (re-run to resume)" % (name, st))
            return 3
        t0 = time.time()
        if name == "compare":
            rc, msg = compare(a)
        elif name == "install":
            ts = [v["started"] for k, v in prog.items() if not k.startswith(("compare|", "install|")) and v.get("started")]
            rc, msg = install(a, min(ts) if ts else 0)
        else:
            ldir = os.path.join(CONV, "logs" if a.direct or a.staging == STAGING else "logs_" + os.path.basename(os.path.dirname(os.path.dirname(a.staging))), name)
            os.makedirs(ldir, exist_ok=True)
            env = dict(os.environ, LPC_SANDBOX=json.dumps(sandbox_cfg(a, name, st.replace(",", "_"))),
                       PYTHONIOENCODING="utf-8")
            p = subprocess.run([sys.executable, "-I", os.path.abspath(__file__), "--_step"] + cmd, cwd=HERE, env=env,
                               capture_output=True, text=True, encoding="utf-8", errors="replace")
            rc = p.returncode
            lp = os.path.join(ldir, (st.replace(",", "_") or "all") + ".log")
            with open(lp, "w", encoding="utf-8") as f:
                f.write("$ %s\n%s\n--- stderr\n%s" % (" ".join(cmd), p.stdout, p.stderr))
            tail = (p.stderr.strip() or p.stdout.strip()).splitlines()[-1:] if rc else []
            msg = "rc %d%s" % (rc, (": " + tail[0][:200]) if tail else "")
        sec = round(time.time() - t0, 1)
        prog[key] = dict(rc=rc, seconds=sec, finished=time.strftime("%Y-%m-%d %H:%M:%S"), started=round(t0),
                         code=code_hash())     # teammates edit converters while a run goes: which code made it
        save_progress(prog_path, prog)
        log_line("%-10s %-10s %6.1f s  %s" % (name, st or "-", sec, msg))
        if rc:
            failed.append(key)
    log_line("convert_all done in %.0f s, %d failed%s" % (time.time() - t_all, len(failed),
                                                        (": " + " ".join(failed)) if failed else ""))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
