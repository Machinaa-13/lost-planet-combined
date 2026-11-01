# Developer overlay (2026-10-31)

Our first UI layer: a Dear ImGui panel drawn by our DLL on top of LP2, in `IDXGISwapChain::Present`. Code: `work\dll\src\overlay.cpp`. Library: Dear ImGui v1.91.9 (MIT), in `work\dll\third_party\imgui` (core plus the DX11 backend).

**Use:** **F1** opens and closes it (`LPC.ini [Dev] Overlay=1`, default on; needs `[Dev] Enabled=1` for the movement tools). While it's open, the game gets no keyboard or mouse input, and the mouse moves the overlay's own cursor.

| Section | What |
|---|---|
| Info | fps, current scene (class name), player position (x, y, z; "not in gameplay" in menus and cutscenes) |
| Movement | Fly toggle (same as F5), speed ×1/×2/×4/×8 (same as F6) |
| Camera | FOV slider (live; 0 = game default), "Save FOV to LPC.ini" |
| LP1 test table | Picks any `nativePC\lpc\redirect_*.txt`, or off; written to `LPC.ini [LP1Test] Redirect`; applies on restart |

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
