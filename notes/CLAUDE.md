# Lost Planet Combined

A private fan remaster: both Lost Planet 1 and Lost Planet 2 campaigns, solo or 2–4 player co-op, from one lobby with Steam invites, at any resolution including 32:9, with the settings a modern PC game is expected to have. Built on a rebuilt (decompiled) Lost Planet 2 engine that reads its content from each player's own copies of both games.

Owner: Chris. Plays with a couple of friends. Nothing from this project is published.

## Roles

- **WC** = the advisor chat. Plans the work, writes your job prompts (they start with `WC:`), keeps the design doc, and reviews your results by reading this folder.
- **You (Claude Code)** = the hands on this PC. Run the tools, write the code, do the long jobs.
- Report results by writing to `notes\`. WC reads them there. Keep chat summaries short.

## Ground rules

- Never touch `D:\Steam\...`. Work only on copies in `source-files\`, and never modify those copies either; write output elsewhere.
- No Capcom files or code in git: no game files, no unpacked exe, no Ghidra projects, no decompiled code. Commit only our own scripts, notes, and data we generate.
- The unwrapped LP2 program (`LP2DX11.exe.unpacked.exe`) stays private.
- Online is Steamworks only. No Games for Windows Live anywhere.
- Long jobs must be resumable: progress file, and stop cleanly between steps when a `work\STOP` file exists.
- If something is ambiguous, take the most reasonable reading, say which in your report, and keep going. Ask before anything that can't be undone.

## Folder layout

| Folder | What's in it |
|---|---|
| `tools\` | ARCtool, Ghidra 12.2 (`ghidra_12.2_PUBLIC`), Steamless, our XFS converter (`tools\xfs\`), drag-and-drop batch files |
| `source-files\LP1`, `source-files\LP2` | Copies of game files we work from. Read-only. |
| `ghidra-projects\LP1`, `\LP2` | Analyzed Ghidra projects. Back up before big changes. |
| `notes\` | Recon reports, findings, job prompts. Start here. |
| `work\` | Our code and generated data. Git repo. |

Steam installs (read-only reference): `D:\Steam\steamapps\common\Lost Planet 2` and `D:\Steam\steamapps\common\lost planet extreme condition`.

## What we know so far

Details in `notes\recon-01.md` to `recon-03.md`.

- LP2 program: 32-bit, VS2008, 40,641 functions. Was SteamStub-wrapped; unwrapped with Steamless. Uses Havok (physics), Scaleform GFx (Flash menus/HUD), Winsock. Still calls GFWL `xlive.dll`.
- LP1 program: 32-bit, VS2005, 15,471 functions. No wrapper. Already uses Steamworks (lobbies, friends).
- ~2,730 MT Framework class names in LP2 as plain text (`c` class, `u` game object, `s` system, `r` resource). No PDB, no RTTI for Capcom code.
- Archives: MT `.arc`, v8 (LP2) / v7 (LP1), zlib. ARCtool unpacks them. ARCtool can't convert LP2's XFS v8; our `tools\xfs\` converter does, byte-for-byte both ways.
- LP2 per-chapter gameplay data: `nativePC\arcXmlTmpPC\variable\aArea_<ep>_<ch>_v.arc` — enemy placement (normal / easy / extreme), mission state machines, trigger zones, AI navigation.

## How we build it

- Decompile LP2 by swapping in rebuilt functions one at a time while the original keeps running (like the GTA III / Vice City fan rebuilds). The game stays playable throughout. Do HUD, camera, resolution and input early.
- Check rebuilt functions by behavior (same inputs, same results), not byte matching.
- From LP1, decompile only what loads its levels, scripts and mission data, then teach the new engine to read LP1 content.
- Third-party library code (Havok, Scaleform, MSVC runtime) gets identified and labeled, not rewritten.

## Key decisions

- **Steam:** runs under Spacewar (app 480), separate from the LP2 install. Lobbies carry a private tag so only ours show up. Start the game before accepting invites.
- **Host authority:** gameplay data (weapon stats, enemy health, spawns) follows the host's copy, so slightly different game versions still play in sync. Big files (maps, models, sound) load from each player's own copy.
- **Menus:** Halo 3 style with Lost Planet colors (thermal-energy orange highlight, dark steel panels, ice-white text). Floating panels over a live in-game scene. On 32:9 the menus dock to the sides and the middle 16:9 stays clear. Full mouse and keyboard support. New UI drawn by our engine, not edits of the old Flash files. Mockup lives in WC.
- **Movement default:** Hybrid (LP2 mobility, LP1-style fewer knockdowns). No sprint.
- **Main menu scene:** follows the campaign you're continuing (LP2 jungle or LP1 snow).

## Version 1 (the build to play through with friends)

- LP2 decompiled enough to run on the new code
- LP1 campaign playable start to finish, solo and co-op
- Lobby with Steam invites; host pause; rejoin after disconnect; version check; shared progress for guests
- Enemy count scaling for co-op; restart from last checkpoint, any reached checkpoint, or the whole mission
- 32:9 and any resolution, FOV (separate on foot / VS), borderless, key remap, mouse and keyboard in every menu
- Camera options (distance, height, shoulder swap, shake, auto-center)
- Movement presets and Modern feel toggles (animation canceling, faster get-up / swaps / VS entry, objective markers)
- Full graphics menu; new renderer (DX12/Vulkan), built last within V1
- Cutscenes full width, auto-falling back to 16:9 when a scene breaks; co-op skip vote with ready count
- Clean menus with settings search and live previews (main menu and pause menu)
- Developer menu, performance overlay, crash logs, rolling save backups
- Modifiers, picked in the lobby and changeable mid-game by the host (incl. arsenal: Full / LP1 only / LP2 only, friendly fire)
- Loadout picker (first playthrough: only weapons found so far) and post-game unlocks (all weapons, all checkpoints, auto-skip cutscenes)
- Varied human enemies carrying and using weapons from both games
- Accessibility: high-contrast outlines, weather density slider, crosshair options, reduce flashing, sound indicators, sound captions, no button mashing, toggle instead of hold, aim assist options, solo game speed slider (no menu narration)
- Ping system, photo mode
- Stretch goals: split-screen, host migration

Build order inside Version 1: core first (LP2 running on new code, LP1 campaign, co-op, display/camera/input basics), then everything else. New renderer last.

## Version 2

- HD texture pack
- Colonies-style modes: boss rush, score attack, off-limits

## Current phase

Recon done. Next: function map of LP2 (`notes\cc-prompt-01-function-map.md`).
