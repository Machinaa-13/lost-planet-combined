# Lost Planet Combined - tester kit (dev build)

A private fan project: both Lost Planet campaigns in one game, on Lost Planet 2's engine. Lost Planet 1's stages run
inside LP2 with our own code, with modern PC settings (any resolution incl. 32:9, FOV, mouse feel, new menus).

**This kit is private. Please don't pass it on.** It contains only our own code (DLLs, setup, converters, tools).
It contains **no game files**: setup builds everything from **your own** Steam copies of both games, in a separate folder.
Your Steam installs are only read, never changed, and your normal LP2 save is not touched.

This is the **dev build**: our developer tools are on (fly, level loader, overlay, dev door). See `docs\dev-keys.md`.
Game build: **main b34ee1e (2026-12-05 evening)**, the same build our developer plays.

## What you need

- Windows 10 or 11, 64-bit.
- **Lost Planet 2** (Steam, the normal DX11 version) and **Lost Planet: Extreme Condition**, installed.
- Lost Planet 1 from **DVD or another retail store should work too** (untested: setup checks the files the conversion
  needs and names any that are missing; it needs `LostPlanetDX10.exe`). **Lost Planet 2 needs the Steam version for now**:
  setup stops with a clear message on any other version (please send us `setup\setup.log` then, it has what we need to
  add support).
- About **25 GB free** on the drive you install to (a copy of LP2, about 13 GB, plus about 6.5 GB of converted LP1 content and its build files).
- About **15-45 minutes** for the first setup (mostly the LP1 conversion; the PC can be used meanwhile). **Missions 0
  and 1 are playable after about 5-10 minutes**, the rest converts while you play. Measured on our PC (8 parallel
  jobs, fake Steam folders on the same drive; this build, 2026-12-06): "You can play" **3 min 43 s** after setup
  started, everything done after **11 min 7 s** (the previous kit: 4.5-5.5 / 12-13 min). A PC with fewer cores or a
  slower disk takes longer; the window shows the minutes left.
- No internet connection is needed.

## Setup

1. Unzip the kit anywhere (not inside a Steam folder), e.g. `D:\LPC-kit`.
2. Double-click **`Setup.exe`** (`Setup.bat` does the same in a console window). The window shows the Lost Planet 2
   and Lost Planet 1 folders it found and an install folder (`LostPlanetCombined-Game` next to the kit), each with a
   green tick or a plain-words problem. **Browse...** picks another folder (e.g. a DVD install of LP1: the game's main
   folder, LP2 = the one with `LP2DX11.exe`, LP1 = the one with `nativePC`; for the install folder an empty folder, or
   a folder like `D:\Games` and setup makes `LostPlanetCombined-Game` inside it). Then press **INSTALL**.
   (In `Setup.bat`: **Y** / Enter uses what was found, **B** opens a folder window.)
3. It then, by itself:
   1. checks both games (what you picked is remembered for the next run);
   2. **copies** your Lost Planet 2 folder to `<install folder>\game` (your Steam folder is only read);
   3. unwraps the copy's `LP2DX11.exe` with **Steamless** (removes Steam's DRM wrapper so our code can attach; the
      original is kept as `LP2DX11.original.exe`) and sets its 4 GB memory flag. **Steamless** is by atom0s
      (https://github.com/atom0s/Steamless, licence CC BY-NC-ND 4.0); this kit includes the unmodified v3.1.0.5
      release in `Steamless\`, and setup checks its files before using it. To use your own copy instead:
      `Setup.bat -Steamless C:\path\to\Steamless.CLI.exe`;
   4. puts our files into the copy (`dinput8.dll`, `xlive.dll`, `LPC.ini`, ...);
   5. converts the LP1 stages from your Lost Planet 1 files into the copy (the long step, shown live in the window);
   6. as soon as Missions 0 and 1 are converted, creates a **Lost Planet Combined** shortcut on your desktop, lights
      the **PLAY** button and says **you can play Missions 0 and 1 now**. The other stages keep converting; in the game
      they are greyed out (CONVERTING...) until they're ready, and open by themselves when done. Leave the window
      open, or close it: it asks whether to keep converting in the tray or stop safely. Start `Setup.exe` again later
      to finish (it goes on where it stopped).
4. If anything stops it, the window says what is missing and what to do (**Open log** shows the details). **Start
   `Setup.exe` again to continue**: finished
   steps are skipped and the LP1 conversion resumes where it stopped. Log: `<install folder>\setup\setup.log`.

Options: `Setup.bat -Target D:\Games\LPC -LP2 "<LP2 folder>" -LP1 "<LP1 folder>" -Yes` (no questions, no windows),
`-Redo lp1` (do one step again: copy, unwrap, files, lp1, finish), `-SkipLp1` (LP2 only).
Stop cleanly between steps: create an empty file `<install folder>\setup\STOP`.

It runs in its own folder, so it doesn't clash with other mods (e.g. Recolonised with its own xlive / dinput8): those
stay in your Steam folder and are not copied over ours. If your Steam LP2 folder has another `dinput8.dll` / `xlive.dll`,
the copy keeps it renamed as `*.not-lpc`.

## Playing

Start the **Lost Planet Combined** shortcut (or `<install folder>\LostPlanetCombined.exe`; it checks the folder first and
names anything missing). Don't start the game through Steam: that starts your normal LP2.

- Our main menu comes up (no press-start screen). **Campaign**: switch the game with **< LOST PLANET >** (left / right),
  pick a **STAGE**, then **START**. LP1 = all 37 stages of Lost Planet 1, LP2 = its chapters.
- Everything is offline / single player with AI partners in this build.
- The F11 overlay's **Load a level** jumps to any stage in 1-2 s from gameplay (dev build).
- **Controls:** keyboard + mouse (LP2's bindings, rebindable in SETTINGS > KEYBINDS) or a pad. **Esc** = pause menu
  (restart checkpoint / mission, settings, quit). **F1** = emote wheel. Settings (resolution, FOV, mouse, audio, rules)
  are in SETTINGS; the rest is in `game\LPC.ini`.
- **Menu theme:** two looks for our menus: Halo-style (default) and **Lost Planet** (LP1/LP2-style panels, LP2's own
  font and menu sounds, read from your LP2 install). Switch in **SETTINGS > DISPLAY > MENU THEME > Lost Planet**
  (applies at once). The Lost Planet theme is new: tell us what looks off.
- The very first start creates this build's own LP2 save by itself (LP2's "Save new game?" is answered Yes; the
  corner says "Profile loaded"). The LP2 save for this build lives in `Documents\CAPCOM\LOST PLANET 2\LPC\` (a separate profile; your normal save
  folder is not used). Our DLL keeps rolling backups of that whole Documents folder in `game\save-backups\`.

## Changes

- 2026-12-05 (evening): **newest game build** (LP1 Akrid AI and sheen, uAk40 death effect, hive and warehouse look,
  data-post glow, unit effect twins and the rest of today's fixes). Setup converts six more
  LP1 data parts. **Already installed the previous kit?** Unzip this one, run its `Setup.exe` (or `Setup.bat`) with the
  same install folder: finished steps are skipped, our DLLs are refreshed and only the new parts are built.
- 2026-12-05 (update): **Setup.exe**, a proper installer window (folders found / Browse, progress, PLAY as soon as
  Missions 0 and 1 are ready, Stop safely / continue later, Uninstall). `Setup.bat` still works the same way.
- 2026-12-05 (update): **much faster setup**: the LP1 conversion runs up to 8 parts at once in a recorded safe order
  and its heavy steps are 4x faster. Missions 0 and 1 are playable after about 5 minutes (was: near the end, 1-2 hours).
- 2026-12-04 (update): setup shows the LP1 conversion live in its window. Stages not converted yet are greyed out in
  the game (CONVERTING...) and can't be started; Missions 0 and 1 open as soon as they are converted (in this build
  near the end of the conversion; a faster order that makes them playable much sooner comes with the next update).
- 2026-12-04 (update): **Fixed: setup stopped at the LP1 step when Lost Planet 1 was installed in Steam (the first kit
  always did).** Re-run `Setup.bat` with the same install folder; finished steps are skipped.
- 2026-12-04 (update): setup now shows the game folders it found and lets you **browse** to another one (or to a DVD /
  retail copy of LP1) and to the install folder in a Windows folder window.
- 2026-12-04 (update): squad navigation in s223 fixed (Wayne's squad finds its way in Mission 0; the first kit's
  build failed that one step). **Already installed the first kit?** Unzip this one, run its `Setup.bat` and give it
  the same install folder (or `Setup.bat -Target <your install folder>`): finished steps are skipped, our DLLs are
  refreshed and only the missing step is built (a minute or so).

## Known limits

- **Co-op is not ready** in this build (offline only). Steam lobbies / invites come later.
- **LP1 Missions 0 and 1** (s223, s104, s111) are the most complete (scripting, squad, doors, boss, cut-scenes).
  **Stages past Mission 1 are rough**: they load and play, but scripting, events, lighting and some enemies are not
  finished; expect missing or wrong things there, and some crashes.
- First start after setup takes a bit longer (shader cache). Fullscreen (exclusive) mode can crash on Alt+Tab with some
  monitors: the default borderless window is safer.

## Feedback (very welcome)

- Press **F9** in the game: it saves a bug report (two screenshots, where you are, what's on screen, the log) to
  `game\reports\<date-time>\` and opens a note box for a line of text. Zip that folder and send it to us.
- Crashes write `game\crash\<time>.txt` (+ a dump): send that, plus `game\LPC.log`.
- Screenshots: **F12** -> `game\shots\`.
- Setup problems: `<install folder>\setup\setup.log`.

## Dev tools

`docs\dev-keys.md` (F5 fly, F6 speed, F11 overlay, F12, LPC.warp, quick start), `docs\warp.md` (level loading),
`docs\door.md` (the dev door: a local-only pipe for scripts to read / change the running game; client `dev\door.py`,
run it with the kit's own `python\python.exe`). Turn the tools off in `game\LPC.ini` `[Dev]` (`Enabled`, `Overlay`,
`Door` = 0).

## Uninstall

Start `Setup.exe`, pick the install folder and press **Uninstall** (or delete the install folder and the desktop
shortcut yourself). Your Steam games were never changed. Optional:
`Documents\CAPCOM\LOST PLANET 2\LPC\` is this build's save.

## Credits

Thanks to **Flawed Oberron**: our LP1 physics-floor converter adapts code from his lp2-mapedit (Havok packfile and MOPP
tools), our light bake follows his approach, and our network log follows his xlive-steamworks-lp2 (built on sokie's
xlive-steamworks). Both MIT. Also thanks to atom0s (Steamless), Tsuda Kageyu (MinHook) and Omar Cornut (Dear ImGui).

## Third-party

Third-party parts (Python, numpy, Pillow, Steamless, MinHook, Dear ImGui, code adapted from lp2-mapedit and
xlive-steamworks-lp2) and their licences: `LICENSES\THIRD-PARTY.txt` and the licence texts next to it.
