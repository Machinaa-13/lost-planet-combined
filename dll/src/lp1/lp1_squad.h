// LP1 friendly NPCs in LP1 stages: Wayne's squad (s223's uHm41 + the leader), Squad1 2026-11-02.
// Notes: notes\lp1-missions.md "Wayne's squad (Squad1, 2026-11-02)", notes\engine\ai-and-think.md "NPC brains".
//
// Data: work\lp1-port\lp1_squad.py writes lpc\<stage>\squad\ (ObjSet + unit archive with the squad records,
// squad.json) and lpc\redirect_squad_<stage>.txt. With [LP1Test] Squad=1 and the mission runtime on ([LP1Test]
// Mission=1), that table goes in front of the stage's tables (Lp1SquadPrefix, called from Lp1MissionPrefix), so the
// squad's ObjSet replaces the stage's. The squad records are LP1's (uCtrlNpc controller, LP1 groups, positions, arms).
// Brain: LP2's uControl::vfunc_14 asks the think factory (0x00908900) for 0x19014100 (uCtrlNpc + uHm41), which LP2
// doesn't have; we hand it [LP1Test] SquadThink instead (a VS of the squad: LP2's enemy brain of its class). The squad
// keeps LP2's uCtrlNpc side (unit +0xCD0 = 2) with the players' team bytes (+0xCE2 / +0xCE3 = 1, from userData[12]):
// enemies fight them, they fight enemies, nobody on your side targets them, and their deaths cost no Battle Gauge.
//
// C API for the LP1 event interpreter (teammate Script) and the door. Game thread only (a mission hook, a door job at
// the safe point); every call is cheap and fails softly (false / -1) when the member isn't there.
#pragma once
#include <string>

enum Lp1SquadMode {
    kLp1SquadFree = 0,    // the brain decides (LP2 behaviour of the chosen think)
    kLp1SquadHold = 1,    // stay at the hold point (default after a move; the brain may still turn and shoot)
    kLp1SquadFollow = 2,  // keep near your character (moves back when more than ~8 m away)
    kLp1SquadMove = 3,    // on the way to a point (set by Lp1SquadMoveTo; becomes Hold on arrival)
};

struct Lp1SquadMember {
    int handle;         // 0 .. Lp1SquadCount()-1, stable while the stage is loaded (squad.json order)
    int recordId;       // ObjSet record id (= LP1's: s223 0 leader, 1..6 groups 50/90, 8..13 group 100)
    int recordIndex;    // index in the OSF's Hm list
    int group;          // ObjSet group (s223: 50, 90, 100)
    int member;         // LP1 squad member number (LP1 userData[6]: 1..6; the leader 0)
    bool leader;        // LP1's uHm04 (drawn as uHm41)
    bool vs;            // the squad's VS (LP1 controlStatus 2 VS with a squad pilot); brain-driven: no Move / Hold / Follow
    bool present;       // a unit exists for this record (LP2 creates every group at area load, asleep)
    bool awake;         // its group is woken and the unit is active
    bool alive;         // life > 0
    int mode;           // Lp1SquadMode
    float pos[3];       // cm
    float yaw;          // degrees
    float life, lifeMax;
    float goal[3];      // move / hold point (valid for Hold / Move)
    void* unit;         // uHm41 unit, or the VS (or nullptr)
    void* pilot;        // VS: its pilot (uHm41), else nullptr
};

int Lp1SquadCount();                                                    // members of the loaded stage (0 = none)
int Lp1SquadFindRecord(int recordId);                                   // handle or -1
int Lp1SquadFindMember(int member, int group);                          // LP1 member no. (+ group, -1 = any); -1
int Lp1SquadFindUnit(const void* unit);                                 // handle of a unit, or -1
bool Lp1SquadGet(int handle, Lp1SquadMember* out);
bool Lp1SquadMoveTo(int handle, const float pos[3], bool run, const char* who);   // go there, then Hold
bool Lp1SquadFace(int handle, float yawDeg, const char* who);           // turn to a heading (world yaw, degrees)
bool Lp1SquadSetMode(int handle, int mode, const char* who);            // Free / Hold (here) / Follow
bool Lp1SquadTeleport(int handle, const float pos[3], float yawDeg, const char* who);
bool Lp1SquadDespawn(int handle, const char* who);                      // remove this member's unit
bool Lp1SquadWake(int handle, const char* who);                         // wake its group (Lp1MissionWake)

// ---- plumbing
void Lp1SquadInstall();                                   // from Lp1MissionInstall (mission.cpp)
std::string Lp1SquadPrefix(const std::string& stage);     // from Lp1MissionPrefix: "lpc\redirect_squad_s223.txt" or ""
namespace door { struct Json; }
door::Json Lp1SquadJson();                                // door "mission squad" (any thread)
bool Lp1SquadCommandNow(const std::string& line, std::string* what, std::string* why);  // door jobs (game thread)
