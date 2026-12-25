// LP1's campaign flow between missions + the LP1 AI partners host rule (Flow, 2026-11-24). Header: lp1_flow.h (what
// LP1 does, what we do, the switches). Notes: notes\lp1-missions.md "Between missions (Flow, 2026-11-24)".
#include "../lpc.h"
#include "mission.h"
#include "lp1_demo.h"
#include "lp1_voice.h"
#include "lp1_flow.h"
#include "../dev/warp.h"   // Warp2 2026-12-03: WarpRequests (a warp the flow didn't make ends it)
#include "../ui/ui_ingame.h"   // Warp2: ReportLp1ClearHandled
#include "../dev/construct_profile.h"   // Forge9m 2026-12-22: CProfileGateRequestArea
#include <atomic>
#include <intrin.h>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>

bool Lp1TablesLoaded();   // lp1_redirect.cpp: an LP1 stage's tables are loaded (true during its area set-up)

void Lp1SysSe(int req);   // lp1_hints.cpp (Sound12: SYSTEM_00, game thread)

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

// PartnersOff 2026-12-24 (lead: the rule must hold online too; Off = empty places). Online the members come from the
// host's lobby, not from the set-up above: the host's Start (uIdCampaignLobby::hostFillMembers 0x00EBC6E0, thiscall
// (bool), RET 4) and the result screen's next start (aCampaignResult::fillAiAndStart 0x0089E5C0, no args, plain RET)
// fill every free place up to sNetRuleMediator aiSlot with an AI partner (fillAiMember). Measured before (LP2m host,
// System Link, 4 open slots, rule Off): rows 1-3 AI with bodies, net numbers 2-4. With the rule Off and an LP1 stage
// next (LP1 tables loaded, the rule block's episode / area 1-08), aiSlot is 0 while they run, then LP2's own value back.
constexpr uintptr_t kHostFill = 0x00EBC6E0;
constexpr uintptr_t kResultFill = 0x0089E5C0;
using HostFill_t = int(__fastcall*)(void* self, void* edx, char go);
using ResultFill_t = int(__cdecl*)();
HostFill_t oHostFill;
ResultFill_t oResultFill;
std::atomic<int> g_fillsEmptied{0};

bool Lp1StageNext(u8* rule) {   // the start that runs now loads an LP1 stage
    u8 ep = 0, area = 0;
    return Lp1TablesLoaded() && Rd(rule + 0x78, &ep) && Rd(rule + 0x79, &area) && ep == 1 && area == 8;
}
template <class F> int WithoutAi(const char* who, F call) {
    u8* rule = nullptr;
    u8 ai = 0;
    bool off = Rd((void*)kNetRule, &rule) && rule && Rd(rule + kAiSlot, &ai) && !RuleOn() && Lp1StageNext(rule);
    if (!off) return call();
    Wr<u8>(rule + kAiSlot, 0);
    int r = call();
    Wr<u8>(rule + kAiSlot, ai);
    g_fillsEmptied++;
    Log("lp1 flow: %s: LP1 AI partners rule Off: free places stay empty (aiSlot %u -> 0 while it fills, then back)", who, ai);
    return r;
}
int __fastcall hkHostFill(void* self, void* edx, char go) {
    if (go != 1) return oHostFill(self, edx, go);
    return WithoutAi("host's Start (hostFillMembers)", [&] { return oHostFill(self, edx, go); });
}
int __cdecl hkResultFill() {
    return WithoutAi("next start from the result (fillAiAndStart)", [&] { return oResultFill(); });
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
    {   // Forge9m 2026-12-22: in a Construct profile LP2's own area requests (a chapter's next area, its restart) are
        // dropped: you stay on the map (MISSION: the end callback). Warp's requests come from our DLL and pass.
        DWORD caller = (DWORD)(uintptr_t)_ReturnAddress();
        if (CProfileGateRequestArea(episode, chapter, caller >= 0x00400000 && caller < 0x00400000 + kExeSizeOfImage)) return;
    }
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
unsigned g_warps = 0;      // Warp2 2026-12-03: WarpRequests() when the state began (a new one = a warp from elsewhere)

double Now() { return LpcTestNow(); }   // Turbo 2026-11-29: QPC seconds; game time under the door's test-only `time speed` (lpc.h)

void ImSeBuild(double t0);   // Sound12 (below)
void Enter(St s, const char* why) {
    static const char* const kName[] = {"idle", "demos", "intermission", "loading", "restart load"};
    Log("lp1 flow: %s -> %s (%s; mission %d, intermission %d)", kName[(int)g_st], kName[(int)s], why, g_mission, g_imMission);
    g_st = s;
    g_t0 = Now();
    g_warps = WarpRequests();   // Warp2: the flow's own loads (START, restart) are counted before this
    if (s == St::Intermission) {
        g_imUp = g_t0;
        g_startReq = false;
        ImSeBuild(g_t0);   // Sound12: LP1's screen sounds
        // LP1's InterMission archive brings BGM00001 (its title / menu theme) and plays it under the screen: the stage
        // music fades first (0.5 s), the theme starts after it (a fade also takes streams started while it runs)
        Lp1MusicFade(0.5f);
        g_cueAt = g_t0 + 0.7;
    }
}

bool HasIntermission(int mission) { return mission >= 1 && mission <= 11; }

// ---------------------------------------------------------------- Sound12 2026-12-02: the InterMission screen's sounds
// LP1 uIdInterMission00 (update vfunc_17 0x0095BFA0 -> 0x0095BC80 / 0x0095B780; all playSeByName(SYSTEM\SYSTEM_00, req,
// 0, 0, 1), 2D): the lines slide in (state 3 0x0095B880) 25; 16 frames later the mission number 28; per rundown block
// (objectives, destination, other: 0x0095BAB0) its mark 26, its heading 26, after 8 frames its lines 27 each (4 frames
// apart; a press shows the block's rest with one 27); 24 frames after the last block 28 with "A : Start Mission";
// START (0x0095B780) 9 and the music fades over 30 frames. Times below are LP1's, measured from the InterMission01 row
// in 7 LP1 tours (work\scratch\parity\run3_retour_*, run4_retour2_*: 25 at 1.55 s, 28 2.18, 26 2.72 / 3.00, 27 3.27 /
// 3.56, 26 4.38 / 4.66, 27 4.93, 26 5.61 / 5.89, 27 6.16 / 6.45, 28 7.40; +-0.01 s). How many lines click per block
// comes from LP1's message check 0x00670FA0 on sMessage slot 0 (not the PDA text: Mission 1 clicks 2 / 1 / 2 of its
// 4 / 1 / 4 lines); only Mission 1's is measured, the other missions use the same counts (GUESS).
struct ImSe { double at; int req; bool skippable; };
std::vector<ImSe> g_imSe;
size_t g_imSeNext = 0;
std::atomic<bool> g_imSkip{false};
unsigned g_imSePlayed = 0;
void ImSeBuild(double t0) {
    static const int kLines[3] = {2, 1, 2};               // Mission 1 (LP1 tours); GUESS for the others
    static const double kGapAfter[3] = {0.82, 0.68, 0.95}; // a block's last sound -> the next block's mark / the final 28
    g_imSe.clear(); g_imSeNext = 0; g_imSkip = false;
    g_imSe.push_back({t0 + 1.55, 25, false});
    g_imSe.push_back({t0 + 2.18, 28, false});
    double s = t0 + 2.72;
    for (int i = 0; i < 3; i++) {
        g_imSe.push_back({s, 26, true});
        g_imSe.push_back({s + 0.28, 26, true});
        double end = s + 0.28;
        for (int k = 0; k < kLines[i]; k++) { end = s + 0.55 + 0.285 * k; g_imSe.push_back({end, 27, true}); }
        s = end + kGapAfter[i];
    }
    g_imSe.push_back({s, 28, false});   // the last block's gap leads to the final 28
}
void ImSeTick(double now) {
    if (g_imSkip.exchange(false) && g_imSeNext < g_imSe.size()) {   // ours shows all the text at once: one 27 now, the
        bool any = false;                                          // final 28 LP1's 0.95 s later, the rest dropped
        for (size_t i = g_imSeNext; i < g_imSe.size(); i++) if (g_imSe[i].skippable) any = true;
        if (any) {
            std::vector<ImSe> rest;
            for (size_t i = g_imSeNext; i < g_imSe.size(); i++) if (!g_imSe[i].skippable && g_imSe[i].req != 28) rest.push_back(g_imSe[i]);
            rest.push_back({now, 27, false});
            rest.push_back({now + 0.95, 28, false});
            g_imSe = rest; g_imSeNext = 0;
            Log("lp1 flow: intermission text shown at once: SYSTEM_00 27 now, 28 in 0.95 s");
        }
    }
    while (g_imSeNext < g_imSe.size() && now >= g_imSe[g_imSeNext].at) {
        Lp1SysSe(g_imSe[g_imSeNext].req);
        g_imSePlayed++;
        g_imSeNext++;
    }
}

}  // namespace

// ================================================================ API
void Lp1FlowInstall() {
    HookCode((void*)kSetupSession, (void*)hkSetup, (void**)&oSetup, "aEpisodeBase::setupSessionPlayers 0x008A0C40 (LP1 AI partners rule)");
    HookCode((void*)kRequestArea, (void*)hkRequestArea, (void**)&oRequestArea, "sPlanetArea::requestArea 0x0083B7A0 (LP1 AI partners rule: set-up again)");
    HookCode((void*)kHostFill, (void*)hkHostFill, (void**)&oHostFill, "uIdCampaignLobby::hostFillMembers 0x00EBC6E0 (LP1 AI partners rule online)");
    HookCode((void*)kResultFill, (void*)hkResultFill, (void**)&oResultFill, "aCampaignResult::fillAiAndStart 0x0089E5C0 (LP1 AI partners rule online)");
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

// Chris 2026-11-25 ("an after action report after every mission, even LP1"): the prologue gets the report too, so with
// the flow on every mission's closing demos follow the report's NEXT (Lp1FlowNext); the flow off plays them at the clear
bool Lp1FlowDemosAtClear(int) { return !Lp1FlowOn(); }

bool Lp1FlowBusy() {
    std::lock_guard<std::mutex> l(g_m);
    return g_st != St::Idle;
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

void Lp1PartnersForget() { g_savedAi = -1; }

void Lp1FlowFrame() {
    if (g_savedAi >= 0 && WarpKeepPartners()) {   // LP2's campaign menu fills the slots itself: an older stage's value must not go over them
        const char* sc = CurrentScene();
        if (sc && (!strcmp(sc, "aCampaign") || !strcmp(sc, "aCampaignList") || !strncmp(sc, "aCampaignLobby", 14))) Lp1PartnersForget();
    }
    std::lock_guard<std::mutex> l(g_m);
    if (g_st == St::Idle) return;
    double now = Now(), in = now - g_t0;
    const char* scene = CurrentScene();
    if (scene && !strcmp(scene, "aTitle")) { Log("lp1 flow: title is up: flow reset"); g_st = St::Idle; g_restart = false; return; }
    std::string stage = Lp1MissionStage();
    // Warp2 2026-12-03: a warp the flow didn't ask for (the door, a scenario, our menus) ends the closing demos / the
    // InterMission screen: the screen's pause (ui_ingame.cpp) must not stay over the warp's load, and the old mission's
    // intermission must not come up over the new stage. Turbo2's bench: s111 clear -> InterMission 02 -> `warp lp1 223`.
    if ((g_st == St::Demos || g_st == St::Intermission) && WarpRequests() != g_warps) {
        Log("lp1 flow: a warp took over (%s, mission %d, intermission %d): flow ended, the screen closed",
            g_st == St::Demos ? "closing demos" : "InterMission screen", g_mission, g_imMission);
        if (g_st == St::Intermission) Lp1MusicFade(1.f);   // its theme (BGM00001) goes as at START
        g_imSe.clear(); g_imSeNext = 0;
        g_st = St::Idle;
        g_restart = g_test = false;
        ReportLp1ClearHandled();   // the cleared stage is still in for a frame or two: no second report over the warp
        return;
    }
    switch (g_st) {
    case St::Demos:
        if (in > 1.0 && !Lp1DemoBusy()) Enter(HasIntermission(g_imMission) ? St::Intermission : St::Loading, "closing demos done");
        else if (in > 600) Enter(St::Intermission, "closing demos still busy after 600 s");
        if (g_st == St::Loading) { std::string why; if (!Lp1MissionNextNow(&why)) { Log("lp1 flow: next mission: %s", why.c_str()); g_st = St::Idle; } }
        break;
    case St::Intermission:
        if (g_cueAt && now >= g_cueAt) { g_cueAt = 0; Lp1AudioCue("intermission"); }
        ImSeTick(now);   // Sound12
        if (g_startReq.exchange(false)) {
            g_imSe.clear(); g_imSeNext = 0;
            Lp1SysSe(9);     // Sound12: LP1 0x0095B780: START = SYSTEM_00 9 (and the music fade below)
            Log("lp1 flow: START: SYSTEM_00 9 (%u screen sounds before it)", g_imSePlayed);
            g_imSePlayed = 0;
            if (g_test) { Log("lp1 flow: test intermission closed by START"); g_st = St::Idle; break; }
            if (g_restart) {   // Flow3: a restart loaded the mission's first stage before the rows: just play
                Lp1MusicFade(1.f);   // Sound12: LP1 0x0095B780 fadeBgm(-1, 0, 30 frames)
                g_restart = false;
                Log("lp1 flow: START MISSION after the restart rows: %s (already in) plays", stage.c_str());
                g_st = St::Idle;
                break;
            }
            std::string why;
            Lp1MusicFade(1.f);   // Sound12: LP1 0x0095B780 fadeBgm(-1, 0, 30 frames) (was 2 s)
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

void Lp1IntermissionSkip() { g_imSkip = true; }   // Sound12 (ui_intermission.cpp: the text shown at once)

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
    if (mission <= 0) {
        if (g_test) { g_st = St::Idle; g_test = false; Log("lp1 flow: test intermission closed"); }
        else if (g_st == St::Intermission) {
            // Warp2 2026-12-03: door `ui.intermission 0` used to answer "applied" and leave a real screen up (and the
            // game paused under it): s111_clear_skip's and crash_warploop's clean-ups. Now it closes it: no START, no
            // load; the cleared stage stays and plays on unpaused.
            g_imSe.clear(); g_imSeNext = 0;
            g_st = St::Idle;
            g_restart = false;
            Lp1MusicFade(1.f);
            ReportLp1ClearHandled();   // the stage stays cleared: no second report for it
            Log("lp1 flow: InterMission screen %d closed by the door (no START: no load, the stage plays on)", g_imMission);
        }
        return true;
    }
    if (!HasIntermission(mission) || g_st != St::Idle) return false;
    g_test = true;
    g_mission = mission - 1;
    g_imMission = mission;
    g_fromStage = Lp1MissionStage();
    Enter(St::Intermission, "door test");
    return true;
}
