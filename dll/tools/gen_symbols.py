"""Generate build/LPC.sym for crash reports and the door (`watch <name>`): "address<TAB>name" per function.

Names come from the one names source, work/ghidra-sync/names_merge.py, which merges work/function-map/function_map.csv
(every function), names_to_apply.csv (names added since), names harvested from teammates' Ghidra copies and the lead's
resolved.csv; a name is never dropped, conflicts stay as before (see work/ghidra-sync/conflicts.csv).
LP2 only: our DLL runs only in LP2DX11.exe, so LP1 names (lp1_names.csv) never appear in a crash report.
Addresses and names only, no code."""
import os, sys

HERE = os.path.dirname(os.path.abspath(__file__))
DLL = os.path.dirname(HERE)
WORK = os.path.dirname(DLL)
sys.path.insert(0, os.path.join(WORK, "ghidra-sync"))
import names_merge  # noqa: E402

funcs, _labels, conflicts, stats = names_merge.merge("LP2")
rows = sorted((a, n.full, n.bucket) for a, n in funcs.items())
os.makedirs(os.path.join(DLL, "build"), exist_ok=True)
with open(os.path.join(DLL, "build", "LPC.sym"), "w", encoding="utf-8", newline="\n") as f:
    for a, n, b in rows:
        f.write("%08x\t%s%s\n" % (a, n, "" if b == "game" else " [%s]" % b))
print("wrote", len(rows), "symbols (%d improved by names_to_apply/harvest, %d new, %d conflicts kept as before)"
      % (stats["improved"], stats["new"], stats["conflicts"]))
