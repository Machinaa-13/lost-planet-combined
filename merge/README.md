# work\merge: the merge gate (Merge, 2026-11-06)

Tools for the lead to merge one teammate at a time out of the shared tree `work\` without picking up anyone
else's half-done edits. Full guide: `notes\merge.md`.

| Script | What |
|---|---|
| `hooks.py` | every hook / patch target in `dll\src` (HookCode, REBUILD_*, HookIat, byte patches, vtable slots) with symbol, file:line, owner; flags double hooks, hook vs rebuild, patches inside a hook's jump, non-function targets. `--diff` = only what the uncommitted changes add |
| `owners.py` | every uncommitted hunk (`git diff HEAD -U0` + untracked files) with its owner from the `// Name 2026-11-0x` marks; `--stage <Name> --into <worktree>` writes that teammate's patch and applies it in a clean worktree |
| `smoke.py <copy>` | installs a build in a test copy (default stops: LP1 223, 104, 111, the dev room, LP2 1-1), checks door status / crash\ / LPC.log at each, takes a shot, quits, PASS/FAIL |
| `smoke.py <copy> --hud [--accept]` | HUD / menu screenshots at 5120x1440 and 1920x1080 (window kept off-screen) against known-good images in `golden\` (not in git: game screenshots); compare done by `imgdiff.ps1` |
| `gate.py <Name>` | worktree at HEAD -> owners --stage -> hooks --diff -> build default + split -> smoke on LP2p -> summary + the commit commands (never commits or installs) |
| `mergelib.py` | shared helpers (git, marks, function map, build, worktree prep) |

Typical use:

```
python work\merge\owners.py                      # who has what uncommitted right now
python work\merge\hooks.py --diff                # any hook conflicts in it
python work\merge\gate.py Stride2 --split        # the whole check for one teammate
```

Nothing here writes to the main checkout's files or index. Worktrees and outputs live under `work\scratch\merge\`.
