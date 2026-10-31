"""Resumable runner for job 02 (structure recovery). Same conventions as run_function_map.py:
progress in work/structure/progress.json, a work/STOP file stops cleanly between steps.

  python py/run_structure.py            run all pending steps
  python py/run_structure.py --redo X   forget step X (and run it again)
  python py/run_structure.py --only X   run just step X
"""
import argparse, datetime, json, os, subprocess, sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from run_function_map import ghidra, WORK, STOP  # noqa: E402

ST = os.path.join(WORK, "structure")
FM = os.path.join(WORK, "function-map")
PROGRESS = os.path.join(ST, "progress.json")


def st(n):
    return os.path.join(ST, n)


LP1_DTI_CTOR = "0x0063f440"


def lp1(script, *args, write=False):
    os.makedirs(st("lp1"), exist_ok=True)
    return ghidra(script, *args, write=write, proj="LP1", program="LostPlanetDX10.exe", log_name=script.replace(".java", "-LP1.log"))


def py(module, *args):
    subprocess.run([sys.executable, os.path.join(WORK, "py", module), *args], check=True)


STEPS = [
    ("emu_props", lambda: ghidra("EmuProps.java", os.path.join(FM, "dti_vfuncs.csv"), st("props_raw.csv"), st("props_funcs.csv"))),
    ("fields", lambda: py("fields.py")),
    ("struct_plan", lambda: py("build_structs.py")),
    # slot 3 -> createProperty: regenerate the job-01 names list and re-apply (ApplyNames only renames our own names)
    ("rename_cp", lambda: (py("dti_names.py"),
                           ghidra("ApplyNames.java", os.path.join(FM, "names_to_apply.csv"), write=True))),
    ("apply_structs", lambda: ghidra("ApplyStructs.java", st("struct_plan.tsv"), st("structs-report.txt"), write=True)),
    ("emu_singletons", lambda: ghidra("EmuSingletons.java", os.path.join(FM, "dti.csv"), st("singletons_raw.csv"), "^s[A-Za-z0-9_]+$")),
    ("static_singletons", lambda: ghidra("StaticSingletons.java", os.path.join(FM, "dti.csv"), st("singletons_static.csv"))),
    ("singletons", lambda: py("singletons.py")),
    # steps 2 + 3 applied together: singleton globals, MtDTI/MtProperty types, core API names and signatures
    ("apply_globals", lambda: ghidra("ApplyGlobals.java", st("core_api.tsv"), st("singletons.csv"), os.path.join(FM, "dti.csv"),
                                     st("globals-report.txt"), write=True)),
    # step 4: reads the exe directly (no Ghidra); also maps source-files\LP2\aArea_1_01_v (read-only)
    ("type_ids", lambda: py("type_ids.py")),
    ("area_table", lambda: py("area_table.py")),
    # step 6: LP1 first pass. Same scripts, LP1's MtDTI ctor (0x0063f440, found from the "sCamera" init).
    ("lp1_discover", lambda: lp1("Discover.java", st("lp1/discover-report.txt"), LP1_DTI_CTOR, write=True)),
    ("lp1_dti_scan", lambda: lp1("ScanDTI.java", st("lp1/dti.csv"), st("lp1/dti_vtables.csv"), LP1_DTI_CTOR)),
    ("lp1_tables", lambda: (py("lp1_tables.py"), py("lp1_tables.py", "--decode"))),
]


def load():
    return json.load(open(PROGRESS)) if os.path.exists(PROGRESS) else {"steps": {}}


def save(s):
    os.makedirs(ST, exist_ok=True)
    tmp = PROGRESS + ".tmp"
    json.dump(s, open(tmp, "w"), indent=2)
    os.replace(tmp, PROGRESS)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--redo", action="append", default=[])
    ap.add_argument("--only")
    a = ap.parse_args()
    s = load()
    for r in a.redo:
        s["steps"].pop(r, None)
    save(s)
    for name, fn in STEPS:
        if a.only and name != a.only:
            continue
        if s["steps"].get(name, {}).get("status") == "done" and not a.only:
            continue
        if os.path.exists(STOP):
            print(f"STOP file found, stopping before step '{name}'")
            return
        print(f"== {name}")
        t0 = datetime.datetime.now()
        s["steps"][name] = {"status": "running", "started": t0.isoformat(timespec="seconds")}
        save(s)
        try:
            fn()
        except Exception as e:
            s["steps"][name].update(status="failed", error=str(e)[:2000])
            save(s)
            raise
        s["steps"][name].update(status="done", finished=datetime.datetime.now().isoformat(timespec="seconds"),
                                seconds=round((datetime.datetime.now() - t0).total_seconds(), 1))
        save(s)
    print("all requested steps done")


if __name__ == "__main__":
    main()
