// LP1's Sepia (uAk0B) on LP1 stages (Foes, 2026-12-02; parity s104-EN08). Notes: notes\engine\lp1.md "Sepia (uAk0B):
// LP1's AI script on LP2's interpreter (Foes)", shared Foes.md / Foes2.md.
//
// Trace (s104, by the group-5 nests, 60 s, LP1n vs LP2e, AI partners off): LP1's Sepias idle (0, 0), back off (2, 8),
// wander (2, 0) / (2, 5) and bite (1, 0..2); ours mostly (0, 2) and (2, 9) and bit with (1, 3..5), acts LP1 never
// uses. Cause: LP2's cThinkEmAk0B runs LP2's own Sepia script on LP2's AI system.
//  - The script (LP1's cThinkScript tables for models 0xB / 0x8B), the AI-system bypass and the conditions LP2
//    renumbered moved to lp1_akai.cpp (Foes2, 2026-12-03: every ported Akrid class; data lp1-port\lp1_akrid_ai.py).
//    Foes2 found LP1's walk wait (condition 0x60000047, moment bit 0x08000000) must be LP2's 0x60000048 (the bit is
//    in mMomentFlag's high dword): with LP1's raw number the Sepia stood in (2, 0) step 3 for good.
//  - Here: act (2, 8), the back-off: LP1 0x0076BA60 plays motion 1 at -2x or motion 2 at -4x speed (random), LP2's
//    0x00A41AE0 motion 7 at 1x. Its first step is redone with LP1's motion. (Acts (1, 0..2), (2, 5), (2, 9) play the
//    same motions in both; (2, 0) is a medium twin; mode 0 is uAkrid's in both.)
//  - Class conditions 2 / 3 / 4 (target within const + arg cm, 3D; LP1 0x006E6970 / 0x006E6A90 / 0x006E6B90, LP2
//    0x00959A60 / 0x00959B60 / 0x00959C60): LP2 raised the model 0xB / 0x8B constants 600 / 750 / 450 to 700 / 900 /
//    600 (models 0x17 / 0x1C unchanged), so LP1's script attacked from farther away (Foes2, 2026-12-03). LP1's values
//    are used on LP1 stages.
// [LP1Test] Lp1Ak0BAi=1 (0 = LP2's Sepia, also the script swap in lp1_akai.cpp).
#include "../lpc.h"
#include "mission.h"
#include "../lp2_locks.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

bool Lp1BossStageUp();   // lp1_boss.cpp

namespace {

using u8 = uint8_t;
constexpr uintptr_t kBackOff = 0x00A41AE0;
constexpr uintptr_t kDist3D = 0x0090D6F0;   // target within dist cm (3D); stdcall (unit, dist) with ECX = think
constexpr uintptr_t kCond[3] = {0x00959A60, 0x00959B60, 0x00959C60};   // class conditions 2 / 3 / 4 (unit, arg; RET 8)
constexpr uint32_t kLp1Dist[3] = {600, 750, 450};   // LP1 models 0xB / 0x8B (LP2 700 / 900 / 600)
using Dist_t = uint8_t(__fastcall*)(u8* think, void* edx, u8* unit, uint32_t dist);
Dist_t oCond[3];
volatile LONG g_dists;

using Act_t = void(__fastcall*)(u8* unit);
using PlayMot_t = void(__fastcall*)(u8* self, void* edx, unsigned motion, float blend, float start, float speed, unsigned attr);
Act_t oBackOff;
int g_on = 1;
volatile LONG g_backs;

template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
void __fastcall hkBackOff(u8* u) {
    u8 step = 0xFF;
    Rd(u + 0x1B, &step);
    oBackOff(u);
    if (g_on <= 0 || step != 0 || !Lp1BossStageUp()) return;
    float base = 1.f;
    Rd(u + 0xD4C, &base);   // mBaseMotSpd (LP1 +0xC08)
    bool fast = (rand() & 1) != 0;   // LP1 0x0076BA60: rand & 1 -> motion 2 at -4x, else motion 1 at -2x
    Lp2LockSnap snap;
    __try {
        ((PlayMot_t)(*(void***)u)[0x38C / 4])(u, nullptr, fast ? 2u : 1u, 10.f, 0.f, base * (fast ? -4.f : -2.f), 0);
        InterlockedIncrement(&g_backs);
    } __except (Lp2LockFault(GetExceptionCode(), snap, "lp1_ak0b.cpp back-off")) {}
}

uint8_t DistCond(int i, u8* think, void* edx, u8* unit, uint32_t arg) {
    u8 model = 0;
    if (g_on > 0 && unit && Rd(unit + 0x1E, &model) && (model == 0x0B || model == 0x8B) && Lp1BossStageUp()) {
        InterlockedIncrement(&g_dists);
        return ((Dist_t)kDist3D)(think, edx, unit, kLp1Dist[i] + arg);
    }
    return oCond[i](think, edx, unit, arg);
}
uint8_t __fastcall hkCond2(u8* t, void* e, u8* u, uint32_t a) { return DistCond(0, t, e, u, a); }
uint8_t __fastcall hkCond3(u8* t, void* e, u8* u, uint32_t a) { return DistCond(1, t, e, u, a); }
uint8_t __fastcall hkCond4(u8* t, void* e, u8* u, uint32_t a) { return DistCond(2, t, e, u, a); }

void OnLoad(const char* stage) { Lp1MissionLog("ak0b: %s: LP1 back-offs %ld, LP1 distances %ld", stage, (long)g_backs, (long)g_dists); }
const Lp1StageHook kHook = {"ak0b: LP1's Sepia back-off (Foes)", nullptr, OnLoad, nullptr, nullptr, nullptr};

}  // namespace

void Lp1AkridAiInstall();   // lp1_akai.cpp (Foes2): LP1's Akrid scripts, all ported classes

void Lp1Ak0BInstall() {
    static bool done;
    if (done) return;
    done = true;
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    g_on = GetPrivateProfileIntW(L"LP1Test", L"Lp1Ak0BAi", 1, ini.c_str());
    if (g_on > 0) {
        HookCode((void*)kBackOff, (void*)hkBackOff, (void**)&oBackOff, "uAk0B act (2, 8) 0x00A41AE0 (LP1's back-off motion, Foes)");
        HookCode((void*)kCond[0], (void*)hkCond2, (void**)&oCond[0], "cThinkEmAk0B condition 2 0x00959A60 (LP1's 600 cm, Foes2)");
        HookCode((void*)kCond[1], (void*)hkCond3, (void**)&oCond[1], "cThinkEmAk0B condition 3 0x00959B60 (LP1's 750 cm, Foes2)");
        HookCode((void*)kCond[2], (void*)hkCond4, (void**)&oCond[2], "cThinkEmAk0B condition 4 0x00959C60 (LP1's 450 cm, Foes2)");
    }
    Lp1MissionAddHook(&kHook);
    Lp1AkridAiInstall();
    Log("lp1 ak0b: [LP1Test] Lp1Ak0BAi=%d", g_on);
}
