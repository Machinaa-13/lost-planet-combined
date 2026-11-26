// LP2 lock guard (Hang, 2026-11-25). Notes: notes\engine\sound.md "Leaked sound locks", notes\door.md (locks.*).
//
// Our code calls LP2's sound / resource functions inside __try / __except (EXCEPTION_EXECUTE_HANDLER) so a bad
// pointer doesn't crash the game. But those functions hold LP2 critical sections while they run:
//   sSound queue lock   sSound + 0x3CEF0 (queueSe 0x0057D670, stream / stop queue 0x0057D740, sound update)
//   sSound system lock  sSound + 0x4     (sSound::vfunc_05 update, when multithreaded)
//   sResource lock      sResource + 0x4  (addRef 0x0049E450, release, getResource, the loader thread)
// An exception inside them (addRef DebugBreak()s on a refcount < 1, e.g. a stream request that was already freed)
// unwinds past their LeaveCriticalSection: the game thread keeps the lock, and the next job worker that queues a
// sound (uSoundSequenceSe -> queueSe) blocks on it while the game thread waits for the workers: a frozen game with
// no crash (game\LP2u 20261125-142844-hang: both locks owned by the game thread, recursion 1).
//
// Lp2LockSnap snap; __try { ... LP2 call ... } __except (Lp2LockFilter()) { Lp2LockHeal(snap, "what"); }
// Snap records how deep this thread owns each lock before the call; Heal leaves the ones the call left behind and
// logs it (door locks.healed / locks.faults).
#pragma once
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

struct Lp2LockSnap {
    LONG depth[3];
    Lp2LockSnap();   // records this thread's ownership depth of the three locks now
};
// Releases what this thread owns beyond the snap (after an exception in an LP2 call); returns how many it released.
int Lp2LockHeal(const Lp2LockSnap& snap, const char* what, DWORD code = 0);
// __except filter: counts the fault, keeps its code for the log line, always EXCEPTION_EXECUTE_HANDLER.
int Lp2LockFilter(DWORD code);
DWORD Lp2LockLastCode();
// One-step form for any __try around an LP2 call (Hang sweep, 2026-11-25):
//   Lp2LockSnap lp2snap; __try { ... } __except (Lp2LockFault(GetExceptionCode(), lp2snap, "file:line")) { ... }
// counts the fault, gives back the locks the call left held (in the filter, before the unwind) and returns
// EXCEPTION_EXECUTE_HANDLER.
int Lp2LockFault(DWORD code, const Lp2LockSnap& snap, const char* what);
// Our per-frame work (dev\warp.cpp hkAreaMove, before LP2's area update): releases what the game thread acquired
// since the snap and didn't give back (a leak from a path without its own guard). Returns how many.
int Lp2LockSettle(const Lp2LockSnap& snap, const char* where);
// Check between frames (game thread, outside any LP2 call): a lock the game thread still owns here was leaked by a
// path that isn't guarded (logged once per lock). Returns the number held.
int Lp2LockCheckIdle(const char* where);
bool Lp2LockDoorGet(const char* name, double* v);   // locks.healed / faults / heldIdle
// Any thread: "sSound queue +0x3CEF0 owner 43872 depth 1, ..." for the locks someone holds now (hang report).
void Lp2LockOwners(char* out, size_t n);
