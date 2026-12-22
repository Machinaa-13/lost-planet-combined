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
// Squad7 2026-12-09: LP1's foot plants at an act's start (lp1_squad.cpp kSqActRules: LP1 frames, from Fx5's s223 trace)
enum { kSqActStopRun, kSqActStopWalk, kSqActStopWalkTo, kSqActTurnFromRun, kSqActTurnFromWalk, kSqActTurnFromJump,
       kSqActSignalFromRun, kSqActSignal13FromRun, kSqActKneel, kSqActStandUp, kSqActFall, kSqActKinds };
bool Lp1SquadActPlants(int handle, int kind, const char* who);
bool Lp1SquadArriveWithin(int handle, float cm);           // Squad7 2026-12-09: the current move's arrival radius
bool Lp1SquadMotionScale(int handle, float scale);   // Squad7 round 3: motion speed of the current move (mBaseMotSpd)
bool Lp1SquadFace(int handle, float yawDeg, const char* who);           // turn to a heading (world yaw, degrees)
bool Lp1SquadSetMode(int handle, int mode, const char* who);            // Free / Hold (here) / Follow
bool Lp1SquadTeleport(int handle, const float pos[3], float yawDeg, const char* who);
bool Lp1SquadDespawn(int handle, const char* who);                      // remove this member's unit
bool Lp1SquadWake(int handle, const char* who);                         // wake its group (Lp1MissionWake)
bool Lp1SquadGesture(int handle, bool on, const char* who);             // Leader 2026-11-26: an LP1 gesture owns the body (lp1_leadermot.cpp)
bool Lp1SquadGestureBlocked(int handle);                                // VsDetail2 2026-12-09: the body is busy with ours (wire / Follow): no LP1 gesture
bool Lp1SquadBracing(int handle);                                       // Squad12 2026-12-02: the Green Eye stomp's brace (3, 0x13) plays
bool Lp1SquadGrappleTo(int handle, const float target[3], float aimUpCm, const char* who);   // Squad8 2026-11-28: LP1 ACT 0x2500: wire from here at target + aimUp, climb over where it hits; then Hold (Move until up)

// ---- fights (Squad3 2026-11-24): LP1's squad fights are their think scripts (lp1_events.cpp runs them); these carry
// the LP1 commands out on the LP2 body. Real LP1 s223 (game\LP1i): the squad lands from the h22 ledge, picks the
// tutorial Akrid, advances on it firing (acts 0x7800 run / 0x7200 walk) and fires 10-shot bursts standing; first shot
// 5.8 s after group 20 wakes, dead at 11.6 s. A member in a fight has its LP2 brain paused (it held the target but never
// fired) and aims / fires / turns / advances only on these calls; it goes back to its mode 1 s after the last one.
bool Lp1SquadHasTarget(int handle, int kind);                  // LP1 cond 0x60000034 n: a target of that kind (3 = Akrid) known
bool Lp1SquadSelectTarget(int handle, int kind, float pos[3]); // LP1 cmd 0x60000025 n: pick it (nearest); pos = its position
// Foes3 2026-12-04: LP1 think +0x38 = the unit cmd 0x60000025 put there, kept until it dies (conditions 0x6000001C /
// 1E / 1F test it). false = none (never picked, or dead): pos untouched
bool Lp1SquadThinkTarget(int handle, float pos[3]);
// Foes3 2026-12-04: a squad VS hit hard (the Green Eye's foot shapes): LP1's hit reaction (3, 3) and its push away
// from `from` (LP1n: 17 m in ~2 s); VsFightFrame waits for it
bool Lp1SquadVsKnock(int handle, const float from[3]);
bool Lp1SquadAimAt(int handle, float upCm, float aim[3]);      // LP1 NPC cmd 3 n: aim at the target + n cm (aim = that point)
bool Lp1SquadFire(int handle, int slot);                       // LP1 cmd 0x60000021 n: fire weapon slot n this frame
bool Lp1SquadAdvance(int handle, int how);                     // LP1 act 0x7800 (2 run) / 0x7200 (1 walk) on the target; 0 = stand
bool Lp1SquadFaceTarget(int handle);                           // LP1 act 0x1100 in a fight: turn to the target
bool Lp1SquadFighting(int handle);
bool Lp1SquadJump(int handle, const float* faceTo = nullptr);  // LP1 act 0x0400: jump (up a low step on the way); faceTo: jump toward it (Squad9)
bool Lp1SquadTurn(int handle, float yawDeg, float seconds, const char* who);   // Squad9 2026-11-29: LP1 act 0x1100 out of a fight: turn on the spot in `seconds`

// ---- plumbing
void Lp1SquadInstall();                                   // from Lp1MissionInstall (mission.cpp)
std::string Lp1SquadPrefix(const std::string& stage);     // from Lp1MissionPrefix: "lpc\redirect_squad_s223.txt" or ""
namespace door { struct Json; }
door::Json Lp1SquadJson();                                // door "mission squad" (any thread)
door::Json Lp1SquadShotsJson(unsigned since);             // Foes3: door "mission squad shots [since N]" (any thread)
bool Lp1SquadCommandNow(const std::string& line, std::string* what, std::string* why);  // door jobs (game thread)
