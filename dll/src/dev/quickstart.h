// Quick start (developer tool): boot straight into a playable area with no menu pressing.
// LPC.ini [Dev] QuickStart=1 (every launch), QuickStartOnce=1 (next launch only; the overlay sets it when it
// restarts into a stage), SkipCutscenes=1 (skip aEvent / aArea_OP_* cutscenes all the time, not only on the way in),
// QuickStartKeys=<script> (the menu path, see quickstart.cpp). Findings: notes\quick-start.md.
#pragma once
#include <windows.h>

void QuickStartInstall();                         // main.cpp Init(), after IntroInstall()
void QuickStartKeyboard(BYTE* keys, DWORD size);  // overlay.cpp hkGetDeviceState, keyboard device, every frame
void QuickStartPanel();                           // overlay.cpp Panel(): the "Quick start" section (ImGui)
bool QuickStartActive();
