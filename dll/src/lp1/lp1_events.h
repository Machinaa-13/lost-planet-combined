// LP1 real-time event interpreter + NPC think-script runner (Script, 2026-11-02).
// Notes: notes\lp1-missions.md "Mission scripting (Script, 2026-11-02)", notes\engine\lp1.md "Real-time events and
// NPC scripts". Data: lpc\lp1_events.json from work\lp1-port\lp1_events.py (LP1's own bytecode, decoded offline).
//
// Two LP1 script machines run here, on the game thread inside the mission runtime (src\lp1\mission.cpp hooks):
//   * uRealEventCtrl (LP1 0x006A9450): 4 contexts per controller, 34 commands. Started by AreaHit SUCCESS 0x8
//     (EVENT NO = kind << 8 | no; kind 1 is one-shot) and by cScr223's load (kind 0 no 8 on every s223 load).
//     Flag ops / tests / branches / waits / calls run exactly; demos (op 2, 0x1F) are skipped (no LP1 cut-scenes);
//     unit binds, think scripts, effects, shakes, sounds are logged; killGroup = Lp1MissionDelete; teleportPlayer moves
//     you; the player-in-VS test reads your character.
//   * cThinkScript (LP1 0x006CFBD0) for s223's squad: the leader uHm04 and the six uHm41 per half. Each squad record
//     runs its LP1 brain script; moves / warps go to Squad1's lp1_squad.h API (Lp1SquadMoveTo / Teleport) when the
//     member is there, else to a virtual position (so the flags it sets still come in LP1's order and timing).
//     Mission-flag commands (NPC 0xF / 0x10, think 0x6000002A..2E) set our flag bank.
// Switches: [LP1Test] Events=1 (interpreter), NpcScripts=1 (squad scripts), S223=1 (stage_s223.cpp tutorial hook).
#pragma once
#include <string>
#include <vector>

void Lp1EventsInstall();                                   // from Lp1MissionInstall (mission.cpp, one marked call)
bool Lp1EventsStart(int kind, int no, const char* who);    // start a real-time event (kind 1: once per mission)
bool Lp1EventsStartAt(unsigned addr, const char* who);     // start a controller at a script address (tests)
int Lp1EventsRunning();                                    // live controllers
// NPC scripts: s223 member state for the tutorial hook / door
struct Lp1NpcInfo { int record, group, member; bool leader, running, virt; std::string script, where; float pos[3]; };
int Lp1NpcList(Lp1NpcInfo* out, int max);

// stage_s223.cpp
void Lp1S223Install();
bool Lp1S223Input(const std::string& name, int value, std::string* why);   // door "mission tut <name> <0|1>"
std::string Lp1S223Status();                                               // one line for "mission events"

namespace door { struct Json; Json EventsCommand(const std::vector<std::string>& args, const std::string& agent); }
