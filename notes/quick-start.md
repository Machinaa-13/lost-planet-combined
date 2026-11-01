# Quick start (dev tool): boot straight into a level

Date: 2026-10-31. Teammate: Grapple. Code: `work\dll\src\dev\quickstart.h`, `quickstart.cpp`.

**State:** built (the full DLL compiles and links with `src\dev\*.cpp`). Not run yet.

## What it does

**Starting it:**
- `LPC.ini [Dev] QuickStart=1`, or the overlay's "Go from the title" button.
- From the title screen, the DLL plays the menu path for you: START → no save → brightness → Campaign → Connection Type Offline → Create Game → Start Game → "Begin the Mission?" Yes.
- Then it skips the opening cutscenes (Escape, then Enter, in `aEvent` / `aArea_OP_*`) until a playable `aArea_*` has been on screen for 4 s.
- The LP1 table in `[LP1Test] Redirect` applies as usual, in the prologue area `aArea_1_08` (`RedirectScene`).

**Stage picker** (F1 overlay, "Quick start" section):
- Choose an LP1 table (`nativePC\lpc\redirect_*.txt`), or "LP2 only".
- "Restart into it" writes the table and `[Dev] QuickStartOnce=1`, then restarts the game. The relaunch comes 2 s after this process ends.
- The new process clears the flag at once and quick-starts that one time.

**Always-on skip:** `[Dev] SkipCutscenes=1` (also a checkbox) skips `aEvent` / `aArea_OP_*` cutscenes all the time, not only on the way in.

| Key | Default | |
|---|---|---|
| `[Dev] QuickStart` | 0 | 1 = every launch |
| `[Dev] QuickStartOnce` | 0 | next launch only (set by the overlay's restart) |
| `[Dev] SkipCutscenes` | 0 | skip cutscenes always |
| `[Dev] QuickStartKeys` | job 05's proven script | `@scene` waits for a scene (30 s limit); `KEY seconds` taps a key, then waits; `WAIT seconds` |

Default script, the same keys and timings as `work\scratch\runclear.ps1`, which job 05's test runs used:

`@aTitle, WAIT 4, RETURN 4.5, BACK 3.5, RETURN 3.5, RETURN 3, RETURN 4.5, RETURN 4, RETURN 3.5, UP 2.5, RETURN 2`

## How (option B, scene-guarded)

**Where the keys go:**
- The keys go into the game's own DirectInput keyboard read. The overlay's `GetDeviceState` hook calls `QuickStartKeyboard` for the keyboard device.
- The game polls the keyboard once per frame (`sKeyboard::vfunc_06` `0x00693EA0` → `0x00693D10`, DIK → VK bitmap). `sPlanetPad` (`0x00860860`) maps that into the menus' virtual pad. Each key is held for 0.12 s.
- Nothing goes through window messages, so another focused window never gets these keys.
- While the game is in the background it doesn't read the keyboard, and the script clock pauses.

**Guards. It stops (logged as `quickstart: stopped: …`):**
- on any scene outside the menu path (allowed: aTitle, aGuide, aColorBar, aMainMenu, aCampaign, aCampaignLobby, aEvent, aArea_*). So it can never wander into PC SETTINGS, options, versus, or campaign search.
- if you press a key yourself (F-keys, Alt, Tab and Windows keys excepted)
- if no area is reached within 150 s
- It pauses while the overlay is open.

## Option A: findings (not built)

The scene state machines:
- `aTitle::vfunc_07` `0x008AF5A0` → `aGuide`, `aPcSetting`, …, chosen by uIdTitle's result at +0x194.
- `aGuide::vfunc_07` `0x008ABF50`:
  - save check → `aColorBar` (brightness) or `aMainMenu`
  - its states 9–11 are the invite-join path straight to `aCampaignLobby` / `aBattlePlayerLobby`
- `aMainMenu::vfunc_07` `0x008AD370`: result 0 → `aCampaign`.
- `aCampaign::vfunc_07` `0x0089C560`: 4/5 → `aCampaignLobby`, 0–3 → `aCampaignList`, 6 → split screen.
- `aCampaignLobby::vfunc_07` `0x0089CD80`: on start, `sPlanetArea::requestArea(g_sGameManager mEpisodeNo, mAreaNo)`, or back to `aCampaign`.
- `requestArea` `0x0083B7A0` raises `mCampaignProgressNo` (in memory) if the area is further than it, then switches scenes through `sPlanetArea` vtable +0x24 (`0x0083C6D0`).

The actual session set-up isn't in these state machines: offline network mode, game mode, rule, episode/chapter, difficulty, AI partners. The Flash screens' ActionScript callbacks do it (`uIdCampaign` / `uIdCampaignLobby` vfunc_39 `0x00EB32E0` / `0x00EBB080`). Calling requestArea from the title would skip that set-up, and nothing I could test confirms what's missing. So the menu-key route is the dependable one for now. The direct route needs those two callbacks decompiled and one test run (estimate 2–4 h).

Cutscene skip, direct: `aEvent::vfunc_07` `0x008AA240` dispatches 70 per-event functions on `g_sGameManager +0x264`. There's no single skip flag there, so the skip stays on keys.

## Saves

- The path is the game's own "no save" choice (BACK at the save prompt). Nothing is written to Chris's save.
- `requestArea`'s progress update only changes memory.
- The restart button writes only `LPC.ini` keys (`[Dev] QuickStartOnce`, `[LP1Test] Redirect`).
- **If Chris ever creates a real LP2 save, the title prompts change.** The script may then go off-path, and the scene guard stops it; adjust `QuickStartKeys`. The prompt it might meet then (load / overwrite) is in aGuide, which the guard allows. So check the first run after making a save.

## Pace

| | Estimate | Actual |
|---|---|---|
| Find the start path (option A) | 1.5 h | ~0.6 h |
| Build option B, stage picker, notes | 1.5 h | ~0.7 h |
