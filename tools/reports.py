"""Bug reports from the F9 key (Report, 2026-11-29; the DLL side: dll/src/dev/bugreport.cpp).

Each report is a folder game/<copy>/reports/<yyyymmdd-hhmmss>_<stage>/ with shot_ui.png (with HUD / menus),
shot_game.png (without), report.txt, state.json, lpc_log.txt (last 60 s), events.jsonl (last 30 s of the door's event
ring), settings.ini (LPC.ini) and note.txt (Chris's one line, when he typed one).

    python work/tools/reports.py                 new reports in Chris's copy (game/LP2): summary + copy to
                                                 work/scratch/reports/<copy>/<folder>/ (gitignored) for agents
    python work/tools/reports.py --all           every report again, not only the new ones
    python work/tools/reports.py --copy LP2u     another copy (or --copy all)
    python work/tools/reports.py show [name]     one report in full (newest if no name; a part of the name is enough)
    python work/tools/reports.py --no-copy       list only, copy nothing, don't mark as seen

"New" = not yet copied to work/scratch/reports (work/scratch/reports/seen.json). Read-only on the game folders.
"""
import argparse
import json
import os
import shutil
import sys

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
GAME = os.path.join(ROOT, "game")
SHARED = os.path.join(ROOT, "work", "scratch", "reports")
SEEN = os.path.join(SHARED, "seen.json")
KEYS = ("Time", "Note", "Where", "Mission", "Checkpoint", "Player", "In", "Act", "Camera", "Cut-scene", "Menus",
        "Partners", "FPS", "Errors", "Build")


def copies(which):
    if which == "all":
        return sorted(d for d in os.listdir(GAME) if d.startswith("LP2") and os.path.isdir(os.path.join(GAME, d, "reports")))
    return [which]


def reports(copy):
    base = os.path.join(GAME, copy, "reports")
    if not os.path.isdir(base):
        return []
    return sorted((d for d in os.listdir(base) if os.path.isfile(os.path.join(base, d, "report.txt"))), reverse=False)


def fields(path):
    out = {}
    try:
        with open(os.path.join(path, "report.txt"), encoding="utf-8", errors="replace") as f:
            for line in f:
                if ":" in line and not line.startswith(" "):
                    k, v = line.split(":", 1)
                    out.setdefault(k.strip(), v.strip())
    except OSError:
        pass
    return out


def load_seen():
    try:
        with open(SEEN, encoding="utf-8") as f:
            return set(json.load(f))
    except (OSError, ValueError):
        return set()


def save_seen(seen):
    os.makedirs(SHARED, exist_ok=True)
    with open(SEEN, "w", encoding="utf-8") as f:
        json.dump(sorted(seen), f, indent=1)


def summary(copy, name, path, dest=None):
    f = fields(path)
    print(f"== {copy}/{name}")
    for k in KEYS:
        if k in f and f[k] and not (k == "Note" and f[k] == "(none)"):
            print(f"   {k + ':':<11} {f[k]}")
    files = sorted(os.listdir(path))
    missing = [x for x in ("shot_ui.png", "shot_game.png", "lpc_log.txt", "events.jsonl", "state.json") if x not in files]
    if missing:
        print(f"   MISSING:    {', '.join(missing)}")
    print(f"   folder:     {dest or path}")
    print()


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cmd", nargs="?", default="list", choices=("list", "show"))
    ap.add_argument("name", nargs="?", default="")
    ap.add_argument("--copy", default="LP2", help="game copy (LP2 = Chris's), or all")
    ap.add_argument("--all", action="store_true", help="every report, not only new ones")
    ap.add_argument("--no-copy", action="store_true", help="don't copy to work/scratch/reports or mark as seen")
    a = ap.parse_args()

    if a.cmd == "show":
        found = [(c, r) for c in copies(a.copy) for r in reports(c) if a.name in r]
        if not found:
            print("no such report")
            return 1
        c, r = found[-1]
        path = os.path.join(GAME, c, "reports", r)
        print(open(os.path.join(path, "report.txt"), encoding="utf-8", errors="replace").read())
        log = os.path.join(path, "lpc_log.txt")
        if os.path.exists(log):
            lines = open(log, encoding="utf-8", errors="replace").read().splitlines()
            print(f"--- lpc_log.txt: last 25 of {len(lines)} lines")
            print("\n".join(lines[-25:]))
        print(f"\nfolder: {path}")
        return 0

    seen = load_seen()
    shown = 0
    for c in copies(a.copy):
        for r in reports(c):
            key = f"{c}/{r}"
            if key in seen and not a.all:
                continue
            src = os.path.join(GAME, c, "reports", r)
            dest = None
            if fields(src).get("Note") == "(still being typed)":  # the note box is still up: next time
                print(f"== {c}/{r}: still being written (note box open), skipped for now\n")
                continue
            if not a.no_copy:
                dest = os.path.join(SHARED, c, r)
                if not os.path.isdir(dest):
                    shutil.copytree(src, dest)
                seen.add(key)
            summary(c, r, src, dest)
            shown += 1
    if not a.no_copy:
        save_seen(seen)
    if not shown:
        print(f"no new reports ({a.copy}); --all lists every one")
    return 0


if __name__ == "__main__":
    sys.exit(main())
