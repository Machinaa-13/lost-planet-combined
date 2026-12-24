// LP1 doors (Hatch, 2026-11-02): LP1-only door classes (uOm83xx) for the LP1 mission runtime, plus the flag mirror for
// LP2's own copy of LP1's door (uOm8317). Notes: notes\lp1-missions.md "LP1 doors (Hatch, 2026-11-02)".
//
// Data: lpc\<stage>\doors.txt from work\lp1-port\lp1_doors.py (door lines: kind, LP1 record, model, pos, angle, box;
// mirror lines: LP1 flag bits LP2's uOm8317 reads from LP2's own flag words).
// Each door is our own uScr (LP2's scenery unit, sPlanetUnit move line 35) showing the converted LP1 model, baked at
// the LP1 record's position / angle. While a door is closed the runtime keeps you (and the AI partners) out of its
// box; "open" = hidden and no collision (a scenery uScr can't be moved, so no opening motion).
// Kinds (LP1 behaviour):
//   flag    s111 uOm8300 (the hive's ENTRANCE): opens when mission [5] 0x2000000 (KIND 13 NO 6) is set; setonload:
//           LP1's uAk40 sets it in its set-up (slot 52 0x0079E9D0) when the stage's units are created, so we set it
//           at stage load and the door is open when you arrive. Never closes.
//   vsgate  s223 uOm8318 mode 1: when your controlled unit is a VS it triggers (LP1's flow advance 0x0065EB50 there
//           only preloads d22x02: the mission goes on), 1.5 s later it opens (LP1: rises 5 m), then mission [5]
//           0x800000 (KIND 13 NO 8). Mission 0 ends later, at Green Eye's cmd 0x10 (lp1_ak10.cpp; End0 2026-11-08).
//           [LP1Test] VsGateClear=1 = the old clear at boarding (Hatch's reading; tables with clear=1).
//   lift / sink / near: uOm8318 modes 0 / 2 and uOm8300's proximity door (other stages; not used in Missions 0/1).
// Switches: LPC.ini [LP1Test] Doors=1 (default; 0 = none drawn, no push), DoorMirror=1 (uOm8317 flag mirror),
// DoorPush=1 (the closed-door push-out), DoorLit=1 (Doors1 2026-12-23: doors with a lit= model are drawn as lit units on
// line 26 that move by their position; 0 = the grey uScr stand-ins and flipbooks).
// Hook: registered as an Lp1StageHook from Lp1DoorsInstall (called from Lp1MissionInstall).
#pragma once
#include <string>

namespace door { struct Json; }

void Lp1DoorsInstall();                                    // src\lp1\mission.cpp Lp1MissionInstall()
// Doors 2026-11-25 (s223-OB11): uOm8317 update hook (lp1_doorsfx.cpp): true = skip this update; after an area exit the
// doors wait until the flag mirror has synced LP2's words ([LP1Test] DoorHold=1).
bool Lp1DoorsHoldUpdate();
door::Json Lp1DoorsJson();                               // door "mission doors" (any thread)
// door "mission door <n> open|close|auto|fire" (game thread, at the safe point). open/close force the state until
// "auto"; fire = what LP1's trigger does (flag: sets the flag; vsgate: as if you boarded a VS).
bool Lp1DoorCommandNow(int n, const std::string& what, std::string* result, std::string* why);
bool Lp1DoorIsOpen(int n);
// door "mission board" (test): ask LP2 to put you into the nearest VS the way its AI boards partners
bool Lp1DoorBoardNow(std::string* result, std::string* why);                                 // current state of door n of the loaded stage
std::string Lp1DoorStatesText();                  // CoopSync 2026-12-23: "n:0|1,..." (the host's doors for its guests)
int Lp1DoorFollowHost(const std::string& states);  // CoopSync 2026-12-23: a guest opens what the host opened; returns how many
