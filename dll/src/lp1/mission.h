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
#include <map>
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
unsigned Lp1MissionEventsSince(unsigned since, std::vector<std::string>* out);   // Doors 2026-11-25: numbered event lines
door::Json Lp1MissionJson(const std::string& what);         // "status", "flags", "zones"
bool Lp1MissionOn();
bool Lp1MissionGauge();                                      // [Rules] BattleGauge (host rule; default 0 on LP1 stages)
void Lp1MissionSetGauge(bool on);
void Lp1MissionSetOn(bool on);
bool Lp1MissionFireNow(const std::string& zone, std::string* what, std::string* why);   // "h3" / "s5" (hit / set zone)
bool Lp1MissionFlagNow(int kind, int no, int ctrl, unsigned* oldWord, unsigned* newWord, std::string* why);
bool Lp1MissionWordNow(int kind, unsigned value, unsigned* oldWord, std::string* why);   // whole word
bool Lp1MissionReloadNow(std::string* what, std::string* why);   // re-read mission.json (flags kept)
bool Lp1MissionDieNow(std::string* why);
int Lp1MissionRespawns();                                    // Roar7: LP2 respawns seen (dead -> alive on the same load; lp1_loadout.cpp)                    // your character's life to 0 (test deaths)
bool Lp1MissionRestartNow(std::string* why);                // back to the last checkpoint (flag snapshot + warp)
double Lp1MissionLoadedAt();                                 // Continue 2026-11-25: when the current stage loaded (0 = none): a new load = a new value
int Lp1MissionLoadKind();        // Loadout1 2026-12-08: the current stage's load: 1 mission start, 2 arrival from another stage of the mission, 3 retry (checkpoint restart / reload), 4 other; 0 none
bool Lp1MissionRestartMissionNow(std::string* why);         // Continue 2026-11-25: the mission from its first stage (flags reset)
bool Lp1MissionBadCheckpoint(float x, float y, float z);   // Mods1 2026-12-24: test setup: the checkpoint is at a place you would fall from
void Lp1MissionForget();   // Flow4 2026-11-26: test setup: checkpoint + mission forgotten, the next LP1 load is a mission start
bool Lp1MissionNextNow(std::string* why);                   // clear panel: on to the next mission's first stage
void Lp1MissionClosePanel();
bool Lp1MissionSayNow(int kind, int no, std::string* why);  // show a radio message (test)
bool Lp1MissionKillGroupNow(int group, bool hard, std::string* what, std::string* why);  // -1 = the bosses' groups (test)
int Lp1MissionBosses(void** units, const char** names, int max);  // Vista 2026-11-02: live LP1 bosses (HUD boss bar)

// ---- extension API (lead, 2026-11-02, Missions 0/1 job): per-stage hooks, the real-time event interpreter, LP1 doors,
// the squad, bosses. Each feature lives in its own file under src\lp1\ and registers a hook from its install function
// (called from Lp1MissionInstall). Hooks run on the game thread inside Lp1MissionFrame with the mission lock held (it is
// recursive, so the calls below are fine from a hook, a door job or the game thread; never from another thread).
struct Lp1StageHook {
    const char* name;                                        // for the log ("s223 tutorial", "events", "doors" ...)
    const char* stage;                                       // "s223" = only that stage; nullptr = every LP1 stage
    void (*onLoad)(const char* stage);                       // stage data loaded (flags already reset / carried / restored)
    void (*onFrame)(const char* stage, double now, float dt);// every mission frame after the zone checks (not while
                                                             // dead, jumping, teleporting or with the clear panel up)
    bool (*onEvent)(int eventNo, const char* who);           // zone SUCCESS 0x8 (EVENT NO = kind << 8 | no): true = ran
    void (*onUnload)(const char* stage);                     // the stage is going away (another stage / scene loaded)
};
void Lp1MissionAddHook(const Lp1StageHook* hook);            // static storage; call once from an install function
unsigned Lp1MissionWord(int kind);                           // flag word: KIND 0..7 global, 8..23 mission [0..15], others
bool Lp1MissionTest(int kind, int no);                       // bit 0x80000000 >> no
void Lp1MissionFlag(int kind, int no, int ctrl, const char* who);   // ctrl 0 clear / 1 set / 2 toggle (logged)
void Lp1MissionLog(const char* fmt, ...);                    // the mission event log (LPC.log + door status "events")
void Lp1MissionWake(int group, const char* who);             // AreaSet CTRL 0 (once; LP1 flag gates are the caller's job)
void Lp1MissionDelete(int group, int ctrl, const char* who); // AreaSet CTRL 1 kill / 2 kill + re-arm
void Lp1MissionShowMessage(int kind, int no, const char* who);   // a radio line from the stage's converted messages
void Lp1MissionRequestClear(const char* who);                // mission [7] bit 0x1 (requestMissionClear / flow advance)
int Lp1MissionPages(int kind, int no, float* firstSeconds);   // Sound 2026-11-24: pages of a converted message (0 = none), page 0's time (LP1 scale)
float Lp1RadioPageScale();                                   // Sound 2026-11-24: LP1 page wait = n / 60 s (0.5), [LP1Test] RadioPageHalf
bool Lp1PostAsleep(const void* unit);                         // Doors 2026-11-25 (lp1_postgate.cpp): an object of an unwoken group (LP1 hasn't made it)
std::string Lp1TableStage();                                 // the same from the loaded redirect tables: already right while a stage's units are made
std::string Lp1MissionStage();                               // "s223" while a stage's mission data is loaded, else ""
int Lp1MissionNumber();                                      // LP1 mission number of the loaded stage (-1 = none)
std::string Lp1MissionNextStage();                           // Roar6 2026-12-23: the next mission's first stage when this is its mission's last stage, else ""
void* Lp1MissionPlayer();                                    // the unit the camera follows (your character), or nullptr
// CoopSync 2026-12-23 (lp1_coop.cpp): the host's load decision state ("m.key=value" lines) and a guest taking it over
std::string Lp1MissionCoopState();
void Lp1MissionCoopApply(const std::map<std::string, std::string>& kv, const char* why);
bool Lp1MissionCoopCleared(int* mission, std::string* stage);   // CoopSync step 2: this stage's mission is cleared
bool Lp1MissionCoopClear(const char* why, std::string* err);    // CoopSync step 2: a guest takes the host's clear
std::string Lp1MissionCoopLive();   // CoopSync step 3: the host's live mission state ("s." lines, full)
int Lp1MissionCoopApplyLive(const std::map<std::string, std::string>& kv, std::string* what);   // a guest takes it; returns changes
