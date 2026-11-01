# New UI, phase 1: our own title and main menu (Facade, 2026-11-01)

Chris: "make the new UI, this UI stinks". Phase 1 replaces LP2's Flash title and main menu with our own front end, drawn by our DLL over LP2's renderer. The design follows `menu-direction.md` (approved layout) and the CLAUDE.md "Key decisions".

**State:** built and tested in game on 2026-11-01 (5120×1440): main menu, Settings and Campaign screens, and Start → LP1 s104 in game all work. Quit and the controller are untested; see "Test results" at the end.

## What you see

The game opens straight into our main menu. There's no "press start" step.

- **Background:** LP2's title video (`title_bg_ep01.wmv`) keeps playing, using the fill rule:
  - On a 16:9 screen it plays as is.
  - On a wider screen it plays centered at 16:9, with blurred, stretched copies of itself filling the sides, and soft shadows over the seams.
  - LP2's Flash title layer is hidden ("PRESS START", logo, filter).
- **Top left:** the logo `LOST PLANET COMBINED`, with the orange accent line under it.
- **Main list:** **Campaign, Versus, Settings, Quit.** The selected item is thermal orange, with a sliding highlight bar.
- **Under the list:** `Continue: <game> - <stage> - <difficulty>`. It shows the last stage started from our menu, or else the furthest LP2 chapter reached in the save.
- **Top right:** the party roster, `PARTY 1 / 4`, with you as host and an "Invite a friend..." slot. It's a placeholder until the Steam lobby exists.
- **Bottom left:** key hints. They're clickable, and switch to A/B labels when a controller is used.
- **Bottom right:** the version.
- **32:9:** everything docks to the side bands, and the middle 16:9 stays clear.

**Campaign** (our first lobby, solo for now):
- **GAME** `< LOST PLANET >` / `< LOST PLANET 2 >`. This is where the LP1/LP2 switch lives.
- **STAGE:**
  - LP1: the stages in `nativePC\lpc\stages.txt`.
  - LP2: one entry per chapter (episode + part), from the area table. The cutscene-only areas are skipped.
  - Left/right steps through the stages. Enter opens a scrolling list.
  - Locked LP2 chapters (beyond `mCampaignProgressNo`) are dimmed. With `[Dev] Enabled=1`, everything is open.
- **DIFFICULTY:** Easy / Normal / Hard / Extreme. It's remembered but **not applied yet**: Warp has no difficulty parameter, so LP2 uses the lobby default.
- **START:**
  - It calls Warp (`dev\warp.h`): `WarpToLp1Table(table)` for an LP1 stage, `WarpToLp2(episode, chapter)` for an LP2 chapter.
  - It's gated on `WarpCanStart`; when Warp can't start, the row is dimmed and shows Warp's reason.
  - While Warp works (it switches the LP1 table at run time, drives LP2's menus with the quick-start macro, then loads the area), a **STARTING** panel covers the screen over the last video frame. Esc / B cancels.
- A right-side panel shows the stage's name, its description, and a note.

**Settings** (written to `LPC.ini` the moment they change):

| Row | LPC.ini | Applies |
|---|---|---|
| Field of view | `[Camera] FOV` (0 = game default 45) | now |
| Mouse sensitivity | `[Mouse] Sensitivity` (shown as × of 0.05°/count) | now |
| Aim sensitivity | `[Mouse] AimSensitivity` (× of 0.035) | now |
| Invert mouse Y | `[Mouse] InvertY` | now |
| Reticle Locked / Free | `[Feel] Reticle` | now |
| Motion blur | `[Feel] MotionBlur` | now. Exception: Off needs a restart if the game started with blur on, because blur.cpp hooks only then. |
| Swap while moving | `[Feel] SwapWhileMoving` | next launch |
| Partner catch-up | `[Coop] PartnerCatchUp` | next launch (party.cpp reads it at start) |
| New menus | `[UI] NewMenus` | next launch |

**Versus:** a toast saying "Versus is coming later."

**Quit:** a confirm panel (Quit / Cancel), then the process ends.
- In the test, `WM_CLOSE` did **not** end LP2 at the title: it was still running 8 s later, probably because LP2 answers it with a Flash confirm that is hidden under our menu.
- Nothing is unsaved at the title, so Quit calls `TerminateProcess`, as quick start's restart does.

**Input:** keyboard (arrows or WASD, Enter/Space, Esc/Backspace), mouse (our own cursor, hover selects, click, right-click = back, wheel on settings and lists), and controller (D-pad or left stick, A/Start, B). Every input drives the same selection. The arrows repeat when held. The F1 developer overlay still opens on top; it takes the input while it's open.

## How it works

**Code:** `work\dll\src\ui\`:

| File | What |
|---|---|
| `ui.h` | what the rest of the DLL calls |
| `ui_internal.h` | module internals |
| `ui_main.cpp` | `UiInstall`, `UiVisible`, `UiDraw` |
| `ui_style.cpp` | colours, fonts, panels, text with letter spacing, easing |
| `ui_input.cpp` | DirectInput hand-off, XInput hook, key repeat, cursor |
| `ui_backdrop.cpp` | video capture and blur |
| `ui_game.cpp` | Flash hide, title timer, stage lists, start through Warp |
| `ui_settings.cpp` | LPC.ini helpers |
| `ui_menu.cpp` | the screens |

**Drawing:** Dear ImGui **draw lists** (not ImGui windows) on the background draw list, in the overlay's `IDXGISwapChain::Present` hook. The F1 overlay draws on top.

**Font:** Bahnschrift, a DIN-style face that ships with Windows 10/11.
- It's loaded from `C:\Windows\Fonts` at start, so no font file is copied into our repo or install.
- Fallbacks: Segoe UI Semibold, Segoe UI, then ImGui's built-in font.
- 4 sizes, relative to the screen height: 4.0 / 3.1 / 2.15 / 1.75 %.

**Hiding LP2's Flash:**
- We hook `uFlash::vfunc_09` (`0x0077B770`, the Flash movie draw, `__thiscall`, 1 arg, `RET 4`) and skip it while our menu is up.
- Every Flash screen draws through it: `uPlanetFlash::vfunc_09` `0x00F49ED0` calls it when `mIsFlashDraw` (+0x75) is set.
- The Flash screens keep running, so they get empty input (see below).
- The title video is a `uMovie` (`vfunc_09` `0x00554460`), drawn by the renderer, so it stays.

**Title timer:**
- `aTitle::vfunc_07` (`0x008AF5A0`) counts `+0x38` down in state 1 / sub-state 2 while nobody presses START, then switches to `aLogo` (the attract loop).
- We hook it and keep the timer full while our menu is up.

**Input:**
- **Mouse:** `overlay.cpp`'s DirectInput hooks hand the mouse state and buffered mouse events to `UiMouseState` / `UiMouseEvent` before the quick-start macro sees them.
- **Keyboard:** the hooks hand the keyboard state over too (`UiKeyboardState` / `UiKeyEvent`), but only so it can be blanked for the game. Navigation reads `GetAsyncKeyState` once per UI frame, only while the game window has the focus. One source avoids double presses.
- While our menu or the STARTING panel is up, the game gets zeroed input. The macro's injected keys still reach the game, because they're added after our clear.
- **Controller:** LP2's `xinput1_3!XInputGetState`. LP2 imports it by ordinal, and the DLL isn't loaded yet when ours starts, so the function itself is hooked (MinHook) once the module appears; the UI frame retries once a second. Pad 0 is read and zeroed for the game while we capture.

**Video backdrop:**
- Every frame in `aTitle`, the video rectangle (centered 16:9, or the whole back buffer with `[UI] VideoRect=Full`) is copied into our texture with a full mip chain, and `GenerateMips` is called.
- The blur is the mip that is about 40 px tall, zoomed to cover the screen width and sampled 9× with small offsets. It's averaged with blend-factor blending (ImGui draw callbacks), so the back buffer's alpha doesn't matter.
- Then a dark veil, the sharp mip 0 in the center, and seam shadows.
- During STARTING the last captured frame is kept.

**Start:** `ui::StartCampaign` is the one call; Warp does the loading.
- The UI marks the start done or failed only after Warp has picked the request up (Menus/Loading seen). A 10 s timeout covers a request that's never picked up.

**Scene:** `CurrentScene()` (intro.cpp). The menu is up in `aTitle` and during a start.

## Shared-file edits (all marked `LPC UI`)

| File | Change |
|---|---|
| `overlay.cpp` | input hand-off in both DirectInput hooks; `UiAddFonts` after the default font; the frame runs when `UiVisible()` even with F1 closed; `UiDraw` before `Panel()`. The overlay's cursor and `MouseDrawCursor` apply only while F1 is open. Present is hooked when `[UI] NewMenus=1` even with `[Dev] Overlay=0`; F1 is then disabled. |
| `main.cpp` | `UiInstall()` after `ShotInstall()` |
| `build.bat` | `src\ui\*.cpp`, `advapi32.lib` (`GetUserNameA` for the roster name) |
| `dev\quickstart.h/.cpp` | `QuickStartRequest` / `QuickStartStatusText` (Warp uses `QuickStartRequest`) |

## LPC.ini `[UI]`

| Key | Default | |
|---|---|---|
| `NewMenus` | 1 (written on first start) | 0 = LP2's own title and menus |
| `VideoRect` | Center | `Full` if LP2 draws the title video over the whole back buffer |
| `PlayerName` | Windows user name | roster name until Steam |
| `LastGame`, `LastStage`, `LastDifficulty` | written by Start | the Continue line and the Campaign defaults |

## What's next

- **Difficulty:** needs a Warp parameter. `sNetRuleMediator` (0x01852850) +0x76 `difficulty` and `cInfoGame mSingleWork.mDifficulty` (+0x200) are the candidates.
- **The rest of the front end:**
  - pause menu (same widgets)
  - LP2's other Flash screens (results, game over, lobby) when we leave the title
  - settings search and live previews
  - key remap, graphics, audio
  - UI sounds (we're silent now)
- **Steam lobby roster** once the Steamworks seam lands; the Invite slot then opens the Steam overlay.
- **Title video:**
  - swap per game: LP1's `titlemenu1-3.wmv` when Continue is LP1
  - a real Gaussian blur pass (our own shader) if the mip blur shows blockiness
- **Main menu scene:** the Halo 3 style live 3D scene, later.

## Test results (2026-11-01, 10:32–10:46, 5120×1440, `[LP1Test] Redirect` = s104)

Screenshots are game-window captures in `work\scratch\facade\`:

| Shot | What it shows |
|---|---|
| `t3.png` | main menu with the Continue line |
| `t5_mouse.png` | mouse hover |
| `t6_settings.png` | Settings |
| `t10_campaign.png` | Campaign over a bright video frame: the blurred sides show well |
| `t11_starting.png` | the STARTING panel |
| `t12_ingame.png` | in s104 after Start, with LP2's HUD back |

**Works:**
- **Boot:** it goes straight from start-up to our menu. The logos are skipped, LP2's Flash title is gone, and the title video plays at 2560×1440 in the middle with the blur fill on both sides.
- **Video size:** `ui: video backdrop 2560x1440, blur from mip 5 (80x45)`. LP2 draws the title video centered at 16:9, so `[UI] VideoRect=Center` is right.
- **The title stays up:** no attract loop back to `aLogo` while our menu is up.
- **Mouse:** our cursor, hover select, click into Settings.
- **Keyboard:** arrows and Enter move and select (after a test-script bug was fixed; see below).
- **Campaign:** shows LP1 by default (s104 is loaded), with the stage name, details and the roster.
- **Start:**
  - Warp took the request from `aTitle` and drove LP2's menus: `aGuide` → `aMainMenu` → `aCampaign` → `aCampaignLobbySplit` → OP cutscene skipped → `aArea_1_08` with s104.
  - It took about 47 s, all under our STARTING panel.
  - `ui: start done`. The HUD and Flash were back in gameplay.
- **Continue line:** from `[UI] LastStage`, or else from the LP1 stage this launch has loaded.

**Fixed during the test:**
- the sides were too dark (veil 150 → 80)
- the controller hook (see Input)
- the Quit path (`WM_CLOSE` → `TerminateProcess`)
- the STARTING dim (0.35 → 0.15)

**Not tested yet:**
- Quit (`TerminateProcess` build)
- the controller (lazy XInput hook build)
- an LP2 chapter start
- a cancelled start
- a 16:9 screen

The installed DLL is the test build: it has the Quit and keyboard fixes, but not the lazy XInput hook or the lighter STARTING dim. The next build from `work\dll` includes them.

**A test-tool note:** `cap.ps1 -press A,B` through `powershell -File` arrives as one string. That's why the first key tests seemed to do nothing. The script now splits on commas.

**What Chris should try:**
- Start the game: you land in the new menu.
- Use the mouse, arrows / WASD + Enter, and Esc.
- **Settings:** change the FOV and the mouse sensitivity, then start a stage and feel them.
- **Campaign:** switch GAME with left/right, open STAGE with Enter and pick another LP1 stage (Warp swaps the table at run time), then START. Try an LP2 chapter too.
- Esc on STARTING cancels and leaves you in LP2's own menus.
- Quit → Quit.
- `[UI] NewMenus=0` brings LP2's menus back.