# Developer overlay (2026-10-31)

Our first UI layer: a Dear ImGui panel drawn by our DLL on top of LP2, in `IDXGISwapChain::Present`. Code: `work\dll\src\overlay.cpp`. Library: Dear ImGui v1.91.9 (MIT), in `work\dll\third_party\imgui` (core plus the DX11 backend).

**Use:** **F11** opens and closes it (F1 until 2026-11-01; key: `[Dev] OverlayKey`, a virtual-key code, default `0x7A`; `LPC.ini [Dev] Overlay=1`, default on; needs `[Dev] Enabled=1` for the movement tools). While it's open, the game gets no keyboard or mouse input, and the mouse moves the overlay's own cursor.

| Section | What |
|---|---|
| Info | fps, current scene (class name), player position (x, y, z; "not in gameplay" in menus and cutscenes) |
| Movement | Fly toggle (same as F5), speed ×1/×2/×4/×8 (same as F6) |
| Camera | FOV slider (live; 0 = game default), "Save FOV to LPC.ini" |
| Players and partners | every `sGameManager mpPlayer[16]` entry: slot, class, position, distance to you |
| Campaign | furthest chapter reached; **Unlock all chapters** button (2026-10-31) |
| Quick start → Load a level (2026-11-01) | LP1 stages and LP2 chapters: **Load now** (1–2 s from gameplay, macro from the title), **Reload level**, Restart into it (`notes\warp.md`) |
| LP1 test table | Picks any `nativePC\lpc\redirect_*.txt`, or off; written to `LPC.ini [LP1Test] Redirect`; applies on restart (collapsed "Advanced" section) |

**How it works:**
- **Drawing:** Present is hooked once the game's swap chain exists (`window.cpp` → `OverlayAttach`). Each frame the overlay makes a render-target view of the back buffer, draws ImGui, and restores the game's render targets. No state is kept across ResizeBuffers.
- **Input:** LP2 reads mouse and keyboard through DirectInput 8, and we are its `dinput8.dll` proxy.
  - `IDirectInput8::CreateDevice` is hooked to learn which device is the mouse and which the keyboard.
  - `GetDeviceState` / `GetDeviceData` are hooked on the device vtables. While the overlay is open, mouse deltas, wheel and buttons go to the overlay, and the game receives empty state and no events.
  - Win32 window-message input isn't used: Present may run on another thread than the window, and ImGui is single-threaded.
- **Style:** dark steel panels with thermal-energy orange accents; UI scale = screen height / 1080 (1.33 at 5120×1440).

**Verified (2026-10-31):**
- hooks installed (Present, CreateDevice, GetDeviceState, GetDeviceData)
- renders over menus and cutscenes at 122 fps
- the cursor moves and clicks register (speed radio)

**This is the foundation for our own menus** (`menu-direction.md`): drawing our own UI over LP2's renderer and taking the game's input both work.


## Campaign unlocks (2026-10-31)

- **What decides which chapters you can pick:** `sGameManager::mCampaignProgressNo` (+0xF4) = the furthest area table index reached. Every chapter up to it is selectable. Chris's save: 78 = `aArea_1_08` (the prologue).
- **Where it's set:** `sPlanetArea::requestArea` (0x0083B7A0) raises it through the setter 0x007DDEB0 when a chapter starts, and copies it to the player's lobby record (`sNetRuleMediator` g 0x01852850, u16 at +0x1A8 + slot × 0x7C; slot from 0x008029C0 on g 0x01852144). `sPlanetArea::vfunc_09` (0x0083C6D0) restores it when the save loads. `+0xFC` is the current area index (setter 0x007DDF00).
- **The button** writes 161 (`aArea_6_05`, the last campaign entry before the Episode 6 epilogue) through the same setter and into the lobby record. It's in memory only, but the game writes it into the save at its next save, so the unlock sticks. Backup taken first: `D:\Lost Planet Combined\save-backups\Lostplanet2Save-2026-10-31-before-unlock`.
- **Save file:** `Documents\CAPCOM\LOST PLANET 2\Player1\Lostplanet2.Lostplanet2Save-capcom`, 0x20-byte header (hash, version 2, 0x1000), then 0x5000 bytes XORed with 0x73. In memory the decoded body sits at `sSaveLoadManager` (g 0x01852CD4) +0x5024; the save/load state machines use +0x24 (0x5000 bytes). We don't write the file.
- Not yet tested in game (Chris was playing when it was built).

## Screenshot key (2026-11-01)

**F12** (`[Dev] ShotKey`, a virtual-key code) saves the game frame at full resolution, without the overlay, to `game\LP2\shots\<date-time>_<stage>_<scene>.png`. It also logs `shot: ... | stage | scene | position` to `LPC.log`, so "look at my last screenshot" is enough. Code: `work\dll\src\shot.cpp`. The PNG is written with WIC on a worker thread.

## Chris's wishlist for the dev tools (2026-11-01, "not now")

- god mode (no damage)
- infinite thermal energy
- all weapons
- spawning Vital Suits and enemies

## F11 and level loading (2026-11-01, Warp)

- Chris: the whole dev menu on **F11**. The toggle is `[Dev] OverlayKey` (default `0x7A`). F1 is free; F5 fly, F6 speed and F12 screenshot are unchanged.
- Quick start → **Load a level** loads any LP1 stage or LP2 chapter without a restart. **Load now** closes the overlay. Details, the API for the new main menu and the test runs are in `notes\warp.md`.
