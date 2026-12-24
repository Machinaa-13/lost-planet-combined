// LP1's attack tickets on LP1 stages (AttackWin, 2026-12-23). Notes: notes\engine\ai-and-think.md "Attack tickets".
//
// Both games gate an enemy's attack start with think condition 0x40000008, and their Akrid scripts ask it before
// attacking (LP1 scripts of uAk00, uAk01, uAk09, uAk0B, uAk11, uAk40 and one more; ours runs LP1's own scripts on LP2's
// runner, lp1_akrid_ai.py, so the same asks reach LP2's answer). The rules differ:
//   LP1 (condition 0x006FD500 -> 0x006FCEA0 -> 0x009A4120, per-frame timer 0x009A41A0, counts zeroed every frame by
//   0x009A42C0): kind = (unit vfunc 0x314 & 0x17F77) ? 1 : 0. A kind gives at most 1 / 3 / 5 / 10 (kind 1: 5 / 10 / 25 /
//   50) starts IN ONE FRAME, Easy .. Extreme (0x00CBF510 / 518). The first start of a frame sets the window to 60 / 90 /
//   120 / 180 frames (0x00CBF520 / 530); when no start refreshes it and it runs out, starts stop for 90 / 60 / 45 / 30
//   frames (kind 1 180 / 120 / 90 / 60; 0x00CBF540 / 550). Frames = LP1's 60 fps frames (sPlanetMain +0x68).
//   LP2 (condition 0x0098A3F0 -> 0x009891D0 -> cInfoGame 0x00F74D00, timer 0x00F74E40, pre-count 0x00F74EE0): the same
//   tables, but the count starts each frame at the number of units ALREADY ATTACKING (so the max is "attacking at
//   once", not "starting this frame"), the window starts only when nobody attacks, times count LP2's 30 fps frames
//   (mTrueDeltaTime: twice as long), one player x0.8 max / x0.8 window / x1.2 pause (two x0.9 / x0.9 / x1.1), and Akrid
//   models 0x01 (Trilid), 0x0B (Sepia), 0x17, 0x1C, 0x77, 0x9B always pass (0x61 kind 4; humans kind 5).
// On LP1 stages this answers condition 0x40000008 with LP1's rule (own state, ticked by LP2's per-frame ticket timer
// 0x00F74E40, whose own work still runs for LP2's other users). [LP1Test] AttackWindow=1 (0 = LP2's rule).
#include "../lpc.h"
#include "mission.h"
#include "lp1_attackwin.h"
#include "../mods.h"   // Mods1 2026-12-23: ModsAttackAsk
#include <cstdio>

bool Lp1BossStageUp();   // lp1_boss.cpp: an LP1 stage is up

namespace {

using u8 = uint8_t;
constexpr uintptr_t kInfoManager = 0x01852238;   // sInfoManager*; cInfoGame mDifficulty at +0x5E0
constexpr uintptr_t kMain = 0x018D08AC;          // g_sMain (sPlanetMain*); mTrueDeltaTime at +0x14810 (30 fps frames)
constexpr int kMax[2][4] = {{1, 3, 5, 10}, {5, 10, 25, 50}};                       // LP1 0x00CBF510 / 0x00CBF518
constexpr float kWindow[2][4] = {{60, 90, 120, 180}, {60, 90, 120, 180}};          // LP1 0x00CBF520 / 0x00CBF530
constexpr float kPause[2][4] = {{90, 60, 45, 30}, {180, 120, 90, 60}};             // LP1 0x00CBF540 / 0x00CBF550

int g_on = 1;
struct Kind { bool open = true; float window = 0, pause = 0; int count = 0; };
Kind g_k[2];
volatile LONG g_asks[2], g_granted[2], g_denied[2], g_closed[2];   // since the game started (door lp1.attack*)

template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool On() { return g_on > 0 && Lp1BossStageUp(); }
// LP2 difficulty (3 Easy, 0 Normal, 1 Hard, 2 Extreme) -> LP1 level 0 Easy .. 3 Extreme (Normal when unknown)
int Lv() {
    u8* info = nullptr;
    u8 d = 0;
    if (!Rd((void*)kInfoManager, &info) || !info || !Rd(info + 0x5E0, &d)) return 1;
    switch (d) { case 3: return 0; case 0: return 1; case 1: return 2; case 2: return 3; default: return 1; }
}

// LP1 0x009A4120
bool Grant(int k) {
    Kind& s = g_k[k];
    int lv = Lv();
    InterlockedIncrement(&g_asks[k]);
    if (!s.open) { InterlockedIncrement(&g_closed[k]); InterlockedIncrement(&g_denied[k]); return false; }
    if (s.count >= kMax[k][lv]) { InterlockedIncrement(&g_denied[k]); return false; }
    if (s.count == 0) s.window = kWindow[k][lv];
    s.count++;
    InterlockedIncrement(&g_granted[k]);
    return true;
}

// LP1 0x009A42C0 (counts) + 0x009A41A0 (timers), d in LP1 60 fps frames
void Tick(float d) {
    int lv = Lv();
    for (int k = 0; k < 2; k++) {
        Kind& s = g_k[k];
        s.count = 0;
        if (s.window <= 0.f) {
            s.open = false;
            if (s.pause > 0.f) { s.pause -= d; if (s.pause > 0.f) continue; }
            s.open = true;
        } else {
            s.open = true;
            s.window -= d;
            if (s.window <= 0.f) { s.pause += kPause[k][lv]; s.open = false; }
        }
    }
}

// condition 0x40000008: thiscall(think?, unit, arg) RET 8 (0x0098A3F0: push ecx; push esi; mov esi,[esp+0xC]; ...)
using Cond_t = unsigned(__fastcall*)(void* self, void* edx, u8* unit, int arg);
Cond_t oCond;
unsigned __fastcall hkCond(void* self, void* edx, u8* unit, int arg) {
    if (int a = unit ? ModsAttackAsk() : 0) return a > 0 ? 1u : 0u;   // Mods1 2026-12-23: ENEMY AGGRESSION, both campaigns
    if (!unit || !Lp1BossStageUp()) {
        unsigned r = oCond(self, edx, unit, arg);
        ModsAttackAnswer(r != 0);
        return r;
    }
    unsigned attr = 0;
    __try {
        using V = unsigned(__fastcall*)(void*, void*);
        V f = *(V*)(*(u8**)unit + 0x348);   // LP2's twin of LP1 vfunc 0x314 (the same 0x17F77 test in 0x0098A3F0)
        attr = f(unit, nullptr);
    } __except (EXCEPTION_EXECUTE_HANDLER) { return oCond(self, edx, unit, arg); }
    int k = (attr & 0x17F77) ? 1 : 0;
    if (g_on > 0) {
        bool yes = Grant(k);
        ModsAttackAnswer(yes);
        return yes ? 1u : 0u;
    }
    unsigned r = oCond(self, edx, unit, arg);   // LP2's rule, counted the same way (A/B on LP1 stages)
    InterlockedIncrement(&g_asks[k]);
    InterlockedIncrement(r ? &g_granted[k] : &g_denied[k]);
    return r;
}

// LP2's per-frame ticket timer (fastcall, ecx = cInfoGame part): ours ticks with it, on LP1 stages only
using Timer_t = void(__fastcall*)(void* self);
Timer_t oTimer;
void __fastcall hkTimer(void* self) {
    oTimer(self);
    if (!On()) return;
    u8* m = nullptr;
    float dt = 0.f;
    if (!Rd((void*)kMain, &m) || !m || !Rd(m + 0x14810, &dt) || !(dt >= 0.f) || dt > 10.f) return;
    Tick(dt * 2.f);   // LP2 30 fps frames -> LP1 60 fps frames
}

void OnLoad(const char* stage) {
    for (Kind& s : g_k) s = Kind{};
    int lv = Lv();
    Lp1MissionLog("attack window: %s: LP1's tickets, level %d: kind 0 %d per frame, window %.0f, pause %.0f; kind 1 %d, %.0f, %.0f "
                  "(60 fps frames); so far %ld / %ld granted, %ld / %ld denied", stage, lv, kMax[0][lv], kWindow[0][lv],
                  kPause[0][lv], kMax[1][lv], kWindow[1][lv], kPause[1][lv], g_granted[0], g_granted[1], g_denied[0], g_denied[1]);
}
const Lp1StageHook kHook = {"attack window: LP1 attack tickets", nullptr, OnLoad, nullptr, nullptr, nullptr};

}  // namespace

// door: lp1.attack* (fields.cpp)
int Lp1AttackWinOn() { return g_on; }
void Lp1AttackWinSetOn(int v) { g_on = v ? 1 : 0; for (Kind& s : g_k) s = Kind{}; Log("lp1 attack window: %s", g_on ? "LP1's" : "LP2's"); }
long Lp1AttackWinCount(int what, int kind) {   // what 0 asks, 1 granted, 2 denied, 3 denied while closed; kind 0 / 1 / -1 both
    volatile LONG* t[4] = {g_asks, g_granted, g_denied, g_closed};
    if (what < 0 || what > 3) return 0;
    return kind < 0 ? t[what][0] + t[what][1] : kind <= 1 ? t[what][kind] : 0;
}

void Lp1AttackWinInstall() {
    static bool done;
    if (done) return;
    done = true;
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    g_on = GetPrivateProfileIntW(L"LP1Test", L"AttackWindow", 1, ini.c_str());
    // with the switch off the hook still counts LP2's answers on LP1 stages (A/B measurement)
    HookCode((void*)0x0098A3F0, (void*)hkCond, (void**)&oCond, "cThinkEnemy condition 0x40000008 0x0098A3F0 (LP1 attack tickets, AttackWin)");
    HookCode((void*)0x00F74E40, (void*)hkTimer, (void**)&oTimer, "cInfoGame attack ticket timer 0x00F74E40 (LP1 attack tickets, AttackWin)");
    Lp1MissionAddHook(&kHook);
    Log("lp1 attack window: [LP1Test] AttackWindow=%d", g_on);
}
