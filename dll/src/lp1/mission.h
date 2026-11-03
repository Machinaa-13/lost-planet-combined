// LP1 mission runtime (Forge, 2026-11-02): LP1's own mission logic for LP1 stages played inside LP2.
// Notes: notes\lp1-missions.md ("Mission 1 build"), notes\engine\lp1.md "Mission logic".
//
// Data: lpc\<stage>\mission.json from work\lp1-port\lp1_mission.py (LP1 rAreaHitLayout trigger zones, rAreaSetLayout
// spawn zones, boss records, continue points, stage jumps, radio messages from LP1's MSG1 file).
// Switch: LPC.ini [LP1Test] Mission=1 (or door "mission on" + a warp). With it on, lp1_redirect.cpp puts
// lpc\redirect_mission_<stage>.txt in front of the stage's tables, which gives LP2's sAreaSet an inert layout, so the
// ObjSet groups only wake when OUR runtime says so (LP1's flag gates, despawn zones). Normal Warp tables are unchanged.
//
// What runs where:
//   Lp1MissionFrame   game thread, start of the sPlanetArea update (dev\warp.cpp hkAreaMove; the door's safe point):
//                     stage detection, zone checks against your character, actions, radio list, boss watch,
//                     death -> respawn at the last LP1 continue point, stage jumps (Warp + teleport), mission clear.
//   Lp1MissionDraw    Present (overlay.cpp): the radio subtitle line and the "Mission complete" panel.
//   door "mission ..." src\lp1\mission_door.cpp.
#pragma once
#include <string>
#include <vector>

void Lp1MissionInstall();                                   // main.cpp Init(): reads [LP1Test] Mission
void Lp1MissionFrame();                                     // dev\warp.cpp hkAreaMove (game thread)
std::string Lp1MissionPrefix(const std::string& tables);    // lp1_redirect.cpp: mission table to load first ("" = none)
bool Lp1MissionOverlayWanted();                             // overlay.cpp: something to draw with F11 closed
void Lp1MissionDraw();                                      // overlay.cpp: inside the ImGui frame
void Lp1MissionPanel();                                     // overlay.cpp: F11 developer panel section

// ---- for the door (mission_door.cpp). Json-returning reads are safe from any thread; *Now() calls run on the game
// thread (door jobs at the safe point).
namespace door { struct Json; }
door::Json Lp1MissionJson(const std::string& what);         // "status", "flags", "zones"
bool Lp1MissionOn();
bool Lp1MissionGauge();                                      // [Rules] BattleGauge (host rule; default 0 on LP1 stages)
void Lp1MissionSetGauge(bool on);
void Lp1MissionSetOn(bool on);
bool Lp1MissionFireNow(const std::string& zone, std::string* what, std::string* why);   // "h3" / "s5" (hit / set zone)
bool Lp1MissionFlagNow(int kind, int no, int ctrl, unsigned* oldWord, unsigned* newWord, std::string* why);
bool Lp1MissionWordNow(int kind, unsigned value, unsigned* oldWord, std::string* why);   // whole word
bool Lp1MissionReloadNow(std::string* what, std::string* why);   // re-read mission.json (flags kept)
bool Lp1MissionDieNow(std::string* why);                    // your character's life to 0 (test deaths)
bool Lp1MissionRestartNow(std::string* why);                // back to the last checkpoint (flag snapshot + warp)
bool Lp1MissionNextNow(std::string* why);                   // clear panel: on to the next mission's first stage
void Lp1MissionClosePanel();
bool Lp1MissionSayNow(int kind, int no, std::string* why);  // show a radio message (test)
bool Lp1MissionKillGroupNow(int group, bool hard, std::string* what, std::string* why);  // -1 = the bosses' groups (test)
int Lp1MissionBosses(void** units, const char** names, int max);  // Vista 2026-11-02: live LP1 bosses (HUD boss bar)
