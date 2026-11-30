# work\merge: the merge gate (Merge, 2026-11-06)

Tools for the lead to merge one teammate at a time out of the shared tree `work\` without picking up anyone
else's half-done edits. Full guide: `notes\merge.md`.

| Script | What |
|---|---|
| `hooks.py` | every hook / patch target in `dll\src` (HookCode, REBUILD_*, HookIat, byte patches, vtable slots) with symbol, file:line, owner; flags double hooks, hook vs rebuild, patches inside a hook's jump, non-function targets. `--diff` = only what the uncommitted changes add |
| `owners.py` | every uncommitted hunk (`git diff HEAD -U0` + untracked files) with its owner from the `// Name 2026-11-0x` marks; `--stage <Name> --into <worktree>` writes that teammate's patch and applies it in a clean worktree |
| `smoke.py <copy>` | installs a build in a test copy (default stops: LP1 223, 104, 111, the dev room, LP2 1-1), checks door status / crash\ / LPC.log at each, takes a shot, quits, PASS/FAIL |
| `smoke.py <copy> --hud [--accept]` | HUD / menu screenshots at 5120x1440 and 1920x1080 (window kept off-screen) against known-good images in `golden\` (not in git: game screenshots); compare done by `imgdiff.ps1` |
| `gate.py <Name>` | branch flow (`team/<name>` exists): gate worktree at main -> merge --no-ff the branch -> hooks --diff vs main -> build default + split -> smoke on LP2p -> the lead's `merge --ff-only` command. Mark flow (`--marks`, or no branch): worktree at HEAD -> owners --stage -> same checks -> the commit commands. Never commits to main or installs |
| `gate.py --train [Name ...]` / `train.py` | merge train (Train 2026-11-24): many branches onto main under one lock, hooks + one build pair (cl /MP, default + split at once) + one smoke on the combined result; a failure is bisected over the chain's prefixes and only the culprit is dropped; ONE `--ff-only` command. `gate.py <Name> --queue` asks for the next train (no lock), `--queue-list` shows it |
| `install.py [--dry-run]` | the lead's one-command install into game\LP2 (Pipeline 2026-11-29, `notes\merge-and-install.md`): build main, install the DLL, run every `--data` / `--manual` step landed since the last install in a fixed order (record `game\LP2\LPC.installed_data.json`), relink idle copies, smoke LP2q |
| train extras | `--shards 3` (smoke split over LP2p, LP2q + pool copies at once), failed scenarios retried once on a fresh copy (`gate.py --flakes`), bisect runs only the failing stops / scenarios; `--queue --manual "<cmd>"` = install-only steps; every smoke copy takes Chris's gameplay ini keys (`..\gamecopy\ini_sync.py`); copies: `..\gamecopy\pool.py claim / release / list` |
| `team.ps1` | `new / list / update / remove / path -Name <Teammate>`: one worktree + `team/<name>` branch per teammate |
| `mergelib.py` | shared helpers (git, marks, function map, build, worktree prep) |

Typical use:

```
python work\merge\owners.py                      # who has what uncommitted right now
python work\merge\hooks.py --diff                # any hook conflicts in it
python work\merge\gate.py Stride2 --split        # the whole check for one teammate
```

Nothing here writes to the main checkout's files or index. Worktrees and outputs live under `work\scratch\merge\`.

## Branch per teammate (Branch, 2026-11-08; Chris approved 2026-11-08)

New teammates get their own git worktree + branch instead of uncommitted, marked edits in the shared `work\`:

| Who | Command |
|---|---|
| lead / teammate | `powershell -ExecutionPolicy Bypass -File work\merge\team.ps1 new -Name Stride3` -> worktree `D:\Lost Planet Combined\work-Stride3`, branch `team/stride3` from main, MinHook sources / Steamworks SDK / golden images / big dumps copied in (gitignored), build commands printed |
| teammate | works and **commits on its branch** in its worktree (never pushes, never touches main); `team.ps1 update -Name Stride3` merges main in |
| lead | `python work\merge\gate.py Stride3` (branch flow when `team/stride3` exists): gate worktree at main -> `git merge --no-ff team/stride3` (conflict = NOT READY + files) -> hooks --diff vs main -> builds -> smoke LP2p -> READY prints `git -C work merge --ff-only <merge commit>` (+ `gate\Stride3\merge.ps1`) |
| anyone | `team.ps1 list` (ahead / behind / dirty per branch), `team.ps1 remove -Name X` (refuses unmerged commits / uncommitted files unless `-Force`; `-KeepBranch`) |

The worktree is a **direct child of the project folder** on purpose: every Python tool finds `game\`, `source-files\`,
`tools\` as the parent of its work folder (`mtlib.ROOT`, `scenarios\lib.ROOT`, `lp1door.ROOT`, ...). The old mark
flow (`gate.py <Name> --marks`, implied without a branch) still works; owners.py now takes only names from the
brief's teammates table + the shared `<Name>.md` notes and lists unknown `<Word> date` marks loudly (the 11-07 "Fix"
incident). Full guide: `notes\merge.md` "Branch per teammate".
