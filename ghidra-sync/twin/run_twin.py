"""Twin: run the headless Ghidra steps for LP1 <-> LP2 function matching, resumable.

Steps (in order; each is skipped when its output exists; stops between steps when work\\STOP exists):
  export_lp1 / export_lp2   TwinExport.java  -> scratch\\twin\\export\\<game>_funcs.tsv  (seconds to minutes)
  sigs_lp1 / sigs_lp2       TwinBSim.java sigs -> scratch\\twin\\bsim\\xml_<game>\\sigs_NNN.xml + vec_NNN.tsv (hours for LP2)
  insert_lp2 / insert_lp1   TwinBSim.java insert -> scratch\\twin\\bsim\\db_<game>.mv.db  (H2 BSim database, medium_32)
  query_lp1                 LP1 functions -> nearest in db_lp2 -> scratch\\twin\\bsim\\near_lp1_vs_lp2\\near_NNN.tsv
  query_lp2                 LP2 functions -> nearest in db_lp1 -> scratch\\twin\\bsim\\near_lp2_vs_lp1\\near_NNN.tsv
Then run match.py (pure Python, no Ghidra).

Ghidra projects used: ghidra-copies\\twin-lp1, ghidra-copies\\twin-lp2 (copies; opened -readOnly, never saved).
Usage: python run_twin.py [step ...]      (no args = all steps)
Env: TWIN_MAXMEM (default 8G) heap for each headless run.
"""
import os, subprocess, sys, time

ROOT = r"D:\Lost Planet Combined"
HERE = os.path.dirname(os.path.abspath(__file__))
HEADLESS = os.path.join(ROOT, "tools", "ghidra_12.2_PUBLIC", "support", "analyzeHeadless.bat")
SCR = os.path.join(ROOT, "work", "scratch", "twin")
STOP = os.path.join(ROOT, "work", "STOP")
PROGRESS = os.path.join(SCR, "progress.md")
PROJ = {
    "lp1": (os.path.join(ROOT, "ghidra-copies", "twin-lp1"), "LP1", "LostPlanetDX10.exe"),
    "lp2": (os.path.join(ROOT, "ghidra-copies", "twin-lp2"), "LP2", "LP2DX11.exe.unpacked.exe"),
}
BS = os.path.join(SCR, "bsim")


def log(msg):
    line = "- %s %s\n" % (time.strftime("%Y-%m-%d %H:%M:%S"), msg)
    with open(PROGRESS, "a", encoding="utf-8") as f:
        f.write(line)
    print(line, end="", flush=True)


def headless(game, script, args, logname):
    projdir, proj, prog = PROJ[game]
    env = dict(os.environ)
    env["GHIDRA_HEADLESS_MAXMEM"] = os.environ.get("TWIN_MAXMEM", "8G")
    cmd = [HEADLESS, projdir, proj, "-process", prog, "-noanalysis", "-readOnly",
           "-scriptPath", HERE, "-postScript", script] + args
    lp = os.path.join(SCR, "logs", logname + ".log")
    os.makedirs(os.path.dirname(lp), exist_ok=True)
    with open(lp, "w", encoding="utf-8") as lf:
        subprocess.run(cmd, stdout=lf, stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL, env=env)
    return open(lp, encoding="utf-8", errors="replace").read()


def done_sigs(game):
    d = os.path.join(BS, "xml_" + game)
    return os.path.exists(os.path.join(d, "COMPLETE"))


def step(name):
    game = name.split("_")[1]
    if name.startswith("export"):
        out = os.path.join(SCR, "export", game + "_funcs.tsv")
        if os.path.exists(out):
            return True
        tmp = out + ".part"
        txt = headless(game, "TwinExport.java", [tmp], name)
        if "LPC_TWIN_EXPORT" not in txt:
            log("%s FAILED (logs\\%s.log)" % (name, name)); return False
        os.replace(tmp, out)
        log("%s done: %s" % (name, txt.split("LPC_TWIN_EXPORT")[1].split("\n")[0].strip()))
        return True
    if name.startswith("sigs"):
        d = os.path.join(BS, "xml_" + game)
        if done_sigs(game):
            return True
        txt = headless(game, "TwinBSim.java", ["sigs", d, "4000"], name)
        if "LPC_TWIN sigs complete" in txt:
            open(os.path.join(d, "COMPLETE"), "w").write(time.strftime("%Y-%m-%d %H:%M:%S\n"))
            log("%s done (%d chunks)" % (name, len([f for f in os.listdir(d) if f.startswith("sigs_")])))
            return True
        log("%s stopped/failed after %d chunks (logs\\%s.log); re-run to resume" %
            (name, len([f for f in os.listdir(d) if f.startswith("sigs_") and f.endswith(".xml")]), name))
        return False
    if name.startswith("insert"):
        mark = os.path.join(BS, "db_%s.inserted" % game)
        if os.path.exists(mark):
            return True
        txt = headless(game, "TwinBSim.java", ["insert", os.path.join(BS, "xml_" + game), os.path.join(BS, "db_" + game)], name)
        if "LPC_TWIN inserted" in txt or "LPC_TWIN already inserted" in txt:
            open(mark, "w").write(time.strftime("%Y-%m-%d %H:%M:%S\n"))
            log("%s done" % name); return True
        log("%s FAILED (logs\\%s.log)" % (name, name)); return False
    if name.startswith("query"):
        other = "lp2" if game == "lp1" else "lp1"
        outd = os.path.join(BS, "near_%s_vs_%s" % (game, other))
        mark = os.path.join(outd, "COMPLETE")
        if os.path.exists(mark):
            return True
        txt = headless(game, "TwinBSim.java", ["query", os.path.join(BS, "xml_" + game), os.path.join(BS, "db_" + other), outd, "10", "0.5"], name)
        if "LPC_TWIN query complete" in txt:
            open(mark, "w").write(time.strftime("%Y-%m-%d %H:%M:%S\n"))
            log("%s done" % name); return True
        log("%s stopped/failed (logs\\%s.log); re-run to resume" % (name, name)); return False
    raise SystemExit("unknown step " + name)


STEPS = ["export_lp1", "export_lp2", "sigs_lp1", "sigs_lp2", "insert_lp2", "insert_lp1", "query_lp1", "query_lp2"]

if __name__ == "__main__":
    os.makedirs(os.path.join(SCR, "export"), exist_ok=True)
    todo = sys.argv[1:] or STEPS
    for s in todo:
        if os.path.exists(STOP):
            log("STOP file present, stopping before " + s); break
        if not step(s):
            break
