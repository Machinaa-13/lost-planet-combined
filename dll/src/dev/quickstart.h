// Quick start (developer tool): boot straight into a playable area with no menu pressing.
// LPC.ini [Dev] QuickStart=1 (every launch), QuickStartOnce=1 (next launch only; the overlay sets it when it
// restarts into a stage), SkipCutscenes=1 (skip aEvent / aArea_OP_* cutscenes all the time, not only on the way in),
// QuickStartKeys=<script> (the menu path, see quickstart.cpp). Findings: notes\quick-start.md.
#pragma once
#include <windows.h>
#include <string>

void QuickStartInstall();                         // main.cpp Init(), after IntroInstall()
void QuickStartKeyboard(BYTE* keys, DWORD size);  // overlay.cpp hkGetDeviceState, keyboard device, every frame
void QuickStartPanel();                           // overlay.cpp Panel(): the "Quick start" section (ImGui)
bool QuickStartActive();
// LPC UI (src\ui): our main menu's Campaign start uses the macro until a direct load exists
void QuickStartRequest(bool start);                    // start (from the title screen) or stop, like the overlay buttons
void QuickStartDoorInstall();   // main.cpp, after DoorInstall()
bool QuickStartKeys(const std::string& script, std::string* why);   // Turbo3 2026-12-24: door "warp keys": press keys in LP2's own menus (tests)
void QuickStartStatusText(char* out, size_t size);     // the status line the overlay shows
// Warp (dev\warp.cpp): the shared stage picker restarts through this; the warp follows the macro to its end
void QuickStartRestartInto(const wchar_t* redirect);   // write [LP1Test] Redirect (if given), QuickStartOnce=1, restart
bool QuickStartFinished();                             // the macro reached a playable area (phase Done)
