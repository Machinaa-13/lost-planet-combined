"""Size the engine-core / platform part of a full rewrite (Atlas, rewrite sizing 2026-11-01).

python py/rewrite_size_core.py [--csv out.csv]

Reads rebuild/tracker.csv (game functions), function-map/function_map.csv (class names) and
function-map/calls.csv (call graph). Assigns each game function to one bucket:

  1. by class name (regex table BUCKETS below, first match wins)
  2. unnamed functions: by translation-unit neighbourhood (the named functions just before and after it
     agree, within 0x4000 bytes), then by callers (all named callers in one bucket), repeated 3 times
  3. unnamed, still open, in the MT-library address range 0x00450000-0x007D0000 with callers from
     3+ buckets: 'core_util' (containers, strings, math helpers used everywhere)

Prints functions / bytes per bucket. Buckets that are not core/platform are collapsed into 'other'
(rendering, gameplay, UI, network, AI, physics are other teammates' areas).
"""
import bisect
import collections
import csv
import os
import re
import sys

WORK = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

MINE = [
    ("core_rt", r"^(MtObject|MtDTI|MtProperty\w*|Mt\w*Allocator|MtArray|MtHeapArray|MtString|Mt\w*Stream|MtFile|"
                r"MtThread|MtPerformance\w*|MtRegistry|MtFCurve|cSystem|MtCriticalSection|MtEvent|MtList)$"),
    ("math_geom", r"^(MtGeom\w*|MtCollision\w*|MtGeometry|MtVector\w*|MtMatrix|MtQuaternion|MtMath)$"),
    ("main_loop", r"^(sMain|sApp|sPlanetMain|sToolBase|sTool|sPlanetTool|sSyncPoint|cEGJob|cGJob|sBenchmark|"
                  r"sPlanetBenchmark|sDesktopTrace)$"),
    ("unit", r"^(sUnit|sPlanetUnit|cUnit)$"),
    ("resource", r"^(cResource|sResource|sPlanetResource|rArchive|rArchivePack|sArchiveManager|cResMan|cResItem)$"),
    ("area_core", r"^(sArea|sPlanetArea|cArea|aAreaEpisodeBase|aEpisodeBase|aEpisode_\w+|aGame|aLost2|aFlow|"
                  r"sAreaHit|sAreaSet|sAreaTerritory|sAreaBarrier|rArea\w+|sSectionList|rScrList|sScrEditData|"
                  r"rScrEditData\w*|rObjSet|rObjSetXml|sCullingBox)$"),
    ("area_chapters", r"^aArea_\w+$"),
    ("scene_flow", r"^a[A-Z]\w*$"),           # aTitle, aMainMenu, aLobby, aBattle*, aGameOver... (menus/flow)
    ("input", r"^(sPad|sPlanetPad|sMouse|sPlanetMouse|sKeyboard|sPlanetKeyboard|cKeyCommand|sVibration|sVibMgr|"
              r"rPlanetVibration|cPlanetGFxPad|sCursor)$"),
    ("save", r"^(sSaveLoadManager|sStorage|sPlanetStorage|rSaveData|cNetStorage)$"),
    ("sound", r"^(sSound|sPlanet2Sound|rSound\w*|uSound\w*|uPlanet2(Se|Sub|Stream|Sound|Sequence)\w*|rPlanetReverb|"
              r"rPlanetEQ)$"),
    ("config", r"^(sPlanetConfig|cInfoConfig|sGameManager)$"),
    ("movie", r"^(rMovie\w*|uMovie)$"),
]
MINE_RE = [(n, re.compile(p)) for n, p in MINE]


def bucket_of_class(ns):
    root = ns.split("::")[0]
    if not root:
        return None
    for n, rx in MINE_RE:
        if rx.match(root):
            return n
    return "other"


def main():
    fm = {r["address"].lower(): r for r in csv.DictReader(open(os.path.join(WORK, "function-map", "function_map.csv")))}
    tr = list(csv.DictReader(open(os.path.join(WORK, "rebuild", "tracker.csv"))))
    game = {}
    for r in tr:
        a = int(r["address"], 16)
        game[a] = dict(size=int(r["size"]), sub=r["subsystem"], ns=fm[r["address"].lower()]["namespace"],
                       callers=int(r["callers"] or 0))
    b = {}
    for a, g in game.items():
        if a < 0x00450000:
            b[a] = "other"           # GFWL / Xbox Live wrapper block (network teammate)
            continue
        b[a] = bucket_of_class(g["ns"])
    callers = collections.defaultdict(set)
    for row in csv.reader(open(os.path.join(WORK, "function-map", "calls.csv"))):
        if row[0] == "caller" or not row[1].startswith("0x"):
            continue
        try:
            cr, ce = int(row[0], 16), int(row[1], 16)
        except ValueError:
            continue
        if ce in game and cr in game:
            callers[ce].add(cr)
    addrs = sorted(game)
    how = {a: ("class" if b[a] else None) for a in addrs}
    for _ in range(3):
        named = [a for a in addrs if b[a]]
        for a in addrs:
            if b[a]:
                continue
            i = bisect.bisect_left(named, a)
            p = named[i - 1] if i > 0 else None
            n = named[i] if i < len(named) else None
            if p and n and b[p] == b[n] and a - p < 0x4000 and n - a < 0x4000:
                b[a] = b[p]; how[a] = "tu"
                continue
            cs = {b[c] for c in callers[a] if b.get(c)}
            if len(cs) == 1:
                b[a] = cs.pop(); how[a] = "callers"
    for a in addrs:
        if b[a]:
            continue
        cs = {b[c] for c in callers[a] if b.get(c)}
        if 0x00450000 <= a < 0x007D0000 and len(cs) >= 3:
            b[a] = "core_util"; how[a] = "shared"
        elif not cs and not callers[a]:
            b[a] = "unreached"; how[a] = "none"
        else:
            b[a] = "other_unsure"; how[a] = "mixed"
    tot = collections.Counter(); byt = collections.Counter(); hw = collections.defaultdict(collections.Counter)
    for a in addrs:
        tot[b[a]] += 1; byt[b[a]] += game[a]["size"]; hw[b[a]][how[a]] += 1
    order = [n for n, _ in MINE] + ["core_util", "other", "other_unsure", "unreached"]
    print(f"{'bucket':16s} {'funcs':>7s} {'bytes':>10s}  how (class / tu / callers / shared)")
    for k in order:
        print(f"{k:16s} {tot[k]:7d} {byt[k]:10,d}  {dict(hw[k])}")
    print(f"{'TOTAL':16s} {sum(tot.values()):7d} {sum(byt.values()):10,d}")
    mine = [n for n, _ in MINE] + ["core_util"]
    print(f"{'core+platform':16s} {sum(tot[k] for k in mine):7d} {sum(byt[k] for k in mine):10,d}")
    # size distribution per bucket (for pace math)
    print("\nsize bands (funcs / bytes): <=64 B | 65-512 B | 513-2048 B | >2 KB")
    for k in mine:
        bands = [[0, 0] for _ in range(4)]
        for a in addrs:
            if b[a] != k:
                continue
            s = game[a]["size"]
            j = 0 if s <= 64 else 1 if s <= 512 else 2 if s <= 2048 else 3
            bands[j][0] += 1; bands[j][1] += s
        print(f"{k:16s} " + " | ".join(f"{n:5d} / {s:9,d}" for n, s in bands))
    if "--csv" in sys.argv:
        out = sys.argv[sys.argv.index("--csv") + 1]
        with open(out, "w", newline="") as f:
            w = csv.writer(f)
            w.writerow(["address", "size", "bucket", "how", "namespace"])
            for a in addrs:
                w.writerow([f"0x{a:08x}", game[a]["size"], b[a], how[a], game[a]["ns"]])


if __name__ == "__main__":
    main()
