"""Inventory of LP1 stage sound (Echo, job: LP1 sound in LP2).

python lp1_sound_inv.py [--packs] [stage ...]

For every LP1 stage archive (source-files\\LP1\\<stage>.arc; the ZZPack2 archives are read read-only from the LP1
install when --packs is given): the rScrList mType 9 entries (sound) and every sound-class resource with its size and
magic. Writes work\\scratch\\echo\\sound_inv.json and prints a summary. Python 3 stdlib only, reads only.
"""
import collections, csv, json, os, sys
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mtlib
sys.path.insert(0, os.path.join(mtlib.ROOT, "tools", "xfs"))
import xfs8

SRC1 = os.path.join(mtlib.ROOT, "source-files", "LP1")
LP1_INSTALL = r"D:\Steam\steamapps\common\lost planet extreme condition\nativePC"
OUT = os.path.join(mtlib.ROOT, "work", "scratch", "echo")


def lp1_names():
    d = {}
    for r in csv.DictReader(open(os.path.join(HERE, "lp1_type_ids.csv"), encoding="utf-8")):
        d[int(r["lp1_id"], 16)] = r["cls"]
    return d


NAMES = lp1_names()
BY_NAME = {v: k for k, v in NAMES.items()}
SOUND = lambda c: c.startswith("rSound") or c.startswith("rReverb")


def scrlist_rows(arc):
    rows = []
    for e in arc.entries:
        if NAMES.get(e.type) == "rScrList":
            import lp1_xfs
            d, _ = lp1_xfs.convert(e.data)
            for i, r in enumerate(xfs8.XFS(d).root["mpArray"]):
                if r and r.get("mType"):
                    rows.append(dict(row=i, file=e.name, mType=r["mType"], name=r.get("mListName"),
                                     p=[r.get("mPara1"), r.get("mPara2"), r.get("mPara3"), r.get("mPara4")]))
    return rows


def inv(path):
    arc = mtlib.Arc(path)
    res = []
    for e in arc.entries:
        c = NAMES.get(e.type, "%08x" % e.type)
        if SOUND(c):
            res.append(dict(cls=c, name=e.name, size=len(e.data), magic=e.data[:4].hex(),
                            head=e.data[:16].hex()))
    try:
        sl = scrlist_rows(arc)
    except Exception as ex:  # noqa
        sl = [dict(error=str(ex))]
    return dict(sounds=res, scr9=[r for r in sl if r.get("mType") == 9], arc_version=arc.version)


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    files = []
    if args:
        files = [os.path.join(SRC1, a + ".arc") for a in args]
    else:
        files = sorted(os.path.join(SRC1, f) for f in os.listdir(SRC1) if f.endswith(".arc"))
    if "--packs" in sys.argv:
        z2 = os.path.join(LP1_INSTALL, "ZZPack2")
        files += sorted(os.path.join(z2, f) for f in os.listdir(z2) if f.endswith(".arc"))
    out = {}
    tot = collections.Counter()
    for p in files:
        k = os.path.basename(p)[:-4]
        if "ZZPack2" in p:
            k = "ZZPack2/" + k
        try:
            out[k] = inv(p)
        except Exception as ex:
            out[k] = dict(error=str(ex))
            continue
        for s in out[k]["sounds"]:
            tot[s["cls"]] += 1
    os.makedirs(OUT, exist_ok=True)
    json.dump(out, open(os.path.join(OUT, "sound_inv.json"), "w"), indent=1)
    for k, v in out.items():
        if "error" in v:
            print(k, "ERROR", v["error"])
            continue
        c = collections.Counter(s["cls"] for s in v["sounds"])
        print(k, dict(c), "scr9:", [r["name"] for r in v["scr9"]])
    print("total", dict(tot))


if __name__ == "__main__":
    import safeargs
    safeargs.check(__doc__)
    main()
