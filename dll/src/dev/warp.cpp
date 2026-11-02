// Warp: load a level now (developer tool + API). Notes: notes\warp.md. Header: warp.h.
//
// What a jump is (checked in the exe, notes\warp.md "How the game changes areas"):
//   sPlanetArea::requestArea(ep, ch) 0x0083B7A0 (__thiscall on g_sPlanetArea, ret 8) finds (ep, ch) in the area table
//   0x017465F8, raises mCampaignProgressNo if it's further, and calls the scene switch (vtable +0x24 = 0x0083C6D0),
//   which sets mEpisodeNo / mAreaNo / the current area index (+0xFC) and stores the requested DTI in sArea +0x3828.
//   Nothing is torn down there: the switch itself runs at the end of the next sArea update (sArea::vfunc_06
//   0x004A1F10 -> 0x004A20A0), which exits and deletes the old area (aAreaEpisodeBase::vfunc_08 0x0087C340 releases
//   its resources, Havok slots, collision, area sets, sounds) before the new one is created. A request for the area
//   that is already running recreates it too (0x004A20A0 always rebuilds the top of the stack), which is exactly how
//   the game's own pause-menu restart works: aAreaEpisodeBase::vfunc_07 0x0087BB52 calls
//   requestArea(mEpisodeNo, mAreaNo). aCampaignResult (0x0089FF30 state 2) uses the same call for the next chapter.
//   So a warp from gameplay = the game's own restart / next-chapter call, made from our hook at the start of the
//   sPlanetArea update (0x0083C610, __thiscall, no args, plain ret) on the game thread.
#include "warp.h"
#include "quickstart.h"
#include "../lpc.h"
#include "../door/door.h"
#include "spawn.h"  // Armory 2026-11-02
#include "imgui.h"
#include <cctype>
#include <cstdio>
#include <cstring>

bool Lp1SetTable(const std::string& tables);  // lp1_redirect.cpp
std::string Lp1CurrentTable();

namespace {

// ---------------------------------------------------------------- game addresses
constexpr DWORD kAreaTable = 0x017465F8;  // 16-byte entries: flags, episode, part, chapter, link[4], info[4], class name*
constexpr int kAreaCount = 0xC2;
BYTE** const g_ppPlanetArea = (BYTE**)0x018D0CD4;
BYTE** const g_ppGameManager = (BYTE**)0x018520C0;
using RequestArea_t = void(__thiscall*)(void* self, unsigned episode, unsigned chapter);
const RequestArea_t RequestArea = (RequestArea_t)0x0083B7A0;
using AreaMove_t = void(__fastcall*)(BYTE* self, void* edx);
AreaMove_t oAreaMove;
AreaMove_t oAreaExit;          // aAreaEpisodeBase::vfunc_08 0x0087C340 (__thiscall, no args, plain ret): area exit
volatile LONG g_exits;         // how many campaign areas have exited
LONG g_exitsAtRequest;         // g_exits when the current warp was requested
int g_retries;
bool g_fromArea;               // the warp was requested inside a campaign area (its exit is what we wait for)

const char* AreaName(int i) {
    if (i < 0 || i >= kAreaCount) return nullptr;
    return *(const char**)(kAreaTable + i * 16 + 12);
}
int FindArea(int ep, int ch) {
    for (int i = 1; i < kAreaCount; i++) {
        const BYTE* e = (const BYTE*)(kAreaTable + i * 16);
        if (e[1] == ep && e[3] == ch && AreaName(i)) return i;
    }
    return -1;
}

// ---------------------------------------------------------------- state
CRITICAL_SECTION g_lock;
bool g_have;          // a request is queued for the game thread
bool g_force;         // experiment (LPC.warp "direct"): requestArea in any scene, no menu macro
WarpLevel g_req;      // the queued request
WarpLevel g_target;   // what we're loading / last loaded
bool g_haveLast;
WarpLevel g_last;
WarpState g_state = WarpState::Idle;
std::string g_text = "idle";
double g_since, g_sceneSince;
bool g_sawMacro;
std::string g_lastScene;

double Now() {
    static LARGE_INTEGER f;
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return (double)c.QuadPart / (double)f.QuadPart;
}

void SetState(WarpState s, const std::string& text) {  // under g_lock
    g_state = s;
    g_text = text;
    Log("warp: %s", text.c_str());
}

std::wstring Wide(const std::string& s) {
    wchar_t w[1024];
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w, 1024);
    return w;
}

bool StartsWith(const std::string& s, const char* p) { return s.rfind(p, 0) == 0; }

// a campaign area (incl. its cutscenes and the results / game-over screens): a warp goes straight through requestArea
bool InCampaign() {
    std::string scene = CurrentScene(), area = CurrentArea();
    auto campaignArea = [](const std::string& a) {
        return StartsWith(a, "aArea_") && !StartsWith(a, "aArea_ONLINE") && !StartsWith(a, "aArea_BLOODY") &&
               !StartsWith(a, "aArea_TUTOREAL");
    };
    if (campaignArea(scene)) return true;
    // CurrentArea() keeps the area only through aEvent; the results / game-over screens are their own scenes
    return scene == "aCampaignResult" || scene == "aGameOver" || (scene == "aEvent" && campaignArea(area));
}

bool IsLp1Area(const WarpLevel& l) { return l.episode == 1 && l.chapter == 8; }  // the area LP1 stages borrow

// ---------------------------------------------------------------- campaign progress (same as overlay.cpp's unlock)
bool ReadProgress(unsigned* out) {
    __try {
        BYTE* gm = *g_ppGameManager;
        if (!gm) return false;
        *out = *(unsigned*)(gm + 0xF4);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
void WriteProgress(unsigned index) {
    __try {
        BYTE* gm = *g_ppGameManager;
        if (!gm) return;
        ((void(__thiscall*)(void*, unsigned))0x007DDEB0)(gm, index);  // mCampaignProgressNo setter
        BYTE* rule = *(BYTE**)0x01852850;                               // sNetRuleMediator: the lobby record copy
        void* net = *(void**)0x01852144;
        if (rule && net) {
            unsigned slot = ((unsigned(__fastcall*)(void*))0x008029C0)(net);
            if (slot < 16) *(WORD*)(rule + 0x1A8 + slot * 0x7C) = (WORD)index;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

// The area on top of sPlanetArea's scene stack is `want`, it has finished loading (cArea +0x20, set by
// sArea::vfunc_06 0x004A1F10 once the area's ready check passes and it has started) and no switch is pending (+0x3828).
// Stack: mpArea[8] at +0x382C, mAreaPt at +0x3824. An aEvent cutscene on top counts as not there yet.
bool TopAreaReady(BYTE* pa, const char* want) {
    __try {
        if (*(void**)(pa + 0x3828)) return false;
        unsigned n = *(unsigned*)(pa + 0x3824);
        if (n == 0 || n > 8) return false;
        BYTE* top = *(BYTE**)(pa + 0x382C + (n - 1) * 4);
        if (!top || !*(top + 0x20)) return false;
        using GetDti_t = BYTE*(__thiscall*)(void*);
        BYTE* dti = ((GetDti_t)(*(void***)top)[4])(top);  // vtable slot 4 = getDTI
        const char* name = dti ? *(const char**)(dti + 4) : nullptr;
        return name && !strcmp(name, want);
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

bool SwitchPending(BYTE* pa) {  // a scene switch is requested and hasn't run yet (sArea +0x3828)
    __try { return *(void**)(pa + 0x3828) != nullptr; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

bool CallRequestArea(BYTE* planetArea, int ep, int ch) {
    __try {
        RequestArea(planetArea, (unsigned)ep, (unsigned)ch);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// ---------------------------------------------------------------- game thread
// Point the LP1 redirect at the level's tables (LP2 targets: none) and remember it in LPC.ini, so a restart and the
// screenshot names (shot.cpp) agree with what is loaded.
bool SameTables(const std::string& x, const std::string& y);  // below: same table set, file names compared
bool ApplyTables(const WarpLevel& l) {
    std::string want = IsLp1Area(l) ? l.table : std::string();
    if (!SameTables(Lp1CurrentTable(), want) && !Lp1SetTable(want)) return false;  // every ";"-separated table, extras added by lp1_redirect
    WritePrivateProfileStringW(L"LP1Test", L"Redirect", Wide(want).c_str(), (g_gameDir + L"\\LPC.ini").c_str());
    return true;
}

void Direct(BYTE* planetArea, const WarpLevel& l) {  // under g_lock
    if (!ApplyTables(l)) { SetState(WarpState::Failed, "failed: LP1 table not found: " + l.table); return; }
    unsigned before = 0;
    bool havePro = ReadProgress(&before);
    g_exitsAtRequest = g_exits;
    g_fromArea = StartsWith(CurrentScene(), "aArea_") || CurrentScene() == std::string("aEvent");
    if (!CallRequestArea(planetArea, l.episode, l.chapter)) {
        SetState(WarpState::Failed, "failed: requestArea raised an exception");
        return;
    }
    unsigned after = 0;
    if (havePro && ReadProgress(&after) && after != before) {
        WriteProgress(before);  // a warp is not progress: keep the save's furthest chapter as it was
        Log("warp: campaign progress put back %u -> %u", after, before);
    }
    g_target = l;
    g_last = l;
    g_haveLast = true;
    g_since = Now();
    g_retries = 0;
    char buf[200];
    sprintf_s(buf, "loading %s (%s)", l.label.c_str(), AreaName(FindArea(l.episode, l.chapter)));
    SetState(WarpState::Loading, buf);
}

void Tick(BYTE* planetArea) {
    double now = Now();
    std::string scene = CurrentScene();
    if (scene != g_lastScene) { g_lastScene = scene; g_sceneSince = now; }
    EnterCriticalSection(&g_lock);
    if (g_have) {
        g_have = false;
        WarpLevel l = g_req;
        bool force = g_force;
        g_force = false;
        if (InCampaign() || force) {
            Direct(planetArea, l);
        } else if (scene == "aTitle") {
            // the menus do the session set-up (offline, rule, partners): the macro plays them, with the new table on
            if (!ApplyTables(l)) {
                SetState(WarpState::Failed, "failed: LP1 table not found: " + l.table);
            } else {
                g_target = l;
                g_last = l;
                g_haveLast = true;
                g_since = now;
                g_sawMacro = false;
                QuickStartRequest(true);
                SetState(WarpState::Menus, "starting from the title: " + l.label);
            }
        } else {
            SetState(WarpState::Failed, "failed: not in gameplay or on the title screen (scene " + scene + ")");
        }
    }
    if (g_state == WarpState::Menus) {
        if (QuickStartActive()) g_sawMacro = true;
        if (g_sawMacro && QuickStartFinished()) {
            const char* want = AreaName(FindArea(g_target.episode, g_target.chapter));
            if (want && CurrentArea() != std::string(want)) Direct(planetArea, g_target);  // e.g. an LP2 chapter: one more hop
            else SetState(WarpState::Done, "in " + g_target.label + " (via the menus)");
        } else if (g_sawMacro && !QuickStartActive()) {
            char st[160];
            QuickStartStatusText(st, sizeof(st));
            SetState(WarpState::Failed, std::string("failed: quick start ") + st);
        } else if (!g_sawMacro && now - g_since > 10.0) {
            SetState(WarpState::Failed, "failed: the menu macro didn't start (game window in the background?)");
        }
    } else if (g_state == WarpState::Loading) {
        const char* want = AreaName(FindArea(g_target.episode, g_target.chapter));
        // the old area really went (a reload of the same area included); from the results / title screens there is
        // no campaign area to exit, so only the new area's readiness counts
        bool exited = g_exits != g_exitsAtRequest || !g_fromArea;
        bool pending = SwitchPending(planetArea);
        if (!exited && !pending && now - g_since > 0.5 && g_retries < 3) {
            // something replaced our request before the switch ran (an area script starting an event, say): ask again
            g_retries++;
            Log("warp: the switch didn't happen (scene %s), requesting again (%d)", scene.c_str(), g_retries);
            CallRequestArea(planetArea, g_target.episode, g_target.chapter);
            g_since = now;
        } else if (want && exited && TopAreaReady(planetArea, want)) {
            char buf[200];
            sprintf_s(buf, "in %s after %.1f s", g_target.label.c_str(), now - g_since);
            SetState(WarpState::Done, buf);
        } else if (now - g_since > 300.0) {  // long enough for an unskipped opening cutscene
            SetState(WarpState::Failed, "failed: the area didn't load within 300 s (scene " + scene + ")");
        }
    }
    LeaveCriticalSection(&g_lock);
}

// Scripted tests: a text file game\LP2\LPC.warp with one command ("lp1 104", "lp2 2 1", "table redirect_x.txt",
// "reload") is run and deleted (checked twice a second, [Dev] Enabled=1 only). Lets test scripts and other sessions
// warp without clicking through the picker.
void PollCommandFile() {
    static double next;
    double now = Now();
    if (now < next) return;
    next = now + 0.5;
    if (!DevEnabled()) return;
    std::wstring path = g_gameDir + L"\\LPC.warp";
    if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) return;
    char line[256] = {};
    if (FILE* f = _wfopen(path.c_str(), L"rb")) { fgets(line, sizeof(line), f); fclose(f); }
    DeleteFileW(path.c_str());
    if (DoorEnabled() && _strnicmp(line, "direct", 6)) {  // dev door on ("direct" stays here: an experiment): the line goes through the door's queue (logged, claim-checked, one at a time)
        std::string l(line), why;
        while (!l.empty() && (l.back() == '\n' || l.back() == '\r' || l.back() == ' ')) l.pop_back();
        if (!l.empty() && !DoorSubmitText("warp " + l, "LPC.warp", &why)) Log("warp: LPC.warp '%s' refused: %s", l.c_str(), why.c_str());
        return;
    }
    char cmd[32] = {}, arg[200] = {};
    int a = 0, b = 0;
    sscanf_s(line, "%31s", cmd, (unsigned)sizeof(cmd));
    std::string why;
    bool ok = false;
    if (!_stricmp(cmd, "lp1") && sscanf_s(line, "%*s %d", &a) == 1) ok = WarpToLp1(a, &why);
    else if (!_stricmp(cmd, "lp2") && sscanf_s(line, "%*s %d %d", &a, &b) == 2) ok = WarpToLp2(a, b, &why);
    else if (!_stricmp(cmd, "table") && sscanf_s(line, "%*s %199s", arg, (unsigned)sizeof(arg)) == 1) ok = WarpToLp1Table(arg, &why);
    else if (!_stricmp(cmd, "reload")) ok = WarpReload(&why);
    else if (!_stricmp(cmd, "direct") && sscanf_s(line, "%*s %d %d", &a, &b) == 2 && FindArea(a, b) >= 0) {
        // experiment: requestArea from any scene (e.g. the title), skipping the menus' session set-up
        WarpLevel l;
        l.label = "direct " + std::to_string(a) + "-" + std::to_string(b);
        l.episode = a;
        l.chapter = b;
        if (a == 1 && b == 8) l.table = Lp1CurrentTable();
        EnterCriticalSection(&g_lock);
        g_req = l;
        g_have = g_force = ok = true;
        LeaveCriticalSection(&g_lock);
    }
    else why = "unknown command";
    Log("warp: LPC.warp '%s': %s%s", cmd, ok ? "queued" : "refused: ", ok ? "" : why.c_str());
}

void __fastcall hkAreaExit(BYTE* self, void* edx) {
    LONG n = InterlockedIncrement(&g_exits);
    if (g_state == WarpState::Loading) Log("warp: area exit %ld (old area going)", n);
    oAreaExit(self, edx);
}

void __fastcall hkAreaMove(BYTE* self, void* edx) {
    SpawnFrame();     // Armory 2026-11-02: queued spawn / give-weapon requests (dev\spawn.cpp)
    DoorSafePoint();  // dev door: queued changes are applied here, one per frame, before the area update
    PollCommandFile();
    Tick(self);
    oAreaMove(self, edx);
}

// ---------------------------------------------------------------- level list
CRITICAL_SECTION g_listLock;
bool g_built;
std::vector<WarpLevel> g_levels, g_levelsTests;

std::string GameDirA() {
    char buf[MAX_PATH];
    WideCharToMultiByte(CP_UTF8, 0, g_gameDir.c_str(), -1, buf, MAX_PATH, nullptr, nullptr);
    return buf;
}

std::string FileOf(const std::string& t) {
    size_t s = t.find_last_of("\\/");
    return s == std::string::npos ? t : t.substr(s + 1);
}

// A table set as in stages.txt / [LP1Test] Redirect ("lpc\\a.txt;lpc\\b.txt": since 2026-11-01 a stage can carry its
// scenery table plus its LP1 sound table) as lower-case file names, in order.
std::vector<std::string> Files(const std::string& tables) {
    std::vector<std::string> out;
    for (size_t a = 0; a <= tables.size();) {
        size_t b = tables.find(';', a);
        if (b == std::string::npos) b = tables.size();
        std::string t = tables.substr(a, b - a);
        while (!t.empty() && (t.back() == ' ' || t.back() == '\t')) t.pop_back();
        while (!t.empty() && (t.front() == ' ' || t.front() == '\t')) t.erase(t.begin());
        if (!t.empty()) {
            t = FileOf(t);
            for (auto& c : t) c = (char)tolower((unsigned char)c);
            out.push_back(t);
        }
        a = b + 1;
    }
    return out;
}
bool SameTables(const std::string& x, const std::string& y) { return Files(x) == Files(y); }

int StageFrom(const std::string& label, const std::string& file) {  // "(s104)" in the label, else "_s104.txt"
    size_t p = label.find("(s");
    if (p != std::string::npos && p + 5 < label.size() && isdigit((unsigned char)label[p + 2])) return atoi(label.c_str() + p + 2);
    p = file.rfind("_s");
    if (p != std::string::npos && p + 2 < file.size() && isdigit((unsigned char)file[p + 2])) return atoi(file.c_str() + p + 2);
    return 0;
}

void Build() {
    std::string dir = GameDirA() + "\\nativePC\\lpc\\";
    std::vector<std::string> files;
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA((dir + "redirect_*.txt").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do files.push_back(fd.cFileName); while (FindNextFileA(h, &fd));
        FindClose(h);
    }
    auto exists = [&](const std::string& f) {
        for (auto& a : files) if (!_stricmp(a.c_str(), f.c_str())) return true;
        return false;
    };
    // nativePC\lpc\stages.txt: "label <TAB> table <TAB> description", campaign order; empty table = plain LP2 prologue
    if (FILE* f = fopen((dir + "stages.txt").c_str(), "rb")) {
        char line[1024];
        while (fgets(line, sizeof(line), f)) {
            std::string s(line);
            while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.pop_back();
            if (s.empty() || s[0] == '#') continue;
            size_t t1 = s.find('\t'), t2 = t1 == std::string::npos ? t1 : s.find('\t', t1 + 1);
            WarpLevel l;
            l.label = s.substr(0, t1);
            // the table column may hold several tables ("lpc\a.txt;lpc\b.txt"): keep them all, in order (first match wins)
            std::vector<std::string> set = Files(t1 == std::string::npos ? "" : s.substr(t1 + 1, t2 == std::string::npos ? std::string::npos : t2 - t1 - 1));
            l.what = t2 == std::string::npos ? "" : s.substr(t2 + 1);
            bool missing = false;
            for (auto& f : set) {
                if (!exists(f)) { missing = true; Log("warp: stages.txt: %s: table %s not found, row skipped", l.label.c_str(), f.c_str()); }
                l.table += (l.table.empty() ? "lpc\\" : ";lpc\\") + f;
            }
            if (missing) continue;
            if (!set.empty()) l.lp1Stage = StageFrom(l.label, set[0]);
            g_levels.push_back(l);
        }
        fclose(f);
    }
    bool havePrologue = false;
    for (auto& l : g_levels) if (l.table.empty()) havePrologue = true;
    if (!havePrologue) g_levels.insert(g_levels.begin(), WarpLevel{"LP2 - Prologue (aArea_1_08)", "LP2's own first area.", "", 1, 8, 0, false});
    // LP2 chapters from the area table (episodes 1-6, without the prologue / epilogue cutscene entries)
    static const char* kCutsceneOnly[] = {"aArea_2_18", "aArea_4_06", "aArea_6_22", "aArea_6_24", "aArea_6_25",
                                          "aArea_6_26", "aArea_6_23", "aArea_6_06", "aArea_6_27", "aArea_6_28"};
    for (int i = 1; i < kAreaCount; i++) {
        const BYTE* e = (const BYTE*)(kAreaTable + i * 16);
        const char* nm = AreaName(i);
        if (!nm || e[1] < 1 || e[1] > 6 || e[3] == 0 || e[3] == 99) continue;
        if (e[1] == 1 && e[3] == 8 && havePrologue) continue;  // listed above as "LP2 - Prologue"
        bool dup = false;
        for (auto& l : g_levels) dup |= l.lp1Stage == 0 && l.episode == e[1] && l.chapter == e[3] && l.table.empty() && !(e[1] == 1 && e[3] == 8);
        if (dup) continue;  // the table's last row repeats aArea_1_01 as a fallback
        bool cut = false;
        for (auto* c : kCutsceneOnly) cut |= !strcmp(c, nm);
        char label[160];
        sprintf_s(label, "LP2 - Episode %d, part %d - %s%s", e[1], e[2], nm, cut ? " (cutscene)" : "");
        WarpLevel l;
        l.label = label;
        l.what = cut ? "LP2 chapter that is mostly a cutscene." : "LP2's own chapter, unchanged.";
        l.episode = e[1];
        l.chapter = e[3];
        g_levels.push_back(l);
    }
    g_levelsTests = g_levels;
    for (auto& f : files) {
        bool known = false;
        for (auto& l : g_levels)
            for (auto& x : Files(l.table)) known |= !_stricmp(x.c_str(), f.c_str());
        if (known) continue;
        WarpLevel l;
        l.label = "test: " + f;
        l.what = "Developer test table (notes\\lp1-map-test*.md).";
        l.table = "lpc\\" + f;
        l.lp1Stage = StageFrom("", f);
        l.test = true;
        g_levelsTests.push_back(l);
    }
    g_built = true;
    Log("warp: %u levels (%u with test tables)", (unsigned)g_levels.size(), (unsigned)g_levelsTests.size());
}

std::string Lower(std::string s) {
    for (auto& c : s) c = (char)tolower((unsigned char)c);
    return s;
}

// ---------------------------------------------------------------- picker (the overlay's Quick start section)
int g_pick = -1;
bool g_showTests;

void Preselect(const std::vector<WarpLevel>& list) {
    if (g_pick >= 0 && g_pick < (int)list.size()) return;
    g_pick = 0;
    EnterCriticalSection(&g_lock);
    bool haveLast = g_haveLast;
    WarpLevel last = g_last;
    LeaveCriticalSection(&g_lock);
    std::string cur = Lp1CurrentTable();
    for (int i = 0; i < (int)list.size(); i++) {
        if (haveLast ? (list[i].label == last.label) : (!cur.empty() && SameTables(list[i].table, cur))) { g_pick = i; break; }
    }
}

void LoadPick(const std::vector<WarpLevel>& list) {
    if (g_pick < 0 || g_pick >= (int)list.size()) return;
    std::string why;
    if (WarpTo(list[g_pick], &why)) {
        OverlaySetOpen(false);  // close the overlay so the level starts with the game's input
    } else {
        EnterCriticalSection(&g_lock);
        SetState(WarpState::Failed, "not started: " + why);
        LeaveCriticalSection(&g_lock);
    }
}

}  // namespace

// ================================================================ API
unsigned AreaExitCount() { return (unsigned)g_exits; }  // lp1_area_script.cpp: re-decide per area instance

const std::vector<WarpLevel>& WarpLevels(bool withTests) {
    EnterCriticalSection(&g_listLock);
    if (!g_built) Build();
    LeaveCriticalSection(&g_listLock);
    return withTests ? g_levelsTests : g_levels;
}

bool WarpCanStart(std::string* why) {
    std::string scene = CurrentScene();
    if (InCampaign() || scene == "aTitle") {
        if (scene == "aTitle" && QuickStartActive()) { if (why) *why = "the menu macro is already running"; return false; }
        return true;
    }
    if (why) *why = "only from gameplay (a campaign area) or the title screen; now in " + scene;
    return false;
}

bool WarpTo(const WarpLevel& level, std::string* why) {
    if (FindArea(level.episode, level.chapter) < 0) { if (why) *why = "no such area"; return false; }
    if (!oAreaMove) { if (why) *why = "warp not installed"; return false; }
    if (!WarpCanStart(why)) return false;
    EnterCriticalSection(&g_lock);
    g_req = level;
    g_have = true;
    g_text = "queued: " + level.label;
    LeaveCriticalSection(&g_lock);
    Log("warp: request %s (ep %d ch %d, table '%s') in scene %s", level.label.c_str(), level.episode, level.chapter,
        level.table.c_str(), CurrentScene());
    return true;
}

bool WarpToLp2(int episode, int chapter, std::string* why) {
    for (auto& l : WarpLevels(false))
        if (l.lp1Stage == 0 && l.table.empty() && l.episode == episode && l.chapter == chapter) return WarpTo(l, why);
    WarpLevel l;  // not in the list (e.g. a cutscene entry): still allowed if the area table has it
    char label[64];
    const char* nm = AreaName(FindArea(episode, chapter));
    sprintf_s(label, "LP2 - %s", nm ? nm : "?");
    l.label = label;
    l.episode = episode;
    l.chapter = chapter;
    return WarpTo(l, why);
}

bool WarpToLp1(int stage, std::string* why) {
    for (auto& l : WarpLevels(true))
        if (l.lp1Stage == stage && !l.test) return WarpTo(l, why);
    for (auto& l : WarpLevels(true))
        if (l.lp1Stage == stage) return WarpTo(l, why);
    if (why) { char b[64]; sprintf_s(b, "no LP1 stage s%d in stages.txt", stage); *why = b; }
    return false;
}

bool WarpToLp1Table(const std::string& table, std::string* why) {
    // a whole set ("lpc\a.txt;lpc\b.txt", e.g. Lp1CurrentTable()) matches the level with exactly that set; a single
    // file also matches the level whose set contains it (e.g. the scenery table of a stage that also has a sound table)
    std::vector<std::string> want = Files(table);
    if (want.empty()) { if (why) *why = "no table given"; return false; }
    for (auto& l : WarpLevels(true))
        if (!l.table.empty() && Files(l.table) == want) return WarpTo(l, why);
    if (want.size() == 1)
        for (auto& l : WarpLevels(true))
            for (auto& x : Files(l.table))
                if (x == want[0]) return WarpTo(l, why);
    // Tester 2026-11-02: any other set whose files all exist under nativePC\lpc loads as an ad-hoc LP1 level
    // (e.g. "table redirect_x.txt;redirect_env_full_s131.txt;redirect_sound_s131.txt" from LPC.warp)
    WarpLevel l;
    for (auto& f : want) {
        if (GetFileAttributesW((g_gameDir + L"\\nativePC\\lpc\\" + Wide(f)).c_str()) == INVALID_FILE_ATTRIBUTES) {
            if (why) *why = "table not found under nativePC\\lpc: " + f;
            return false;
        }
        l.table += (l.table.empty() ? "lpc\\" : ";lpc\\") + f;
    }
    l.label = "LP1 tables " + l.table;
    l.lp1Stage = StageFrom(l.label, want[0]);
    l.test = true;
    return WarpTo(l, why);
}

bool WarpReload(std::string* why) {
    EnterCriticalSection(&g_lock);
    bool have = g_haveLast;
    WarpLevel l = g_last;
    LeaveCriticalSection(&g_lock);
    if (!have) {  // nothing warped yet: reload what is loaded
        std::string t = Lp1CurrentTable();
        if (!t.empty()) return WarpToLp1Table(t, why);
        return WarpToLp2(1, 8, why);
    }
    return WarpTo(l, why);
}

WarpState WarpStatus(std::string* text) {
    EnterCriticalSection(&g_lock);
    WarpState s = g_state;
    if (text) *text = g_text;
    LeaveCriticalSection(&g_lock);
    return s;
}

void WarpCancel() {
    EnterCriticalSection(&g_lock);
    g_have = false;
    if (g_state == WarpState::Menus) QuickStartRequest(false);
    if (g_state == WarpState::Menus || g_state == WarpState::Loading) SetState(WarpState::Idle, "cancelled");
    LeaveCriticalSection(&g_lock);
}

void WarpInstall() {
    InitializeCriticalSection(&g_lock);
    InitializeCriticalSection(&g_listLock);
    HookCode((void*)0x0083C610, (void*)hkAreaMove, (void**)&oAreaMove, "sPlanetArea update 0x0083C610 (warp)");
    HookCode((void*)0x0087C340, (void*)hkAreaExit, (void**)&oAreaExit, "aAreaEpisodeBase exit 0x0087C340 (warp)");
    Log("warp: installed");
}

// ================================================================ UI
static void StatusLine() {
    std::string t;
    WarpState s = WarpStatus(&t);
    ImVec4 col = s == WarpState::Failed ? ImVec4(1.f, 0.45f, 0.35f, 1.f)
               : s == WarpState::Done ? ImVec4(0.6f, 0.9f, 0.6f, 1.f) : ImVec4(0.85f, 0.85f, 0.85f, 1.f);
    ImGui::PushTextWrapPos(0.f);
    ImGui::TextColored(col, "Load: %s", t.c_str());
    ImGui::PopTextWrapPos();
}

void WarpPanel() {
    ImGui::NewLine();  // the Quick start buttons above end with SameLine
    ImGui::SeparatorText("Load a level");
    const auto& list = WarpLevels(g_showTests);
    if (list.empty()) { ImGui::TextDisabled("(no levels: nativePC\\lpc\\stages.txt missing?)"); return; }
    Preselect(list);
    ImGui::SetNextItemWidth(-FLT_MIN);
    if (ImGui::BeginCombo("##level", list[g_pick].label.c_str(), ImGuiComboFlags_HeightLarge)) {
        for (int i = 0; i < (int)list.size(); i++) {
            if (i > 0 && list[i].table.empty() && !list[i - 1].table.empty()) ImGui::Separator();  // LP1 stages | LP2 chapters
            if (ImGui::Selectable(list[i].label.c_str(), i == g_pick)) g_pick = i;
            if (i == g_pick && ImGui::IsWindowAppearing()) ImGui::SetScrollHereY(0.5f);
            if (ImGui::IsItemHovered() && !list[i].what.empty()) ImGui::SetTooltip("%s", list[i].what.c_str());
        }
        ImGui::EndCombo();
    }
    const WarpLevel& l = list[g_pick];
    std::string why;
    bool can = WarpCanStart(&why);
    if (!can) ImGui::BeginDisabled();
    if (ImGui::Button("Load now")) LoadPick(list);
    if (!can) ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("%s", can ? "In gameplay: loads at once. On the title screen: plays the menus, then loads." : why.c_str());
    ImGui::SameLine();
    if (!can) ImGui::BeginDisabled();
    if (ImGui::Button("Reload level")) {  // the last level loaded (or what is loaded now)
        std::string r;
        if (WarpReload(&r)) OverlaySetOpen(false);
        else { EnterCriticalSection(&g_lock); SetState(WarpState::Failed, "not started: " + r); LeaveCriticalSection(&g_lock); }
    }
    if (!can) ImGui::EndDisabled();
    ImGui::SameLine();
    bool restartable = IsLp1Area(l);
    if (!restartable) ImGui::BeginDisabled();
    if (ImGui::Button("Restart into it")) QuickStartRestartInto(Wide(l.table).c_str());
    if (!restartable) ImGui::EndDisabled();
    ImGui::SameLine();
    bool tests = g_showTests;
    if (ImGui::Checkbox("Test tables", &tests)) { g_showTests = tests; g_pick = -1; }
    if (!l.what.empty()) ImGui::TextWrapped("%s", l.what.c_str());
    StatusLine();
}
