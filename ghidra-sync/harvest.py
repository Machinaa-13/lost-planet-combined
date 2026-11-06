"""Harvest what teammates named in their own Ghidra copies (ghidra-copies\\<name>) and did not bring back.

For every copy: fingerprint the program database (md5 of the .gbf files). A copy whose database is byte-identical to
the main project's (ghirdra-projects\\LP1|LP2) cannot hold anything new: it is marked harvested without running Ghidra.
Otherwise ExportUserNames.java runs headless READ-ONLY on the copy (-readOnly -noanalysis; nothing is saved) and the
export is diffed against the main project's export: function names, labels, comments, data types that differ.

Output (work\\ghidra-sync\\):
  harvest\\<copy>.csv   rows the copy has that the main project does not (kind,game,address,namespace,name,detail,source,main)
  harvest\\summary.csv  one row per copy: game, size, last modified, lock, fingerprint, status, counts
  candidates.csv       all harvested function/label names, merged, with conflict flags
Progress / cache: work\\scratch\\ledger\\harvest_state.json (fingerprints by size+mtime; harvested copies are skipped
while their files are unchanged). Stops cleanly between copies when work\\STOP exists.

Usage: python harvest.py [--only copy1,copy2] [--jobs 2] [--force]
"""
import argparse, csv, hashlib, json, os, subprocess, sys, time
from concurrent.futures import ThreadPoolExecutor

ROOT = r"D:\Lost Planet Combined"
COPIES = os.path.join(ROOT, "ghidra-copies")
MAIN = os.path.join(ROOT, "ghirdra-projects")
SYNC = os.path.join(ROOT, "work", "ghidra-sync")
HARV = os.path.join(SYNC, "harvest")
SCR = os.path.join(ROOT, "work", "scratch", "ledger")
EXP = os.path.join(SCR, "export")
STATE = os.path.join(SCR, "harvest_state.json")
HEADLESS = os.path.join(ROOT, "tools", "ghidra_12.2_PUBLIC", "support", "analyzeHeadless.bat")
STOP = os.path.join(ROOT, "work", "STOP")
FIELDS = ["kind", "game", "address", "namespace", "name", "detail", "source", "main"]

sys.path.insert(0, SYNC)
import names_merge as nm  # noqa: E402


def load_state():
    try:
        return json.load(open(STATE, encoding="utf-8"))
    except Exception:
        return {"files": {}, "copies": {}}


def save_state(st):
    tmp = STATE + ".tmp"
    json.dump(st, open(tmp, "w", encoding="utf-8"), indent=1)
    os.replace(tmp, STATE)


def project_info(d):
    """(game, size, mtime of newest file, locked, list of db files)"""
    gpr = [f for f in os.listdir(d) if f.endswith(".gpr")]
    if not gpr:
        return None
    game = gpr[0][:-4]
    size, newest, dbs = 0, 0.0, []
    for base, dirs, files in os.walk(d):
        for f in files:
            p = os.path.join(base, f)
            try:
                s = os.stat(p)
            except OSError:
                continue
            size += s.st_size
            if not f.endswith((".lock", ".lock~")) and os.sep + "user" + os.sep not in p:
                newest = max(newest, s.st_mtime)
            if f.endswith(".gbf") and os.sep + "idata" + os.sep in p:
                dbs.append(p)
    locked = os.path.exists(os.path.join(d, game + ".lock"))
    return game, size, newest, locked, sorted(dbs)


def md5_file(p, st):
    s = os.stat(p)
    key = p.lower()
    c = st["files"].get(key)
    if c and c["size"] == s.st_size and c["mtime"] == s.st_mtime:
        return c["md5"]
    h = hashlib.md5()
    with open(p, "rb") as f:
        while True:
            b = f.read(1 << 22)
            if not b:
                break
            h.update(b)
    st["files"][key] = {"size": s.st_size, "mtime": s.st_mtime, "md5": h.hexdigest()}
    return h.hexdigest()


def fingerprint(dbs, root, st):
    h = hashlib.md5()
    for p in dbs:
        h.update(os.path.relpath(p, root).lower().encode())
        h.update(md5_file(p, st).encode())
    return h.hexdigest()


def run_export(projdir, game, out):
    log = out + ".log"
    cmd = [HEADLESS, projdir, game, "-process", "-noanalysis", "-readOnly", "-scriptPath", SYNC,
           "-postScript", "ExportUserNames.java", out]
    with open(log, "w", encoding="utf-8") as lf:
        subprocess.run(cmd, stdout=lf, stderr=subprocess.STDOUT)
    txt = open(log, encoding="utf-8", errors="replace").read()
    if "LPC_EXPORT" not in txt:
        raise RuntimeError("export failed for %s (see %s)" % (projdir, log))
    return out


def read_export(path):
    F, L, C, T = {}, {}, {}, {}
    for line in open(path, encoding="utf-8"):
        c = line.rstrip("\n").split("\t")
        if c[0] == "F":
            F[int(c[1], 16)] = (c[2], c[3], c[4])
        elif c[0] == "L":
            L.setdefault(int(c[1], 16), set()).add((c[2], c[3], c[4]))
        elif c[0] == "C":
            C[(int(c[1], 16), c[2])] = c[3]
        elif c[0] == "T":
            T[c[1]] = (c[2], c[3], c[4] if len(c) > 4 else "")
    return F, L, C, T


def diff(main, copy, game):
    mF, mL, mC, mT = main
    cF, cL, cC, cT = copy
    rows = []
    for a, (ns, n, src) in cF.items():
        m = mF.get(a)
        if m and (m[0], m[1]) == (ns, n):
            continue
        rows.append(dict(kind="function", game=game, address="0x%08x" % a, namespace=ns, name=n, detail="",
                         source=src, main=("%s::%s" % m[:2] if m and m[0] else (m[1] if m else ""))))
    for a, syms in cL.items():
        ms = mL.get(a, set())
        for ns, n, src in syms:
            if src == "ANALYSIS" or (ns, n, src) in ms:
                continue
            rows.append(dict(kind="label", game=game, address="0x%08x" % a, namespace=ns, name=n, detail="",
                             source=src, main=";".join(sorted("%s::%s" % (x[0], x[1]) if x[0] else x[1] for x in ms))))
    for (a, t), txt in cC.items():
        if mC.get((a, t)) == txt:
            continue
        rows.append(dict(kind="comment", game=game, address="0x%08x" % a, namespace="", name=t, detail=txt,
                         source="", main=mC.get((a, t), "")))
    for p, v in cT.items():
        if mT.get(p) == v:
            continue
        rows.append(dict(kind="datatype", game=game, address="", namespace="", name=p, detail="%s|%s|%s" % v,
                         source="new" if p not in mT else "changed", main="%s|%s|%s" % mT[p] if p in mT else ""))
    return rows


def write_csv(path, rows, fields):
    tmp = path + ".tmp"
    with open(tmp, "w", encoding="utf-8", newline="") as f:
        w = csv.DictWriter(f, fields, lineterminator="\r\n")
        w.writeheader()
        for r in rows:
            w.writerow(r)
    os.replace(tmp, path)


def main_export(game, st):
    """Fingerprint + export of the main project as it is now. Every main version ever seen is kept
    (state main_versions[game][fp] = export file): a copy is compared with the main version it was made from."""
    fp = fingerprint([p for p in project_info(MAIN)[4] if os.sep + game + ".rep" + os.sep in p], MAIN, st)
    vers = st.setdefault("main_versions", {}).setdefault(game, {})
    out = vers.get(fp)
    if not out or not os.path.exists(out):
        if os.path.exists(os.path.join(MAIN, game + ".lock")):
            raise RuntimeError("main project %s is open in Ghidra; close it first" % game)
        out = os.path.join(EXP, "main-%s-%s.tsv" % (game, fp[:8]))
        print("exporting main", game, fp[:8])
        run_export(MAIN, game, out)
        vers[fp] = out
    st.setdefault("main_fp", {})[game] = fp
    save_state(st)
    return fp, out


def register(name, st):
    """new_copy.ps1: remember that copy <name> was made from the current main version (nothing to harvest yet)"""
    d = os.path.join(COPIES, name)
    game, size, newest, locked, dbs = project_info(d)
    fp, _ = main_export(game, st)
    st["copies"][name] = dict(copy=name, game=game, size=size, size_gb=round(size / 2**30, 2), origin=fp,
                              last_modified=time.strftime("%Y-%m-%d %H:%M", time.localtime(newest)), locked=0,
                              fingerprint=fp, newest=newest, status="identical-to-main", harvested="yes",
                              functions=0, labels=0, comments=0, datatypes=0)
    write_csv(os.path.join(HARV, name + ".csv"), [], FIELDS)
    save_state(st)
    print("registered", name, "made from main", game, fp[:8])


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--only", default="")
    ap.add_argument("--jobs", type=int, default=2)
    ap.add_argument("--force", action="store_true")
    ap.add_argument("--register", default="", help="record a fresh copy (new_copy.ps1)")
    a = ap.parse_args()
    os.makedirs(HARV, exist_ok=True)
    os.makedirs(EXP, exist_ok=True)
    st = load_state()
    if a.register:
        register(a.register, st)
        return
    names = sorted(d for d in os.listdir(COPIES) if os.path.isdir(os.path.join(COPIES, d)))
    if a.only:
        names = [n for n in names if n in a.only.split(",")]
    mains = {}
    for game in ("LP1", "LP2"):
        mains[game], _ = main_export(game, st)
    loaded = {}

    def load(path):
        if path not in loaded:
            loaded[path] = read_export(path)
        return loaded[path]

    todo = []
    for n in names:
        if os.path.exists(STOP):
            print("STOP file: stopping before", n)
            break
        d = os.path.join(COPIES, n)
        info = project_info(d)
        if not info:
            continue
        game, size, newest, locked, dbs = info
        prev = st["copies"].get(n)
        rec = dict(copy=n, game=game, size=size, size_gb=round(size / 2**30, 2),
                   last_modified=time.strftime("%Y-%m-%d %H:%M", time.localtime(newest)), locked=int(locked))
        if prev and prev.get("origin"):
            rec["origin"] = prev["origin"]
        if locked:
            rec.update(status="locked-skipped", harvested="no")
            st["copies"][n] = {**(prev or {}), **rec}
            print("%-14s locked (open in Ghidra): skipped" % n)
            continue
        if prev and prev.get("harvested") == "yes" and prev.get("newest") == newest and not a.force:
            print("%-14s unchanged since last harvest" % n)
            continue
        fp = fingerprint(dbs, d, st)
        rec.update(fingerprint=fp, newest=newest)
        vers = st["main_versions"][game]
        if fp in vers:
            rec.update(status="identical-to-main" if fp == mains[game] else "identical-to-older-main",
                       origin=fp, harvested="yes", functions=0, labels=0, comments=0, datatypes=0)
            write_csv(os.path.join(HARV, n + ".csv"), [], FIELDS)
            st["copies"][n] = rec
            save_state(st)
            print("%-14s db identical to a main %s version (%s): nothing to harvest" % (n, game, fp[:8]))
        else:
            todo.append((n, d, game, rec))
    save_state(st)

    def work(item):
        n, d, game, rec = item
        if os.path.exists(STOP):
            return n, None, "stopped"
        out = os.path.join(EXP, n + ".tsv")
        run_export(d, game, out)
        vers = st["main_versions"][game]
        origin = vers.get(rec.get("origin", ""), vers[mains[game]])
        cur = vers[mains[game]]
        rows = diff(load(origin), read_export(out), game)
        if origin != cur:  # drop what the main project has meanwhile got anyway
            rows = [r for r in rows if not same_now(r, load(cur))]
        write_csv(os.path.join(HARV, n + ".csv"), rows, FIELDS)
        cnt = {k: sum(1 for r in rows if r["kind"] == k[:-1]) for k in ("functions", "labels", "comments", "datatypes")}
        return n, {**rec, **cnt, "status": "exported", "harvested": "yes"}, None

    if todo:
        with ThreadPoolExecutor(max(1, min(a.jobs, 3))) as ex:
            for n, rec, err in ex.map(work, todo):
                if err:
                    print("%-14s %s" % (n, err))
                    continue
                st["copies"][n] = rec
                save_state(st)
                print("%-14s exported: %d functions, %d labels, %d comments, %d datatypes differ" % (
                    n, rec["functions"], rec["labels"], rec["comments"], rec["datatypes"]))

    # summary + candidates (copies that no longer exist drop out)
    for n in [n for n in st["copies"] if not os.path.isdir(os.path.join(COPIES, n))]:
        del st["copies"][n]
    save_state(st)
    sfields = ["copy", "game", "size_gb", "last_modified", "locked", "status", "harvested", "functions", "labels",
               "comments", "datatypes", "fingerprint"]
    srows = [{k: v.get(k, "") for k in sfields} for _, v in sorted(st["copies"].items())]
    write_csv(os.path.join(HARV, "summary.csv"), srows, sfields)
    build_candidates(st)


def same_now(r, cur):
    """True if the current main project already has what this harvested row says"""
    F, L, C, T = cur
    if r["kind"] == "function":
        m = F.get(int(r["address"], 16))
        return bool(m) and (m[0], m[1]) == (r["namespace"], r["name"])
    if r["kind"] == "label":
        return any((x[0], x[1]) == (r["namespace"], r["name"]) for x in L.get(int(r["address"], 16), ()))
    if r["kind"] == "comment":
        return C.get((int(r["address"], 16), r["name"])) == r["detail"]
    return T.get(r["name"]) is not None and "%s|%s|%s" % T[r["name"]] == r["detail"]


def build_candidates(st):
    """Merge every harvest\\<copy>.csv (functions + labels) into candidates.csv with conflict flags."""
    fm = {"LP2": nm.load_base("LP2"), "LP1": nm.load_base("LP1")}
    by = {}
    for copy, rec in sorted(st["copies"].items()):
        p = os.path.join(HARV, copy + ".csv")
        if not os.path.exists(p):
            continue
        for r in csv.DictReader(open(p, encoding="utf-8")):
            if r["kind"] not in ("function", "label"):
                continue
            by.setdefault((r["game"], r["kind"], r["address"]), []).append((copy, rec.get("last_modified", ""), r))
    out = []
    for (game, kind, addr), lst in sorted(by.items()):
        names = {(r["namespace"], r["name"]) for _, _, r in lst}
        base = fm[game].get(int(addr, 16)) if kind == "function" else None
        for copy, mt, r in lst:
            flags = []
            if len(names) > 1:
                flags.append("copies-disagree")
            if base and base.quality == 2 and nm.quality(r["name"]) == 2 and (base.namespace, base.name) != (r["namespace"], r["name"]) \
                    and not r["name"].startswith(base.name + "_"):
                flags.append("contradicts-%s" % base.origin)
            if nm.quality(r["name"]) == 0:
                flags.append("default-name")
            out.append(dict(game=game, kind=kind, address=addr, namespace=r["namespace"], name=r["name"], copy=copy,
                            copy_modified=mt, source=r["source"], main=r["main"],
                            current=(base.full if base else ""), conflict=";".join(flags)))
    write_csv(os.path.join(SYNC, "candidates.csv"), out,
              ["game", "kind", "address", "namespace", "name", "copy", "copy_modified", "source", "main", "current", "conflict"])
    print("candidates.csv: %d rows, %d flagged" % (len(out), sum(1 for r in out if r["conflict"])))


if __name__ == "__main__":
    main()
