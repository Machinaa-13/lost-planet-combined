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
//   sNetRuleMediator 0x01852850 +0x76 difficulty (not applied yet).
#include "ui_internal.h"
#include "../dev/warp.h"
#include "../dev/shotcam.h"  // Lens 2026-11-02: door shot.hideHud
#include <atomic>
#include <cstdio>

namespace ui {

// ---------------------------------------------------------------- Flash hide, title timer
static std::atomic<bool> g_hideFlash;
void SetHideFlash(bool on) { g_hideFlash = on; }

using FlashDraw_t = void(__fastcall*)(void* self, void* edx, void* arg);
static FlashDraw_t oFlashDraw;
static void __fastcall hkFlashDraw(void* self, void* edx, void* arg) {
    if (g_hideFlash || ShotHideHud()) return;  // Lens 2026-11-02: door shot.hideHud
    oFlashDraw(self, edx, arg);
}

bool InTitle() { return strcmp(CurrentScene(), "aTitle") == 0; }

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
            if (GetFileAttributesA((std::string(dir) + e.lp1Table).c_str()) == INVALID_FILE_ATTRIBUTES) continue;
            if (e.label.rfind("LP1 - ", 0) == 0) e.label = e.label.substr(6);
            e.episode = 1;
            e.area = 8;  // every LP1 stage borrows aArea_1_08 for now ([LP1Test] RedirectScene)
            lp1->push_back(e);
        }
        fclose(f);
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
// The one start call. Warp (dev\warp.cpp, a teammate's module) does the loading: from the title it drives LP2's menus
// with the quick-start macro, switches the LP1 redirect table at run time, and warps to the exact chapter.
static std::atomic<int> g_state{(int)StartState::Idle};
static bool g_seen;        // Warp has picked our request up (its state was Menus or Loading at least once)
static ULONGLONG g_startTick;

bool StartCampaign(const StageEntry& st, int difficulty, std::string* why) {
    if (st.locked) { *why = "Not unlocked yet: reach this chapter in the campaign first."; return false; }
    bool ok = st.game == 1 ? WarpToLp1Table(st.lp1Table, why) : WarpToLp2(st.episode, st.area, why);
    if (!ok) {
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
    IniWrite(L"UI", L"LastGame", st.game == 1 ? "1" : "2");
    IniWrite(L"UI", L"LastStage", st.label.c_str());
    IniWrite(L"UI", L"LastDifficulty", d);
    Log("ui: start %s (game %d, episode %d, area %d, table %s, difficulty %d not applied yet) through Warp",
        st.label.c_str(), st.game, st.episode, st.area, st.lp1Table.empty() ? "-" : st.lp1Table.c_str(), difficulty);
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
void GameKeyboardPoll() {}  // game thread, every keyboard poll (nothing to do since the Warp switch)
void GameInit() {
    std::string red = IniStr(L"LP1Test", L"Redirect", "");
    size_t semi = red.find(';');
    if (semi != std::string::npos) red = red.substr(0, semi);
    g_loadedTable = red.empty() ? "" : FileName(red);
}

}  // namespace ui
