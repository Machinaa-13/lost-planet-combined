// Background game copies (dev\bgcopy.cpp, Gate 2026-11-06): a copy whose window is not in front reads no keyboard,
// mouse or pad, never moves / clips / hides the cursor, and never takes the focus by itself.
// LPC.ini [Dev] BackgroundInput=0 (input gate) and NoActivate=1 (focus guard); both default to today's behaviour
// (1 / 0), so Chris's game\LP2 is unchanged. make_game_copy.ps1 / start_copy.ps1 set them in test copies.
// Notes: notes\door.md "Background copies: input and focus", notes\engine\input.md.
#pragma once
#include <windows.h>

void BgCopyInstall();   // main.cpp, right after WindowInstall (chains its import hooks)
void BgCopyFrame();     // overlay.cpp Present hook, every frame (XInput hooks, foreground tracking)

bool BgCopyFront();     // the foreground window belongs to this process
bool BgInputGated();    // [Dev] BackgroundInput=0 and not in front: real input is being dropped
// Report 2026-11-29: the bug report's note box (ui\ui_bugnote.cpp). While swallowing, GetAsyncKeyState / GetKeyState /
// GetKeyboardState read every key as up for the whole process; the box reads the real ones with these (0 while gated).
void BgCopySwallowKeys(bool on);
SHORT BgCopyKeyRaw(int vk);       // GetAsyncKeyState, unswallowed
SHORT BgCopyKeyStateRaw(int vk);  // GetKeyState, unswallowed (Caps Lock toggle bit)

// called by the existing input hooks right after the real read; they zero / drop the data while gated.
// kind: 1 mouse, 2 keyboard, 0 other DirectInput device
void BgCopyDeviceState(int kind, DWORD size, void* data);     // overlay.cpp hkGetDeviceState
void BgCopyDeviceData(int kind, DWORD* count);                // overlay.cpp hkGetDeviceData
void BgCopyPadState(DWORD idx, DWORD* packet, void* gamepad, DWORD size);  // ui_input.cpp hkXInputGetState

// Smooth 2026-11-06: while Chris's own game (game\LP2, the un-renamed "sPlanetMain" mutex) runs, a copy (NoActivate=1)
// caps itself to [Dev] YieldFps (default 60, 0 = off), uncapped door time included (door\clock.cpp applies it)
int BgCopyYieldFps();   // 0 = no cap now
bool BgCopyDoorGet(const char* name, double* v);  // door\fields.cpp: input.* fields
bool BgCopyDoorSet(const char* name, double v);   // input.selfTest 1
