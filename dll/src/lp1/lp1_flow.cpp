// LP1's campaign flow between missions + the LP1 AI partners host rule (Flow, 2026-11-24). Header: lp1_flow.h (what
// LP1 does, what we do, the switches). Notes: notes\lp1-missions.md "Between missions (Flow, 2026-11-24)".
#include "../lpc.h"
#include "mission.h"
#include "lp1_demo.h"
#include "lp1_voice.h"
#include "lp1_flow.h"
#include <atomic>
#include <intrin.h>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>

bool Lp1TablesLoaded();   // lp1_redirect.cpp: an LP1 stage's tables are loaded (true during its area set-up)

namespace {

using u8 = uint8_t;

// ---------------------------------------------------------------- AI partners
// aEpisodeBase::setupSessionPlayers 0x008A0C40 (cArea::vfunc_06's area entry; void, no stack args, plain RET; reads only
// globals): offline (sPlanetNetwork +0x20 bit 1 clear) in the campaign rules 13 / 14 it fills member slots 1..3, the
// first sNetRuleMediator aiSlot (+0x72) of them with AI partners (0x00828CA0), the rest as empty members (0x007DEC10
// with the record's active byte 0), then sGameManager +0x50188 = AI count and mPlayerNum (+0x254) = 1 + AI count. LP2's
// own lobby option for fewer AI partners uses the same field. Online it builds nothing (the session brings the members).
constexpr uintptr_t kSetupSession = 0x008A0C40;
constexpr uintptr_t kNetRule = 0x01852850;      // sNetRuleMediator*
constexpr uintptr_t kGameManager = 0x018520C0;  // sGameManager*
constexpr int kAiSlot = 0x72;
using Setup_t = void(__fastcall*)(void* self, void* edx);
Setup_t oSetup;
std::atomic<int> g_made{-1};
int g_savedAi = -1;   // aiSlot to give back when an LP2 area (or an LP1 stage with the rule on) sets up next

template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
template <class T> bool Wr(void* p, T v) {
    __try { *(T*)p = v; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

std::wstring IniPath() { return g_gameDir + L"\\LPC.ini"; }
std::string IniGet(const wchar_t* sec, const wchar_t* key, const wchar_t* def) {
    wchar_t buf[64];
    GetPrivateProfileStringW(sec, key, def, buf, 64, IniPath().c_str());
    std::string s;
    for (wchar_t* p = buf; *p; p++) s += (char)*p;
    return s;
}
bool RuleOn() {
    std::string v = IniGet(L"Rules", L"Lp1Partners", L"Off");
    return v == "On" || v == "on" || v == "1";
}

void __fastcall hkSetup(void* self, void* edx) {
    u8* rule = nullptr;
    u8 ai = 0;
    bool haveRule = Rd((void*)kNetRule, &rule) && rule && Rd(rule + kAiSlot, &ai);
    bool lp1 = Lp1TablesLoaded();
    bool off = lp1 && !RuleOn();
    if (haveRule) {
        if (off) {
            if (g_savedAi < 0) g_savedAi = ai;
            Wr<u8>(rule + kAiSlot, 0);
        } else if (g_savedAi >= 0) {
            Wr<u8>(rule + kAiSlot, (u8)g_savedAi);   // LP2 chapter, or the rule on: LP2's own value back
            g_savedAi = -1;
        }
    }
    oSetup(self, edx);
    u8* gm = nullptr;
    int made = -1;
    if (Rd((void*)kGameManager, &gm) && gm) { int v = 0; if (Rd(gm + 0x50188, &v)) made = v; }
    g_made = made;
    u8 now = 0;
    if (haveRule) Rd(rule + kAiSlot, &now);
    Log("lp1 flow: area set-up: %s stage, LP1 AI partners rule %s ([Rules] Lp1Partners): aiSlot %u -> %u, %d AI partners built",
        lp1 ? "LP1" : "LP2", RuleOn() ? "On" : "Off", ai, now, made);
}

// The set-up runs once per campaign session: it sets sPlanetMain mGameInfoFlag (+0x14598) bit 0x20000000
// (0x0084DB50(2)) and the area entry (aEpisodeBase::vfunc_06 0x008A1BD0 -> cArea::vfunc_06 0x008A13A0) skips it while
// that bit is set. Area changes inside a session (our Warp, LP1's stage jumps and restarts, LP2's own next chapter)
// don't even reach that entry (seen: no call), so the members, and with them the AI partners, would stay as the
// session's first area made them. So at every sPlanetArea::requestArea 0x0083B7A0 (thiscall (episode, chapter),
// RET 8; Warp applies the target's LP1 tables before it calls) in an offline campaign, when the wanted AI count (an LP1
// stage with the rule off: 0, else LP2's own aiSlot) differs from the members' (sGameManager +0x50188), the set-up runs
// again right there, as at a campaign start; the new area then builds its party from the new members.
constexpr uintptr_t kRequestArea = 0x0083B7A0;
constexpr uintptr_t kMain = 0x018D08AC;          // g_sMain (sPlanetMain*)
constexpr int kGameInfoFlag = 0x14598;
constexpr unsigned kSessionSetUp = 0x20000000u;
using RequestArea_t = void(__fastcall*)(void* self, void* edx, unsigned episode, unsigned chapter);
RequestArea_t oRequestArea;

void __fastcall hkRequestArea(void* self, void* edx, unsigned episode, unsigned chapter) {
    u8* main = nullptr;
    u8* gm = nullptr;
    u8* rule = nullptr;
    unsigned flag = 0;
    int have = -1, ruleNo = -1;
    u8 ai = 0, mode = 1;
    const char* scene = CurrentScene();
    bool inArea = scene && (!strncmp(scene, "aArea_", 6) || !strcmp(scene, "aEvent"));
    if (inArea && Rd((void*)kMain, &main) && main && Rd(main + kGameInfoFlag, &flag) && (flag & kSessionSetUp) &&
        Rd((void*)kGameManager, &gm) && gm && Rd(gm + 0x50188, &have) && Rd(gm + 0x8174, &ruleNo) && Rd(gm + 0x256, &mode) &&
        mode == 0 && (ruleNo == 13 || ruleNo == 14) && Rd((void*)kNetRule, &rule) && rule && Rd(rule + kAiSlot, &ai)) {
        bool lp1 = Lp1TablesLoaded();
        int lp2Ai = g_savedAi >= 0 ? g_savedAi : ai;
        int want = lp1 && !RuleOn() ? 0 : lp2Ai;
        if (want != have) {
            Log("lp1 flow: request area %u-%u (%s stage): %d AI partners wanted, the session has %d: player set-up again",
                episode, chapter, lp1 ? "LP1" : "LP2", want, have);
            __try { _InterlockedAnd((volatile long*)(main + kGameInfoFlag), (long)~kSessionSetUp); }
            __except (EXCEPTION_EXECUTE_HANDLER) {}
            hkSetup(nullptr, nullptr);   // offline: it checks the network bit itself
        }
    }
    oRequestArea(self, edx, episode, chapter);
}

// ---------------------------------------------------------------- flow
enum class St { Idle, Demos, Intermission, Loading, RestartWait };   // RestartWait: Flow3, a restart's stage load
std::mutex g_m;
St g_st = St::Idle;
int g_mission = -1;        // the mission that was cleared
int g_imMission = 0;       // the intermission's mission (g_mission + 1)
double g_t0 = 0;           // when the state began
double g_imUp = 0;         // when the intermission came up
double g_cueAt = 0;        // when to start the intermission theme (0 = done)
std::string g_fromStage;   // the stage the flow started in (the load of another one ends it)
std::atomic<bool> g_startReq{false};
bool g_test = false;       // door test screen (no mission behind it)
bool g_restart = false;    // Flow3: a mission restart: the stage is in already, START only closes the screen
double g_restartLoad = 0;  // Flow3: Lp1MissionLoadedAt() when the restart was asked (a new value = its load)
std::string g_restartDemos;   // Flow3: the rows before the intermission ("d70000")
int g_on = -1;

double Now() { return GetTickCount64() / 1000.0; }

void Enter(St s, const char* why) {
    static const char* const kName[] = {"idle", "demos", "intermission", "loading", "restart load"};
    Log("lp1 flow: %s -> %s (%s; mission %d, intermission %d)", kName[(int)g_st], kName[(int)s], why, g_mission, g_imMission);
    g_st = s;
    g_t0 = Now();
    if (s == St::Intermission) {
        g_imUp = g_t0;
        g_startReq = false;
        // LP1's InterMission archive brings BGM00001 (its title / menu theme) and plays it under the screen: the stage
        // music fades first (0.5 s), the theme starts after it (a fade also takes streams started while it runs)
        Lp1MusicFade(0.5f);
        g_cueAt = g_t0 + 0.7;
    }
}

bool HasIntermission(int mission) { return mission >= 1 && mission <= 11; }

}  // namespace

// ================================================================ API
void Lp1FlowInstall() {
    HookCode((void*)kSetupSession, (void*)hkSetup, (void**)&oSetup, "aEpisodeBase::setupSessionPlayers 0x008A0C40 (LP1 AI partners rule)");
    HookCode((void*)kRequestArea, (void*)hkRequestArea, (void**)&oRequestArea, "sPlanetArea::requestArea 0x0083B7A0 (LP1 AI partners rule: set-up again)");
    if (IniGet(L"Rules", L"Lp1Partners", L"").empty())   // make the rule visible
        WritePrivateProfileStringW(L"Rules", L"Lp1Partners", L"Off", IniPath().c_str());
    Log("lp1 flow: LP1 AI partners %s ([Rules] Lp1Partners); flow between missions %s ([UI] Lp1Flow)",
        RuleOn() ? "On" : "Off (Wayne alone)", Lp1FlowOn() ? "on (LP1's flow + our report)" : "off");
}

bool Lp1PartnersRule() { return RuleOn(); }
int Lp1PartnersMade() { return g_made; }

bool Lp1FlowOn() {
    if (g_on < 0) g_on = GetPrivateProfileIntW(L"UI", L"Lp1Flow", 1, IniPath().c_str()) != 0 ? 1 : 0;
    return g_on == 1;
}

bool Lp1FlowDemosAtClear(int mission) { return !Lp1FlowOn() || mission == 0; }
bool Lp1FlowReportFor(int mission) { return !Lp1FlowOn() || mission != 0; }

bool Lp1FlowBusy() {
    std::lock_guard<std::mutex> l(g_m);
    return g_st != St::Idle;
}

void Lp1FlowAfterClear(int mission) {
    std::lock_guard<std::mutex> l(g_m);
    if (g_st != St::Idle) return;
    g_mission = mission;
    g_imMission = mission + 1;
    g_fromStage = Lp1MissionStage();
    g_test = false;
    Enter(HasIntermission(g_imMission) ? St::Intermission : St::Loading, "prologue cleared, its closing demos done");
    if (g_st == St::Loading) { std::string why; if (!Lp1MissionNextNow(&why)) Log("lp1 flow: next mission: %s", why.c_str()); }
}

bool Lp1FlowNext(int mission) {
    std::lock_guard<std::mutex> l(g_m);
    if (!Lp1FlowOn() || g_st != St::Idle) return false;
    g_mission = mission;
    g_imMission = mission + 1;
    g_fromStage = Lp1MissionStage();
    g_test = false;
    // the mission's closing demos (Mission01 -> d11x00) play after LP1's result screen, before its next intermission
    if (Lp1DemoMissionEnd(mission, "lp1 flow: after the report")) Enter(St::Demos, "report NEXT: closing demos");
    else if (HasIntermission(g_imMission)) Enter(St::Intermission, "report NEXT");
    else {
        Enter(St::Loading, "report NEXT, no intermission");
        std::string why;
        if (!Lp1MissionNextNow(&why)) { Log("lp1 flow: next mission: %s", why.c_str()); g_st = St::Idle; return false; }
    }
    return true;
}

void Lp1FlowFrame() {
    std::lock_guard<std::mutex> l(g_m);
    if (g_st == St::Idle) return;
    double now = Now(), in = now - g_t0;
    const char* scene = CurrentScene();
    if (scene && !strcmp(scene, "aTitle")) { Log("lp1 flow: title is up: flow reset"); g_st = St::Idle; g_restart = false; return; }
    std::string stage = Lp1MissionStage();
    switch (g_st) {
    case St::Demos:
        if (in > 1.0 && !Lp1DemoBusy()) Enter(HasIntermission(g_imMission) ? St::Intermission : St::Loading, "closing demos done");
        else if (in > 600) Enter(St::Intermission, "closing demos still busy after 600 s");
        if (g_st == St::Loading) { std::string why; if (!Lp1MissionNextNow(&why)) { Log("lp1 flow: next mission: %s", why.c_str()); g_st = St::Idle; } }
        break;
    case St::Intermission:
        if (g_cueAt && now >= g_cueAt) { g_cueAt = 0; Lp1AudioCue("intermission"); }
        if (g_startReq.exchange(false)) {
            if (g_test) { Log("lp1 flow: test intermission closed by START"); g_st = St::Idle; break; }
            if (g_restart) {   // Flow3: a restart loaded the mission's first stage before the rows: just play
                Lp1MusicFade(2.f);
                g_restart = false;
                Log("lp1 flow: START MISSION after the restart rows: %s (already in) plays", stage.c_str());
                g_st = St::Idle;
                break;
            }
            std::string why;
            Lp1MusicFade(2.f);
            if (Lp1MissionNextNow(&why)) Enter(St::Loading, "START MISSION");
            else { Log("lp1 flow: START MISSION: %s: screen closed", why.c_str()); g_st = St::Idle; }
        }
        break;
    case St::RestartWait:   // Flow3: the restart's load of the mission's first stage, then its rows over it
        if (Lp1MissionLoadedAt() > g_restartLoad && !stage.empty() && Lp1MissionPlayer() && in > 0.3) {
            g_fromStage = stage;
            if (!g_restartDemos.empty() && Lp1DemoPlayList(g_restartDemos.c_str(), "lp1 flow: mission restart (LP1 result 4)"))
                Enter(St::Demos, "restart: the mission's rows from the start of its group");
            else Enter(St::Intermission, "restart: no demo before the intermission");
        } else if (in > 40) { Log("lp1 flow: the restart's stage didn't load in 40 s: rows skipped"); g_st = St::Idle; g_restart = false; }
        break;
    case St::Loading:
        // the screen stays up over the old stage until the next one is in play (LP1: 1.4 s from START to gameplay)
        if (!stage.empty() && stage != g_fromStage && in > 0.5) { Log("lp1 flow: %s loaded: done", stage.c_str()); g_st = St::Idle; }
        else if (in > 30) { Log("lp1 flow: the next stage didn't load in 30 s (stage now '%s'): screen closed", stage.c_str()); g_st = St::Idle; }
        break;
    default: break;
    }
}

Lp1Intermission Lp1IntermissionNow() {
    std::lock_guard<std::mutex> l(g_m);
    Lp1Intermission r;
    r.up = g_st == St::Intermission || (g_st == St::Loading && g_imMission > 0 && HasIntermission(g_imMission) && !g_test);
    r.mission = g_imMission;
    r.since = r.up ? Now() - g_imUp : 0;
    r.starting = g_st == St::Loading;
    return r;
}

void Lp1IntermissionStart(const char* who) {
    std::lock_guard<std::mutex> l(g_m);
    if (g_st != St::Intermission || g_startReq) return;
    g_startReq = true;
    Log("lp1 flow: START MISSION (%s), mission %d", who ? who : "?", g_imMission);
}

bool Lp1FlowRestartMission(int mission) {
    std::lock_guard<std::mutex> l(g_m);
    if (!Lp1FlowOn() || g_st != St::Idle || !HasIntermission(mission)) return false;
    // LP1's flow table 0x00B57D58: the rows of a mission's group (word bits 20..23) before its InterMission are the
    // previous mission's closing demo that belongs to this group: group 1 = d70000 (row 4), group 2 = d11x00 (row 7)
    g_restartDemos = mission == 1 ? "d70000" : mission == 2 ? "d11x00" : "";
    g_mission = mission - 1;
    g_imMission = mission;
    g_test = false;
    g_restart = true;
    g_restartLoad = Lp1MissionLoadedAt();
    g_fromStage = Lp1MissionStage();
    Enter(St::RestartWait, "mission restart (LP1: Restart the mission from the beginning)");
    return true;
}

bool Lp1IntermissionTest(int mission) {
    std::lock_guard<std::mutex> l(g_m);
    if (mission <= 0) { if (g_test) { g_st = St::Idle; g_test = false; Log("lp1 flow: test intermission closed"); } return true; }
    if (!HasIntermission(mission) || g_st != St::Idle) return false;
    g_test = true;
    g_mission = mission - 1;
    g_imMission = mission;
    g_fromStage = Lp1MissionStage();
    Enter(St::Intermission, "door test");
    return true;
}
