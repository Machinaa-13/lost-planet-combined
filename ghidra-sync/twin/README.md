# Twin: LP1 <-> LP2 function matching

Matches LP1 functions (`LostPlanetDX10.exe`, 24,056) to LP2 functions (`LP2DX11.exe.unpacked.exe`, 60,846) and moves
names both ways. Method, numbers and precision: `notes\lp1-lp2-matching.md`.

Everything Ghidra does here is **read-only** (`-readOnly -noanalysis`) on our own copies `ghidra-copies\twin-lp1` and
`ghidra-copies\twin-lp2`. Raw data and decompiles go to `work\scratch\twin\` (gitignored). Only our CSVs land in
`work\function-map\`. Nothing is applied to the main projects from here: Ledger's sync (`work\ghidra-sync\`) does that.

## Re-run (about 6 minutes in total)

```
cd "D:\Lost Planet Combined\work\ghidra-sync\twin"
python run_twin.py      # headless Ghidra steps, each skipped when its output exists (see below to redo)
python match.py         # pure Python, ~1 min: writes the CSVs in work\function-map\
python check.py         # automatic consistency checks (optional)
```

When **names grow** (teammates name more LP2 or LP1 functions), only `python match.py` is needed: it reads the names
fresh from `work\ghidra-sync\merged_lp2.csv` / `merged_lp1.csv` (Ledger's one names source; falls back to
`function_map.csv` / `lp1_names.csv`) and the LP2 / LP1 Ghidra exports. The address pairs do not depend on names.

When the **programs change** (new functions found, Ghidra re-analysed, LP1 DTI rescanned), refresh the copies and redo
the Ghidra steps: delete `work\scratch\twin\export\` and `work\scratch\twin\bsim\` (or just the parts that changed),
recopy `ghirdra-projects\LP1|LP2` to `ghidra-copies\twin-lp1|twin-lp2` (or `new_copy.ps1`), then run both scripts.

`run_twin.py` steps (resumable; a `work\STOP` file stops it between steps; BSim signatures are written in chunks of
4,000 functions, so a stopped `sigs` step resumes at the next chunk):

| Step | Script | Output (`work\scratch\twin\`) | Time |
|---|---|---|---|
| `export_lp1`, `export_lp2` | `TwinExport.java` | `export\<game>_funcs.tsv`: per function size, mnemonics, byte/mnemonic hashes, calls, strings, globals, constants | 15 s each |
| `sigs_lp1`, `sigs_lp2` | `TwinBSim.java sigs` | `bsim\xml_<game>\sigs_NNN.xml` (BSim descriptions), `vec_NNN.tsv` (feature vectors) | 1 / 2 min |
| `insert_lp2`, `insert_lp1` | `TwinBSim.java insert` | `bsim\db_<game>.mv.db`: local H2 BSim database, template `medium_32`, one per game | 10 s |
| `query_lp1`, `query_lp2` | `TwinBSim.java query` | `bsim\near_lp1_vs_lp2\`, `near_lp2_vs_lp1\`: top 10 BSim neighbours (similarity >= 0.5) | 30 s each |

Single steps: `python run_twin.py sigs_lp2 insert_lp2`. Heap per headless run: env `TWIN_MAXMEM` (default 8G).
Note: `bsim.bat` cannot take our project path (the space in "Lost Planet Combined" breaks its file: URL), which is why
`TwinBSim.java` creates and queries the H2 databases through the BSim Java API inside a headless script.

## Outputs (`work\function-map\`)

| File | Rows | What |
|---|---|---|
| `lp1_from_lp2.csv` | LP1 function | `lp1_address, lp2_address, name, namespace, method, similarity, confidence, band, apply, support, bucket, name_source, lp2_name, lp1_name`. Names for LP1 functions that have none yet. `apply=yes` = high band (or LP1's own MT structure): the rows to apply. `lp2_address` empty = name from LP1's own vtables only |
| `lp1_from_lp2_apply.csv` | LP1 function | the `apply=yes` rows in the `lp1_names.csv` / `names_to_apply.csv` layout (`address,kind,namespace,name,confidence,evidence`), for Ledger's `names_merge.py` |
| `lp2_from_lp1.csv`, `lp2_from_lp1_apply.csv` | LP2 function | the reverse: LP1 names (hand names, Function ID) for LP2 functions that are unnamed or only structural (`vfunc_NN` becomes `vfunc_NN_<lp1name>`) |
| `lp1_lp2_pairs.csv` | pair | every accepted pair, named or not (same columns as `lp1_from_lp2.csv`): the address map LP1 <-> LP2 |
| `lp1_lp2_classes.csv` | class | LP1 class -> LP2 class: same name (816) or learned rename (8, e.g. `sSoundN` -> `sSound`, `uShellModelA8` -> `uShellA8`) |

Columns: `method` = pass that accepted the pair (`lib_` prefix: LP2 side is library code, `bucket` says which);
`similarity` = BSim cosine of the two feature vectors (mnemonic 3-gram cosine x 0.9 where a function has no BSim
vector; 1.0 for exact bytes); `confidence` 0-1 per method (calibrated on hand checks); `band` high >= 0.90, medium
>= 0.75, low; `support` = votes (vtable slots, unique strings, matched neighbours); `name_source` = `lp2` (LP2's name),
`lp2+lp1slot` (LP1's class and slot number with LP2's meaning, `vfunc_08_load`), `lp1_dti` (LP1's own structure).

## Files here

| File | What |
|---|---|
| `run_twin.py` | runs the headless steps (above) |
| `TwinExport.java` | per-function feature export |
| `TwinBSim.java` | BSim signatures, H2 database, nearest-neighbour queries |
| `TwinDecomp.java` | decompiles an address list (for hand checks) |
| `match.py` | the matcher: passes, one-to-one resolution, class/role checks, names, outputs |
| `check.py` | consistency checks: class agreement, already-known names |
| `validate.py` | hand-check helper: `sample`, `decomp`, `show`, `tally` (verdicts in `scratch\twin\validation.csv`) |

## Round 2 (2026-11-30): twins.csv, twin.py, new passes, hand-found pairs

```
python match.py --no-hand   # validation run without the hand seeds -> scratch\twin\pairs_nohand.csv only (~40 s)
python match.py             # the real run (~40 s)
python twins.py             # twins.csv, twins_changed.csv, twins_coverage.csv, twins_report.txt (~5 s)
```

New passes in `match.py` (each one-to-one, class/role check as before):

| Pass | What | Band |
|---|---|---|
| `hand` | `work\function-map\twin_hand.csv` (kind `exact`): pairs teammates found by hand. Seeds for the call-graph passes; add a row when you confirm a twin by hand | high (0.99) |
| `callgap` | VT "function reference" without a similarity floor: in a matched pair (confidence >= 0.75), the callees between the same two matched calls pair up by position when both gaps hold 1-3 free functions; needs >= 2 voting pairs and 60% purity. Finds the twins LP2 rewrote (LP1's MT19937 rand vs LP2's xorshift128, timers with new branches). Size guard: no getter vs big function | by votes: 2 medium, 4+ high |
| `vtgap` | the same on vtables: per class pair, slots between two matched slots, same gap size (1-4) on both sides | by votes |
| `bsim_class` | BSim mutual best >= 0.5 when both functions sit in the same MT class pair | medium / low only |

Names: a `callgap` / `vtgap` pair with BSim similarity < 0.5 carries no LP2 name to LP1 (the twin may do something
else now); LP1's own structural names (`lp1_dti`) are applied whatever the pair's band. LP1 names that came from Twin
itself (origin `twin` in `merged_lp1.csv`) are never read back as "existing" names.

`twins.py` outputs (`work\function-map\`):

| File | What |
|---|---|
| `twins.csv` | lp1_addr, lp2_addr, score (= confidence), method, lp1_name, lp2_name, band, class + vtable slot in each game, sizes, similarity, bucket, `changed`, `change_note` |
| `twins_changed.csv` | high / medium pairs whose code differs notably (instructions +-25%, calls added / dropped through the pair map, strings), with a weight; the hints where LP2 changed LP1's logic |
| `twins_coverage.csv` | per LP1 class (LP1 vtables, else the LP2 twin's class, else LP2's code bucket): functions, high / medium / low / unmatched |
| `twins_report.txt` | totals and the verdict on every hand-found pair (judged on the `--no-hand` run) |

Agents: `python work\tools\twin.py <addr|name> [--lp1|--lp2]` (see its docstring).
