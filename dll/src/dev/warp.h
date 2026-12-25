// Warp (developer tool + API): load a level now, from gameplay or from the title screen. Notes: notes\warp.md.
//
// LP2 chapters: sPlanetArea::requestArea(episode, chapter) (0x0083B7A0) on the game thread, the same call the game's
// own pause-menu restart and aCampaignResult make. LP1 stages: switch the LP1 redirect table at runtime
// (lp1_redirect.cpp Lp1SetTable) and (re)load aArea_1_08, which every LP1 stage borrows.
// From the title screen (Relay 2026-11-02): direct by default (WarpStartOptions): LP2's own title START is played by
// setting the title screen's result, aGuide loads the save, then requestArea from aMainMenu / aColorBar, no menu keys.
// The quick-start menu macro (dev\quickstart.cpp) stays as the fallback. From other menus: refused (false + reason).
//
// Every call is safe from any thread (the UI calls it from the Present hook): it only queues a request, which the
// game thread runs at the start of the next sPlanetArea update (0x0083C610). Campaign progress
// (sGameManager mCampaignProgressNo) is put back after the jump, so warping never unlocks chapters in the save.
#pragma once
#include <string>
#include <vector>

struct WarpLevel {
    std::string label;             // readable name ("LP1 - Mission 1: ... (s104)", "LP2 - Episode 2, part 1 - aArea_2_01")
    std::string what;              // one-line description
    std::string table;             // LP1 redirect tables ("lpc\\redirect_env_full_s104.txt"); "" = plain LP2
    int episode = 1, chapter = 8;  // LP2 area to load (LP1 stages: 1, 8 = aArea_1_08)
    int lp1Stage = 0;              // LP1 stage number (104 = s104); 0 for LP2 chapters
    bool test = false;             // developer test table (not listed in stages.txt)
};

// ---- API (for the main menu, src\ui, and the dev overlay)
bool WarpToLp2(int episode, int chapter, std::string* why = nullptr);  // e.g. WarpToLp2(2, 1) = aArea_2_01
bool WarpToLp1(int stage, std::string* why = nullptr);                 // e.g. WarpToLp1(104) = s104 (stages.txt)
bool WarpToLp1Table(const std::string& table, std::string* why = nullptr);  // any table, "lpc\\redirect_x.txt" or file name
bool WarpTo(const WarpLevel& level, std::string* why = nullptr);
bool WarpTitle(std::string* why);                  // out of LP2's campaign menus back to the title (door "warp title")
bool WarpReload(std::string* why = nullptr);       // the last level warped to (or the current LP1 table / area)
bool WarpCanStart(std::string* why = nullptr);     // would a warp be accepted right now (title screen or gameplay)?
enum class WarpState { Idle, Menus, Loading, Done, Failed };  // Menus = quick-start macro driving LP2's menus
WarpState WarpStatus(std::string* text = nullptr);
void WarpCancel();                                 // drops a queued request / stops the menu macro
bool WarpLeavesLp1();                             // Mods1 2026-12-24: a warp from an LP1 stage / the dev room to an LP2 map is loading
// WarpSafe 2026-11-30: LP2 changing area (a scene switch pending, or a scene on sPlanetArea's stack still loading:
// a chapter end's NEXT LEVEL, a restart, a warp). A request taken then is held (state Loading, text "held: ...") and
// runs once LP2 has been settled for 0.5 s: a requestArea mid-change gave the loading area the new area's numbers
// (LP2's fatal "Failed open file ... rader_map_6_01.arc", notes\warp.md "Warp waits for LP2's area changes").
// Warp2 2026-12-03: pendingSeconds = how long sArea +0x3828 (the requested switch) has been set without running;
// stuck = how many times the watchdog found it pending past [Debug] WarpStuckSeconds (30 s) since the last switch ran;
// paused = LP2's pause (sPlanetMain mStatusFlag 0x1000 STA_PAUSE_NOW) is on now; stuckTotal / pauseRescues = since the
// start: stuck checks, and pending switches freed from a pause (2 s grace).
struct WarpLp2Info { bool busy = false, settling = false, held = false, queued = false, paused = false; double heldSeconds = 0, pendingSeconds = 0; int stuck = 0, stuckTotal = 0, pauseRescues = 0; std::string why; };
WarpLp2Info WarpLp2();
// Warp2 2026-12-03: a scene switch is requested (sArea +0x3828) and hasn't run yet. LP2 runs it only inside sArea's
// update, which sPlanetArea::vfunc_06 0x0083C610 SKIPS while STA_PAUSE_NOW is set: a pause held over a pending switch
// never ends the switch (the 2026-12-03 "warp never finishes" bug). ui_ingame.cpp lifts its pause while this is true.
bool WarpSwitchPending();
unsigned WarpRequests();   // Warp2: every accepted warp request counts one (lp1_flow: a warp it didn't make ends it)
const std::vector<WarpLevel>& WarpLevels(bool withTests = false);  // stages.txt (LP2 prologue + LP1) then LP2 chapters

// ---- LP1 stages still converting (Kit 2026-12-04). The tester kit's setup lets people play Missions 0/1 while
// build_all converts the rest; it keeps nativePC\lpc\ready.txt: a "# building" or "# done" header, then one sNNN per
// stage whose files are complete. Without ready.txt (dev game, older builds) every stage is ready. Read at most once a
// second (by its write time), any thread. WarpTo refuses an LP1 stage that isn't ready (with a corner notice).
bool Lp1StageReady(int stage);   // 104 = s104
bool Lp1StagesBuilding();        // ready.txt exists and says "# building"
bool Lp1ReadyListed();           // ready.txt exists (a kit build)

// ---- start options (Relay 2026-11-02): applied to the next request made from the title screen
// difficulty: LP2's own value (3 Easy, 0 Normal, 1 Hard, 2 Extreme; -1 = leave as is). It goes to the three places the
//   game keeps it (sNetRuleMediator +0x76, sGameManager +0x25C, cInfoGame mDifficulty = sInfoManager +0x5E0, the one
//   gameplay reads), so LP2's own lobby DIFF row follows it too.
// pad: who plays (0 = controller, 1 = keyboard + mouse; -1 = keyboard + mouse). The title's START normally decides it.
// direct: start without LP2's menus (title -> aGuide loads the save -> requestArea); false = the old menu macro.
//   A direct start that can't go on falls back to the macro by itself (WarpProgress().fallback).
// friendlyFire: LP2's own FF rule (sNetRuleMediator attackTarget +0x64 / sGameManager +0x25D, setter 0x007DDFA0):
//   2 Blowback (LP2's default), 0 Lethal, 1 Off; -1 = leave. character: 0 = the chapter's story character, 1 = your own
//   (sGameManager +0x50870 bit 3, read by 0x007E66E0); -1 = as the save has it.
struct WarpStartOptions { int difficulty = -1; int pad = -1; bool direct = true; int friendlyFire = -1; int character = -1; };
// Turbo3 2026-12-24: LP2's campaign menu (where a "mission failed" that nobody answers ends after 36 s) empties its
// rules (sNetRuleMediator::clearAll 0x0081F680), so a start from our menu had no AI partners from then on.
// [Rules] KeepPartners=1 (default): every offline start from the title has LP2's own three again (its Create Game page's value).
bool WarpKeepPartners();
bool WarpLobbyDrops();               // [LP1Test] LobbyDropsStage=1 (default): arriving there also drops the LP1 stage's tables
void WarpLobbyDropsSet(bool on);     // door lp1.lobbyDropsStage
void WarpKeepPartnersSet(bool on);   // door rules.keepPartners (this run only)
void WarpSetStartOptions(const WarpStartOptions& o);
int WarpDifficultyFromMenu(int menuIndex);  // (comment kept below)
bool WarpApplyDifficulty(int lp2Value);      // Diff1 2026-12-09: set LP2's difficulty now (all three copies; door game.difficulty)
int WarpDifficultyNow();                     // Diff1: cInfoGame mDifficulty (LP2's value), -1 unknown  // our menus' Easy/Normal/Hard/Extreme (0..3) -> LP2's value
struct WarpProgressInfo {
    WarpState state = WarpState::Idle;
    int step = 0, steps = 3;   // 1 session set-up (title, save), 2 loading the area, 3 in the level
    std::string stepText;      // what is happening now, in words ("Loading your save", "Loading aArea_1_08", ...)
    std::string scene;         // LP2's scene right now
    double seconds = 0;        // since the start was taken
    bool direct = false;       // the direct path (false = the menu macro)
    bool fallback = false;     // the direct path gave up and the macro took over
};
WarpProgressInfo WarpProgress();
// The profile (save) load at the title, done once while our title menu shows (aGuide's sign-in + load, no dialogs).
enum class WarpProfile { None, Loading, Loaded, Failed };
void WarpProfileLoad();              // ask for it (the UI calls this when the title first shows)
WarpProfile WarpProfileState();
bool WarpQuiet();                    // our set-up is driving hidden LP2 scenes, or LP2's alert box shows a notice we
                                     // turned into a toast: hide LP2's alert box (uIdAlert00) and its sounds

// ---- wiring
void WarpInstall();       // main.cpp Init(): hooks the sPlanetArea update
void WarpPanel();         // dev/quickstart.cpp QuickStartPanel(): level picker, Load now, Reload level, Restart into it

// coopdoor 2026-12-23: the direct start's title / aGuide steps and the LP1 table switch, for dev\coop.cpp (game thread)
bool WarpTitleStart();          // pad 0 + uIdTitle "START" (as the title screen's own decide)
void WarpGuideStep();           // aGuide: answer its OK / new-save questions as the direct start does
void WarpPressDecide();         // the pad's decide trigger for this frame (alert boxes)
void WarpSceneSwitch(unsigned long dti);   // sPlanetArea vtable +0x24 (the menus' scene change)
bool WarpSetLp1Stage(int stage, int* episode, int* chapter, std::string* why);  // LP1 redirect tables of a stage, no load
// CoopSync 2026-12-23 (lp1\lp1_coop.cpp)
bool WarpLevelForTable(const std::string& table, WarpLevel* out);   // the stages.txt level with exactly this table set
bool WarpApplyLevelTables(const WarpLevel& l);                      // set its tables (no load), as a warp would
bool WarpSameTables(const std::string& a, const std::string& b);    // the same table files
