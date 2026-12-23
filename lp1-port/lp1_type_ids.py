"""Write work\\lp1-port\\lp1_type_ids.csv: every LP1 class with its real LP1 type ID (MT19937 name hash, see
mtlib.lp1_type_id), the LP2 ID of the same name (CRC32), the LP1 resource extension, and whether / with which
extension LP2 has the class. structure\\lp1\\dti.csv's type_id column assumed CRC32 and is wrong for every class
whose ID is computed from the name (the 631 explicit IDs are fine)."""
import csv, os, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import mtlib
import safeargs

safeargs.check(__doc__)

l1 = mtlib.lp1_classes()
l2 = {v["name"]: v for v in mtlib.lp2_classes().values()}
out = os.path.join(mtlib.HERE, "lp1_type_ids.csv")
rows = []
for tid, c in sorted(l1.items(), key=lambda kv: kv[1]["name"]):
    o = l2.get(c["name"])
    rows.append(dict(cls=c["name"], parent=c["parent"], lp1_id="0x%08x" % tid, lp2_id="0x%08x" % mtlib.type_id(c["name"]),
                     resource=int(c["resource"]), lp1_ext=c["ext"] or "", in_lp2=int(o is not None),
                     lp2_ext=(o or {}).get("ext") or ""))
with open(out, "w", newline="", encoding="utf-8") as f:
    w = csv.DictWriter(f, fieldnames=list(rows[0].keys()))
    w.writeheader()
    w.writerows(rows)
res = [r for r in rows if r["resource"]]
print("classes", len(rows), "resource classes", len(res), "with ext", sum(1 for r in res if r["lp1_ext"]),
      "resource classes also in LP2", sum(r["in_lp2"] for r in res))
