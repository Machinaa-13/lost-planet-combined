"""Resumable runner for the LP2 function-map job.

Each step runs once; finished steps are recorded in function-map/progress.json.
Create a file named STOP in work/ to stop cleanly before the next step.

  python py/run_function_map.py            run all pending steps
  python py/run_function_map.py --redo X   forget step X (and run it again)
  python py/run_function_map.py --only X   run just step X
"""
import argparse, datetime, json, os, subprocess, sys

WORK = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ROOT = os.path.dirname(WORK)
FM = os.path.join(WORK, "function-map")
PROGRESS = os.path.join(FM, "progress.json")
STOP = os.path.join(WORK, "STOP")
HEADLESS = os.path.join(ROOT, "tools", "ghidra_12.2_PUBLIC", "support", "analyzeHeadless.bat")
PROJ_DIR = os.path.join(ROOT, "ghirdra-projects")  # sic: folder is spelled this way on disk
PROJ = "LP2"
PROGRAM = "LP2DX11.exe.unpacked.exe"
SCRIPTS = os.path.join(WORK, "ghidra-scripts")
LOGS = os.path.join(WORK, "scratch", "logs")  # gitignored


def ghidra(script, *args, write=False, proj=PROJ, program=PROGRAM, log_name=None):
    """Run one Ghidra script headless on a program (LP2 by default)."""
    os.makedirs(LOGS, exist_ok=True)
    cmd = [HEADLESS, PROJ_DIR, proj, "-process", program, "-noanalysis",
           "-scriptPath", SCRIPTS, "-postScript", script, *args]
    if not write:
        cmd.insert(cmd.index("-noanalysis") + 1, "-readOnly")
    env = dict(os.environ, GHIDRA_HEADLESS_MAXMEM="16G")
    log = os.path.join(LOGS, log_name or script.replace(".java", ".log"))
    with open(log, "w", encoding="utf-8", errors="replace") as lf:
        p = subprocess.run(cmd, stdout=lf, stderr=subprocess.STDOUT, env=env)
    text = open(log, encoding="utf-8", errors="replace").read()
    if p.returncode != 0 or "LPC_DONE" not in text:
        tail = "\n".join(text.splitlines()[-40:])
        raise RuntimeError(f"{script} failed (rc={p.returncode}), log {log}\n{tail}")
    return text


def py(module, *args):
    subprocess.run([sys.executable, os.path.join(WORK, "py", module), *args], check=True)


def fm(name):
    return os.path.join(FM, name)


STEPS = [
    # Ghidra's auto-analysis missed most vtable-only code; find it first (writes to the project).
    ("discover", lambda: ghidra("Discover.java", fm("discover-report.txt"), write=True)),
    ("split_merged", lambda: ghidra("SplitMerged.java", fm("split-report.txt"), write=True)),
    ("export", lambda: ghidra("ExportFunctions.java", fm("functions.csv"), fm("calls.csv"))),
    ("export_vtables", lambda: ghidra("ExportVtables.java", fm("vtables_raw.csv"))),
    ("dti_scan", lambda: ghidra("ScanDTI.java", fm("dti.csv"), fm("dti_vtables.csv"))),
    ("classify", lambda: py("classify.py")),
    ("dti_names", lambda: py("dti_names.py")),
    ("apply_names", lambda: ghidra("ApplyNames.java", fm("names_to_apply.csv"), write=True)),
    ("reexport", lambda: ghidra("ExportFunctions.java", fm("functions.csv"), fm("calls.csv"))),
    ("reclassify", lambda: py("classify.py")),
    ("subsystems", lambda: py("subsystems.py")),
]


def load():
    if os.path.exists(PROGRESS):
        return json.load(open(PROGRESS))
    return {"steps": {}}


def save(state):
    os.makedirs(FM, exist_ok=True)
    tmp = PROGRESS + ".tmp"
    json.dump(state, open(tmp, "w"), indent=2)
    os.replace(tmp, PROGRESS)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--redo", action="append", default=[])
    ap.add_argument("--only")
    a = ap.parse_args()
    state = load()
    for r in a.redo:
        state["steps"].pop(r, None)
    save(state)
    for name, fn in STEPS:
        if a.only and name != a.only:
            continue
        if state["steps"].get(name, {}).get("status") == "done" and not a.only:
            continue
        if os.path.exists(STOP):
            print(f"STOP file found, stopping before step '{name}'")
            return
        print(f"== {name}")
        t0 = datetime.datetime.now()
        state["steps"][name] = {"status": "running", "started": t0.isoformat(timespec="seconds")}
        save(state)
        try:
            fn()
        except Exception as e:
            state["steps"][name].update(status="failed", error=str(e)[:2000])
            save(state)
            raise
        state["steps"][name].update(status="done", finished=datetime.datetime.now().isoformat(timespec="seconds"),
                                    seconds=round((datetime.datetime.now() - t0).total_seconds(), 1))
        save(state)
    print("all requested steps done")


if __name__ == "__main__":
    main()
