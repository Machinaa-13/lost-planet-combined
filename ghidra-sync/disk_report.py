"""Disk report for ghidra-copies: writes deletable.csv (one row per copy). Deletes NOTHING; the lead asks Chris first.

Columns: copy, game, size_gb, last_modified (newest program file), last_used (newest file incl. Ghidra's user/ state),
harvested (harvest.py found nothing it has not exported), lossless (database byte-identical to a main project version:
deleting it loses nothing), owner, owner_status (from the team brief / shared notes; edit OWNERS below when it changes),
deletable (yes = harvested + lossless + owner not active; ask = owner still active; no = not harvested yet).
Run harvest.py first.
"""
import csv, json, os, re, time

ROOT = r"D:\Lost Planet Combined"
COPIES = os.path.join(ROOT, "ghidra-copies")
SYNC = os.path.join(ROOT, "work", "ghidra-sync")
STATE = os.path.join(ROOT, "work", "scratch", "ledger", "harvest_state.json")

# teammate -> status, from team-brief.md (Missions 0/1 table, 2026-11-02..06) and the teammates' shared notes.
# "active" = listed as working now; "done" = brief/notes say finished or stopped; anything not listed = earlier job.
OWNERS = {
    "clock": "active (Clock, door time control; was using clock-lp2 on 2026-11-06)",
    "twin": "active (Twin, LP1<->LP2 matching; copies made 2026-11-06 14:53)",
    "oracle": "active (Oracle; copies made 2026-11-06)",
    "reel": "done (brief: Reel done, db7a114)",
    "sweep": "done (Sweep.md: pipeline done, committed 40e66fa)",
    "visor": "stopped at a checkpoint (Visor.md)",
    "ak10": "brief: Ak10 (Missions 0/1)", "ak10b": "brief: Ak10 (second copy)",
    "chime": "brief: Chime", "cine": "brief: Cine", "callsign": "brief: Callsign", "flake": "brief: Flake",
    "hatch": "brief: Hatch", "hive": "brief: Hive", "lumen2": "brief: Lumen2", "script": "brief: Script",
    "script3": "brief: Script3", "squad1": "brief: Squad1", "grip": "shared note Grip.md", "post": "shared note Post.md",
    "shell": "shared note Shell.md", "stride2": "shared note Stride2.md",
}
ACTIVE = {"clock", "twin", "oracle"}


def owner_of(copy):
    base = re.sub(r"-lp[12][a-z]?$", "", copy)
    return base


def newest(d, with_user):
    m = 0.0
    for b, _, fs in os.walk(d):
        if not with_user and (os.sep + "user" in b):
            continue
        for f in fs:
            if f.endswith((".lock", ".lock~")):
                continue
            try:
                m = max(m, os.stat(os.path.join(b, f)).st_mtime)
            except OSError:
                pass
    return m


def main():
    st = json.load(open(STATE, encoding="utf-8"))
    vers = {g: set(v) for g, v in st.get("main_versions", {}).items()}
    rows, total, free = [], 0.0, 0.0
    for c in sorted(os.listdir(COPIES)):
        d = os.path.join(COPIES, c)
        if not os.path.isdir(d):
            continue
        rec = st["copies"].get(c, {})
        size = sum(os.path.getsize(os.path.join(b, f)) for b, _, fs in os.walk(d) for f in fs) / 2**30
        game = rec.get("game", "")
        lossless = "yes" if rec.get("fingerprint") in vers.get(game, ()) else "no"
        harvested = rec.get("harvested", "no")
        o = owner_of(c)
        status = OWNERS.get(o, "earlier job (not in the current brief)")
        locked = any(f.endswith(".lock") for f in os.listdir(d))
        if harvested != "yes" or locked:
            dele = "no (not harvested yet%s)" % (", open in Ghidra now" if locked else "")
        elif o in ACTIVE:
            dele = "ask (owner active)"
        else:
            dele = "yes"
        total += size
        if dele == "yes":
            free += size
        rows.append(dict(copy=c, game=game, size_gb="%.2f" % size,
                         last_modified=time.strftime("%Y-%m-%d %H:%M", time.localtime(newest(d, False))),
                         last_used=time.strftime("%Y-%m-%d %H:%M", time.localtime(newest(d, True))),
                         harvested=harvested, lossless=lossless, owner=o, owner_status=status, deletable=dele))
    fields = list(rows[0].keys())
    with open(os.path.join(SYNC, "deletable.csv"), "w", encoding="utf-8", newline="") as f:
        w = csv.DictWriter(f, fields, lineterminator="\r\n")
        w.writeheader()
        w.writerows(rows)
    print("%d copies, %.1f GB; deletable=yes: %d copies, %.1f GB; ask: %d; no: %d" % (
        len(rows), total, sum(r["deletable"] == "yes" for r in rows), free,
        sum(r["deletable"].startswith("ask") for r in rows), sum(r["deletable"].startswith("no") for r in rows)))


if __name__ == "__main__":
    main()
