// Lost Planet Combined front-end UI (phase 1: main menu over LP2's title scene). Notes: notes\new-ui.md.
// Drawn by our DLL with Dear ImGui draw lists in the overlay's IDXGISwapChain::Present hook; LP2's Flash screens are
// hidden underneath while ours are up. LPC.ini [UI] NewMenus=1 (default) turns it on, 0 gives LP2's menus back.
//
// Entry points used by shared files (each call site is marked "LPC UI" there):
//   main.cpp     UiInstall()
//   overlay.cpp  UiAddFonts, UiVisible, UiDraw, UiCapturing, UiKeyboardState, UiMouseState, UiMouseEvent
#pragma once
#include <windows.h>
#include <string>  // Report 2026-11-29: BugNoteText

struct IDXGISwapChain;

void UiInstall();                       // main.cpp Init(), after QuickStartInstall(): reads [UI], installs hooks
bool UiEnabled();                       // [UI] NewMenus
void UiAddFonts(float screenH);         // overlay.cpp, right after the overlay's default font (before the atlas builds)
bool UiVisible();                       // overlay.cpp: our UI wants a frame even with the F1 overlay closed
void UiDraw(IDXGISwapChain* sc);        // overlay.cpp: inside the ImGui frame, before the developer panel

// Input (overlay.cpp's DirectInput hooks, game thread). Each returns true when the game must not see the input
// (the caller clears it). Not called while the F1 overlay is open: the overlay owns the input then.
// Corner notifications (Relay 2026-11-02; Chris: "no dialogs ever"), any thread, any scene: a small panel bottom right.
// Busy shows a spinner and stays until the next notice (or 30 s); Info / Done / Error fade after ~3 s.
// e.g. UiNotify("Saving...", UiNotifyKind::Busy) ... UiNotify("Saved", UiNotifyKind::Done)
enum class UiNotifyKind { Info, Busy, Done, Error };
void UiNotify(const char* text, UiNotifyKind kind = UiNotifyKind::Info);

// Menu music (Chorus 2026-11-02, ui_music.cpp; notes\menu-music.md): random LP1/LP2 menu themes at our title menu,
// LP2's own title BGM dropped. [Audio] MenuMusic. MusicInstall from UiInstall; MusicGameThread from dev\warp.cpp
// hkAreaMove (game thread, the door's safe point).
void MusicInstall();
void MusicGameThread();

bool UiCapturing();
bool UiKeyboardState(BYTE* keys, DWORD size);  // 256-byte DIK state
bool UiMouseState(void* state, DWORD size);    // DIMOUSESTATE / DIMOUSESTATE2
void UiMouseEvent(DWORD ofs, DWORD data);      // one buffered DIDEVICEOBJECTDATA (GetDeviceData), when capturing
void UiKeyEvent(DWORD dik, bool down);         // same for the keyboard
int EmoteGameKey();            // Tailor 2026-11-02: DIK of the emote-wheel key, hidden from the game (0 = none)
int EmoteGameMouseButton();    // ... or the mouse button index (3 / 4) when it is Mouse4 / Mouse5 (-1 = none)

// Vista 2026-11-02: HUD damage numbers. Called by dev\cheats.cpp's mLife setter hook (game thread) when a unit's life
// drops; does nothing unless [UI] NewHud=1 and DamageNumbers=1.
void UiHudLifeChanged(void* unit, float before, float after);
// Nameplates 2026-11-28: partner nameplates. UiHudGameThread from dev\warp.cpp hkAreaMove (game thread): line of
// sight rays; UiHudPlates(what) for the door's hud.* fields (ui_hud.cpp UiHudPlates lists them).
void UiHudGameThread();
int UiHudPlates(int what);
double UiPostArrow(int what);   // PostArrow 2026-12-23: door hud.postArrow* (0 alpha, 1 last taken LP1 number, 2 next, 3 distance m, 4 data loaded)
void UiHudRayTest();

// Report 2026-11-29: the bug report's one-line note box (ui_bugnote.cpp; the report itself: dev\bugreport.cpp).
// BugNoteShow opens it (false = no box possible: our UI is off or the F11 overlay is open); while it is up our UI
// captures input, the game gets none and every other key read sees nothing (bgcopy.cpp swallows them).
// Enter saves the line, Esc skips; BugReportNoteDone (dev\bugreport.h) gets the result. BugNoteDraw: overlay.cpp, after UiDraw.
bool BugNoteShow();
bool BugNoteVisible();                  // up, or its closing key still held
void BugNoteDraw();
bool BugNoteInject(const char* text, int action);  // door "report type|enter|esc": text appended / 1 Enter / 2 Esc
std::string BugNoteText();              // what is typed so far
int BugNoteState();                     // 0 closed, 1 open, 2 closing (waiting for the key to come up)

// Menus 2026-11-28: door menu.* (ui_menu.cpp): injected test input for our menus and their state
namespace ui {
bool MenuDoorGet(const char* what, double* v);
bool MenuDoorSet(const char* what, double v);
}
