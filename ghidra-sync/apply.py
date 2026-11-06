"""Apply the merged names (merged_lp2.csv / merged_lp1.csv, + optional comments_/fields_ files) to a Ghidra project.

Default target: the MAIN projects (ghirdra-projects). Before writing it
  - refuses if the project is open (<game>.lock) or a Ghidra process holds it,
  - backs it up to ghidra-backups\\<yyyymmdd-hhmm>-ledger-<game> (the .gpr + .rep) unless --no-backup,
then runs ApplySync.java headless (-noanalysis, saved) and records the counts in work\\scratch\\ledger\\apply_log.csv.
Usage: python apply.py [--game LP2|LP1|both] [--project-dir DIR] [--no-backup] [--dry]
"""
import argparse, csv, os, shutil, subprocess, sys, time

ROOT = r"D:\Lost Planet Combined"
MAIN = os.path.join(ROOT, "ghirdra-projects")
BACK = os.path.join(ROOT, "ghidra-backups")
SYNC = os.path.join(ROOT, "work", "ghidra-sync")
SCR = os.path.join(ROOT, "work", "scratch", "ledger")
HEADLESS = os.path.join(ROOT, "tools", "ghidra_12.2_PUBLIC", "support", "analyzeHeadless.bat")
STOP = os.path.join(ROOT, "work", "STOP")


def ghidra_holds(projdir):
    """True if a running java process has this project directory on its command line"""
    try:
        out = subprocess.run(["powershell", "-NoProfile", "-Command",
                              "Get-CimInstance Win32_Process -Filter \"Name='java.exe' or Name='javaw.exe'\" | "
                              "Select-Object -ExpandProperty CommandLine"], capture_output=True, text=True).stdout
    except Exception:
        return False
    return projdir.lower().rstrip("\\") in out.lower()


def backup(projdir, game):
    dst = os.path.join(BACK, time.strftime("%Y%m%d-%H%M") + "-ledger-" + game)
    if os.path.exists(dst):
        return dst
    os.makedirs(dst)
    shutil.copy2(os.path.join(projdir, game + ".gpr"), dst)
    shutil.copytree(os.path.join(projdir, game + ".rep"), os.path.join(dst, game + ".rep"))
    return dst


def apply(game, projdir, do_backup=True, dry=False):
    lock = os.path.join(projdir, game + ".lock")
    if os.path.exists(lock):
        raise SystemExit("%s is open in Ghidra (%s exists): close it first" % (game, lock))
    if ghidra_holds(projdir):
        raise SystemExit("a Ghidra process is using %s: wait for it" % projdir)
    merged = os.path.join(SYNC, "merged_%s.csv" % game.lower())
    comments = os.path.join(SYNC, "comments_%s.csv" % game.lower())
    fields = os.path.join(SYNC, "fields_%s.csv" % game.lower())
    if dry:
        print("would apply", merged, "to", projdir, game)
        return None
    bdir = backup(projdir, game) if do_backup else ""
    if bdir:
        print("backup:", bdir)
    log = os.path.join(SCR, "apply-%s-%s.log" % (game, time.strftime("%Y%m%d-%H%M%S")))
    cmd = [HEADLESS, projdir, game, "-process", "-noanalysis", "-scriptPath", SYNC, "-postScript", "ApplySync.java",
           merged, comments if os.path.exists(comments) else "-", fields if os.path.exists(fields) else "-"]
    t = time.time()
    with open(log, "w", encoding="utf-8") as lf:
        subprocess.run(cmd, stdout=lf, stderr=subprocess.STDOUT)
    txt = open(log, encoding="utf-8", errors="replace").read()
    line = next((l for l in txt.splitlines() if "LPC_SYNC" in l), None)
    if not line:
        raise SystemExit("ApplySync failed, see " + log)
    counts = dict(kv.split("=") for kv in line.split("LPC_SYNC", 1)[1].split() if "=" in kv)
    saved = "Save succeeded" in txt or "REPORT: Save" in txt or "saved" in txt.lower()
    print(game, counts, "(%.0f s)" % (time.time() - t))
    p = os.path.join(SCR, "apply_log.csv")
    new = not os.path.exists(p)
    with open(p, "a", encoding="utf-8", newline="") as f:
        w = csv.writer(f, lineterminator="\r\n")
        if new:
            w.writerow(["time", "game", "project", "backup", "log", "counts"])
        w.writerow([time.strftime("%Y-%m-%d %H:%M"), game, projdir, bdir, log, " ".join("%s=%s" % kv for kv in counts.items())])
    return counts


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--game", default="both")
    ap.add_argument("--project-dir", default=MAIN)
    ap.add_argument("--no-backup", action="store_true")
    ap.add_argument("--dry", action="store_true")
    a = ap.parse_args()
    for g in (["LP2", "LP1"] if a.game == "both" else [a.game]):
        if os.path.exists(STOP):
            print("STOP file: stopping before", g)
            return
        apply(g, a.project_dir, not a.no_backup, a.dry)


if __name__ == "__main__":
    main()
