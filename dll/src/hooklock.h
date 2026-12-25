// Starthang 2026-12-24: MinHook calls that suspend threads (Freeze) hold the hook / suspend lock (hooks.cpp; lpc.h has
// the suspender side). Use these instead of MH_EnableHook / MH_DisableHook / MH_RemoveHook / MH_ApplyQueued.
#pragma once
#include <windows.h>
#include "MinHook.h"

void LpcHookLock();     // waits: only MinHook calls (they never wait for a suspender)
void LpcHookUnlock();
long LpcSuspendSkips();     // suspends skipped because the lock was busy
DWORD LpcHookLockOwner();   // thread holding it now (0 = free): the hang report names it

inline MH_STATUS LpcMhEnable(LPVOID t) { LpcHookLock(); MH_STATUS s = MH_EnableHook(t); LpcHookUnlock(); return s; }
inline MH_STATUS LpcMhDisable(LPVOID t) { LpcHookLock(); MH_STATUS s = MH_DisableHook(t); LpcHookUnlock(); return s; }
inline MH_STATUS LpcMhRemove(LPVOID t) { LpcHookLock(); MH_STATUS s = MH_RemoveHook(t); LpcHookUnlock(); return s; }
inline MH_STATUS LpcMhApplyQueued() { LpcHookLock(); MH_STATUS s = MH_ApplyQueued(); LpcHookUnlock(); return s; }
