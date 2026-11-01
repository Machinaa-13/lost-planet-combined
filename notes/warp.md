# Warp: load a level now (dev tool + API)

Date: 2026-11-01. Teammate: Warp. Code: `work\dll\src\dev\warp.h`, `warp.cpp`; small marked edits in `lp1_redirect.cpp`, `lp1_area_script.cpp`, `dev\quickstart.cpp/.h`, `overlay.cpp`, `main.cpp`, `lpc.h`.

**State:** works in game (2026-11-01, tests below). Installed in `game\LP2`.

## What Chris presses

- **F11** opens and closes the developer overlay (it was F1; Chris: "the whole dev menu to F11"). `LPC.ini [Dev] OverlayKey` = virtual-key code, default `0x7A` (F11). F1 is free now.
- In the overlay, section **Load a level** (under Quick start):
  - the level list: the LP2 prologue and the 37 LP1 stages from `stages.txt`, then the LP2 chapters
  - **Load now** loads it and closes the overlay
  - **Reload level** loads the last level again (or whatever is loaded now)
  - **Restart into it** is the old restart path (LP1 stages and the LP2 prologue only)
  - **Test tables** adds the raw `lpc\redirect_*.txt` tables to the list
  - The status line shows what's happening ("in … after 1.0 s").
- **In gameplay** (any campaign area, its cutscenes, the results screen, game over): the level loads directly, **1–2 s**, the same way the game restarts a chapter.
- **On the title screen:** the new LP1 table is switched in at once (no restart), then the quick-start menu macro plays the menus, **~45–50 s** to playable. For an LP2 chapter, one more direct load follows when the macro arrives.
- **Other menus** (main menu, lobby, options, versus): the button is greyed out, and the tooltip says why.
- **Nothing is written to the save.** Campaign progress is put back after each jump (log: `campaign progress put back 106 -> 78`), so loading 3-01 doesn't unlock chapters.
- `[LP1Test] Redirect` is rewritten to what's loaded, so a restart and the F12 screenshot names match. Loading an LP2 chapter clears it.

**Scripted loads** (for test scripts and other sessions, `[Dev] Enabled=1`): write one line to `game\LP2\LPC.warp`. The DLL runs it within 0.5 s and deletes the file.

| Command | Loads |
|---|---|
| `lp1 104` | LP1 stage s104 |
| `lp2 3 1` | `aArea_3_01` |
| `table redirect_x.txt` | any LP1 table |
| `reload` | the last level again |
| `direct 1 8` | experiment, see below |

## API (for the main menu, `src\ui`)

```cpp
#include "../dev/warp.h"
bool WarpToLp2(int episode, int chapter, std::string* why = nullptr);       // (2,1) = aArea_2_01; (1,8) = LP2 prologue, LP1 tables off
bool WarpToLp1(int stage, std::string* why = nullptr);                      // 104 = s104 (stage number from stages.txt)
bool WarpToLp1Table(const std::string& table, std::string* why = nullptr);  // "redirect_env_full_s104.txt" or "lpc\\..."
bool WarpTo(const WarpLevel& level, std::string* why = nullptr);
bool WarpReload(std::string* why = nullptr);
bool WarpCanStart(std::string* why = nullptr);
enum class WarpState { Idle, Menus, Loading, Done, Failed };
WarpState WarpStatus(std::string* text = nullptr);
void WarpCancel();
const std::vector<WarpLevel>& WarpLevels(bool withTests = false);
```

**How a call runs:**
- Any thread can call it. The call checks the scene, queues the request and returns. `false` + a reason means it can't start now.
- The game thread runs the request at the start of the next `sPlanetArea` update (hook on `0x0083C610`, `__thiscall`, no args, plain `ret`).
- Progress comes through `WarpStatus`: Menus (the macro is driving LP2's menus), Loading, then Done. Done means the old area has exited and the new one is on top of the scene stack, finished loading.

**Difficulty:** a direct load keeps the session's difficulty. The title path uses the lobby default (no difficulty parameter yet).

## The list

1. `nativePC\lpc\stages.txt` rows, in campaign order: "LP2 - Prologue (no LP1 content)" and the 37 LP1 stages. Only rows whose table exists are listed.
2. LP2 chapters from the area table in memory, episodes 1–6, without the PROLOGUE/EPILOGUE cutscene entries, e.g. "LP2 - Episode 2, part 1 - aArea_2_01". Ten entries that the area-table export marks as cutscene-only get "(cutscene)". The list has 110 levels in total.
3. With "Test tables": every other `lpc\redirect_*.txt`.

## How the game changes areas (Ghidra, private copy `ghidra-copies\warp`, read-only)

**`sPlanetArea::requestArea(ep, ch)` `0x0083B7A0`** (`__thiscall`, `ret 8`):
- finds (ep, ch) in the area table
- raises `mCampaignProgressNo` when the area is further (setter `0x007DDEB0`, plus the copy in the `sNetRuleMediator` lobby record)
- calls vtable +0x24 = `sPlanetArea::vfunc_09` `0x0083C6D0` with the area's MtDTI (fallback `aArea_1_01`)
- special case 1-14: sets two `sGameManager` flags and calls `0x008110F0(0)`

**`0x0083C6D0`:**
- does nothing while `aReset` / `aError` is in the stack
- `sArea::vfunc_09` `0x004A2230` only stores the DTI at `+0x3828`
- sets `mEpisodeNo` / `mAreaNo` from the class name (`0x007E1EA0`; the previous values go to +0x258 / +0x259), the current area index `+0xFC`, and progress again
- clears `g_sPlanetUnit +0x128EA8`
- Nothing is torn down yet.

**The switch** happens at the end of the next `sArea::vfunc_06` `0x004A1F10` (per frame), once the top area has finished loading (`cArea +0x20`):
- `0x004A20A0` compares the requested DTI's scene chain with the stack (`mpArea[8]` at +0x382C, `mAreaPt` at +0x3824).
- It exits the non-matching top entries (vtable +0x20 = `aAreaEpisodeBase::vfunc_08` `0x0087C340` for campaign areas) and deletes them.
- Then it creates the new ones (`DTI->newInstance`).

**The same area again reloads it.** When the whole chain matches, `0x004A20A0` still rebuilds the top entry. This is the game's own restart: `aAreaEpisodeBase::vfunc_07` `0x0087BB52` calls `requestArea(mEpisodeNo, mAreaNo)`. So 1-08 → 1-08 needs no detour (tested: "area exit" logged, Havok floor removed, new instance).

**Next chapter:** `aCampaignResult::vfunc_07` `0x0089FF30` state 2 calls `requestArea(mEpisodeNo, +0x25B)`:
- other targets: `(ep+1, 0)` at an episode end, `(1, 8)` after the opening (episode 9), `(10, 1)` after 6-99
- Before that it calls `g_sPlanetNetwork` vtable +0x20 when `0x0085D560` says so (split-screen/network check), and clears `+0x113439`.
- Tutorials call `requestArea` straight from an area (`aArea_TUTOREAL_01::vfunc_13`).

**Area exit `0x0087C340`:**
- clears the gameplay flags in `sMain`
- releases area sounds, Flash, collision, AreaHit, AreaSet, ScrEditData, `sPlanetScene` (vtable +0x3C), effects, SceneBox2 and barriers
- releases **all Havok slots** (`0x0084B8E0(-1)`; our sibling-body fix runs there)
- releases the area's 8 resource slots

**So a load from gameplay makes the same call the game makes for restart and next chapter.** The players and AI partners are rebuilt by the new area. An LP2 chapter even brings that episode's squad (Ep2 and Ep3 characters seen), because the area sets them up.

## LP1 stages: runtime table switch

**`Lp1SetTable("lpc\\a.txt;...")`** (`lp1_redirect.cpp`):
- loads the new tables into a fresh map, then swaps it in under an SRW lock
- the `getResource` hook takes the lock shared only for the lookup and copies the target, so the game's own `getResource` (which re-enters for dependencies) runs without the lock
- `""` = no tables
- `RedirectScene` scoping is unchanged (aArea_1_08)
- the hook is now always installed; it returns at once when nothing is active

**`[LP1Test] ExtraRedirect=<tables; …>`** (asked by main for Thermal's `lpc\redirect_lp1_objmasks.txt`, set in `game\LP2\LPC.ini`):
- appended after every LP1 table set, at start-up and on every runtime switch
- never loaded on its own: with no stage table (plain LP2), there are no extras
- stage lines come first, so the stage wins on a shared key
- logged as `lp1: N resource redirects from … (extra)` at start-up and `lp1: extra table … (+15 keys)` on a switch

**Area script** (`lp1_area_script.cpp`, mode 1, default):
- The hook is always installed and decides **once per area instance**: again only after an area has exited (`AreaExitCount()`, counted by Warp's hook on `0x0087C340`).
- The first try (checked every frame) failed in game: when loading the plain LP2 prologue from an LP1 stage, the *old* 1-08 instance ran one more frame with its script back on. It started its opening event, which replaced the pending reload, so the LP1 stage stayed.
- Warp also re-requests (up to 3×) if no area exit follows a request made inside a campaign area.
- Mode 2 (timer patch) still decides once at start-up.

**Why nothing stale survives:**
- Redirected resources are cached under their LP1 path, so the next stage's requests can't hit the previous stage's files. The exception is when both stages use the same LP1 file, and then it's the same content.
- The old 1-08 exits and is deleted before the new one is created, and its exit releases what the area holds. A resource at 0 references is unregistered and deleted (`0x0049E4A0`).
- The new instance requests everything again through the hook.
- Seen in game: s104 → s112 → (restart) s211 → reload → prologue → s104, each one correct.

## Test (2026-11-01, game window captures in `work\scratch\warp\t*.png`)

| From | To | Time | Result |
|---|---|---|---|
| title | s104 (macro) | ~47 s | playable, partners on foot |
| s104 | s112 | 1.0 s | ice caves |
| title | aArea_2_01 (macro + hop) | ~47 s | Ep2 chapter with the Ep2 squad |
| 2-01 | s211 | 1.3 s | snowfield, extras loaded |
| s211 | s211 (reload) | 0.9 s | |
| s211 | LP2 prologue | 3.4 s | vanilla 1-08 (after the fix; before it, s211 stayed) |
| prologue | s104 → reload | 1.2 / 1.0 s | moves and turns normally |
| s104 | aArea_3_01 | 1.7 s | Ep3 desert, objective text, controllable |
| overlay | "Reload level" (real mouse click) | 1.0 s | overlay closes, level reloads |

**Experiment: `direct 1 8` on the title screen** (`requestArea` with no menus): s104 was on screen in 2 s with partners and HUD, but **the player had no control** (no camera, no movement). The title's START / lobby set-up (pad and player assignment, session) is missing. So the title path stays on the macro. Making it direct needs that set-up found (`notes\quick-start.md` option A: `uIdCampaign` / `uIdCampaignLobby` callbacks).

## Edits outside warp.*

| File | Change |
|---|---|
| `lp1_redirect.cpp` | `Lp1SetTable`, `Lp1CurrentTable`, `ExtraRedirect`; SRW lock around the map; hook always installed |
| `lp1_area_script.cpp` | mode 1 hook always installed, decides per area instance |
| `dev\quickstart.cpp/.h` | the stage picker block moved to `WarpPanel()`; `QuickStartRestartInto()`, `QuickStartFinished()` |
| `overlay.cpp` | toggle key F1 → `[Dev] OverlayKey` (F11); `OverlaySetOpen()` |
| `main.cpp`, `lpc.h` | `WarpInstall()`; declarations (`Lp1SetTable`, `Lp1CurrentTable`, `AreaExitCount`, `OverlaySetOpen`) |

## Limits / open

- **Co-op:** a host load is a plain `requestArea`; it skips aCampaignResult's network step. It's meant for solo/offline dev use until the Steam session work checks it.
- **Other menus:** loading from menus other than the title isn't supported. From the title it's the macro (~45 s) until the menus' session set-up is understood.
- **Cross-episode loads** keep the current session (difficulty, loadout). The area sets up the episode's characters.
- **Object masks:** the objmask textures are first requested during aLogo (outside `RedirectScene`). Thermal should check that 1-08 requests them again.

## Fix 2026-11-01: multi-table stages

`stages.txt` rows can now carry several tables. Whiteout adds each stage's LP1 sound table, e.g. `lpc\redirect_env_full_s104.txt;lpc\redirect_sound_s104.txt`.

**The bug:** the list builder kept only the last file of the column. So Load now, Reload and the `[LP1Test] Redirect` write-back used the sound table alone, and the scenery was dropped.

**The fix (`warp.cpp`):**
- A level's `table` is now the whole set, in order: every file must exist, or the row is skipped and logged.
- That full set goes to `Lp1SetTable`, which already loaded every `;` entry, and to the ini.
- Table sets are compared by their file-name list (`SameTables`): for preselecting the current level, skipping a needless switch, and in `WarpToLp1Table`.
- `WarpToLp1Table` takes a whole set (e.g. `Lp1CurrentTable()`), or a single file that is part of a set.
- `ExtraRedirect` stays separate: `lp1_redirect.cpp` appends it, and it is never written to `Redirect`.

Built, not yet run in game.
