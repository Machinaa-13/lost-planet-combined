# Lost Planet Combined: work repo

Our own scripts, notes and generated address/name data only. No game files, no unpacked exe, no Ghidra project, no decompiled code.

- `ghidra-scripts/`: Ghidra headless scripts (Java)
- `py/`: Python post-processing and the job runner
- `function-map/`: generated CSVs (addresses, names, tags) and `progress.json`
- `notes/`: copies of the reports in `..\notes\` (the originals live there for WC)

Run the function-map job: `python py\run_function_map.py` (resumable; create `work\STOP` to stop between steps).
