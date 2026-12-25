// LpcLock (Squad7, team/locks 2026-12-24): the lock for our own tables that LP2's worker threads touch.
//
// LP2 runs its unit update (think, move, weapons, shells, motions, effect and SE requests, foot contacts, spawns from
// cObjSetControl) on 7-9 job threads at once (sMain::parallelFor), so any hook there can run on two threads at the
// same moment, for two different units. Measured with [Dev] HookThreads=1 (hooks.cpp): 171 of 226 hooks that ran in a
// five-scenario tour were called off the game thread. Game thread only: frame timer, area / scene changes, Havok step
// and contacts (shell hits), sound update, Present, mission frame (Lp1StageHook), door. Details: notes\engine\mt-core.md
// "Which of our hooks run on several threads".
//
//   LpcLock g_tabLock;                          // one per table (or per small group of tables), next to it
//   { LpcHold h(g_tabLock); g_tab.push_back(x); }   // short: find / insert / erase / copy out
//
// Rules: hold it only for our own data (std::map / vector / fixed arrays / strings and a "first one loads" flag);
// never call into LP2 while holding it (an LP2 lock held by another worker that is waiting for ours = a hang with no
// LP2 lock in the report, notes\engine\sound.md "SE hooks run on LP2's worker threads"); copy what you need out, let
// go, then call LP2. Not recursive: a function that takes it must not be called from inside the same lock.
// Counters: InterlockedIncrement or std::atomic, no lock. A pointer into a vector is only good while you hold the lock.
#pragma once
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

struct LpcLock {
    SRWLOCK l = SRWLOCK_INIT;
    void lock() { AcquireSRWLockExclusive(&l); }
    void unlock() { ReleaseSRWLockExclusive(&l); }
};
struct LpcHold {   // exclusive for this scope
    explicit LpcHold(LpcLock& k) : k_(k) { k_.lock(); }
    ~LpcHold() { k_.unlock(); }
    LpcHold(const LpcHold&) = delete;
    LpcHold& operator=(const LpcHold&) = delete;
private:
    LpcLock& k_;
};
