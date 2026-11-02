WC: job 08, a full unattended day (pasted by Chris on 2026-11-02; saved here verbatim in substance)

Re-read CLAUDE.md first: new sections "Sharing: the shell", "The dev door", "Agents working together", "Writing down what you learn". (This is job 08; the pace log already used "job 07" for Thermal's LP1 objects work.)

Review of job 06 and the 11-01 work: accepted. Steam: one-PC System Link join (run 7) done; the real Steam run is still open and can wait (co-op with friends isn't urgent). Warp, the new main menu, LP1 sound, motion and the rewrite sizing are good. The rewrite answer stands: stay hybrid for V1; the calibration batch is the next measured step (track F). LPC.warp is the seed of this job's main feature.

Rules for today: don't stop to ask; take the most reasonable reading, write it down, keep going (ground rules still apply). Anything that needs Chris goes into notes\for-chris.md (what to test, how, what's needed). Use teammates; one job per Ghidra project (private read-only copies under ghidra-copies\ are fine). Commit per step, resumable, work\STOP honored. Estimate in hours; log estimate vs actual in pace-log.md. Order: track A first; B and E don't need the game and start right away in parallel.

Track A (first): the dev door. Claude Code can look into and change the running game without restarting it.
1. A control line: local-only named pipe (\\.\pipe\lpc-door-<instance>), plus a CLI client (work\door\door.py or door.exe) returning JSON. Keep LPC.warp working, routed through the door. Start with:
   - read: scene, player position, camera state, fps, any LPC.ini value, any memory field by name from our structs (types.h)
   - write: LPC.ini values that apply live (FOV, sensitivity, reticle, ...), named struct fields, with type and range checks
   - actions: warp / reload (Warp API), teleport the player, spawn an enemy or VS if quick to find, F12-style screenshot to a file, toggle [Rebuild] switches
   - watch: record a function's calls (arguments, return value, count) for N seconds through a temporary hook; recorded calls become test cases for rebuilt code
2. Hot-swappable code: split the DLL into the host (stays loaded: proxy, MinHook, hooks, the door, crash handler) and the feature module (lpc_game.dll, reloadable: rebuilt functions, feel, UI, LP1 helpers; whatever is practical). Hooks call through a table the host swaps; load from a versioned copy so the build can overwrite the file; state that must survive lives in the host or is handed over. Command: door reload-module; the swap happens at a safe point between frames (game thread, e.g. the sPlanetArea update hook Warp uses). Write down which changes still need a restart.
3. Live data reload: document Warp's reload as the data reload for converted LP1 maps (1 s). Finer per-resource reload optional.
4. Door off unless [Dev] Door=1; never in the shell friends get.

Track B (parallel, no game): the shell, phase 1.
1. LostPlanetCombined.exe (work\shell\): starts our game copy with our DLLs; checks the exe version (timestamp 0x4C57AB89), DLLs, LPC.ini, needed folders; names exactly what's missing. Points at game\LP2 for now (setting).
2. File-use logger in the DLL: every file the game opens (getResource hook + file opens under the game folder), with scene and stage; merged across sessions (game\LP2\files-used.csv -> work\shell\ script builds manifest.csv). Say how much of LP2 and LP1 it covers today.
3. README-friends.md draft: where to find LP1/LP2 folders (Steam: right-click > Manage > Browse local files), which folders to copy (not single files), where to put them, run the exe. Plain words.
4. First-launch setup plan only (don't build): unwrap their LP2 exe, convert LP1 with our converters, build the slim folder; packaging (Python bundled or ported?), first-launch time, what can go wrong.

Track C: agents working together safely.
1. One gatekeeper: the door queues requests and applies them one at a time at the safe point.
2. Claims: an agent claims an area (camera, ui, lp1:s211, ...); the door refuses other agents' changes there; claims expire unless renewed.
3. Change log with undo (game\<instance>\door-log.csv: who, what, old, new, time); door undo <id>, door undo-last <agent>.
4. Automatic rollback: module calls inside exception guards; errors right after a change or swap -> undo, mark bad, keep running. Crash reports name the last changes and agents.
5. One module swap at a time, ~10 s stability wait.
6. Separate game copies for risky work: generalize make_second_instance.ps1 to N copies (game\LP2b, LP2c, ...; hard links, own LPC.ini, own door pipe). Chris's copy only gets small value tweaks; code swaps only when he says so. Measure how many copies this PC runs at once (memory, GPU, fps).
7. Test: two or three agents changing different areas in parallel, plus one deliberate bad change that gets rolled back.

Track D: writing down what you learn.
1. notes\engine\ as the manual for LP2's engine, one file per system (camera, input, HUD/Flash, areas and loading, resources, network, sound, motion, AI, VS, weapons, ...): what functions do, what values mean, what's unknown. Seed from existing notes (link, don't copy everything) + index.md.
2. Names flow back into work\function-map\ / types.h / tracker.csv.
3. Lead checks every teammate's work against this. No notes, not done.

Track E (parallel, no game): self-test backlog. Use the door, Warp and spare game copies to test things marked "built, not yet run": the multi-table Warp fix, Thermal's LP1 objects (lp1_osf.py), the campaign unlock button, the scene-scoped redirects, anything else marked that way. Fix what you can; feel checks into for-chris.md. Then: wire the T-ENG upper-body swap, apply the new menu's difficulty, identify the snow mound "Dig" class. Chris's dev wishlist (god mode, infinite T-ENG, all weapons, spawn VS/enemies) as door commands plus F11 buttons if you get there.

Track F (if time is left): the calibration batch (rewrite\summary.md): port four real gameplay pieces, verify in shadow mode, time it. Use the door's watch to record test cases and set up situations (teleport, spawn). Report the measured pace against summary §5 thresholds.

Reports: notes\door.md (A and C), notes\shell.md (B) + work\shell\README-friends.md, notes\engine\index.md (D), E/F results in their notes, notes\for-chris.md, notes\pace-log.md, a short summary for Chris at the end.
