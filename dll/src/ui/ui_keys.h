// Settings > KEYBINDS (Keys, 2026-11-02). Notes: notes\new-ui.md "Settings pages and keybinds", notes\engine\input.md
// "How LP2 stores and saves key bindings".
//
// Wiring (each call site is marked "Keys" there):
//   ui_setpages.cpp  the KEYBINDS page draws these rows
//   dev\warp.cpp     KeysGameThread() in hkAreaMove (game thread, the door's safe point)
//   door\fields.cpp  keys.* fields (tests: start a rebind, "next key pressed = X", read LP2's map back)
//   ui_hud.cpp       KeysIconFrameName: LP2's key icon frame -> key text for the HUD prompts
#pragma once
#include <string>

namespace ui {
struct InputFrame;
struct SetRowView;

// key ids shared by LP2's actions and ours: 1..255 = Windows virtual-key code (mouse buttons: 1 left, 2 right,
// 4 middle, 5 / 6 = Mouse 4 / 5), 0x100 wheel up, 0x101 wheel down, 0 = not bound
enum : int { kKeyWheelUp = 0x100, kKeyWheelDown = 0x101 };
std::string KeyDisplayName(int key);     // "W", "L-SHIFT", "SPACE", "LMB", "WHEEL UP", "-" ...
const char* KeysIconFrameName(int frame);  // LP2's keyboard icon frame (sPlanetFlash icon table +0xC) -> key text, "" unknown

// the KEYBINDS page (rows, Enter = rebind, Backspace in a rebind = unbind)
int KeysRowCount();
void KeysRowView(int i, SetRowView* v);
void KeysAccept(int i);                  // Enter / click on a row
bool KeysCapturing();                    // waiting for the new key: the page owns every key and button
void KeysCaptureFrame(const InputFrame& in);  // UI thread, every frame while capturing
void KeysPageOpened();                   // re-read our actions' keys (LPC.ini) when the page shows
std::string KeysStatus();                // last result ("Swapped with ...", "Saved", ...) for the help panel; "" none

void KeysGameThread();                   // dev\warp.cpp hkAreaMove: applies LP2 key changes, requests the save

// door (fields.cpp)
bool KeysDoorGet(const char* what, double* v);
bool KeysDoorSet(const char* what, double v);
}  // namespace ui
