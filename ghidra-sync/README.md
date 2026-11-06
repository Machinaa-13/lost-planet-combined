# ghidra-sync: Ghidra names flow back (Ledger, 2026-11-06)

Full story and numbers: `notes\ghidra-sync.md`. Run everything from PowerShell with `-ExecutionPolicy Bypass`.

| File | What |
|---|---|
| `sync.ps1` | lead, after each merge: harvest -> merge -> back up + apply to main projects -> LPC.sym -> packs (`-NoApply` to leave Ghidra alone) |
| `new_copy.ps1 -Name <t> -Game LP1\|LP2` | a teammate's own Ghidra copy from the current main project, registered for harvest |
| `harvest.py` | fingerprints / exports every copy under `ghidra-copies\` (read-only), writes `harvest\<copy>.csv`, `harvest\summary.csv`, `candidates.csv` |
| `ExportUserNames.java` | read-only export of function names, labels, comments, data types of one program |
| `names_merge.py` | the one names source: function_map + names_to_apply / lp1_names + harvest + `resolved.csv` -> `merged_lp2.csv`, `merged_lp1.csv`, `conflicts.csv`, `comments_*.csv`, `fields_*.csv` |
| `resolved.csv` | the lead's decisions on `conflicts.csv` rows (`game,address,kind,namespace,name,note`); always win |
| `apply.py` + `ApplySync.java` | backup (`ghidra-backups\<date>-ledger-<game>`) + apply to `ghirdra-projects\LP1\|LP2`; refuses while a project is open |
| `disk_report.py` -> `deletable.csv` | per copy: size, last modified/used, harvested, lossless, owner, deletable (nothing is ever deleted here) |
| `twin\` | not ours: teammate Twin's LP1<->LP2 matching scripts |

LPC.sym: `work\dll\tools\gen_symbols.py` reads `names_merge.merge("LP2")`; `install.bat` regenerates it every install,
`build.bat` refreshes it in build folders. State/caches: `work\scratch\ledger\` (harvest_state.json, exports, logs).
