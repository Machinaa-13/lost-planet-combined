"""Generate build/LPC.sym for crash reports: "address<TAB>name" per function, from work/function-map/function_map.csv
(our own names and Ghidra's library names; addresses only, no code)."""
import csv, os

HERE = os.path.dirname(os.path.abspath(__file__))
DLL = os.path.dirname(HERE)
WORK = os.path.dirname(DLL)
csv.field_size_limit(10**8)

rows = []
for r in csv.DictReader(open(os.path.join(WORK, "function-map", "function_map.csv"), encoding="utf-8")):
    name = (r["namespace"] + "::" if r["namespace"] else "") + r["name"]
    rows.append((int(r["address"], 16), name, r["bucket"]))
rows.sort()
os.makedirs(os.path.join(DLL, "build"), exist_ok=True)
with open(os.path.join(DLL, "build", "LPC.sym"), "w", encoding="utf-8", newline="\n") as f:
    for a, n, b in rows:
        f.write("%08x\t%s%s\n" % (a, n, "" if b == "game" else " [%s]" % b))
print("wrote", len(rows), "symbols")
