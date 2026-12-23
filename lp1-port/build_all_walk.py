"""Walk side for every LP1 stage, in LP1 campaign order (job 06): runs build_stage.py --stage X for each stage and
logs time and the key numbers per stage to work\\scratch\\lp1port-A\\walk_all.log (+ .json).

python build_all_walk.py [stage ...]      default: all 37 in campaign order; stops cleanly if work\\STOP exists
Resumable: a stage whose lpc\\<stage>\\manifest.json is newer than build_stage.py, every converter it uses and the
stage's objset_manifest.json (lp1_osf.py's LP1 objects) is skipped (delete the manifest to force it).
After each rebuilt stage: env_mod.py --merge-only, so redirect_env_full*_<stage>.txt (the table Warp loads through
lpc\\stages.txt) carries the new walk table, incl. the LP1 object lines (Drift, 2026-11-02: 34 stages had been built
before their objset_manifest.json existed and loaded no LP1 objects)."""
import json, os, subprocess, sys, time
HERE = os.path.dirname(os.path.abspath(__file__))
WORK = os.path.dirname(HERE)
ROOT = os.path.dirname(WORK)
LPC = os.path.join(ROOT, "game", "LP2", "nativePC", "lpc")
LOG = os.path.join(WORK, "scratch", "lp1port-A", "walk_all.log")
ORDER = ("223 104 111 102 105 106 121 124 123 131 201 202 204 205 211 112 113 221 222 224 132 151 141 "
         "401 402 501 502 413 411 412 601 602 603 611 612 621 622").split()
TOOLS = ["build_stage.py", "lp1_sbc.py", "lp1_hkx.py", "lp1_lnv.py", "lp1_geo.py", "lp1_tex.py"]


def fresh(st):
    m = os.path.join(LPC, st, "manifest.json")
    if not os.path.exists(m):
        return False
    t = os.path.getmtime(m)
    om = os.path.join(LPC, st, "objset_manifest.json")
    if os.path.exists(om) and os.path.getmtime(om) >= t:
        return False
    return all(os.path.getmtime(os.path.join(HERE, x)) < t for x in TOOLS)


def summary(st):
    m = json.load(open(os.path.join(LPC, st, "manifest.json"), encoding="utf-8"))
    out = dict(stage=st, start=m.get("lp1_start", {}).get("pos"))
    for c in m["converted"]:
        if c["kind"] == "sbc":
            out.setdefault("sbc", []).append("%s %d polys %d parts%s" % (
                c["path"].split("\\")[-1], c["polys"], c["parts"],
                (" unmapped %s" % c["unmapped_specials"]) if c.get("unmapped_specials") else ""))
        if c["kind"] == "hkx":
            out["hkx_bodies"] = c["bodies"]
    for s in m["staged"]:
        if s["kind"] == "lnv":
            out["nav"] = "%d polys, %d pieces, largest %s" % (s["polygons"], s["components"], s["largest"][:3])
    return out


def main():
    stages = ["s" + s.lstrip("s") for s in (sys.argv[1:] or ORDER)]
    os.makedirs(os.path.dirname(LOG), exist_ok=True)
    results = []
    for st in stages:
        if os.path.exists(os.path.join(WORK, "STOP")):
            print("STOP file found, stopping before", st)
            break
        if fresh(st):
            print(st, "up to date, skipped")
            results.append(dict(summary(st), skipped=True))
            continue
        t0 = time.time()
        p = subprocess.run([sys.executable, os.path.join(HERE, "build_stage.py"), "--stage", st],
                           capture_output=True, text=True)
        dt = time.time() - t0
        if p.returncode:
            r = dict(stage=st, error=p.stderr.strip().splitlines()[-1] if p.stderr else "rc %d" % p.returncode,
                     seconds=round(dt))
        else:
            r = dict(summary(st), seconds=round(dt))
            q = subprocess.run([sys.executable, os.path.join(HERE, "env_mod.py"), "--stage", st, "--merge-only"],
                               capture_output=True, text=True)
            r["env_full"] = "merged" if q.returncode == 0 else (q.stderr or q.stdout).strip().splitlines()[-1]
        results.append(r)
        line = json.dumps(r)
        print(line)
        with open(LOG, "a", encoding="utf-8") as f:
            f.write(time.strftime("%H:%M:%S ") + line + "\n")
    json.dump(results, open(LOG.replace(".log", ".json"), "w"), indent=1)


if __name__ == "__main__":
    import safeargs
    safeargs.check(__doc__)
    main()
