// In-game Start / pause menu (Atrium, 2026-11-02). Notes: notes\ingame-menu.md.
// Halo 3 style: Esc / Start in gameplay opens our panel over the (paused) live scene, with tabs OBJECTIVES,
// CHALLENGES, STATS, SCOREBOARD, SETTINGS and the actions RESUME / RESTART CHECKPOINT / RESTART MISSION / QUIT TO MENU.
// It replaces LP2's PDA pause pages (uIdPdaGFx): the same Start press, the same pause call, LP2's screen never opens.
// Switch: LPC.ini [UI] NewPause=1 (default 0 until Chris approves; needs [UI] NewMenus=1 for the fonts and input).
//
// Wiring (each call site is marked "Atrium" there):
//   ui_main.cpp   IngameInstall (UiInstall), IngameVisible / IngameCapturing (UiVisible), IngameFrame (UiDraw)
//   dev\warp.cpp  IngameGameThread() in hkAreaMove (game thread, the door's safe point): pause / unpause, restarts,
//                 quit, and the stats scan (ui_stats.cpp)
//   door\fields.cpp  ui.pause, ui.tab, ui.action, ui.kills, ui.deaths, ui.partnerKills
#pragma once
#include <string>
#include <vector>

void IngameInstall();          // UiInstall: reads [UI] NewPause, hooks the PDA opener 0x008F9620
bool IngameEnabled();          // [UI] NewPause
bool IngameVisible();          // our pause menu is up (or closing: input still held)
void IngameGameThread();       // dev\warp.cpp hkAreaMove (game thread)
bool IngameForceResume(const char* why);  // Warp2 2026-12-03: drop our pause now (warp watchdog; game thread); false = it wasn't ours
std::string IngamePauseWhy();  // Warp2: "paused (wanted by: LP1 InterMission screen)" for the watchdog's log (game thread)
bool IngameHintVisible();      // a hint card is on screen (LP2's message posts, [UI] NewHints)
struct ImDrawList;
void IngameHintFrame(ImDrawList* dl, float w, float h, float dt);  // ui_main.cpp UiDraw (no input capture)

// hold-Tab overlay: scoreboard + map (ui_tab.cpp; under [UI] NewPause)
void TabInstall();             // IngameInstall: [Controls] ScoreboardKey / ScoreboardPad
bool TabVisible();             // held now in gameplay (the game keeps running)
void TabGameThread();          // IngameGameThread: gathers the map markers while held
void TabFrame(ImDrawList* dl, float w, float h, float dt);  // ui_main.cpp UiDraw
int TabGameKey();              // overlay.cpp: DIK hidden from the game (0 = none)
bool TabOwnsPadBack();         // ui_input.cpp: controller Back hidden from the game
bool TabDoorSet(double v);     // door ui.tabmap 1/0: as if the key were held
bool TabPostTest(double v);
bool TabCardVisible();         // the "data post activated" map card is up (non-blocking)
void TabCardFrame(ImDrawList* dl, float w, float h, float dt);  // ui_main.cpp, gameplay frames
bool TabCardTest(double v);    // door ui.postcard N: show the card for post N    // door ui.posttest N: tap data post N until captured (test)
std::string IngameObjectiveLine();  // the current objective row (ui_ingame.cpp)

// LP2's alert / confirm boxes in our style ([UI] NewAlerts; ui_ingame.cpp)
bool IngameAlertVisible();     // ours is up (or the answering key is still held)
bool IngameAlertDoor(const char* what, double v);

// Action Report after a mission / chapter (ui_report.cpp; under [UI] NewPause)
void ReportInstall();
bool ReportVisible();
void ReportLp1CloseForHost();  // CoopSync 2026-12-23: a co-op guest follows the host's next stage: its LP1 report goes (game thread)
void ReportLp1ClearHandled();  // Warp2: LP1's flow ended a clear without a load: don't reopen for it (game thread)
void ReportGameThread();       // IngameGameThread
bool ReportDoor(const char* what, double v);
bool ReportDoorGet(const char* what, double* v);  // Results 2026-11-06: "rank" (0 S .. 4 D, -1), "state" (results flow)
void IngameRequestAction(int a);  // the Start menu's actions: 2 restart checkpoint, 3 restart mission, 4 quit to menu

// door (game thread at the safe point, or any thread for reads)
bool IngameDoorGet(const char* what, double* v);
bool IngameDoorSet(const char* what, double v);

// ---------------------------------------------------------------- stats (ui_stats.cpp)
struct StatLine {              // one counter set (this chapter, or lifetime)
    int kills = 0, killsHm = 0, killsAk = 0, killsVs = 0, killsInVs = 0, deaths = 0, posts = 0;
    float vsSeconds = 0.f, seconds = 0.f, tengCollected = 0.f, damage = 0.f;
};
struct PartyRow {              // scoreboard row (you, AI partners)
    std::string name;
    bool you = false, present = false;
    int kills = 0, deaths = 0, score = 0, damage = 0;
};
struct Lp2Own {                // LP2's own chapter numbers (cInfoGame mSingleWork, sInfoManager +0x3E0)
    bool ok = false;
    float missionTimer = 0.f, getEnergy = 0.f, gjPoint = 0.f;
    int killAkS = 0, killAkM = 0, killHm = 0, killVs = 0, retry = 0;
};
struct StatsSnapshot {
    StatLine chapter, lifetime;
    std::vector<PartyRow> party;
    Lp2Own lp2;
    std::string chapterKey;    // "lp2 2-1" (episode-part) or "lp1 s104"
    std::string player;        // whose stats (LPC.ini [UI] PlayerName or the Windows user)
};
void StatsLifeChanged(void* unit, float before, float after);  // dev\cheats.cpp life setter hook (damage)
void StatsTick(bool paused);   // game thread, every frame (IngameGameThread)
StatsSnapshot StatsNow();      // any thread
void StatsChapterReset(const char* why);   // restart mission: this chapter starts again
void StatsSave();              // lifetime + challenges to LPCStats.ini (throttled by the caller)
std::string StatsPlayer();

struct Challenge {
    std::string id, name, text, type;  // type: nodeaths | time | vskills | kills | posts | akkills | hmkills
    int value = 0;                     // target (minutes for time)
    int progress = 0, target = 0;      // live (this chapter)
    bool doneNow = false;              // reached in this chapter
    int timesDone = 0;                 // lifetime, from LPCStats.ini
    bool failed = false;               // can't be reached this chapter any more (a death for nodeaths, time over)
};
std::vector<Challenge> ChallengesNow();     // any thread
void ChallengesChapterEnd(const char* how); // game thread: chapter finished (records the chapter-end challenges)
