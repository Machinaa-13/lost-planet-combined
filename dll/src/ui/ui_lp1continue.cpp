// LP1's death -> MISSION FAILED -> Retry, 1:1 on LP1 stages (Continue, 2026-11-25).
//
// Real LP1 (measured in game\LP1e through lp1door, work\scratch\continue\run1..5, shots game\LP1e\shots\cont_*):
//  - death: Wayne falls (act 4), the follow camera stays with the body, the HUD stays; nothing else for 2.3 s
//    (cMissionBase result 2 at 2.27 / 2.29 / 2.32 / 2.38 s in 4 deaths, s223 and s104).
//  - then the MISSION FAILED screen over the frozen view: dark red tint + grid, letterbox bars, a red line sweeping in
//    from the left, "MISSION FAILED" on it (+0.6 s), the menu (+1.1..1.4 s): Retry (default) / Restart / Quit with a help
//    line: "Restart the mission from a waypoint." / "Restart the mission from the beginning." / "Abort the mission."
//    Up / Down wrap. Keys before the menu is up are ignored. No countdown: it waits for you.
//  - Restart and Quit ask first (default No): "This will reset your progress back to the last waypoint. Are you sure you
//    wish to proceed?" / "This will save your progress up to the last waypoint and return you to the main menu. Are you
//    sure you wish to proceed?" Restart = result 4: the mission's flow again (Mission 1: d70000 -> InterMission01 -> s104).
//  - Retry (result 5): ~1 s fade to black, the stage again, ~1 s fade in; control 2.1-2.3 s after Enter, at the last
//    continue point (its pos / angle), with cInfoGame::loadContinue's snapshot (0x009A3940): mission / enemy-set /
//    area-hit / bullet-set words, data posts, global 1..7. So zones and groups after the checkpoint come back unfired /
//    asleep (killed Akrid of a group woken after the checkpoint: gone, group asleep again), flags set after it are
//    cleared. Your character is new: full life, T-ENG 1000, the mission's start weapons (the snapshot has no loadout).
//  - Death -> control for a player who presses Enter as soon as the menu is up: ~3.7 + 2.1 = ~5.8 s.
// Ours (LP1 stage, mission runtime on, solo, Battle Gauge off = LP1 rules): the same screen in our style (steel rows,
// orange highlight, LP1's red tint / grid / line), the same timings; Retry = Lp1MissionRestartNow (the checkpoint's
// flag snapshot + the stage again, as LP1), Restart = Lp1MissionRestartMissionNow (the mission's first stage, flags reset;
// LP1's d70000 / InterMission before it are not replayed: Flow's), Quit = the pause menu's quit to menu. Input is held
// from the death on (LP2's "respawn sooner" press never reaches the game), Flash hidden while the screen shows.
// Co-op (Online or 2+ human players) and Battle Gauge on: LP2's own respawn, unchanged (LP1 had no co-op continue).
// Switch: [LP1Test] Lp1Continue=1 (default; 0 = LP2's respawn + the checkpoint move, as before).
// Door: ui.lp1continue (read phase; write 1..3 = pick Retry / Restart / Quit, confirmed), ui.lp1continuetimes.
#include "ui_internal.h"
#include "ui_ingame.h"
#include "../dev/warp.h"
#include "../lp1/mission.h"
#include "../lp1/lp1_demo.h"
#include "../lp1/lp1_flow.h"
#include "../dev/construct_profile.h"   // Forge9m 2026-12-22
#include <atomic>
#include <cmath>
#include <cstring>

using namespace ui;

namespace {

enum Phase : int { Idle = 0, Dying = 1, Screen = 2, Confirm = 3, FadeOut = 4, Loading = 5, FadeIn = 6 };
constexpr double kScreenAfter = 2.3;   // death -> screen (LP1 2.27..2.38 s)
constexpr float kTitleAt = 0.4f, kMenuAt = 1.1f, kInputAt = 1.4f;
constexpr float kFadeOut = 0.8f, kRequestAt = 0.6f, kFadeIn = 0.7f, kSettle = 0.55f;

std::atomic<int> g_phase{Idle};
std::atomic<int> g_sel{0};          // 0 Retry, 1 Restart, 2 Quit
std::atomic<int> g_pick{-1};        // UI / door -> game thread
std::atomic<int> g_confirmSel{1};
double g_t0;                        // phase start (game thread clock)
double g_deathAt, g_screenAt, g_pickAt, g_readyAt;
float g_uiT;                        // seconds the screen has been drawn (Present thread)
float g_fadeA;                      // black on top (Present thread mirror)
bool g_seenLoad;
double g_loadId;                    // Lp1MissionLoadedAt() at the death: another load ends the screen
void* g_me;
int g_on = -1;
double g_lastScreenS = -1, g_lastControlS = -1, g_lastTotalS = -1;

double Now() { return GetTickCount64() / 1000.0; }
template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool Life(void* u, float* out) {
    using GetLife_t = float(__thiscall*)(void*);   // uCharacterBase mLife getter 0x009B6F80
    __try { *out = ((GetLife_t)0x009B6F80)(u); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool Online() {
    BYTE* net = nullptr;
    DWORD f = 0;
    return Rd((void*)0x01852144, &net) && net && Rd(net + 0x20, &f) && (f & 2);
}
int Humans() {   // sGameManager mPlayerNum (+0x254) - sNetRuleMediator aiSlot (+0x72), as lp1_hints.cpp
    BYTE* gm = nullptr;
    BYTE* rule = nullptr;
    BYTE n = 1, ai = 0;
    if (!Rd((void*)0x018520C0, &gm) || !gm || !Rd(gm + 0x254, &n)) return 1;
    if (Rd((void*)0x01852850, &rule) && rule) Rd(rule + 0x72, &ai);
    return (int)n - (int)ai;
}
bool On() {
    if (g_on < 0) g_on = IniInt(L"LP1Test", L"Lp1Continue", 1) != 0 ? 1 : 0;
    return g_on == 1;
}
bool Eligible() {   // LP1 rules for a death here
    return On() && IngameEnabled() && Lp1MissionOn() && !Lp1MissionStage().empty() && !Lp1MissionGauge() && !Online() &&
           Humans() < 2 && !Lp1FlowBusy() &&   // not after a clear (demos / InterMission: the flow owns the stage)
           !CProfileActive();   // Forge9m 2026-12-22: Construct: deaths respawn in place (no MISSION FAILED, no reload)
}
void Enter(Phase p, const char* why) {
    static const char* const kName[] = {"idle", "dying", "screen", "confirm", "fade out", "loading", "fade in"};
    Log("lp1 continue: %s -> %s (%s)", kName[g_phase.load()], kName[p], why);
    g_phase = p;
    g_t0 = Now();
    if (p != Dying) g_me = nullptr;   // Crash4: only the Dying phase reads it; no body pointer kept past it
}
const char* kRow[3] = {"RETRY", "RESTART", "QUIT"};
const char* kHelp[3] = {"Restart the mission from a waypoint.", "Restart the mission from the beginning.", "Abort the mission."};
const char* kAsk[3] = {"",
                       "This will reset your progress back to the last waypoint. Are you sure you wish to proceed?",
                       "This will save your progress up to the last waypoint and return you to the main menu. Are you sure you wish to proceed?"};
}  // namespace

// ---------------------------------------------------------------- game thread (IngameGameThread)
void Lp1ContinueGameThread() {
    double now = Now();
    int ph = g_phase;
    if (ph == Idle) {
        if (!Eligible() || Lp1DemoBusy() || ReportVisible()) return;   // a cut-scene's camera unit / the report over a cleared stage
        void* me = Lp1MissionPlayer();
        BYTE cat = 0;
        float life = 1.f;
        if (!me || !Rd((BYTE*)me + 0x1F, &cat) || cat != 1 || !Life(me, &life) || life > 0.f) return;
        g_me = me;
        g_deathAt = now;
        g_loadId = Lp1MissionLoadedAt();
        g_sel = 0;
        Enter(Dying, "your character died on an LP1 stage (LP1: MISSION FAILED in 2.3 s)");
        return;
    }
    if (ph == Dying) {
        float life = 0.f;
        // Crash4 2026-12-03: the load check first: after another load g_me is a freed body (the stale-pointer sweep's
        // one raw holder in lp1_death_continue); its life getter must not run on it
        if (!Eligible() || Lp1MissionLoadedAt() != g_loadId || (Life(g_me, &life) && life > 0.f)) { Enter(Idle, "alive again / another load"); return; }
        if (now - g_deathAt >= kScreenAfter && !Lp1DemoBusy()) {
            g_screenAt = now;
            g_uiT = 0.f;
            g_pick = -1;
            Enter(Screen, "MISSION FAILED");
        }
        return;
    }
    if (ph == Screen || ph == Confirm) {
        if (WarpStatus() == WarpState::Loading || Lp1MissionStage().empty() || Lp1MissionLoadedAt() != g_loadId) {
            Enter(Idle, "a load / scene change took over");
            return;
        }
        int pick = g_pick.exchange(-1);
        if (pick < 0) return;
        g_pickAt = now;
        g_lastScreenS = g_screenAt - g_deathAt;
        if (pick == 2) {   // Quit (confirmed): the pause menu's quit (stats saved, our main menu)
            IngameRequestAction(4);
            Enter(Idle, "Quit");
            return;
        }
        g_sel = pick;
        g_seenLoad = false;
        g_readyAt = 0;
        Enter(FadeOut, pick == 0 ? "Retry" : "Restart");
        return;
    }
    if (ph == FadeOut) {
        if (now - g_t0 >= kRequestAt) {
            IngameRequestAction(g_sel == 0 ? 2 : 3);   // 2 = Lp1MissionRestartNow, 3 = Lp1MissionRestartMissionNow
            Enter(Loading, g_sel == 0 ? "restart from the checkpoint requested" : "restart mission requested");
        }
        return;
    }
    if (ph == Loading) {
        if (WarpStatus() == WarpState::Loading || Lp1MissionStage().empty()) g_seenLoad = true;
        void* me = Lp1MissionPlayer();
        float life = 0.f;
        bool up = g_seenLoad && WarpStatus() != WarpState::Loading && !Lp1MissionStage().empty() && me && Life(me, &life) && life > 0.f;
        if (up && !g_readyAt) g_readyAt = now;
        // Flow3 2026-11-25: Restart replays LP1's rows before the mission (lp1_flow: Mission 1 d70000 -> InterMission01)
        // over the reloaded first stage: stay black until the demo draws or the InterMission screen is up
        if (g_sel == 1 && g_readyAt && Lp1FlowBusy()) {
            char dn[32];
            float fr = -1.f;
            if (Lp1IntermissionNow().up || Lp1DemoNow(dn, sizeof(dn), &fr)) {
                g_lastControlS = now - g_pickAt;
                g_lastTotalS = now - g_deathAt;
                Log("lp1 continue: restart: LP1's rows before the mission took over (%s) %.2f s after the pick",
                    Lp1IntermissionNow().up ? "InterMission" : dn, g_lastControlS);
                Enter(Idle, "restart rows playing");
            } else if (now - g_t0 > 40) Enter(Idle, "the restart rows didn't start in 40 s");
            return;
        }
        if (g_readyAt && now - g_readyAt >= kSettle) {   // the runtime moves you to the checkpoint 0.5 s after the load
            Enter(FadeIn, "in the stage again");
            g_lastControlS = now - g_pickAt;
            g_lastTotalS = now - g_deathAt;
            Log("lp1 continue: death -> screen %.2f s, pick -> control %.2f s, death -> control %.2f s", g_lastScreenS,
                g_lastControlS, g_lastTotalS);
        } else if (now - g_t0 > 40) Enter(Idle, "the reload took over 40 s");
        return;
    }
    if (ph == FadeIn && now - g_t0 >= kFadeIn) Enter(Idle, "done");
}

// ---------------------------------------------------------------- UI (Present thread)
bool Lp1ContinueCapturing() { int p = g_phase; return p >= Dying && p <= Loading; }
bool Lp1ContinueVisible() { int p = g_phase; return p >= Screen; }
bool Lp1ContinueWantsPause() { int p = g_phase; return p == Screen || p == Confirm; }

void Lp1ContinueFrame(ImDrawList* dl, float W, float H, float dt, const InputFrame& in) {
    int ph = g_phase;
    if (ph >= FadeOut) {   // black on top: fade out, hold through the load, fade in
        float a = 1.f;
        double t = Now() - g_t0;
        if (ph == FadeOut) a = fminf(1.f, (float)(t / kFadeOut));
        if (ph == FadeIn) a = fmaxf(0.f, 1.f - (float)(t / kFadeIn));
        if (ph == FadeOut) { /* the screen stays under the fade */ }
        else { dl->AddRectFilled(ImVec2(0, 0), ImVec2(W, H), IM_COL32(0, 0, 0, (int)(255 * a))); return; }
        g_fadeA = a;
    }
    g_uiT += dt;
    float t = g_uiT;
    float a0 = fminf(1.f, t / 0.15f);
    // LP1's look: the frozen view under a dark red tint and a fine grid, letterbox bars, a red line sweeping in
    dl->AddRectFilled(ImVec2(0, 0), ImVec2(W, H), WithA(col::FailTint, (int)(150 * a0)));
    float cell = H / 34.f;
    for (float x = fmodf(W * 0.5f, cell); x < W; x += cell) dl->AddLine(ImVec2(x, 0), ImVec2(x, H), WithA(col::FailGrid, (int)(22 * a0)));
    for (float y = fmodf(H * 0.5f, cell); y < H; y += cell) dl->AddLine(ImVec2(0, y), ImVec2(W, y), WithA(col::FailGrid, (int)(22 * a0)));
    float bar = H * 0.067f;
    dl->AddRectFilledMultiColor(ImVec2(0, 0), ImVec2(W, bar), IM_COL32(0, 0, 0, (int)(235 * a0)), IM_COL32(0, 0, 0, (int)(235 * a0)),
                                IM_COL32(0, 0, 0, (int)(120 * a0)), IM_COL32(0, 0, 0, (int)(120 * a0)));
    dl->AddRectFilledMultiColor(ImVec2(0, H - bar), ImVec2(W, H), IM_COL32(0, 0, 0, (int)(120 * a0)), IM_COL32(0, 0, 0, (int)(120 * a0)),
                                IM_COL32(0, 0, 0, (int)(235 * a0)), IM_COL32(0, 0, 0, (int)(235 * a0)));
    float cx = W * 0.5f, ly = H * 0.365f;
    float sweep = fminf(1.f, t / 0.5f);
    float lx = W * (1.f - (1.f - sweep) * (1.f - sweep));
    dl->AddRectFilled(ImVec2(0, ly - H * 0.006f), ImVec2(lx, ly + H * 0.006f), WithA(col::FailGlow, (int)(60 * a0)));
    dl->AddRectFilled(ImVec2(0, ly - H * 0.0018f), ImVec2(lx, ly + H * 0.0018f), WithA(col::FailLine, (int)(235 * a0)));
    // title on the line
    float ta = fminf(1.f, fmaxf(0.f, (t - kTitleAt) / 0.3f));
    const char* head = "MISSION FAILED";
    float tr = FontSize(Font::Title) * 0.16f;
    float hw = TextWidth(Font::Title, head, tr);
    float hy = ly - FontSize(Font::Title) * 0.55f;
    dl->AddRectFilled(ImVec2(cx - hw * 0.5f - H * 0.02f, hy - H * 0.01f), ImVec2(cx + hw * 0.5f + H * 0.02f, hy + FontSize(Font::Title) * 1.1f),
                      WithA(col::FailTitle, (int)(150 * ta)));
    Text(dl, Font::Title, ImVec2(cx - hw * 0.5f, hy), Alpha(col::Ice, ta), head, tr);
    // the menu
    float ma = fminf(1.f, fmaxf(0.f, (t - kMenuAt) / 0.3f));
    bool live = t >= kInputAt && ph == Screen;
    unsigned nav = live ? in.nav : 0;
    float bw = H * 0.46f, bh = H * 0.055f, gap = H * 0.012f, bx = cx - bw * 0.5f, y0 = H * 0.49f;
    int sel = g_sel;
    if (nav & NavUp) sel = (sel + 2) % 3;
    if (nav & NavDown) sel = (sel + 1) % 3;
    bool accept = (nav & NavAccept) != 0;
    for (int i = 0; i < 3 && ma > 0.f; i++) {
        ImVec2 b0(bx, y0 + i * (bh + gap)), b1(bx + bw, b0.y + bh);
        bool hov = live && in.mouseX >= b0.x && in.mouseX < b1.x && in.mouseY >= b0.y && in.mouseY < b1.y;
        if (hov && in.mouseMoved) sel = i;
        if (hov && in.click) { sel = i; accept = true; }
        bool s = sel == i;
        SkinButton(dl, b0, b1, s ? WithA(col::Orange, 70) : WithA(col::RowFillDark, 210), s ? col::Orange : col::SteelEdge, ma, s, H * 0.006f);
        float tw = TextWidth(Font::Body, kRow[i], FontSize(Font::Body) * 0.06f);
        Text(dl, Font::Body, ImVec2(cx - tw * 0.5f, b0.y + (bh - FontSize(Font::Body)) * 0.5f), Alpha(s ? col::SelText : col::Ice, ma),
             kRow[i], FontSize(Font::Body) * 0.06f);
    }
    g_sel = sel;
    if (ma > 0.f) {   // LP1's help box under the menu
        float hy2 = H * 0.735f, hbw = H * 0.85f, hbh = H * 0.11f;
        Panel(dl, ImVec2(cx - hbw * 0.5f, hy2), ImVec2(cx + hbw * 0.5f, hy2 + hbh), ma);
        const char* help = kHelp[sel];
        Text(dl, Font::Body, ImVec2(cx - TextWidth(Font::Body, help) * 0.5f, hy2 + (hbh - FontSize(Font::Body)) * 0.5f), Alpha(col::Ice, ma), help);
        const char* hint = in.pad ? "A  select     D-PAD  move" : "ENTER  select     ARROWS  move";
        Text(dl, Font::Small, ImVec2(cx - TextWidth(Font::Small, hint) * 0.5f, H * 0.88f), Alpha(col::IceDim, ma), hint);
    }
    if (ph == Screen && accept) {
        if (sel == 0) { g_pick = 0; InputReset(); }
        else { g_confirmSel = 1; g_uiT = fmaxf(g_uiT, kInputAt); g_phase = Confirm; g_t0 = Now(); InputReset(); }
    }
    if (ph == Confirm) {   // LP1 asks first for Restart and Quit (default No)
        int cs = g_confirmSel;
        float ct = (float)(Now() - g_t0);
        int r = ConfirmBox(dl, W, H, 1.f, ct, kAsk[sel], 1, &cs, in, in.nav);
        g_confirmSel = cs;
        if (r == 1) { g_pick = sel; InputReset(); }
        else if (r == 2) { g_phase = Screen; InputReset(); }
    }
    if (in.showCursor && (ph == Screen || ph == Confirm)) {
        float s = H * 0.022f, mx = in.mouseX, my = in.mouseY;
        dl->AddTriangleFilled(ImVec2(mx, my), ImVec2(mx, my + s), ImVec2(mx + s * 0.68f, my + s * 0.68f), col::Ice);
    }
    if (ph == FadeOut) dl->AddRectFilled(ImVec2(0, 0), ImVec2(W, H), IM_COL32(0, 0, 0, (int)(255 * g_fadeA)));
}

// ---------------------------------------------------------------- door
bool Lp1ContinueDoorGet(const char* what, double* v) {
    if (!strcmp(what, "lp1continue")) { *v = g_phase; return true; }
    if (!strcmp(what, "lp1continuesel")) { *v = g_sel; return true; }
    if (!strcmp(what, "lp1continuescreen")) { *v = g_lastScreenS; return true; }
    if (!strcmp(what, "lp1continuecontrol")) { *v = g_lastControlS; return true; }
    if (!strcmp(what, "lp1continuetotal")) { *v = g_lastTotalS; return true; }
    return false;
}
bool Lp1ContinueDoorSet(const char* what, double v) {
    if (strcmp(what, "lp1continue")) return false;
    int p = (int)v;   // 1 Retry, 2 Restart, 3 Quit (as picked and confirmed on the screen)
    if (p < 1 || p > 3 || (g_phase != Screen && g_phase != Confirm)) return false;
    g_sel = p - 1;
    g_pick = p - 1;
    return true;
}
