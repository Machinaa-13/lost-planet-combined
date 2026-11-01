// Warp (developer tool + API): load a level now, from gameplay or from the title screen. Notes: notes\warp.md.
//
// LP2 chapters: sPlanetArea::requestArea(episode, chapter) (0x0083B7A0) on the game thread, the same call the game's
// own pause-menu restart and aCampaignResult make. LP1 stages: switch the LP1 redirect table at runtime
// (lp1_redirect.cpp Lp1SetTable) and (re)load aArea_1_08, which every LP1 stage borrows.
// From the title screen: the quick-start menu macro (dev\quickstart.cpp) with the new table already active, then a
// direct warp if the target isn't the area the macro lands in. From other menus: refused (false + reason).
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
bool WarpReload(std::string* why = nullptr);       // the last level warped to (or the current LP1 table / area)
bool WarpCanStart(std::string* why = nullptr);     // would a warp be accepted right now (title screen or gameplay)?
enum class WarpState { Idle, Menus, Loading, Done, Failed };  // Menus = quick-start macro driving LP2's menus
WarpState WarpStatus(std::string* text = nullptr);
void WarpCancel();                                 // drops a queued request / stops the menu macro
const std::vector<WarpLevel>& WarpLevels(bool withTests = false);  // stages.txt (LP2 prologue + LP1) then LP2 chapters

// ---- wiring
void WarpInstall();       // main.cpp Init(): hooks the sPlanetArea update
void WarpPanel();         // dev/quickstart.cpp QuickStartPanel(): level picker, Load now, Reload level, Restart into it
