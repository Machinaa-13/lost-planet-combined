// The dev door: a local-only control line into the running game (named pipe \\.\pipe\lpc-door-<instance>,
// instance = the game folder's name: LP2, LP2c, ...). Off unless LPC.ini [Dev] Door=1; compiled out with /DLPC_NO_DOOR
// (the shell build friends get). Client: work\door\door.py. Protocol, commands and safety rules: notes\door.md.
//
// Every change goes through one gatekeeper queue and is applied on the game thread at the safe point (start of the
// sPlanetArea update, the same place Warp runs), one at a time; each change is logged with its old value
// (game\<instance>\door-log.csv) and can be undone; agents claim areas; errors right after a change roll it back.
#pragma once
#include "../lpc.h"
#include <string>

bool DoorEnabled();                  // [Dev] Door=1 and not compiled out
void DoorInstall();                  // main.cpp Init(), last
const char* DoorInstance();          // "LP2c"

// ---- calls from the rest of the DLL (all cheap when the door is off)
void DoorSafePoint();                // game thread, start of the sPlanetArea update (dev\warp.cpp hkAreaMove)
void DoorNotePresent();              // render thread, every Present (shot.cpp ShotPresent)
void DoorNoteLog(const char* line);  // log.cpp: every log line (ERROR / MISMATCH / exception lines count as errors)
void DoorNoteError(const char* source, const char* what);  // an error some guard or check detected
std::string DoorCrashSummary();      // crash.cpp: the last changes and the agents, for the crash report
// Queue a text command ("warp lp1 104") without waiting for it: LPC.warp goes through here.
bool DoorSubmitText(const std::string& line, const std::string& agent, std::string* why);
