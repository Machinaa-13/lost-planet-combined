# Adding names (functions, labels, fields)

When you learn what a function, global or field is, put it back here, not only in a note. The engine manual (`notes\engine\`) explains; these files are what scripts, the door and Ghidra use.

## Functions and globals: `py\add_names.py`

1. Write a small CSV with the columns of `names_to_apply.csv`:
   `address,kind,namespace,name,confidence,evidence`
   - `address` `0x00xxxxxx` (LP2 unwrapped exe), `kind` = `function` or `label` (data/global)
   - `namespace` = the MT class (`sPlanetArea`, `uCtrlCamera::SightControl`) or empty; `name` = a short verb/noun (`requestArea`, `unloadSlot`); for globals `g_<what>`
   - `confidence` `high` (read in code / verified in game) or `medium` (inferred), or `does` (the name only says what the code does, its purpose is not known: never counts as named, and a better name may replace it); `evidence` = where it comes from (note § or source file)
2. From `work\`: `python py\add_names.py my_names.csv --dry`, read the report, then without `--dry`.
3. What it does:
   - `function_map.csv`: a default name (`FUN_…`) becomes yours; a structural MT name keeps its slot: `vfunc_09` → `vfunc_09_changeScene`; ctors, `getDTI`, `createProperty` and earlier semantic names are kept and reported (fix by hand if really wrong). `source` becomes `USER_DEFINED`.
   - `names_to_apply.csv`: the row is appended (the Ghidra apply script reads this file).
   - `rebuild\tracker.csv`: the `name` column follows.
   - Files are rewritten atomically; CSV layout and CRLF line ends are kept. Only one teammate should run it at a time.
4. `python py\add_names.py --from-structure` re-imports `structure\core_api.tsv`, `singletons.csv` and the createProperty getters/setters (`get_<field>` / `set_<field>`); it skips what is already there.

## Hooks

A new DLL hook on a game function: add a row to `rebuild\hooks.csv` (`address,target,file,effect,what`; effect `replace` / `patch` / `observe` / `api`, with the calling convention and `ret n` in `target`) and set the tracker's `hook` column (or run `python py\rebuild_scope.py`). `replace` only when our code decides every time (it counts as owned).

## Struct fields: `dll\src\game\types.h`

Add a field only when its offset **and** type are certain: reflected in `structure\class_fields.csv`, or read by working code that was tested in game. Keep the padding explicit (`uint8_t padXX[...]`), comment the offset and the MT field name, and add a `static_assert(offsetof(...))`. Build into your own folder to check: `dll\build.bat ..\scratch\<you>\build`. Don't rename fields other code uses.

## Rebuilt functions

`rebuild\tracker.csv` status/source/notes are written by `py\rebuild_merge.py` from shadow-mode results; register rebuilt code with `REBUILD_THISCALL` (see `notes\rebuild-loop.md`).

## LP1

LP1 (`LostPlanetDX10.exe`) names go in `lp1_names.csv` (same columns, LP1 addresses); `add_names.py` is LP2 only.

`found_functions.csv` (naming wave 11, 2026-12-24): functions Ghidra had missed (column `what`: `new`), pieces that are no functions (`false`), and addresses left out with the reason. `false_pairs.csv`: pairs between the two games that are wrong; `ghidra-sync/twin/match.py` skips them.
