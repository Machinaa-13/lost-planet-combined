"""Correct work/structure/lp1/dti.csv's type_id column (job 05).

LP1 does not hash class names with CRC32 like LP2: its MtDTI hash (LostPlanetDX10.exe 0x0063F5F0) is
MT19937-based, implemented as work/lp1-port/mtlib.py lp1_type_id(). ScanDTI.java filled `type_id` with the
LP2 CRC for name-derived IDs, so those values were wrong. Explicit IDs (pushed by the static initializer) are
kept as they are. id_source is renamed to "lp1hash(name)" for the recomputed rows.
"""
import csv, os, sys

HERE = os.path.dirname(os.path.abspath(__file__))
WORK = os.path.dirname(HERE)
sys.path.insert(0, os.path.join(WORK, "lp1-port"))
import mtlib  # noqa: E402

path = os.path.join(WORK, "structure", "lp1", "dti.csv")
rows = list(csv.DictReader(open(path, encoding="utf-8")))
changed = 0
for r in rows:
    if r["id_source"] in ("crc32(name)", "lp1hash(name)"):
        new = "0x%08x" % mtlib.lp1_type_id(r["name"])
        if new != r["type_id"]:
            changed += 1
        r["type_id"], r["id_source"] = new, "lp1hash(name)"
with open(path, "w", newline="", encoding="utf-8") as f:
    w = csv.DictWriter(f, fieldnames=list(rows[0].keys()))
    w.writeheader()
    w.writerows(rows)

# cross-check against the teammate's verified table
check = {r["cls"]: r for r in csv.DictReader(open(os.path.join(WORK, "lp1-port", "lp1_type_ids.csv"), encoding="utf-8"))}
mism = [r["name"] for r in rows if r["id_source"] == "lp1hash(name)" and r["name"] in check
        and int(check[r["name"]]["lp1_id"], 16) != int(r["type_id"], 16)]
both = sum(1 for r in rows if r["id_source"] == "lp1hash(name)" and r["name"] in check)
print("rows", len(rows), "recomputed", changed, "cross-checked", both, "mismatches", len(mism), mism[:5])
print("rTexture", next(r["type_id"] for r in rows if r["name"] == "rTexture"))
