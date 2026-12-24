// Action Report after every mission / chapter (Atrium, 2026-11-02; Chris: a Halo carnage report replacing LP2's results
// screen). Notes: notes\ingame-menu.md "Action Report". Under [UI] NewPause.
//
// LP2: when the scene is aCampaignResult (its results flow, 0x0089FF30), LP2's result screens (uIdAreaResult /
// uIdChapterResult / uIdMissionComplete) are hidden and get no input, and ours shows. The scene keeps running, so its
// bookkeeping and saving stay LP2's (save notices become Relay's corner toasts).
// Results 2026-11-06: NEXT LEVEL ends LP2's result screens through their own state (no synthetic presses: the screens
// read sPlanetFlash's menu command bits, which never saw the old sPlanetPad +0x7B8 trigger): uIdAreaResult -> state 2
// (as its Continue does), uIdChapterResult -> the answer 'continue' (as its question gives). LP2's own flow then
// decides where (exit 2: requestArea(next)). QUIT TO MAIN MENU answers 'save and quit' and, at the flow's exit (after
// the save), switches to aTitle. The report also shows LP2's rank (area rank uIdAreaResult +0x2AC per row, 0 S .. 4 D;
// at a chapter end the chapter rank 0x00EC29B0) big, Halo style. Details: hkResultUpd / DriveResults below.
// RESTART MISSION is the Start menu's (ui_ingame.cpp). CHANGE LOADOUT opens Tailor's screen (ui_custom.cpp) over the
// report and comes back to it.
// LP1 stages (Forge's mission runtime, src\lp1\mission.h): when its status says the mission is cleared, ours shows and
// Forge's own "Mission complete" panel is closed; NEXT LEVEL = Lp1MissionNextNow.
#include "ui_internal.h"
#include "ui_ingame.h"
#include "ui_custom.h"
#include "../lp1/mission.h"
#include "../lp1/lp1_voice.h"   // Cine2 2026-11-06: Lp1VoiceReportOpened (LP1 results theme with the report)
#include "../lp1/lp1_marks.h"   // Results 2026-11-08: LP1 target marks
#include "../lp1/lp1_flow.h"    // Flow 2026-11-24: LP1's flow between missions (report, closing demos, intermission)
#include "ui_map.h"             // Results 2026-11-08: MapRecordRank (best LP1 rank per stage, Atlas3)
#include "../door/json.h"
#include "../rebuild/rebuild.h"
#include "../lp2_locks.h"   // Hang 2026-11-25: Lp2LockSnap / Lp2LockFault
#include "../dev/construct_profile.h"   // Forge9m 2026-12-22: Construct writes no marks / ranks
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <mutex>

namespace {
using namespace ui;
typedef unsigned char u8;

bool g_on;
std::atomic<bool> g_up;            // the report shows
std::atomic<int> g_req;            // 1 next, 2 quit (game thread), 3 restart
std::atomic<int> g_busy;           // the action running: 1 next, 2 quit, 3 restart
bool g_lp1;                        // the report is for an LP1 mission
int g_sel;
float g_t;
int g_lastGauge = -1;              // Battle Gauge % last seen in gameplay
ULONGLONG g_pressTick, g_busyTick;
bool g_wasCleared;
std::atomic<bool> g_release;       // the player picked: let LP2's results flow leave the scene
std::atomic<bool> g_holding;       // we are holding it at its exit
bool g_holdOk;                     // the hold hook is in (else today's behaviour: LP2 moves on by itself)
bool g_test;                       // opened by the door in gameplay (look only)
ULONGLONG clearTick;               // lead 2026-11-03: when the LP1 clear was seen (the report opens ReportDelay s later)
bool g_gaveBack;                   // (unused since Results 2026-11-06: LP2's screens are never given back)
// Results 2026-11-06: driving LP2's results flow, and LP2's rank for the chapter
std::atomic<bool> g_drive;         // NEXT / QUIT picked: run LP2's result screens out through their timeout paths
std::atomic<bool> g_quit;          // QUIT picked (LP2): at the flow's exit go to the title instead of the next chapter
std::atomic<int> g_rank{-1};       // LP2's rank index for the local player (0 S, 1 A, 2 B, 3 C, 4 D), -1 not known
std::atomic<int> g_rankScore{-1};  // LP2's results score (uIdAreaResult's formula 0x00E7DA10)
std::atomic<int> g_rankNext{-1};   // the score the next better rank needs (this area's table row), -1 at S
std::atomic<int> g_chapterRank{-1};  // at a chapter end: LP2's chapter rank (0 S .. 4 D), else -1
std::atomic<int> g_flowState{-1};  // aCampaignResult state | sub-state << 8 | inner state << 16 (door ui.resultsstate)
ULONGLONG g_driveTick;             // when the drive started
std::atomic<bool> g_forceExit;     // last resort: put aCampaignResult into its exit 2 (next chapter)
u8* g_crFor;                       // the chapter result seen, and since when (hkResultUpd)
ULONGLONG g_crSeen;
u8* g_arDone;                      // the screens answered in this results scene (reset by Open)
u8* g_crDone;
const char* kRankLetter[5] = {"S", "A", "B", "C", "D"};

struct Report {
    StatsSnapshot s;
    std::vector<Challenge> ch;
    std::string title, sub;
    int gauge = -1;
    // Results 2026-11-08: LP1 missions: our rank and the target marks
    int lp1Rank = -1, lp1Score = -1, lp1Next = -1;   // rank 0 S .. 4 D; the score; the next better rank's score
    std::string word;                                // the mission's target-mark word ("EARTH"), empty = none
    unsigned runBits = 0, everBits = 0;              // letters found this run / in any run on this level (bit n = letter n)
};
std::mutex g_lock;
Report g_rep;

template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
int GaugeNow() {  // cockpit (local player record +0x6BC) +0x90 value, +0x94 shown; x 0x016F7C08 = percent
    u8* rec = nullptr; u8* ck = nullptr; u8 shown = 0; int v = 0; float k = 0.f;
    if (!Rd((void*)0x01852078, &rec) || !rec || !Rd(rec + 0x6BC, &ck) || !ck || !Rd(ck + 0x94, &shown) || !shown) return -1;
    if (!Rd(ck + 0x90, &v) || !Rd((void*)0x016F7C08, &k)) return -1;
    int p = (int)(v * k);
    return p < 0 ? 0 : p > 100 ? 100 : p;
}
// Results 2026-11-06: (PressDecide removed. The decide trigger sPlanetPad +0x7B8 bit 0x10000000 is what LP2's alert box
// reads (0x00E79F10); the result screens read sPlanetFlash +0x320 = its cMenuCommand (+0xCC) trigger word +0x254, which
// 0x00F80720 builds every frame from the per-pad trigger words (sPad end + n * 0x68 + 8) and the keyboard, so our
// presses never reached them: LP2's results flow only ever moved on by its own timers.)
bool UnitLive(const u8* u) {  // MT unit pointer still alive (what LP2 checks before using one: (+4 & 7) is 1 or 2)
    unsigned f = 0;
    if (!u || !Rd(u + 4, &f)) return false;
    f &= 7;
    return f == 1 || f == 2;
}
// The local player's rank, score and the next rank's score from the area result (game thread). uIdAreaResult's set-up
// 0x00E7E0E0 (run when it enters state 1, +0x1A0) fills per row i (0..3): +0x2AC + 4i = rank 0..4 (0x00E7BF20 on the
// score), the row's member slot = byte +0x2C8 + 0x7C i + 0x3C. Score = 0x00E7DA10 (__thiscall (row slot), RET 4; reads
// only). Thresholds: table 0x017E39A0, 5 ints per row (area key ep << 8 | area, S / A / B / C minimum), row 0 = default.
bool ReadRank(u8* ar, int* rank, int* score, int* next) {
    Lp2LockSnap lp2snap107;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try {
        u8* net = *(u8**)0x01852144;
        using Slot_t = unsigned(__fastcall*)(void*);
        unsigned me = net ? ((Slot_t)0x008029C0)(net) : 0;  // sPlanetNetwork::getLocalMemberSlot
        int row = -1;  // rows nobody uses keep slot byte 0: prefer row == slot (seen: rows 0-3 slot 0, ranks 3 4 4 4 solo)
        if (me < 4 && ar[0x2C8 + 0x7C * me + 0x3C] == (u8)me) row = (int)me;
        for (int i = 0; i < 4 && row < 0; i++) if (ar[0x2C8 + 0x7C * i + 0x3C] == (u8)me) row = i;
        if (row < 0) return false;
        int r = *(int*)(ar + 0x2AC + 4 * row);
        if (r < 0 || r > 4) return false;
        using Score_t = int(__thiscall*)(void*, int);
        int sc = ((Score_t)0x00E7DA10)(ar, (int)me);
        u8* gm = *(u8**)0x018520C0;
        unsigned key = gm ? ((unsigned)gm[0x257] << 8 | gm[0x25A]) : 0;
        const int* t = (const int*)0x017E39A0;  // row 0 = default
        const int* use = t;
        for (int i = 1; i < 64; i++) {
            int k = t[i * 5];
            if (k < 0) break;
            if ((unsigned)k == key) { use = t + i * 5; break; }
        }
        *rank = r;
        *score = sc;
        *next = r == 0 ? -1 : use[r];  // use[1..4] = S, A, B, C minimum: rank r's better neighbour is use[r]
        return true;
    } __except (Lp2LockFault(GetExceptionCode(), lp2snap107, "ui_report.cpp:107")) { return false; }
}
// At a chapter end (sMain mGameInfoFlag +0x14598 bit 0x400: LP2 shows uIdChapterResult), LP2's chapter rank: 0x00EC29B0
// (no args, plain RET; Atlas3 'computeRank'; uIdChapterResult::vfunc_05 stores it as the chapter's best rank): the
// average of the chapter's area ranks (sInfoManager mGame[difficulty + 0x30 + 100 * (area in part - 1)], which the area
// result's set-up has just written for this area) as 5 - rank, x 10: > 44 S, > 34 A, >= 25 B, >= 15 C, else D; returns
// 5 S .. 1 D. Our index = 5 - that. -1 when this isn't a chapter end.
int ChapterRank() {
    __try {
        u8* m = *(u8**)0x018D08AC;
        if (!m || !(*(unsigned*)(m + 0x14598) & 0x400)) return -1;
        int v = ((int(__cdecl*)())0x00EC29B0)() & 0xFF;
        return v >= 1 && v <= 5 ? 5 - v : -1;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
}
// Network clean-up LP2's own exits do before switching scenes (aCampaignResult states 2-4): 0x0085D560 on
// g_sPlanetNetwork, then its vtable +0x20; +0x113439 = 0
void ResultsNetExit() {
    Lp2LockSnap lp2snap150;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try {
        u8* net = *(u8**)0x01852144;
        if (!net) return;
        using B_t = bool(__thiscall*)(void*);
        using V_t = void(__thiscall*)(void*);
        if (((B_t)0x0085D560)(net)) ((V_t)(*(void***)net)[8])(net);
        net[0x113439] = 0;
    } __except (Lp2LockFault(GetExceptionCode(), lp2snap150, "ui_report.cpp:150")) {}
}
bool ToTitle() {
    Lp2LockSnap lp2snap160;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try {
        u8* area = *(u8**)0x018D0CD4;
        if (!area) return false;
        using F = void(__thiscall*)(void*, void*);
        ((F)(*(void***)area)[9])(area, (void*)0x01855294);  // aTitle::DTI
        return true;
    } __except (Lp2LockFault(GetExceptionCode(), lp2snap160, "ui_report.cpp:160")) { return false; }
}
const char* Scene() { const char* s = CurrentScene(); return s ? s : ""; }
// Results 2026-11-06: an LP1 stage is loaded now (every LP1 stage borrows aArea_1_08 with LP1 tables). Forge's mission
// status stays "cleared" after a warp to an LP2 chapter (seen: the LP1 report opened in LP2 1-01 and NEXT went to s104)
bool OnLp1Stage() {
    u8* gm = nullptr; u8 ep = 0, area = 0;
    if (!Rd((void*)0x018520C0, &gm) || !gm || !Rd(gm + 0x257, &ep) || !Rd(gm + 0x25A, &area)) return false;
    return ep == 1 && area == 8 && Lp1TablesLoaded();
}

// ---------------------------------------------------------------- Results 2026-11-08: LP1 mission rank + target marks
// LP1 doesn't grade missions (its result screen uIdResult00 has energy, time, kills and target marks only), so the
// report gives LP1 missions our own rank, LP2's way: a score from the whole mission run (all its stages: the stats are
// per stage, summed here per lp1_marks.cpp run) against what a perfect run of that mission on that difficulty would
// score (lpc\lp1_marks.json "potential", from the converted ObjSets: work\lp1-port\lp1_marks.py). Score = survival
// (deaths 0 / 1 / 2 / 3: 500 / 200 / 100 / 0, then -100 each: LP2's table 0x0162A904) + 20 an Akrid + 40 a human + 100
// a VS you killed + 100 a data post + 150 a target mark found this run (LP2's 150 counter). Rank by share of the
// potential: [UI] Lp1RankS / A / B / C (default 90 / 75 / 50 / 30 %), meant to put a careful first run (no deaths, most
// enemies, the posts, a mark or two: ~55-70 % on Missions 1 / 2) on B. Not yet checked against real play: tune there. Kept as the best rank of each of the mission's stages (MapRecordRank).
struct Lp1Acc { int runId = -1; std::string key; StatLine last, acc; ULONGLONG tick = 0; };
Lp1Acc g_acc;   // game thread
void AddLine(StatLine& d, const StatLine& s) {
    d.kills += s.kills; d.killsHm += s.killsHm; d.killsAk += s.killsAk; d.killsVs += s.killsVs; d.killsInVs += s.killsInVs;
    d.deaths += s.deaths; d.posts += s.posts; d.vsSeconds += s.vsSeconds; d.seconds += s.seconds;
    d.tengCollected += s.tengCollected; d.damage += s.damage;
}
void Lp1AccTick(ULONGLONG now, bool lp1Stage) {   // the mission run's totals of the stages already left
    if (!lp1Stage || now - g_acc.tick < 500) return;
    g_acc.tick = now;
    Lp1MarksRun m = Lp1MarksNow();
    StatsSnapshot s = StatsNow();
    if (m.runId != g_acc.runId) {
        g_acc = Lp1Acc();
        g_acc.runId = m.runId;
        g_acc.key = s.chapterKey;
        g_acc.tick = now;
    } else if (s.chapterKey != g_acc.key) {
        AddLine(g_acc.acc, g_acc.last);
        Log("report: LP1 mission run: %s done (%.0f s, %d kills, %d deaths), on to %s", g_acc.key.c_str(), g_acc.last.seconds,
            g_acc.last.kills, g_acc.last.deaths, s.chapterKey.c_str());
        g_acc.key = s.chapterKey;
    }
    g_acc.last = s.chapter;
}
int Lp1Score(const StatLine& t, unsigned runBits) {
    int d = t.deaths, surv = d <= 0 ? 500 : d == 1 ? 200 : d == 2 ? 100 : d == 3 ? 0 : -100 * (d - 3);
    return surv + 20 * t.killsAk + 40 * t.killsHm + 100 * t.killsVs + 100 * t.posts + 150 * Lp1MarkLetterCount(runBits);
}
std::wstring Wd(const std::string& s) {
    wchar_t w[256];
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w, 256);
    return n > 0 ? std::wstring(w) : std::wstring();
}
std::wstring StatsIniPath() { return g_gameDir + L"\\LPCStats.ini"; }
// ever-found letters per mission and level: LPCStats.ini [Marks.<player>] m01_L1 = 0x3E (as LP1 keeps cInfoGame +0x694
// per mission and level; saved at the clear, as LP1 does)
unsigned MarksEver(int mission, int level, unsigned add) {
    std::wstring sec = L"Marks." + Wd(StatsPlayer());
    wchar_t key[32], v[32];
    swprintf_s(key, L"m%02d_L%d", mission, level < 0 ? 1 : level);
    GetPrivateProfileStringW(sec.c_str(), key, L"0", v, 32, StatsIniPath().c_str());
    unsigned old = (unsigned)wcstoul(v, nullptr, 0), now = old | add;
    if (now != old && CProfileNoProgress()) CProfileRefused("marks");   // Forge9m 2026-12-22
    else if (now != old) {
        swprintf_s(v, L"0x%X", now);
        WritePrivateProfileStringW(sec.c_str(), key, v, StatsIniPath().c_str());
    }
    return now;
}
void Lp1Grade(Report& r) {   // game thread, at an LP1 report
    Lp1MarksRun m = Lp1MarksNow();
    StatLine t = g_acc.runId == m.runId ? g_acc.acc : StatLine();
    AddLine(t, r.s.chapter);
    r.s.chapter = t;   // the MISSION panel shows the whole mission run
    if (!m.ok) { Log("report: LP1 rank: no mission data (lpc\\lp1_marks.json) for mission %d", m.mission); return; }
    r.word = m.placed ? m.word : std::string();   // no marks block for a mission without marks (Mission 0, s223)
    r.runBits = m.runBits;
    r.everBits = r.word.empty() ? 0 : MarksEver(m.mission, m.level, m.runBits);
    int pot = m.potential > 0 ? m.potential : 3000;
    int pct[4] = {IniInt(L"UI", L"Lp1RankS", 90), IniInt(L"UI", L"Lp1RankA", 75), IniInt(L"UI", L"Lp1RankB", 50),
                  IniInt(L"UI", L"Lp1RankC", 30)};
    int sc = Lp1Score(t, m.runBits), rk = 4;
    for (int i = 0; i < 4; i++) if (sc * 100 >= pot * pct[i]) { rk = i; break; }
    r.lp1Score = sc;
    r.lp1Rank = rk;
    r.lp1Next = rk == 0 ? -1 : (pot * pct[rk - 1] + 99) / 100;
    std::string st = m.stages;
    for (size_t p = 0; p < st.size();) {   // the best rank per stage of the mission (Atlas3's map / Campaign list)
        size_t e = st.find(' ', p);
        std::string one = st.substr(p, e == std::string::npos ? std::string::npos : e - p);
        if (!one.empty()) MapRecordRank("lp1_" + one, 5 - rk);
        if (e == std::string::npos) break;
        p = e + 1;
    }
    Log("report: LP1 rank %s (Lost Planet Combined): mission %d run score %d of %d (%d%%; S/A/B/C at %d/%d/%d/%d%%): %d deaths,"
        " kills %d Akrid %d human %d VS, %d posts, target marks %d of %zu (0x%X, ever 0x%X) %s", kRankLetter[rk], m.mission, sc,
        pot, sc * 100 / pot, pct[0], pct[1], pct[2], pct[3], t.deaths, t.killsAk, t.killsHm, t.killsVs, t.posts,
        Lp1MarkLetterCount(m.runBits), r.word.size(), m.runBits, r.everBits, r.word.c_str());
}
std::atomic<int> g_lp1RankNow{-1};       // door ui.lp1rank
std::atomic<unsigned> g_marksRunNow{0};  // door ui.marks (letters found this run, at the report)

void Open(bool lp1) {
    Report r;
    r.s = StatsNow();
    r.ch = ChallengesNow();
    r.gauge = g_lastGauge;
    const std::string& k = r.s.chapterKey;
    if (lp1) {
        r.title = "LOST PLANET  -  MISSION COMPLETE";
        door::Json j = Lp1MissionJson("status");
        std::string mn = j.str("mission_name");
        r.sub = (mn.empty() ? "" : mn + "   -   ") + "stage " + j.str("stage", k.size() > 4 ? k.substr(4) : "");
    } else {
        r.title = "LOST PLANET 2  -  CHAPTER COMPLETE";
        r.sub = k.size() > 4 ? "Episode " + k.substr(4, k.find('-') - 4) + "  -  Chapter " + k.substr(k.find('-') + 1) : k;
    }
    if (lp1) Lp1Grade(r);   // Results 2026-11-08
    g_lp1RankNow = r.lp1Rank;
    g_marksRunNow = r.runBits;
    {
        std::lock_guard<std::mutex> l(g_lock);
        g_rep = r;
    }
    g_lp1 = lp1;
    g_sel = 0;
    g_t = 0.f;
    g_busy = 0;
    g_up = true;
    g_test = false;
    g_release = false;
    g_holding = false;
    g_drive = false; g_quit = false; g_forceExit = false; g_arDone = g_crDone = nullptr;  // Results 2026-11-06
    InputReset();
    Log("report: action report up (%s, %s): %d players, %zu challenges", lp1 ? "LP1 mission" : "LP2 chapter", k.c_str(),
        (int)r.s.party.size(), r.ch.size());
}

}  // namespace

// LP2's 32:9 side art (uIdSurroundSideBack, a plain cUnit, not a Flash movie, so the Flash hide misses it: its own draw
// vfunc_09 0x00F3F650, __thiscall (viewport), RET 4). It frames LP2's menus and results in the side bands; Chris saw its
// teal lines behind the report. Skipped while one of our full-screen panels is up (report, pause menu, alert box).
using SideDraw_t = void(__fastcall*)(void*, void*, int);
SideDraw_t oSideDraw;
void __fastcall hkSideDraw(void* self, void* edx, int vp) {
    if (g_up || IngameVisible() || IngameAlertVisible() || CustomMenuUp()) return;  // Tailor 2026-11-02: + the loadout room
    oSideDraw(self, edx, vp);
}

// Hold (Chris: the report waits for the player, Halo style). aCampaignResult::vfunc_07 0x0089FF30 (__thiscall, no args,
// plain RET; state byte +4, sub-state +5): state 1 runs the result screens, LP2's own timers and the saves (inner state
// +0x34: 5 / 8 call the storage save 0x008646C0(2, 0), 6 / 9 wait for it); states 2, 3, 4 are the exits (2 =
// requestArea(next chapter), 3 / 4 = another scene through sPlanetArea vtable +0x24). We let everything in state 1 run
// (screens, timers, saves) and skip the update only once it has reached an exit state, until the player picks.
using ResultUpd_t = void(__fastcall*)(u8*, void*);
ResultUpd_t oResultUpd;
// Results 2026-11-06: the drive. aCampaignResult (+0x34 inner state): 0 makes uIdAreaResult (+0x48), 1 waits for it
// (0x0089E370: its state +0x1A0 == 2), books the stats and at a chapter end (sMain mGameInfoFlag 0x400) makes
// uIdChapterResult (+0x4C), 2 waits for that (0x0089E440: its state +0x194 == 8), 3 / 4 episode clear (uIdEpisodeClear
// +0x50, ends with its movie), 5 takes the chapter result's pick +0x190 (1 = continue: gm +0x50204 = 1, which saves at
// the next area's start, then exit 2 = requestArea(next); 2 = save now, then exit 4 = aCampaign, LP2's campaign menu;
// 3 = the epilogue), 6 / 9 wait for the save, 10 done -> exits. Which screens a chapter end gets is decided by the area
// key in aAreaEpisodeBase::vfunc_07 (sMain mGameInfoFlag 0x800 area result, 0x400 chapter result; 1-03 gets none).
// uIdAreaResult (0x00E7E7B0): state 0 waits for its intro unit (+0x190), then its set-up 0x00E7E0E0 grades and books the
// scores and state 1 shows them until its input check 0x00E7CA10 (decide = sPlanetFlash +0x320 bit 1, or its Continue
// button, MsgCampaign 0x8D) or its 30 s countdown +0x1A4 sets bit 4 of +0x4B8 -> state 2 (= done for 0x0089E370). We
// end it once it is in state 1 (set-up and grading done; the rank is read just before): state 2 directly.
// uIdChapterResult (0x00EC5380): state 0 shows the chapter; Continue (Flash callback 0x66) opens LP2's question
// (0x00EC2160); its answer (states 2 / 3) 0 = continue (+0x190 = 1, +0x2C3 = 0), 1 = save and quit (+0x190 = 2,
// +0x2C3 = 1); both mark the local player ready (+0x1A6[slot]), sInfoManager mGame[0x1DFD] = 1, book the rewards
// (0x00EC2DC0) and go to state 5 (rewards) -> 6 / 8. Its 90 s countdown (+0x198, 0x00EC32B0) picks save and quit.
// We give that answer directly once it has been up 1 s in state 0: continue for NEXT LEVEL, save and quit for QUIT
// (whose exit 4 the hold then turns into the title).
void DriveResults(u8* self) {
    ULONGLONG now = GetTickCount64();
    __try {
        u8* ar = *(u8**)(self + 0x48);
        if (UnitLive(ar) && *(int*)(ar + 0x1A0) == 1 && ar != g_arDone) {
            g_arDone = ar;
            *(float*)(ar + 0x1A4) = 0.f;  // (LP2's countdown, as if run out)
            *(int*)(ar + 0x1A0) = 2;
            Log("report: LP2's area result screen ended (state 2)");
        }
        u8* cr = *(u8**)(self + 0x4C);
        if (UnitLive(cr) && cr != g_crDone && *(int*)(cr + 0x194) == 0 && cr == g_crFor && now - g_crSeen > 1000) {
            g_crDone = cr;
            bool quit = g_quit;
            cr[0x2D3] = 1;                    // the start animation counts as shown
            cr[0x2D0] = 1;                    // its countdown no longer picks
            *(unsigned*)(cr + 0x1A6) = 0x01010101;  // everyone ready (as its countdown does; offline 0x00EC2560 does too)
            cr[0x190] = quit ? 2 : 1;
            cr[0x2C3] = quit ? 1 : 0;
            u8* im = *(u8**)0x01852238;       // sInfoManager: mGame (+0x3E0)[0x1DFD] = 1
            if (im) im[0x3E0 + 0x1DFD] = 1;
            ((void(__fastcall*)(u8*))0x00EC2DC0)(cr);  // the rewards LP2 books on every answer
            *(int*)(cr + 0x194) = 5;
            Log("report: LP2's chapter result answered: %s", quit ? "save and quit" : "continue");
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}
void __fastcall hkResultUpd(u8* self, void* edx) {
    u8 st = 0;
    if (g_on) {  // Results 2026-11-06: flow state for the log / door, the rank, the drive
        int fs = -1;
        u8* ar = nullptr;
        u8* cr = nullptr;
        __try { fs = self[4] | self[5] << 8 | (*(int*)(self + 0x34) & 0xFF) << 16; ar = *(u8**)(self + 0x48); cr = *(u8**)(self + 0x4C); }
        __except (EXCEPTION_EXECUTE_HANDLER) {}
        if (fs != g_flowState.exchange(fs) && (g_up || g_busy))
            Log("report: LP2's results flow state %d / sub %d / inner %d", fs & 0xFF, (fs >> 8) & 0xFF, (fs >> 16) & 0xFF);
        if (cr != g_crFor) { g_crFor = cr; g_crSeen = GetTickCount64(); }
        static u8* rankFor;
        int ars = 0;
        if ((ar != rankFor || g_rank < 0) && UnitLive(ar) && Rd(ar + 0x1A0, &ars) && ars >= 1) {
            int r, sc, nx;
            if (ReadRank(ar, &r, &sc, &nx)) {
                rankFor = ar;
                g_rank = r; g_rankScore = sc; g_rankNext = nx;
                int cr = ChapterRank();
                g_chapterRank = cr;
                Log("report: LP2's area rank: %s (index %d), score %d, next rank at %d; chapter rank %s", kRankLetter[r], r, sc, nx,
                    cr >= 0 ? kRankLetter[cr] : "- (not a chapter end)");
            }
        }
        if (g_drive) DriveResults(self);
        if (g_forceExit.exchange(false)) {  // last resort (ReportGameThread, 60 s stuck): exit 2 = requestArea(next)
            __try { self[4] = 2; self[5] = 0; self[6] = 0; } __except (EXCEPTION_EXECUTE_HANDLER) {}
        }
    }
    if (g_on && g_up && !g_release && Rd(self + 4, &st) && st >= 2 && st <= 4) {
        if (!g_holding) { g_holding = true; Log("report: holding LP2's results flow at its exit (state %u) until a pick", st); }
        if (g_quit.exchange(false)) {  // Results 2026-11-06: QUIT: LP2 has saved; leave the way its exits do, to the title
            Log("report: quit: results flow done (exit state %u) -> title", st);
            ResultsNetExit();
            ToTitle();
        }
        return;
    }
    oResultUpd(self, edx);
}

// Tailor 2026-11-02: one install for every user of the side-art skip (the report, and the loadout room, which runs
// without [UI] NewPause too)
void SideArtInstall() {
    static bool done;
    if (done) return;
    done = true;
    HookCode((void*)0x00F3F650, (void*)hkSideDraw, (void**)&oSideDraw, "uIdSurroundSideBack draw 0x00F3F650 (side art off under our panels)");
}

void ReportInstall() {  // [UI] ActionReport (default 1): 0 = LP2's own results flow untouched
    g_on = IniInt(L"UI", L"ActionReport", 1) != 0;
    if (g_on) g_holdOk = HookCode((void*)0x0089FF30, (void*)hkResultUpd, (void**)&oResultUpd, "aCampaignResult::vfunc_07 0x0089FF30 (report hold)");
    if (g_on && !g_holdOk) Log("report: the hold hook failed: LP2's results flow will move on by itself (as before)");
    if (g_on) SideArtInstall();
    Log("report: action report %s ([UI] ActionReport)", g_on ? "on" : "off (LP2's results screens)");
}
bool ReportVisible() { return g_on && g_enabled && g_up; }
// Warp2 2026-12-03 (game thread): LP1's flow ended a clear without loading the next mission (door `ui.intermission 0`
// on a real screen, or a warp took over): the stage still reads "cleared", so without this the report reopened 0.2 s
// later and stayed up over whatever came next (its NEXT then acted as an LP1 NEXT on an LP2 chapter end).
// CoopSync 2026-12-23 (game thread): the host's next mission took a co-op guest along while the guest's own LP1 report
// was still up (nobody pressed NEXT there): close it, and don't reopen it for the old stage's clear
void ReportLp1CloseForHost() {
    g_wasCleared = true;
    clearTick = 0;
    if (!g_up || !g_lp1) return;
    g_up = false;
    g_busy = 0;
    Log("report: closed: the host's next stage took this guest along");
}
void ReportLp1ClearHandled() {
    g_wasCleared = true;
    clearTick = 0;
}

void ReportGameThread() {  // dev\warp.cpp hkAreaMove via IngameGameThread
    if (!g_on) return;
    const char* sc = Scene();
    bool gameplay = !strncmp(sc, "aArea_", 6) && rb::CameraIfFresh();
    if (gameplay) { int g = GaugeNow(); if (g >= 0) g_lastGauge = g; }
    ULONGLONG now = GetTickCount64();
    Lp1AccTick(now, gameplay && !g_up && OnLp1Stage());   // Results 2026-11-08: LP1 mission run totals
    // LP2: the results scene
    bool results = !strcmp(sc, "aCampaignResult");
    if (!results) { g_gaveBack = false; g_drive = false; g_quit = false; if (!g_up) { g_rank = -1; g_chapterRank = -1; } }  // Results 2026-11-06
    if (results && !g_up && !g_busy && !g_gaveBack) Open(false);
    // LP1: Forge's mission cleared (checked once a second; status is a bigger read)
    static ULONGLONG lastLp1;
    // Flow 2026-11-24: while LP1's flow runs the clear (closing demos, the InterMission screen) no report opens
    if (!g_up && !g_busy && Lp1MissionOn() && !Lp1FlowBusy() && now - lastLp1 > (Lp1FlowOn() ? 200u : 1000u) &&
        !strncmp(sc, "aArea_1_08", 10) && OnLp1Stage()) {  // Results 2026-11-06: + on an LP1 stage
        lastLp1 = now;
        door::Json j = Lp1MissionJson("status");
        bool cleared = j.flag("cleared");
        // Flow2 2026-11-25 (Chris: "an after action report after every mission, even LP1"): the prologue (Mission 0) gets
        // the report too, at the same moment; its closing demos (d22x02, d70000) follow NEXT (Lp1FlowNext)
        // lead 2026-11-03 (Chris: "the game ends abruptly"): the report opens [UI] ReportDelay seconds (default 10)
        // after the LP1 clear, so the boss's death / the gate rising / the music play out first.
        // Flow 2026-11-24 (Chris: "at the moment LP1 shows its result"): with LP1's flow on, LP1's result screen comes up
        // 0.2 s after the clear (measured in real LP1), so [UI] Lp1ResultDelay (ms, default 200) instead
        int delayMs = Lp1FlowOn() ? IniInt(L"UI", L"Lp1ResultDelay", 200) : IniInt(L"UI", L"ReportDelay", 10) * 1000;
        if (cleared && !g_wasCleared) { clearTick = now; Log("report: LP1 mission cleared: report in %.1f s", delayMs / 1000.0); }
        if (cleared && clearTick && now - clearTick >= (ULONGLONG)delayMs) {
            clearTick = 0;
            Lp1MissionClosePanel();
            Open(true);
            Lp1VoiceReportOpened();   // Cine2 2026-11-06: LP1's results theme starts with the report, not at the clear
        }
        if (!cleared) clearTick = 0;
        g_wasCleared = cleared;
    }
    int req = g_req.exchange(0);
    if (req && g_busy) req = 0;  // one action at a time
    if (req) {
        // Results 2026-11-06: NEXT lets LP2's flow leave once its screens are run out; QUIT keeps it held and goes to the
        // title at the exit; restart keeps it held (Warp loads over it)
        if (req == 1) g_release = true;
        if (req == 2 && !g_lp1) g_quit = true;
        if ((req == 1 || req == 2) && !g_lp1 && results) { g_driveTick = now; g_drive = true; }
        g_busy = req;
        g_busyTick = now;
        std::string why;
        // Flow 2026-11-24: LP1's flow: the mission's closing demos, then the next mission's InterMission screen
        if (req == 1 && g_lp1 && Lp1FlowNext(Lp1MissionNumber())) Log("report: next mission (LP1): LP1's flow (demos, intermission)");
        else if (req == 1 && g_lp1) Log("report: next mission (LP1): %s", Lp1MissionNextNow(&why) ? "requested" : why.c_str());
        else if (req == 1) Log("report: next level: running LP2's results screens out (their own timeout paths) until the scene moves on");
        else if (req == 2) Log("report: quit to main menu (%s)", g_lp1 ? "now" : "after LP2's results flow has saved");
        else if (req == 3) { if (g_lp1) Lp1MarksResetRun("report: restart mission"); IngameRequestAction(3); Log("report: restart mission"); }  // Results 2026-11-08: + a new marks run
        if (req == 2 && g_lp1) ToTitle();
    }
    int busy = g_busy;
    if (busy == 1 || busy == 2) {
        // Results 2026-11-06: no presses and no give-back (LP2's own screens never show while the report is on). Last
        // resort if LP2's flow is still in its screens after 60 s: leave the way its own exits do (next chapter, or title).
        if (results && !g_lp1 && !g_holding && now - g_busyTick > 60000 && now - g_pressTick > 60000) {
            g_pressTick = now;
            int fs = g_flowState;
            Log("report: ERROR LP2's results flow is stuck (state %d / sub %d / inner %d) 60 s after the pick: %s", fs & 0xFF,
                (fs >> 8) & 0xFF, (fs >> 16) & 0xFF, busy == 2 ? "to the title" : "moving on to the next chapter (exit 2)");
            if (busy == 2) { ResultsNetExit(); ToTitle(); }
            else g_forceExit = true;  // applied in hkResultUpd (it has the scene)
        }
        if (!results && !g_lp1 && busy == 2 && strcmp(sc, "aTitle")) { Log("report: results flow done (scene %s) -> title", sc); ToTitle(); }
    }
    if (busy) {  // the report goes once the scene has moved on (LP2), or a moment after the request (LP1)
        bool done = g_lp1 ? now - g_busyTick > 2500 || Lp1IntermissionNow().up : (!results && now - g_busyTick > 800);   // Flow 2026-11-24: + the InterMission screen took over
        if (done) {
            g_up = false;
            g_busy = 0;
            g_wasCleared = false;
            Log("report: closed (scene %s)", sc);
        }
    }
    if (g_up && !busy && !results && !g_lp1 && !g_test && strcmp(sc, "aCampaignResult")) {  // left without us (shouldn't happen)
        g_up = false;
        Log("report: closed: LP2 left the results scene by itself (%s)", sc);
    }
}

bool ReportDoor(const char* what, double v) {
    if (!g_on) return false;
    if (!strcmp(what, "open")) { Open(v == 1); g_test = true; return true; }  // test: show it now (1 = as for LP1)
    if (!strcmp(what, "action")) { if (!g_up || v < 1 || v > 3) return false; g_req = (int)v; return true; }
    if (!strcmp(what, "results")) {  // test: LP2's own results scene from gameplay (sPlanetArea vtable +0x24, aCampaignResult)
        Lp2LockSnap lp2snap522;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
        __try {
            u8* area = *(u8**)0x018D0CD4;
            using F = void(__thiscall*)(void*, void*);
            ((F)(*(void***)area)[9])(area, (void*)0x01854D70);
            return true;
        } __except (Lp2LockFault(GetExceptionCode(), lp2snap522, "ui_report.cpp:522")) { return false; }
    }
    if (!strcmp(what, "clear")) {  // Results 2026-11-06, test: end this area the way LP2's area scripts do
        // clearArea 0x0084DBC0 (__thiscall on g_sMain 0x018D08AC, bit index; RET 4): bit 0 -> the results flow
        __try {
            void* m = *(void**)0x018D08AC;
            if (!m) return false;
            ((void(__thiscall*)(void*, int))0x0084DBC0)(m, 0);
            return true;
        } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    }
    return false;
}
// Results 2026-11-06: door reads (ui.rank, ui.resultsstate)
bool ReportDoorGet(const char* what, double* v) {
    if (!strcmp(what, "rank")) { *v = g_rank; return true; }
    if (!strcmp(what, "chapterrank")) { *v = g_chapterRank; return true; }
    if (!strcmp(what, "lp1rank")) { *v = g_lp1RankNow; return true; }    // Results 2026-11-08
    if (!strcmp(what, "marks")) { *v = (double)g_marksRunNow; return true; }   // Results 2026-11-08: bits at the report
    if (!strcmp(what, "marksnow")) { *v = (double)Lp1MarksNow().runBits; return true; }   // Results 2026-11-08: live
    if (!strcmp(what, "state")) { *v = !strcmp(Scene(), "aCampaignResult") ? (double)g_flowState : -1; return true; }
    // LP2's own result screens would show: its results scene without our report over it (Flash not hidden)
    if (!strcmp(what, "lp2screens")) { *v = !strcmp(Scene(), "aCampaignResult") && !ReportVisible() ? 1 : 0; return true; }
    return false;
}

// ---------------------------------------------------------------- drawing (Present thread)
namespace {
const char* kActs[4] = {"NEXT LEVEL", "CHANGE LOADOUT", "RESTART MISSION", "QUIT TO MAIN MENU"};
bool Inside(const InputFrame& in, ImVec2 a, ImVec2 b) {
    return in.showCursor && in.mouseX >= a.x && in.mouseX < b.x && in.mouseY >= a.y && in.mouseY < b.y;
}
void RT(ImDrawList* dl, Font f, float r, float y, ImU32 c, const char* s) { Text(dl, f, ImVec2(r - TextWidth(f, s), y), c, s); }
std::string FitS(Font f, std::string s, float w) {
    if (TextWidth(f, s.c_str()) <= w) return s;
    while (s.size() > 1 && TextWidth(f, (s + "...").c_str()) > w) s.pop_back();
    return s + "...";
}
std::string Clock(float sec) { char b[32]; int s = (int)sec; sprintf_s(b, "%d:%02d", s / 60, s % 60); return b; }

std::vector<std::string> Awards(const PartyRow& r, const std::vector<PartyRow>& all, const StatLine& ch) {
    std::vector<std::string> a;
    int maxScore = 0, maxKills = 0, maxDmg = 0;
    for (auto& o : all) { maxScore = (std::max)(maxScore, o.score); maxKills = (std::max)(maxKills, o.kills); maxDmg = (std::max)(maxDmg, o.damage); }
    if (r.score > 0 && r.score == maxScore) a.push_back("MVP");
    if (r.kills > 0 && r.kills == maxKills) a.push_back("Most Kills");
    if (r.damage > 0 && r.damage == maxDmg) a.push_back("Heavy Hitter");
    if (r.deaths == 0 && ch.seconds > 60.f && r.present) a.push_back("Untouchable");
    if (r.you && ch.posts >= 2) a.push_back("Signal Boost");
    if (r.you && ch.killsInVs >= 5) a.push_back("Ironclad");
    return a;
}
}  // namespace

void ReportFrame(ImDrawList* dl, float W, float H, float dt, const InputFrame& in) {
    // lead 2026-11-03 (Chris: the report stayed up after QUIT TO MAIN MENU): its close step runs in ReportGameThread
    // (the sPlanetArea update), which doesn't run at the title, so close it here once the title is up
    if (!strcmp(Scene(), "aTitle")) {
        g_up = false; g_busy = 0; g_release = false; g_holding = false;
        g_drive = false; g_quit = false;      // Results 2026-11-06
        g_wasCleared = true; clearTick = 0;   // the LP1 status stays "cleared" until the next mission loads: don't reopen
        Log("report: closed (title is up)");
        return;
    }
    if (CustomActive()) {  // CHANGE LOADOUT: Tailor's screen over the report; back here when it closes
        unsigned nav = in.nav;
        if (in.rclick) nav |= NavBack;
        CustomFrame(dl, W, H, dt, in, nav);
        return;
    }
    Report r;
    { std::lock_guard<std::mutex> l(g_lock); r = g_rep; }
    g_t += dt;
    float a = fminf(1.f, g_t * 4.f);
    // lead 2026-11-02: an LP1 clear opens the report in the middle of the fight (Space = jump and the mouse button =
    // fire are also accept here): no input for its first 1.5 s, so a press meant for the game can't pick NEXT LEVEL
    bool armed = g_t >= (g_lp1 ? 1.5f : 0.4f);
    unsigned nav = armed ? in.nav : 0u;
    dl->AddRectFilled(ImVec2(0, 0), ImVec2(W, H), WithA(col::Veil, (int)(205 * a)));  // LP2's results soldier stays faint
    SkinUnderlay(dl);  // MenuTheme2
    float center = H * 16.f / 9.f, band = W > center + 2.f ? (W - center) * 0.5f : 0.f;
    bool wide = band >= H * 0.62f;
    float lx, lw, rx, rw, top = H * 0.17f, bottom = H * 0.80f;
    if (wide) { lx = H * 0.07f; lw = band - H * 0.11f; rx = W - band + H * 0.04f; rw = band - H * 0.11f; }
    else { float x0 = (W - fminf(W, center)) * 0.5f + H * 0.06f, ww = fminf(W, center) - H * 0.12f; lx = x0; lw = ww * 0.56f; rx = x0 + ww * 0.60f; rw = ww * 0.40f; }
    // heading
    Text(dl, Font::Title, ImVec2(lx, H * 0.05f), Alpha(col::Ice, a), "ACTION REPORT", FontSize(Font::Title) * 0.1f);
    AccentLine(dl, ImVec2(lx, H * 0.05f + FontSize(Font::Title) * 1.3f), H * 0.2f, a);
    Text(dl, Font::Small, ImVec2(lx, H * 0.12f), Alpha(col::OrangeText, a), FitS(Font::Small, r.title + "   -   " + r.sub, lw).c_str());
    float pad = H * 0.025f;
    Panel(dl, ImVec2(lx - pad, top - pad), ImVec2(lx + lw + pad, bottom), a);
    Panel(dl, ImVec2(rx - pad, top - pad), ImVec2(rx + rw + pad, bottom), a);
    // players
    {
        float x = lx, y = top, w = lw;
        Text(dl, Font::Item, ImVec2(x, y), Alpha(col::Ice, a), "SQUAD", FontSize(Font::Item) * 0.08f);
        y += H * 0.06f;
        float cK = x + w * 0.46f, cD = x + w * 0.58f, cM = x + w * 0.72f, cA = x + w * 0.86f, cS = x + w;
        Text(dl, Font::Small, ImVec2(x, y), Alpha(col::OrangeText, a), "PLAYER");
        RT(dl, Font::Small, cK, y, Alpha(col::OrangeText, a), "KILLS");
        RT(dl, Font::Small, cD, y, Alpha(col::OrangeText, a), "DEATHS");
        RT(dl, Font::Small, cM, y, Alpha(col::OrangeText, a), "DAMAGE");
        RT(dl, Font::Small, cA, y, Alpha(col::OrangeText, a), "ACCURACY");
        RT(dl, Font::Small, cS, y, Alpha(col::OrangeText, a), "SCORE");
        y += H * 0.035f;
        auto rows = r.s.party;
        std::stable_sort(rows.begin(), rows.end(), [](const PartyRow& p, const PartyRow& q) { return p.score > q.score; });
        float rh = H * 0.072f;
        for (auto& p : rows) {
            if (y > bottom - rh) break;
            ImVec2 p0(x - H * 0.008f, y - H * 0.006f), p1(x + w, y + rh - H * 0.01f);
            SkinTableRow(dl, p0, p1, p.you ? WithA(col::Orange, 55) : WithA(col::RowFill, 170), a, p.you, H * 0.004f);
            Text(dl, Font::Body, ImVec2(x, y), Alpha(p.you ? col::OrangeText : col::Ice, a), FitS(Font::Body, p.name, cK - x - w * 0.1f).c_str());
            char b[24];
            sprintf_s(b, "%d", p.kills); RT(dl, Font::Body, cK, y, Alpha(col::Ice, a), b);
            sprintf_s(b, "%d", p.deaths); RT(dl, Font::Body, cD, y, Alpha(col::Ice, a), b);
            sprintf_s(b, "%d", p.damage); RT(dl, Font::Body, cM, y, Alpha(col::Ice, a), b);
            RT(dl, Font::Body, cA, y, Alpha(col::Muted, a), "-");
            sprintf_s(b, "%d", p.score); RT(dl, Font::Body, cS - H * 0.008f, y, Alpha(col::Ice, a), b);
            std::string aw;
            for (auto& s : Awards(p, rows, r.s.chapter)) aw += (aw.empty() ? "" : "   ") + s;
            if (!aw.empty()) Text(dl, Font::Small, ImVec2(x, y + FontSize(Font::Body) * 1.15f), Alpha(col::Orange, a), FitS(Font::Small, aw, w).c_str());
            y += rh;
        }
        Text(dl, Font::Small, ImVec2(x, bottom - H * 0.045f), Alpha(col::Muted, a),
             FitS(Font::Small, "Score: 100 a kill, 1 per 10 damage, 300 a data post, -50 a death. Accuracy isn't tracked yet.", w).c_str());
    }
    // chapter
    {
        float x = rx, y = top, w = rw;
        Text(dl, Font::Item, ImVec2(x, y), Alpha(col::Ice, a), "MISSION", FontSize(Font::Item) * 0.08f);
        y += H * 0.06f;
        const StatLine& c = r.s.chapter;
        char v[64];
        // Results 2026-11-06 (Chris: "a rank would be nice to see in the action report too"): LP2's own rank for the
        // area (what its AREA RESULTS screen shows; at a chapter end the chapter's rank, 0x00EC29B0), big, in an
        // orange-edged plate; it arrives a moment after the report opens (LP2 grades when its area result screen starts)
        // and then scales in
        int ark = g_lp1 ? -1 : (int)g_rank, crk = g_lp1 ? -1 : (int)g_chapterRank;
        int rk = crk >= 0 && crk <= 4 ? crk : ark;
        if (g_lp1) ark = rk = r.lp1Rank;   // Results 2026-11-08: LP1 missions get our rank (LP1 has none)
        if (ark >= 0 && ark <= 4 && rk >= 0 && rk <= 4) {
            static float since;
            static int lastRk = -1;
            if (rk != lastRk) { lastRk = rk; since = g_t; }
            float k = fminf(1.f, (g_t - since) * 5.f), ra = a * k;
            float bs = H * 0.115f;  // the plate
            ImVec2 b0(x + w - bs, y - H * 0.005f), b1(x + w, y - H * 0.005f + bs);
            dl->AddRectFilled(b0, b1, Alpha(WithA(col::Orange, 48), ra));
            dl->AddRect(b0, b1, Alpha(col::Orange, ra), 0.f, 0, fmaxf(1.f, H * 0.0025f));
            dl->AddRectFilled(ImVec2(b0.x, b1.y - H * 0.005f), b1, Alpha(col::Orange, ra));
            ImFont* f = GetFont(Font::Title);
            float fs = bs * 1.0f * (1.25f - 0.25f * k);
            ImVec2 ts = f->CalcTextSizeA(fs, FLT_MAX, 0.f, kRankLetter[rk]);
            dl->AddText(f, fs, ImVec2(floorf((b0.x + b1.x - ts.x) * 0.5f), floorf((b0.y + b1.y - ts.y) * 0.5f - H * 0.003f)),
                        Alpha(rk == 0 ? col::Orange : col::Ice, ra), kRankLetter[rk]);
            float tx = x;
            bool chap = !g_lp1 && rk == crk;
            float lw0 = Text(dl, Font::Small, ImVec2(tx, y), Alpha(col::OrangeText, a), g_lp1 ? "RANK" : chap ? "CHAPTER RANK" : "AREA RANK");
            if (g_lp1)   // Results 2026-11-08: say whose rank it is (LP1 itself never graded missions)
                Text(dl, Font::Small, ImVec2(tx + lw0 + H * 0.012f, y), Alpha(col::Muted, ra), "Lost Planet Combined");
            int sc = g_lp1 ? r.lp1Score : (int)g_rankScore, nx = g_lp1 ? r.lp1Next : (int)g_rankNext;
            if (sc >= 0) {
                sprintf_s(v, g_lp1 ? "Score %d" : "LP2 score %d", sc);
                Text(dl, Font::Body, ImVec2(tx, y + H * 0.028f), Alpha(col::Ice, ra), v);
                if (chap) sprintf_s(v, "This area: %s", kRankLetter[ark]);
                else if (nx > 0) sprintf_s(v, "%s rank at %d", kRankLetter[ark - 1], nx);
                else sprintf_s(v, "Top rank");
                Text(dl, Font::Small, ImVec2(tx, y + H * 0.068f), Alpha(col::IceDim, ra), FitS(Font::Small, v, w - bs - H * 0.02f).c_str());
            }
            y += bs + H * 0.02f;
        }
        // Results 2026-11-08 (Chris: "those coins around LP1 ... add them to the after action report"): LP1's target
        // marks, one tile per letter of the mission's word as LP1's own result screen shows them: found this run =
        // orange, found in an earlier run = dim letter, not found yet = empty
        if (g_lp1 && !r.word.empty()) {
            int n = (int)r.word.size(), got = 0;
            for (int i = 1; i <= n; i++) got += (r.runBits >> i) & 1;
            Text(dl, Font::Small, ImVec2(x, y), Alpha(col::OrangeText, a), "TARGET MARKS");
            sprintf_s(v, "%d / %d", got, n);
            RT(dl, Font::Small, x + w, y, Alpha(got == n ? col::OrangeText : col::Ice, a), v);
            y += H * 0.032f;
            float ts = fminf(H * 0.042f, (w - H * 0.006f * (n - 1)) / n), gap = H * 0.006f;
            ImFont* f = GetFont(Font::Item);
            for (int i = 1; i <= n; i++) {
                bool now = (r.runBits >> i) & 1, ever = (r.everBits >> i) & 1;
                ImVec2 t0(x + (i - 1) * (ts + gap), y), t1(t0.x + ts, t0.y + ts);
                dl->AddRectFilled(t0, t1, Alpha(now ? WithA(col::Orange, 90) : WithA(col::RowFillDark, 220), a));
                dl->AddRect(t0, t1, Alpha(now ? col::Orange : col::SteelEdge, a));
                char ch[2] = {now || ever ? r.word[i - 1] : '\0', 0};
                if (ch[0]) {
                    float fs = ts * 0.72f;
                    ImVec2 sz = f->CalcTextSizeA(fs, FLT_MAX, 0.f, ch);
                    dl->AddText(f, fs, ImVec2(floorf((t0.x + t1.x - sz.x) * 0.5f), floorf((t0.y + t1.y - sz.y) * 0.5f)),
                                Alpha(now ? col::Ice : col::Muted, a), ch);
                }
            }
            y += ts + H * 0.022f;
        }
        auto row = [&](const char* k, const std::string& val, ImU32 col_ = 0) {
            Text(dl, Font::Small, ImVec2(x, y), Alpha(col::IceDim, a), k);
            RT(dl, Font::Small, x + w, y, Alpha(col_ ? col_ : col::Ice, a), val.c_str());
            y += H * 0.03f;
        };
        row("Time", Clock(c.seconds));
        sprintf_s(v, "%d  (%d humans, %d Akrid, %d VS)", c.kills, c.killsHm, c.killsAk, c.killsVs); row("Your kills", v);
        sprintf_s(v, "%d", (int)c.damage); row("Your damage", v);
        sprintf_s(v, "%d", c.deaths); row("Your deaths", v);
        sprintf_s(v, "%d", c.posts); row("Data posts", v);
        if (r.gauge >= 0) { sprintf_s(v, "%d%%", r.gauge); row("Battle Gauge at the end", v, r.gauge <= 25 ? col::DangerReport : col::OrangeText); }
        if (r.s.lp2.ok && !g_lp1) {
            sprintf_s(v, "Akrid %d  humans %d  VS %d  GJ %.0f", r.s.lp2.killAkS + r.s.lp2.killAkM, r.s.lp2.killHm, r.s.lp2.killVs, r.s.lp2.gjPoint);
            row("LP2's count", v);
            sprintf_s(v, "%d", r.s.lp2.retry); row("Retries", v);
        }
        y += H * 0.015f;
        Text(dl, Font::Small, ImVec2(x, y), Alpha(col::OrangeText, a), "CHALLENGES");
        y += H * 0.032f;
        int shown = 0;
        for (auto& ch : r.ch) {
            if (!ch.doneNow) continue;
            Text(dl, Font::Small, ImVec2(x, y), Alpha(col::Ice, a), FitS(Font::Small, "Completed: " + ch.name + "  -  " + ch.text, w).c_str());
            y += H * 0.028f;
            shown++;
        }
        if (!shown) {  // the closest ones
            for (auto& ch : r.ch) {
                if (shown >= 3 || y > bottom - H * 0.06f) break;
                if (ch.type == "nodeaths" || ch.type == "time" || ch.target <= 0) continue;
                sprintf_s(v, "%s  %d / %d", ch.name.c_str(), ch.progress, ch.target);
                Text(dl, Font::Small, ImVec2(x, y), Alpha(col::IceDim, a), FitS(Font::Small, v, w).c_str());
                y += H * 0.028f;
                shown++;
            }
        }
    }
    // actions
    int busy = g_busy;
    float by = bottom + H * 0.04f, bh = H * 0.06f, gap = H * 0.015f;
    float total = wide ? (W - lx * 2.f) : (rx + rw - lx);
    float bw = fminf((total - gap * 3.f) / 4.f, H * 0.42f);
    if (wide) bw = fminf(bw, (rw + pad - gap) * 0.5f);  // two under each panel, inside the band
    float bx = wide ? lx : lx;
    if (!busy) {
        if (nav & (NavRight | NavDown)) g_sel = (g_sel + 1) % 4;
        if (nav & (NavLeft | NavUp)) g_sel = (g_sel + 3) % 4;
    }
    bool accept = !busy && (nav & NavAccept);
    for (int i = 0; i < 4; i++) {
        // 32:9: two buttons under each panel (the middle stays clear); 16:9: one row
        float x0 = bx + i * (bw + gap);
        if (wide) x0 = i < 2 ? lx + i * (bw + gap) : rx + (i - 2) * (bw + gap);
        ImVec2 b0(x0, by), b1(x0 + bw, by + bh);
        bool hov = !busy && Inside(in, b0, b1);
        if (hov && in.mouseMoved) g_sel = i;
        if (hov && in.click && armed) { g_sel = i; accept = true; }  // lead 2026-11-02: armed
        bool sel = g_sel == i;
        SkinButton(dl, b0, b1, sel ? WithA(col::Orange, 75) : WithA(col::RowFillDark, 220), sel ? col::Orange : col::SteelEdge, a, sel);
        if (i == 0 && !ThemeLp()) dl->AddRectFilled(ImVec2(b0.x, b1.y - H * 0.004f), ImVec2(b1.x, b1.y), Alpha(col::Orange, a));  // the default
        std::string t = FitS(Font::Body, kActs[i], bw - H * 0.02f);
        float tw = TextWidth(Font::Body, t.c_str());
        Text(dl, Font::Body, ImVec2(x0 + (bw - tw) * 0.5f, by + (bh - FontSize(Font::Body)) * 0.5f), Alpha(sel ? col::SelText : col::Ice, a), t.c_str());
    }
    if (accept) {
        if (g_sel == 1) { CustomOpen(); Log("report: change loadout"); }
        else g_req = g_sel == 0 ? 1 : g_sel == 2 ? 3 : 2;
        InputReset();
    }
    const char* hint = busy == 1 ? (g_lp1 ? "Loading the next mission..." : "Saving and loading the next chapter...")
                     : busy == 2 ? "Saving, then back to the main menu..." : busy == 3 ? "Restarting the mission..."
                     : in.pad ? "A  select     D-PAD  move" : "ENTER  select     ARROWS  move";
    Text(dl, Font::Small, ImVec2(lx, by + bh + H * 0.025f), Alpha(busy ? col::OrangeText : col::IceDim, a), hint);
    if (in.showCursor) {
        float s = H * 0.022f, mx = in.mouseX, my = in.mouseY;
        ImVec2 p[3] = {ImVec2(mx, my), ImVec2(mx, my + s), ImVec2(mx + s * 0.68f, my + s * 0.68f)};
        dl->AddTriangleFilled(p[0], p[1], p[2], col::Ice);
    }
}
