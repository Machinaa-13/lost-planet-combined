// Developer cheats (dev\cheats.cpp): god mode, infinite T-ENG, notarget (Ghost 2026-11-06). For the F11 overlay and the door.
#pragma once

void CheatsInstall();                    // after DevInstall; does nothing unless [Dev] Enabled=1
void CheatsFrame(void* ctrlCamera);      // camera update (rebuild.cpp), main thread
bool CheatsAvailable();                  // installed (dev tools on)
bool CheatSet(const char* name, bool on);  // "god", "energy", "notarget"; false = unknown name or not installed
bool CheatGet(const char* name);
// Map111 2026-12-02: this thread's next searches see you even under notarget (lp1_boss.cpp: LP1's one boss drop)
void CheatNoTargetBypass(bool on);
long CheatNoTargetHits(int which);    // Ghost 2026-11-06: notarget filter count: 0 searches, 1 target answers, 3 stale targets cleared, 2 all
