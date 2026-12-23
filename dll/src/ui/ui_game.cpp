// Game side of the UI: hiding LP2's Flash screens, keeping the title scene from timing out, the stage lists, and
// the one "start this stage" call.
//
// Addresses (LP2DX11.exe 2010-08-03, unwrapped):
//   0x0077B770  uFlash::vfunc_09, the Flash movie draw (__thiscall, 1 arg, RET 4). uPlanetFlash::vfunc_09
//               (0x00F49ED0) calls it when mIsFlashDraw (+0x75) is set; every uId* screen, the title included,
//               draws through it. Skipping it hides the screen; the movie still updates (input, state machine).
//   0x008AF5A0  aTitle::vfunc_07, the title scene update (__thiscall, no args). State 1 / sub-state 2 counts
//               +0x38 down while nobody presses START and then goes back to aLogo (the attract loop). We keep
//               the timer full while our menu is up.
//   The title video is a uMovie (vfunc_09 0x00554460) drawn by the renderer, not by Flash, so it stays.
//   g_sGameManager 0x018520C0 +0xF4 mCampaignProgressNo (furthest area table index): which chapters are unlocked.
//   Difficulty and the direct start from the title: dev\warp.cpp (WarpStartOptions; Relay 2026-11-02).
#include "ui_internal.h"
#include "../dev/warp.h"
#include "../dev/shotcam.h"  // Lens 2026-11-02: door shot.hideHud
#include "ui_cutscene.h"   // Cine2 2026-11-08
#include "../lp1/lp1_objectives.h"  // Menus 2026-11-28: Lp1MissionTitle (LP1's own mission names)
#include "../dev/construct_profile.h"   // Forge9m 2026-12-22: Construct keeps the Continue line
#include <map>
#include <cctype>
#include <cstdlib>
#include <atomic>
#include <cstdio>

namespace ui {

// ---------------------------------------------------------------- Flash hide, title timer
static std::atomic<bool> g_hideFlash;
void SetHideFlash(bool on) { g_hideFlash = on; }

using FlashDraw_t = void(__fastcall*)(void* self, void* edx, void* arg);
static FlashDraw_t oFlashDraw;
static void __fastcall hkFlashDraw(void* self, void* edx, void* arg) {
    if (HudFlashDraw(self)) return;  // Vista 2026-11-02: a cockpit movie our HUD replaces (ui_hud.cpp)
    if (CutsceneHideFlash(self)) return;  // Cine2 2026-11-08: LP2's HUD movies in its own cut-scenes ([UI] CutsceneFlashHide)
    if (g_hideFlash || ShotHideHud()) return;  // Lens 2026-11-02: door shot.hideHud
    // Relay 2026-11-02: LP2's alert box (uIdAlert00, vtable 0x0162A720) while our set-up drives hidden scenes or when
    // it shows a save / load notice we turned into a corner toast (dev\warp.cpp AlertWatch)
    __try { if (*(DWORD*)self == 0x0162A720 && WarpQuiet()) return; } __except (EXCEPTION_EXECUTE_HANDLER) {}
    oFlashDraw(self, edx, arg);
}

bool InTitleScene() { return strcmp(CurrentScene(), "aTitle") == 0; }
// Relay 2026-11-02: while the profile loads at the title (aGuide runs hidden, then back to aTitle) our title menu stays
bool InTitle() { return InTitleScene() || WarpProfileState() == WarpProfile::Loading; }
bool ProfileLoading() { return WarpProfileState() == WarpProfile::Loading; }

using TitleUpdate_t = void(__fastcall*)(BYTE* self, void* edx);
static TitleUpdate_t oTitleUpdate;
static void __fastcall hkTitleUpdate(BYTE* self, void* edx) {
    // state 1, sub-state 2 = the title is up and waiting; keep its attract timer (+0x38, frames) from running out
    if (g_enabled && g_hideFlash && self[4] == 1 && self[5] == 2) *(float*)(self + 0x38) = 100000.f;
    oTitleUpdate(self, edx);
}

void GameInstall() {
    HookCode((void*)0x0077B770, (void*)hkFlashDraw, (void**)&oFlashDraw, "uFlash::vfunc_09 draw 0x0077B770 (ui)");
    HookCode((void*)0x008AF5A0, (void*)hkTitleUpdate, (void**)&oTitleUpdate, "aTitle::vfunc_07 0x008AF5A0 (ui)");
}

// ---------------------------------------------------------------- stage lists
static std::string g_loadedTable;  // [LP1Test] Redirect as this launch read it (file name only, lower case)
const std::string& LoadedLp1Table() { return g_loadedTable; }

static std::string FileName(std::string s) {
    size_t p = s.find_last_of("\\/");
    if (p != std::string::npos) s = s.substr(p + 1);
    for (auto& c : s) c = (char)tolower((unsigned char)c);
    return s;
}

unsigned CampaignProgress() {
    __try {
        BYTE* gm = *(BYTE**)0x018520C0;
        return gm ? *(unsigned*)(gm + 0xF4) : 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
}

bool Lp1EntryReady(const StageEntry& st) {
    if (st.game != 1) return true;
    int n = 0;
    if (st.stageId.size() > 1 && isdigit((unsigned char)st.stageId[1])) n = atoi(st.stageId.c_str() + 1);
    else {  // "..._s104.txt"
        size_t p = st.lp1Table.rfind("_s");
        if (p != std::string::npos && p + 2 < st.lp1Table.size() && isdigit((unsigned char)st.lp1Table[p + 2])) n = atoi(st.lp1Table.c_str() + p + 2);
    }
    return n <= 0 || Lp1StageReady(n);
}

void BuildStageLists(std::vector<StageEntry>* lp1, std::vector<StageEntry>* lp2) {
    lp1->clear();
    lp2->clear();
    bool dev = IniInt(L"Dev", L"Enabled", 0) != 0;
    // LP1: nativePC\lpc\stages.txt (label <TAB> table <TAB> description), written by the LP1 converters
    char dir[MAX_PATH];
    WideCharToMultiByte(CP_UTF8, 0, (g_gameDir + L"\\nativePC\\lpc\\").c_str(), -1, dir, MAX_PATH, nullptr, nullptr);
    if (FILE* f = fopen((std::string(dir) + "stages.txt").c_str(), "rb")) {
        char line[1024];
        while (fgets(line, sizeof(line), f)) {
            std::string s(line);
            while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.pop_back();
            if (s.empty() || s[0] == '#') continue;
            size_t t1 = s.find('\t'), t2 = t1 == std::string::npos ? t1 : s.find('\t', t1 + 1);
            StageEntry e;
            e.game = 1;
            e.label = s.substr(0, t1);
            std::string table = t1 == std::string::npos ? "" : s.substr(t1 + 1, t2 == std::string::npos ? std::string::npos : t2 - t1 - 1);
            e.detail = t2 == std::string::npos ? "" : s.substr(t2 + 1);
            if (table.empty()) continue;  // "LP2 - Prologue": that one is in the LP2 list
            e.lp1Table = FileName(table);
            // Kit 2026-12-04: while setup still converts, a stage without its table yet stays listed (CONVERTING...)
            if (GetFileAttributesA((std::string(dir) + e.lp1Table).c_str()) == INVALID_FILE_ATTRIBUTES && !Lp1StagesBuilding()) continue;
            if (e.label.rfind("LP1 - ", 0) == 0) e.label = e.label.substr(6);
            e.episode = 1;
            e.area = 8;  // every LP1 stage borrows aArea_1_08 for now ([LP1Test] RedirectScene)
            lp1->push_back(e);
        }
        fclose(f);
    }
    // Menus 2026-11-28 (Chris: "Mission 0: NEVEC Research Facility (?) ..." looks messy): stages.txt's mission titles
    // are the PDA's (one of them a guess, marked "(?)"; Mission 1's "Akrid Hive" is its destination line). Use LP1's own
    // mission names (LP1's mission select: Prologue, A World of Ice, Stronghold Assault ...; lpc\lp1_objectives.json
    // from the player's LP1), drop "(?)", and give the lobby row a short name without the place and stage id.
    // "Mission 6 A: <title> - part 2 - Dome interior (s222)": prefix, title, " - part K", " - place", " (sNNN)".
    {
        std::map<std::string, int> parts;  // "Mission 6 A" -> stages in it
        auto prefixOf = [](const std::string& l) { size_t c = l.find(':'); return c == std::string::npos ? std::string() : l.substr(0, c); };
        for (auto& e : *lp1) { std::string p = prefixOf(e.label); if (!p.empty()) parts[p]++; }
        for (auto& e : *lp1) {
            size_t op = e.label.rfind(" (s");
            if (op != std::string::npos && e.label.back() == ')') e.stageId = e.label.substr(op + 2, e.label.size() - op - 3);
            std::string prefix = prefixOf(e.label);
            if (prefix.rfind("Mission ", 0) != 0) {  // "extra - Snowfield (s211)": as it is, without "(?)"
                size_t q = e.label.find(" (?)");
                if (q != std::string::npos) e.label.erase(q, 4);
                continue;
            }
            int m = atoi(prefix.c_str() + 8);
            std::string rest = e.label.substr(prefix.size() + 1);          // " <title> - part K - place (sNNN)"
            size_t pp = rest.find(" - part ");
            std::string tail = pp == std::string::npos ? std::string() : rest.substr(pp);   // " - part K - place (sNNN)"
            std::string title = pp == std::string::npos ? rest : rest.substr(0, pp);
            while (!title.empty() && title[0] == ' ') title.erase(0, 1);
            size_t q = title.find(" (?)");
            if (q != std::string::npos) title.erase(q, 4);
            std::string own = Lp1MissionTitle(m);
            if (!own.empty()) title = own;
            std::string partText;  // " - part K" (only when the mission has more than one stage)
            if (!tail.empty()) {
                size_t k = 8;  // after " - part "
                while (k < tail.size() && isdigit((unsigned char)tail[k])) k++;
                if (parts[prefix] > 1) partText = tail.substr(0, k);
                else tail = tail.substr(k);  // one stage: "Mission 0: Prologue - Metal facility (s223)"
            }
            e.label = prefix + ": " + title + tail;
            e.shortName = prefix + ": " + title + partText;
        }
    }
    // LP2: the area table (0x017465F8, 194 x 16 bytes: flags, episode, part, chapter, link, info, name).
    // One entry per chapter (episode + part): its first playable area. Part 0 of episode 1 is the prologue mission.
    unsigned progress = CampaignProgress();
    int lastEp = -1, lastPart = -1;
    for (unsigned i = 0; i < 0xC2; i++) {
        const BYTE* b = (const BYTE*)(0x017465F8 + i * 16);
        const char* name = *(const char* const*)(b + 12);
        if (!name || b[1] < 1 || b[1] > 6 || strncmp(name, "aArea_", 6)) continue;
        if (strstr(name, "PROLOGUE") || strstr(name, "EPILOGUE")) continue;
        static const char* kCutsceneOnly[] = {"aArea_2_18", "aArea_4_06", "aArea_6_22", "aArea_6_24", "aArea_6_25",
                                              "aArea_6_26", "aArea_6_23", "aArea_6_06", "aArea_6_27", "aArea_6_28"};
        bool cut = false;  // (Warp's list: areas that are mostly a cutscene; start the chapter after them)
        for (auto* c : kCutsceneOnly) cut |= !strcmp(c, name);
        if (cut) continue;
        if (b[1] == lastEp && b[2] == lastPart) continue;
        lastEp = b[1];
        lastPart = b[2];
        StageEntry e;
        e.game = 2;
        e.episode = b[1];
        e.area = b[3];
        e.tableIndex = (int)i;
        char label[96], detail[160];
        if (b[2] == 0) sprintf_s(label, "Episode %d  -  Prologue", b[1]);
        else sprintf_s(label, "Episode %d  -  Chapter %d", b[1], b[2]);
        sprintf_s(detail, "Starts in %s.", name);
        e.label = label;
        e.detail = detail;
        e.locked = progress && i > progress && !dev;
        lp2->push_back(e);
    }
}

// ---------------------------------------------------------------- start
// The one start call. Warp (dev\warp.cpp) does the loading: from the title it starts directly (title START by its
// result, aGuide loads the save, then requestArea; no menu keys, works in the background), with the menu macro as its
// fallback; it switches the LP1 redirect table at run time and applies the difficulty and who plays (pad / keyboard).
static std::atomic<int> g_state{(int)StartState::Idle};
static bool g_seen;        // Warp has picked our request up (its state was Menus or Loading at least once)
static ULONGLONG g_startTick;

bool StartCampaign(const StageEntry& st, int difficulty, bool pad, std::string* why) {
    if (st.locked) { *why = "Not unlocked yet: reach this chapter in the campaign first."; return false; }
    if (st.game == 1 && !Lp1EntryReady(st)) {  // Kit 2026-12-04
        *why = Lp1StagesBuilding() ? "Still converting: setup is building this stage; it unlocks by itself when done."
                                   : "Not converted: run Setup.bat again (the setup log names what failed).";
        return false;
    }
    WarpStartOptions o;  // Relay 2026-11-02
    o.difficulty = WarpDifficultyFromMenu(difficulty);
    o.pad = pad ? 0 : 1;
    o.direct = IniInt(L"UI", L"DirectStart", 1) != 0;  // 0 = always play LP2's menus with the macro (old way)
    std::string ff = IniStr(L"Rules", L"FriendlyFire", "Blowback");  // the modifiers screen ([Rules])
    o.friendlyFire = ff == "Lethal" ? 0 : ff == "Off" ? 1 : 2;       // LP2's values: 2 Blowback (its default), 0 Lethal, 1 Off
    // Tailor 2026-11-02: the CHARACTERS host rule (Modifiers panel) replaces [UI] Character; Own soldiers by default
    std::string ch = IniStr(L"Rules", L"Characters", "Own");
    o.character = ch == "Story" ? 0 : 1;
    WarpSetStartOptions(o);
    bool ok = st.game == 1 ? WarpToLp1Table(st.lp1Table, why) : WarpToLp2(st.episode, st.area, why);
    if (!ok) {
        WarpSetStartOptions(WarpStartOptions());
        if (why->empty()) *why = "Can't start that right now.";
        else (*why)[0] = (char)toupper((unsigned char)(*why)[0]);
        Log("ui: start %s refused: %s", st.label.c_str(), why->c_str());
        return false;
    }
    g_seen = false;
    g_startTick = GetTickCount64();
    g_state = (int)StartState::Running;
    char d[8];
    sprintf_s(d, "%d", difficulty);
    if (CProfileNoProgress()) CProfileRefused("ini [UI] Last*");   // Forge9m 2026-12-22: the Continue line stays the campaign's
    else {
        IniWrite(L"UI", L"LastGame", st.game == 1 ? "1" : "2");
        IniWrite(L"UI", L"LastStage", st.label.c_str());  // (Menus 2026-11-28: matched by label, or by its "(sNNN)" id)
        IniWrite(L"UI", L"LastDifficulty", d);
    }
    Log("ui: start %s (game %d, episode %d, area %d, table %s, difficulty %d = LP2 %d, %s, %s) through Warp",
        st.label.c_str(), st.game, st.episode, st.area, st.lp1Table.empty() ? "-" : st.lp1Table.c_str(), difficulty,
        o.difficulty, pad ? "controller" : "keyboard + mouse", o.direct ? "direct" : "menu macro");
    return true;
}

// Forge9 2026-12-22: CONSTRUCT's start: the editor's own session on a map (dev\construct.cpp ConstructModeStart), with
// the same loading panel as a campaign start. No [UI] Last* (the Continue line stays the campaign's), no difficulty.
bool StartConstruct(const ConstructMapChoice& m, const std::string& stem, const std::string& name, bool cont, int mission, bool pad, std::string* why) {
    if (m.game == 1) {
        StageEntry st;
        st.game = 1; st.stageId = m.key; st.lp1Table = m.lp1Table;
        if (!Lp1EntryReady(st)) { *why = "Still converting: this stage isn't built yet."; return false; }
    }
    if (!ConstructModeStart(m, stem, name, cont, mission, why)) {
        if (!why->empty()) (*why)[0] = (char)toupper((unsigned char)(*why)[0]);
        Log("ui: construct start %s refused: %s", m.key.c_str(), why->c_str());
        return false;
    }
    (void)pad;
    g_seen = false;
    g_startTick = GetTickCount64();
    g_state = (int)StartState::Running;
    Log("ui: construct start %s (%s), layout %s \"%s\" (%s, mission %d) through Warp", m.key.c_str(), m.label.c_str(), stem.c_str(), name.c_str(),
        cont ? "continue" : "new", mission);
    return true;
}

bool CanStart(std::string* why) {
    if (WarpCanStart(why)) return true;
    if (why && !why->empty()) (*why)[0] = (char)toupper((unsigned char)(*why)[0]);
    return false;
}

void StartCancel() {
    if (g_state != (int)StartState::Running) return;
    WarpCancel();
    Log("ui: start cancelled");
}

StartState StartStatus(std::string* text) {
    std::string t;
    WarpState w = WarpStatus(&t);
    if (g_state == (int)StartState::Running) {  // follow Warp until it finishes
        if (w == WarpState::Menus || w == WarpState::Loading) g_seen = true;
        else if (g_seen && w == WarpState::Done) { g_state = (int)StartState::Done; Log("ui: start done (%s)", t.c_str()); }
        else if (g_seen) { g_state = (int)StartState::Failed; Log("ui: start failed: %s", t.c_str()); }
        else if (GetTickCount64() - g_startTick > 10000) {  // queued but never picked up
            g_state = (int)StartState::Failed;
            t = "the request was not picked up";
            WarpCancel();
            Log("ui: start failed: Warp did not pick the request up within 10 s");
        }
    }
    if (text) *text = g_state == (int)StartState::Failed ? "Could not start: " + t : t;
    return (StartState)g_state.load();
}
void StartLoadProfile() { WarpProfileLoad(); }  // Relay 2026-11-02: the save, quietly, while the title shows

StartProgress StartProgressNow() {  // Relay 2026-11-02: for the loading panel
    WarpProgressInfo w = WarpProgress();
    StartProgress p;
    p.step = w.step;
    p.steps = w.steps;
    p.text = w.stepText;
    p.scene = w.scene;
    p.seconds = (float)w.seconds;
    p.direct = w.direct;
    p.fallback = w.fallback;
    return p;
}
void GameKeyboardPoll() {}  // game thread, every keyboard poll (nothing to do since the Warp switch)
void GameInit() {
    std::string red = IniStr(L"LP1Test", L"Redirect", "");
    size_t semi = red.find(';');
    if (semi != std::string::npos) red = red.substr(0, semi);
    g_loadedTable = red.empty() ? "" : FileName(red);
}

}  // namespace ui
