// Developer cheats (dev\cheats.cpp): god mode, infinite T-ENG. For the F11 overlay and the door.
#pragma once

void CheatsInstall();                    // after DevInstall; does nothing unless [Dev] Enabled=1
void CheatsFrame(void* ctrlCamera);      // camera update (rebuild.cpp), main thread
bool CheatsAvailable();                  // installed (dev tools on)
bool CheatSet(const char* name, bool on);  // "god", "energy"; false = unknown name or not installed
bool CheatGet(const char* name);
