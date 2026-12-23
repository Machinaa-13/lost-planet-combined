"""Dry-run survey of every LP1 stage for the scenery / environment converters (track B, job 06). Python 3 stdlib.

python survey_mod.py [stage ...] [--csv out.csv]

For each source-files\\LP1\\sNNN.arc: converts every texture and model in memory (lp1_tex.convert, lp1_mod.convert,
nothing written), reads the env inputs (env_mod.lp1_env), and reports what the converters had to approximate:
LP1 vertex formats / strides / primitives, material kinds, dropped flags, failures. Resumable: results are cached per
stage in work\\scratch\\lp1port-B\\survey\\<stage>.json; delete a file to redo that stage. Stops cleanly between
stages when work\\STOP exists.
"""
import collections, csv, glob, json, os, sys, time, traceback
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mtlib, lp1_geo, lp1_mod, lp1_tex

SRC1 = os.path.join(mtlib.ROOT, "source-files", "LP1")
CACHE = os.path.join(mtlib.WORK, "scratch", "lp1port-B", "survey")


def survey(stage):
    t0 = time.time()
    arc = mtlib.Arc(os.path.join(SRC1, stage + ".arc"))
    out = dict(stage=stage, models=[], textures=dict(n=0, failed=[], formats=collections.Counter()), env={}, errors=[])
    import stage_mod
    static, sky, anim = stage_mod.lp1_scenery(arc, stage)
    scenery = {n.lower() for n in static + anim + ([sky] if sky else [])}
    out["scenery"] = dict(static=len(static), sky=sky, animated=len(anim),
                          missing=[n for n in static + anim + ([sky] if sky else [])
                                   if not any(e.name.lower() == n.lower() for e in arc.entries)])
    for e in arc.entries:
        if e.type == mtlib.lp1_type_id("rTexture"):
            out["textures"]["n"] += 1
            try:
                _, info = lp1_tex.convert(e.data, e.name)
                out["textures"]["formats"]["%s/%d" % (info["fourcc"], info["lp2_format"])] += 1
            except Exception as ex:
                out["textures"]["failed"].append("%s: %s" % (e.name, ex))
    for e in arc.entries:
        if e.type != mtlib.lp1_type_id("rModel"):
            continue
        if e.name.lower() not in scenery:
            out.setdefault("not_scenery", []).append(e.name)      # objects, actors, weapons, effect models
            continue
        rec = dict(name=e.name)
        try:
            m = lp1_geo.Lp1Model(e.data)
            rec.update(bones=m.bones, meshes=m.nmesh, vertices=m.nvert, lp1_triangles=m.unk14,
                       kinds=dict(collections.Counter("stride%d/vfmt%d/prim%d" % (x["stride"], x["vfmt"], x["prim"]) for x in m.meshes)))
            data, rep = lp1_mod.convert(e.data, "lpc\\", flat_nm="flat", black_mm="mm", black_cm="cm")
            chk = lp1_mod.Lp2Model(data)
            rec.update(ok=chk.encode() == data and not chk.check(), totals=rep["totals"],
                       material_kinds=dict(collections.Counter(x["kind"] for x in rep["materials"])),
                       lp1_material_bits=dict(collections.Counter(x["lp1_flags"].split("/")[1] for x in rep["materials"])),
                       dropped=dict(rep["dropped"]), warnings=rep["warnings"],
                       winding_min=min([x["winding"] for x in rep["meshes"]] or [1.0]))
        except Exception as ex:
            rec.update(ok=False, error="%s: %s" % (type(ex).__name__, ex))
        out["models"].append(rec)
    try:
        import env_mod
        env = env_mod.lp1_env(stage)
        out["env"] = dict(pack=env["source"], lights=env["lights_source"], frame=env["frame"],
                          fog=[env["fog"]["start"], env["fog"]["end"]], sun_diffuse=env["sun"]["diffuse"])
    except Exception as ex:
        out["env"] = dict(error="%s: %s" % (type(ex).__name__, ex))
    out["textures"]["formats"] = dict(out["textures"]["formats"])
    out["seconds"] = round(time.time() - t0, 1)
    return out


def main():
    argv = sys.argv[1:]
    if "--csv" in argv:
        i = argv.index("--csv"); argv = argv[:i] + argv[i + 2:]
    args = [x for x in argv if not x.startswith("--")]
    stages = args or sorted(os.path.basename(p)[:-4] for p in glob.glob(os.path.join(SRC1, "s[0-9]*.arc")))
    os.makedirs(CACHE, exist_ok=True)
    res = []
    for st in stages:
        cp = os.path.join(CACHE, st + ".json")
        if os.path.exists(cp):
            res.append(json.load(open(cp)))
            continue
        if os.path.exists(os.path.join(mtlib.WORK, "STOP")):
            print("work\\STOP present: stopping before", st)
            break
        try:
            r = survey(st)
        except Exception:
            r = dict(stage=st, errors=[traceback.format_exc()])
        json.dump(r, open(cp, "w"), indent=1)
        res.append(r)
        ok = all(m.get("ok") for m in r.get("models", []))
        print("%s %5.1fs models %s ok=%s tex %d failed %d env %s" % (st, r.get("seconds", 0),
              [m["name"].rsplit("\\", 1)[-1] for m in r.get("models", [])], ok, r.get("textures", {}).get("n", 0),
              len(r.get("textures", {}).get("failed", [])), r.get("env", {}).get("error", "ok")))
    if "--csv" in sys.argv:
        with open(sys.argv[sys.argv.index("--csv") + 1], "w", newline="") as f:
            w = csv.writer(f)
            w.writerow(["stage", "model", "ok", "bones", "meshes", "triangles", "lp1_mesh_kinds", "material_kinds",
                        "dropped", "error", "env_pack", "env_lights", "env_frame", "tex_failed"])
            for r in res:
                for m in r.get("models", []) or [{}]:
                    w.writerow([r["stage"], m.get("name", ""), m.get("ok"), m.get("bones"), m.get("meshes"),
                                (m.get("totals") or {}).get("triangles"), json.dumps(m.get("kinds")),
                                json.dumps(m.get("material_kinds")), json.dumps(m.get("dropped")), m.get("error", ""),
                                r.get("env", {}).get("pack", r.get("env", {}).get("error")), r.get("env", {}).get("lights"),
                                r.get("env", {}).get("frame"), len(r.get("textures", {}).get("failed", []))])


if __name__ == "__main__":
    import safeargs
    safeargs.check(__doc__)
    main()
