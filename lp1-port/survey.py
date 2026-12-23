"""Format survey of one MT archive: list every entry, resolve its type via the LP1 and LP2 DTI tables,
and print the file header (magic, version). Usage: python survey.py <archive.arc> [--csv out.csv]"""
import collections, csv, os, struct, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import mtlib


def head(d):
    m = d[:4]
    txt = m.split(b"\0")[0]
    magic = txt.decode("latin1") if txt and all(32 <= c < 127 for c in txt) else m.hex()
    v16 = struct.unpack_from("<H", d, 4)[0] if len(d) >= 6 else None
    v32 = struct.unpack_from("<I", d, 4)[0] if len(d) >= 8 else None
    return magic, v16, v32


def main():
    path = sys.argv[1]
    arc = mtlib.Arc(path)
    l1, l2 = mtlib.lp1_classes(), mtlib.lp2_classes()
    print("ARC version", arc.version, "entries", len(arc.entries))
    rows = []
    for e in arc.entries:
        c1, c2 = l1.get(e.type), l2.get(e.type)
        magic, v16, v32 = head(e.data)
        rows.append(dict(name=e.name, type="%08X" % e.type, lp1_class=c1["name"] if c1 else "?",
                         lp1_ext=(c1 or {}).get("ext") or "", lp2_class=c2["name"] if c2 else "-",
                         lp2_ext=(c2 or {}).get("ext") or "", size=len(e.data), magic=magic,
                         ver16=v16, ver32="%08X" % v32 if v32 is not None else "", flags=e.flags))
    by = collections.defaultdict(list)
    for r in rows:
        by[r["type"]].append(r)
    print("%-8s %-22s %-5s %-22s %-5s %4s %10s  %s" % ("type", "LP1 class", "ext", "LP2 class", "ext", "n", "bytes", "magic/version"))
    for t, rs in sorted(by.items(), key=lambda kv: -sum(r["size"] for r in kv[1])):
        r = rs[0]
        vers = sorted({(x["magic"], x["ver16"]) for x in rs})
        print("%-8s %-22s %-5s %-22s %-5s %4d %10d  %s" % (t, r["lp1_class"], r["lp1_ext"], r["lp2_class"], r["lp2_ext"],
                                                         len(rs), sum(x["size"] for x in rs), vers[:4]))
    if "--csv" in sys.argv:
        with open(sys.argv[sys.argv.index("--csv") + 1], "w", newline="", encoding="utf-8") as f:
            w = csv.DictWriter(f, fieldnames=list(rows[0].keys()))
            w.writeheader()
            w.writerows(rows)


if __name__ == "__main__":
    import safeargs
    safeargs.check(__doc__)
    main()
