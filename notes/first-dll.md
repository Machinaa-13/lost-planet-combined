# First DLL: our code running inside LP2 (job 03, track A)

> **Update 18:00: offline missions work.** Campaign → **Connection Type** → switch "System Link" to **Offline** → **Create Game** (Episode/Chapter/Difficulty/AI players) → **Start Game** → "Begin the Mission?" **Yes**. Episode 1 Chapter 0 (prologue) loaded and played fine with our DLL: full 32:9 width, English subtitles. The gameplay camera hook fired: `camera: gameplay FOV blend, game default 45.000`. So the "blocker" below was wrong; the System Link message only appears because Create Game defaults to System Link. Gameplay testing is possible today.
>
> **Update 18:15: FOV verified in gameplay.** Prologue gameplay with `FOV=60`: the gameplay camera (`uPlanetCamera`, vtable `0x0138DAD8`) runs at `fov 60.000` (game default 45) with `aspect 3.5556`. Cutscene cameras (`uEventMotionCamera`) keep their own FOV, as intended. The HUD stays in the centered 16:9 area.
>
> **Update 18:10: "benchmarks don't work" / Chapter 1 crash = a missing game file, not the DLL.** The game stopped with `Fatal error. Failed open file. …\nativePC\arcXmlTmpPC\variable\aArea_1_01_v.arc 2` (2 = file not found). **`aArea_1_01_v.arc` is missing from both `game\LP2` and the Steam install.** Recon-02 took it from Steam, apparently moving rather than copying it; the only copy was in `source-files\LP2\` (valid ARC v8, original timestamp). `game\LP2` was copied from Steam after that, so it lacked the file too. I restored it into `game\LP2` from `source-files` (hash-identical). After that, benchmark Test B and the prologue → Chapter 1 handover run without errors. **The Steam install itself still lacks the file.** We don't touch `D:\Steam`, so Chris should run Steam → Lost Planet 2 → Properties → Installed Files → *Verify integrity of game files*. Other area names without a `_v.arc` (ST_1–8, BLOODY_00–02, ONLINE_13/14, TUTOREAL_76) don't ship one at all, so they aren't a problem.
>
> New diagnostic (built, installed with the next install): the DLL logs every file the game fails to open (`file not found: …` in `LPC.log`), to catch any other missing data (Chris wondered whether some weather effects are missing).
>
> **Update 18:30: SkipIntros (Chris's request).** The startup scene chain is `aInit → aPowerOn → aLogo (17 s of logos) → aTitle`. Scenes switch through `sPlanetArea::vfunc_09` (`0x0083C6D0`, arg = next scene's MtDTI). Every switch is now logged (`scene: …`). With `LPC.ini [General] SkipIntros=1` (the default), `aLogo`/`aCaution` go straight to `aTitle` until the title has been reached once: the title is up about 1 s after launch, and START works. Side effect: the 32:9 side art ("LOST PLANET 2" panels) is loaded by `aLogo`, so with the skip the side areas show the title video instead. Cosmetic.
>
> **Chris's "tear when turning" = camera motion blur**, not tearing. Captured mid-turn: edge smear, strongest at the screen edges. `Config.ini` has `MotionBlurQuality=HIGH`, and the 32:9 view makes it stronger. Chris is fine with FOV 60 (≈128° horizontal at 32:9). Candidate `LPC.ini` option later: motion blur strength / off.
>
> Also: "the game won't boot" (Chris, after the report) was a false alarm. Nothing had started it since the 17:50 reinstall (no `LPC.log` yet, no crash in Windows' event log). Started directly from `game\LP2\LP2DX11.exe`, it boots fine. A Steam shortcut or `Launcher.exe` starts the original Steam copy without our DLL.

Date: 2026-10-30. Source: `work\dll\`. Commits: one per step (`0f8556a` … `1c3735b`). Track B (OSF) is in `notes\osf.md`.

## Summary

| Step | State | Evidence |
|---|---|---|
| 1. Loader | **Works** | `dinput8.dll` proxy loads, writes `LPC.log`, checks the exe (timestamp `0x4C57AB89` = 2010-08-03 05:39:21 UTC, SizeOfImage `0x1623000`), window title is "Lost Planet Combined" (Chris confirmed on screen) |
| 2. Crash logs | **Works** | `crash\<time>-<reason>.txt` + `.dmp`; tested with a deliberate crash (named function, registers, stack, 20 MB minidump) and on the real "Fatal error" box |
| 3. English | **Works** | log: `game decided 11 (Russian), using 1 (English)`; `sPlanetMain::mUserLanguage` = 1 and `sApp::mLanguage` = 1; title screen, main menu, campaign menu and dialogs all in English |
| 4. Window mode | **Works (borderless)** | popup window 5120×1440 at 0,0, swapchain windowed, two Alt+Tab round trips without a crash, `Config.ini` keeps its own values |
| 5. FOV | **Built, not yet seen in gameplay** | hook installed on the gameplay camera's FOV blend. The campaign can't be entered offline (see below), so nothing has exercised it yet. 32:9 behaviour measured in the benchmark |

`install.bat` / `uninstall.bat` are tested: after uninstall the game folder is identical to before (all 3,574 files, sizes and timestamps).

## What caused the Russian

**Not GFWL, not Windows** (this PC is en-US, `GetUserDefaultLangID` = 0x0409).

- `sPlanetMain` init (`0x0084DAC0`) calls the decision function **`0x0084D900`** (`__thiscall`, argument -1).
- That function reads the string value **`Language`** (an LCID such as `"1033"`) from `HKCU`, then `HKLM`, `\SOFTWARE\CAPCOM\LOSTPLANET 2`. It returns its index in the 22-entry LCID table at `0x01748F00` (1 = 1033 English … **11 = 1049 Russian** …).
- **The key doesn't exist on this PC.** Steam's install script normally writes it; a copied folder never ran that script.
- With no value, the fallback is: argument 0 or 5 → English, 2 → Japanese, **anything else (including -1) → 0xB = Russian**. The result goes into `sPlanetMain::mUserLanguage` (+0x14814), and `sApp::mLanguage` follows it.
- The GFWL function `NetworkCommunityLive::moveGetAccountSelfLanguage` (`0x004178A0`) maps `GetUserDefaultLangID` to an XLive language code, but it isn't on this path.

**Fix:** we hook `0x0084D900` and return the `LPC.ini` language (`Language=English` by default; `Auto` keeps the game's logic). No registry changes, no text patches.

## What caused the alt-tab "fatal error"

The crash handler caught it as a message box:

> caption `Fatal error.` text `DXGI_ERROR_NOT_FOUND : getCore()->ResizeTarget(&mdesc)`

- In its own fullscreen mode the game calls `IDXGISwapChain::ResizeTarget` with the mode from `Config.ini`: **5120×1440 at `RefreshRate=48.00Hz`**. DXGI finds no such mode and returns `DXGI_ERROR_NOT_FOUND`. The game treats that as fatal and calls `ExitProcess(1)`.
- This happens whenever it (re)enters fullscreen, which is why Alt+Tab back kills it. One of my test runs hit it at startup too.
- Not fixed in the game's own fullscreen code. Instead:
  - **Borderless (default)** never calls `ResizeTarget`.
  - **Fullscreen** mode sends `RefreshRate 0` so DXGI picks a rate the monitor supports. Untested, because borderless is the default.
- The 48 Hz in your `Config.ini` probably comes from the game's PC settings mode list. Changing it there to 60 or 120 Hz would also fix plain fullscreen, but there's no reason to use fullscreen now.

## How it works

| Piece | How |
|---|---|
| Loading | `dinput8.dll` proxy in `game\LP2`; the exe imports `DirectInput8Create` from `DINPUT8.dll`, so we load before the exe runs. All five dinput8 exports forward to the real `SysWOW64\dinput8.dll`. No exe changes, `xlive.dll` untouched |
| Version check | PE timestamp + SizeOfImage of the running exe. On mismatch, only the crash handler is installed, no game hooks |
| Hooks | The exe's own import table for game Win32 calls (`CreateWindowExW`, `SetWindowLongA`, `SetWindowPos`, `Get/WritePrivateProfileStringA`, `D3D11CreateDeviceAndSwapChain`), so only the game's calls are affected. MinHook 1.3.3 (vendored, BSD) for game functions (`0x0084D900`, `0x008DE150`), DXGI swapchain methods and the crash-related APIs |
| Crash handler | Unhandled exception filter, kept on top (we hook `SetUnhandledExceptionFilter` and chain to the game's). Error-looking `MessageBoxA/W` calls also get a report. `ExitProcess` is logged with its caller. Function names come from `LPC.sym` (all 60,846 functions from our map) |
| Borderless | `Config.ini` reads of `[DISPLAY] FullScreen` / `Resolution` return `OFF` / desktop size, and the game's writes of those two keys are skipped, so your config isn't changed. The main window is created and kept as `WS_POPUP` covering the monitor (never topmost). The swapchain is forced windowed, `MakeWindowAssociation(NO_ALT_ENTER)` is set, and `SetFullscreenState(TRUE)` and `ResizeTarget` are ignored |
| FOV | `uCtrlCamera` (gameplay camera) keeps `mDefaultFov` at +0x22C. Each frame its update calls the FOV blender `0x008DE150(uCamera* cam, float default)`, which writes `cam->mFov` (+0x30). We scale that result by `LPC.ini FOV ÷ game default`, so zoom and aim transitions still work. **Fixed 2026-10-31:** during aim transitions the blender reads `cam->mFov` back as its start value, so our scaled value compounded (×65/45 per frame → inf → NaN; world black, HUD still drawn). The hook now restores the game's unscaled value before calling the blender and never writes a non-finite value or anything ≥ 170°. FOV units are **degrees**, vertical (the benchmark camera uses 40.0). The first gameplay frame logs the game's default |

## 32:9: how the game handles it today

Measured on 5120×1440 in borderless:

- **3D world: Hor+.** The benchmark camera (`uFreeCamera`) runs with `fov 40.000` and `aspect 3.5556` (= 5120/1440) over the full viewport `0,0,5120,1440`. MT uses a vertical-FOV perspective, so the image gets wider rather than stretched or cropped. I couldn't capture a screenshot during the benchmark (window capture stalls while it renders), so this rests on the camera values.
- **Flash menus (title, main menu, campaign, dialogs):** a **16:9 panel in the middle** with decorative "LOST PLANET 2" side art filling the left and right. Not stretched.
- **HUD in gameplay:** not seen (no gameplay offline). Expect the same 16:9 Flash layout, centered. Not changed, per the job.
- **Title background:** a video (no 3D camera is active on the title screen), shown inside the 16:9 panel.

## What doesn't work / not done

- **Campaign can't be started offline.** Campaign → Create Game says "You need to connect more than one PC with an Ethernet cable for System Link play." Online play goes through GFWL, so gameplay (and the FOV option) can't be reached until the network layer is replaced or a local-session path is found.
- `FOVVehicle` (VS) is read but not applied. The VS view uses the same `uCtrlCamera`, and telling VS from on-foot needs the ride state.
- `Resolution=WIDTHxHEIGHT` in Borderless renders at that size, stretched to the monitor. Untested.
- Windowed mode is the game's own captioned window with its own size. Untested beyond the title screen.
- `Mode=Fullscreen` with `RefreshRate 0` is untested.
- The cursor isn't released or clipped on focus loss (not needed so far; borderless covers the screen).

## LPC.ini (written with defaults on first start)

```ini
[General]
Language=English        ; English, Japanese, German, French, Spanish, Italian, Korean, ChineseTraditional,
                        ; ChineseHK, Portuguese, Russian, Polish, Dutch, Finnish, Swedish, Danish, Norwegian,
                        ; Czech, Hungarian, Slovak, or Auto
[Display]
Mode=Borderless         ; Borderless | Windowed | Fullscreen
Resolution=Desktop      ; Desktop | Game | WIDTHxHEIGHT
[Camera]
FOV=0                   ; degrees; 0 = game default
FOVVehicle=0            ; reserved
; [Debug] TestCrash=15  ; crash on purpose after N seconds (to test crash reports)
```

## Manual test checklist for Chris

The DLL is installed in `game\LP2` now. Start `game\LP2\LP2DX11.exe` as usual (outside Steam).

**Step 1: loader**
1. Start the game. The taskbar and window title say **"Lost Planet Combined"**.
2. Open `game\LP2\LPC.log`. The first lines say `Lost Planet Combined 0.1.0 loaded. exe timestamp 0x4C57AB89 (2010-08-03 …)` and end with `init done`.

**Step 2: crash logs**
1. Quit the game. Add these two lines at the end of `game\LP2\LPC.ini`:
   `[Debug]` and `TestCrash=15`
2. Start the game and wait. After about 15 seconds it closes.
3. `game\LP2\crash\` has a `…-exception.txt` and a `.dmp`. The `.txt` names `TestCrashThread` as the crashing function.
4. Remove the two lines again.

**Step 3: English**
1. Title screen: START / BENCHMARK TEST / PC SETTINGS / QUIT in English.
2. START → the "Save new game?" box, brightness screen and main menu are all in English.
3. Optional: set `Language=Japanese` in `LPC.ini`, start, and see Japanese; set it back to `English`.

**Step 4: window mode**
1. The game fills the whole 5120×1440 screen with no window border, and the taskbar is hidden behind it.
2. Press **Alt+Tab** to another program, then click the game in the taskbar. It comes back, **no "Fatal error"**. Try it several times, also during the benchmark.
3. Alt+Enter does nothing (it's disabled on purpose).
4. Optional: `Mode=Windowed` gives a normal window with a title bar.
5. After quitting: your `Documents\CAPCOM\LOST PLANET 2\config.ini` still says `FullScreen=ON` and `Resolution=5120x1440` (we don't change it).

**Step 5: FOV and 32:9**
1. BENCHMARK TEST → Test A: the 3D scene fills the full width and looks wider, not stretched (round things stay round).
2. FOV in a mission: quit the game, set `FOV=60` in `game\LP2\LPC.ini` (the game's default is 45). Start the game, then START → Campaign → **Connection Type: Offline** → Create Game → Start Game → Begin the Mission: **Yes**. Pick Chapter 1 or later to skip the prologue cutscene. Once you control your character, the view should be clearly wider than with `FOV=0`, and aiming/zoom still works. `LPC.log` shows `camera: gameplay FOV blend, game default 45.000 … LPC FOV 60.00`.

**If anything crashes:** send WC the newest `.txt` from `game\LP2\crash\` and `LPC.log`.

**To remove everything:** run `work\dll\uninstall.bat`. The game folder goes back exactly as it was.

## Note for WC: request from Chris

Chris asked for **more than 4 players** in co-op, and said it should happen "when it's that time", not now. It belongs to the Steamworks / lobby job:
- the 4-player limit spans the GFWL session layer, per-player arrays sized 4, the 4-slot Flash lobby screens and enemy scaling
- CLAUDE.md's V1 currently says 2–4

## What I'd do next

1. ~~Local session without GFWL~~ Not needed: Connection Type → Offline already gives a local campaign (see the update at the top). Next could be a `LPC.ini` option to default Connection Type to Offline, or a dev shortcut that jumps straight to a chapter through `sPlanetArea::requestArea` (0x0083B7A0).
2. **FOV per mode:** read the ride state (`uCtrlCamera` parameters for VS) and apply `FOVVehicle`.
3. **HUD at 32:9:** the Flash HUD is a centered 16:9 layer. Decide (with WC) between centered HUD, edge-anchored HUD, or our own HUD.
4. **Track B follow-ups** (questions from the OSF teammate, need disassembly): how `rScrList` entry types 12/25/26 are handled (is 25 = easy-only?), and how `controlStatus`, `setSplit` and `setPS3` are used in `0x00FD8BF0`. They're listed in `notes\osf.md`.
5. Fix the leftovers from job 02 that WC queued (typed `mp*` pointers, big managers, EmuProps re-run).

## Job 06 Track C: memory ceiling (2026-10-31)

**Large Address Aware: was off, now on for our copy.**
- `game\LP2\LP2DX11.exe` (unwrapped) had Characteristics 0x0103 (no LAA). The Steam original is the same.
- `work\dll\tools\laa.py` sets or clears the flag (0x0020) and fixes the PE checksum. Timestamp and SizeOfImage are unchanged, so our DLL's exe check still matches.
- `install.bat` sets it once (records `LPC.laa`), and `uninstall.bat` clears it again. Steam's copy is never touched.
- Verified: the game starts and plays with the flag (0x0123).

**Peak memory** (address space = the number the 2 GB / 4 GB limit applies to; sampled every second with `work\scratch\memwatch.ps1`):

| Run | Peak virtual | Peak private | Peak working set | vs 2 GB | vs 4 GB |
|---|---|---|---|---|---|
| LP2 prologue 1-08, vanilla, no LAA | 1,443 MB | 733 MB | 533 MB | 70% | — |
| LP1 Stage112, full table (`redirect_env_full`), no LAA | 1,446 MB | 729 MB | 527 MB | 71% | — |
| LP2 1-08 → clear → 1-14 load, LAA on | 1,446 MB | 737 MB | 540 MB | 71% | 35% |
| s112 walk / full tables through the 1-08 → result transition (crashed there; see `lp1-map-test.md`), LAA on | 1,679–1,710 MB | 946–948 MB | 766 MB | 82–83% | 41–42% |

- Chapter 1-01 isn't reachable on this save (only Episode 1 Chapter 0 is unlocked), so the prologue is the LP2 baseline.
- **Headroom:** about 600 MB under 2 GB in normal play, but area transitions peak near 1.7 GB with LP1 content. Without LAA that would have been close to the limit. With LAA we have 2.3+ GB of headroom: enough for more LP1 stages, but not for unbounded growth. The 64-bit question stays with the rewrite track.
