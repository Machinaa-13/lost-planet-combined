# ghidra-sync: Ghidra names flow back (Ledger, 2026-11-06)

Full story and numbers: `notes\ghidra-sync.md`. Run everything from PowerShell with `-ExecutionPolicy Bypass`.

| File | What |
|---|---|
| `sync.ps1` | lead, after each merge: harvest -> merge -> back up + apply to main projects -> LPC.sym -> packs (`-NoApply` to leave Ghidra alone) |
| `new_copy.ps1 -Name <t> -Game LP1\|LP2` | a teammate's own Ghidra copy from the current main project, registered for harvest |
| `harvest.py` | fingerprints / exports every copy under `ghidra-copies\` (read-only), writes `harvest\<copy>.csv`, `harvest\summary.csv`, `candidates.csv` |
| `ExportUserNames.java` | read-only export of function names, labels, comments, data types of one program |
| `names_merge.py` | the one names source: function_map + names_to_apply / lp1_names + harvest + `resolved.csv` -> `merged_lp2.csv`, `merged_lp1.csv`, `conflicts.csv`, `comments_*.csv`, `fields_*.csv` |
| `..\structure\field_names_lp2.csv`, `_lp1.csv` | field names read from the code (`class,offset,type,count,name,confidence,values,meaning,evidence`; offset as in the class itself, inner classes as `A::B`; types u8 s8 bool u16 s16 u32 s32 f32 vec3 vec4 quat ptr ptr:<class> obj:<class> (an object built in, not a pointer; also corrects the class of a part the game names itself); confidence high / medium / checked). `names_merge.py` checks them and writes them to `fields_*.csv`; `ApplySync.java` makes the fields in the class structs, so they show in every decompile. Bytes the game itself names (`structure\class_fields.csv`), the parent class and other fields are never overwritten: such rows are skipped and listed as `LPC_FIELD` in the log. Changing a name here renames it in the project; taking a row out does not remove it there |
| `resolved.csv` | the lead's decisions on `conflicts.csv` rows (`game,address,kind,namespace,name,note`); always win |
| `apply.py` + `ApplySync.java` | backup (`ghidra-backups\<date>-ledger-<game>`) + apply to `ghirdra-projects\LP1\|LP2`; refuses while a project is open |
| `build_index.py` | builds the search index of the Ghidra server offline from a project copy, with 8 decompilers, into a folder of your choice (steps below) |
| `disk_report.py` -> `deletable.csv` | per copy: size, last modified/used, harvested, lossless, owner, deletable (nothing is ever deleted here) |
| `twin\` | not ours: teammate Twin's LP1<->LP2 matching scripts |

LPC.sym: `work\dll\tools\gen_symbols.py` reads `names_merge.merge("LP2")`; `install.bat` regenerates it every install,
`build.bat` refreshes it in build folders. State/caches: `work\scratch\ledger\` (harvest_state.json, exports, logs).

The notes of the naming batches ("Names1 2026-12-23 (code only, ...): text [evidence]") become plate comments through
`names_merge.py` -> `comments_*.csv`; `ApplySync` only sets them where a function has no comment yet.

**Two games: one after the other, never at the same time.** The names step refuses while any Ghidra process uses `ghirdra-projects` (2026-12-24: LP1 stopped halfway through a swap because LP2 was still running; nothing was lost).

## New search index after a sync

The server keeps the index it has, with the old names in the text, until someone replaces it:

1. Copy the project (`LP2.gpr` + `LP2.rep`; safe while the read-only server runs) and apply the names to the copy.
2. `tools\pyghidra-mcp\venv\Scripts\python.exe work\ghidra-sync\build_index.py --gpr <copy>.gpr --out <new folder>`
   (LP1: `--heap 3g`). Below normal priority. `--check 200` first compares one against eight decompilers.
3. Ask the users of the server for a short pause; whoever started the server stops it.
4. `apply.py --game LP2` (makes the backup), rename `<LP2>-pyghidra-mcp\chromadb` to `chromadb-old-<date>`, move the new
   folder in as `chromadb`, start the server, ask one test question. If it fails: swap the folders back.
