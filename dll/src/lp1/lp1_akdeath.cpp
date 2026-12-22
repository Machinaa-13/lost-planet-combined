// LP1's Akrid ice death (all classes) on LP1 stages (Foes, 2026-12-02, whole-class pass over uAk09 / uAk00 / uAk0B /
// uAk01). Notes: notes\engine\lp1.md "Akrid ice death: LP1's arguments, no size scaling (Foes)", lp1-rules\units.md
// "The Akrid base" (ice carcass row), shared Foes.md.
//
// LP1: an Akrid's death act ends in the common ice carcass act (4, 0xE) 0x00703250(a, b, c, d): freeze over a frames
// (0x00703020: +0x1738 / +0x173C = a, +0x1734 = b), hold c frames, then the T-ENG drop + the dead call (slot 327,
// the shatter), hide d frames later, remove 5 frames after that. LP2 kept the act as uCharacterBase slot 321
// (0x009CA1D0, thiscall (a, b, c, d), RET 0x10; acts 0x16 / 0x17 in LP2's numbering) but
//   1. multiplies a and d by the unit's scale x (+0x50) - LP1 never does: a Dongo (scale 0.5..0.6) froze in 0.5 s
//      (LP1n s223 tutorial Dongo: 1.03 s), and
//   2. passes its own numbers for some classes (LP1 per class from its mode-4 dispatchers; LP2 from its vfunc_96):
//        uAk09 / uAk89 (model 9 / 0x89): LP1 (30, 750, 15 on Mission 0 (stage word bits 20..23 = 0) else 450, 2),
//                                       LP2 (30, 750, 450, 2): the tutorial Dongo's carcass stood 15 s (LP1 0.5 s)
//        uAk00 (0x00): LP1 (10, 1300, 450, 2),  LP2 (30, 1500, 450, 30)
//        uAk0B (0x0B): LP1 (10, 290, 90, 2),    LP2 (10, 10, 300, 10)
//        uAk01, uAk09 others: the same in both.
// On LP1 stages, for Akrid (type byte 3) only: LP2's tuple of the class is replaced by LP1's, then a and d are divided
// by the scale so that LP2's multiply gives LP1's frames back. [LP1Test] Lp1AkridIce=1 (0 = LP2's way).
#include "../lpc.h"
#include "mission.h"
#include <cmath>
#include <cstring>
#include <unordered_map>

bool Lp1BossStageUp();   // lp1_boss.cpp
int Lp1MissionNumber();  // mission.cpp

namespace {

using u8 = uint8_t;
constexpr uintptr_t kIceAct = 0x009CA1D0;   // uCharacterBase::vfunc_321
using IceAct_t = void(__fastcall*)(u8* self, void* edx, float a, float b, float c, float d);
IceAct_t oIceAct;
int g_on = 1;
volatile LONG g_scaled, g_retuned, g_m0Dongo;
volatile LONG g_mission0;   // set on the game thread at the stage load (no mission lock from LP2's unit threads)

template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

struct Row { int cls; float lp2[4]; float lp1[4]; };
const Row kRows[] = {
    {0x00, {30.f, 1500.f, 450.f, 30.f}, {10.f, 1300.f, 450.f, 2.f}},   // uAk00 (LP1 0x007343E0 / LP2 0x00A030B0)
    {0x0B, {10.f, 10.f, 300.f, 10.f}, {10.f, 290.f, 90.f, 2.f}},       // uAk0B (LP1 0x0076CF30 / LP2 0x00A43660)
};

bool Same(const float* a, float x0, float x1, float x2, float x3) {
    return fabsf(a[0] - x0) < 0.01f && fabsf(a[1] - x1) < 0.01f && fabsf(a[2] - x2) < 0.01f && fabsf(a[3] - x3) < 0.01f;
}

// called every update of the act (LP2 reads a at step 0, c at step 1 -> 2, d at step 2 -> 3 and in step 3)
void __fastcall hkIceAct(u8* self, void* edx, float a, float b, float c, float d) {
    uint32_t type = 0;
    float scale = 1.f;
    if (g_on > 0 && Rd(self + 0x1C, &type) && (type >> 24) == 3 && Lp1BossStageUp() && Rd(self + 0x50, &scale)) {
        int cls = (type >> 16) & 0xFF;
        float in[4] = {a, b, c, d};
        for (const Row& r : kRows) {
            if (r.cls == cls && Same(in, r.lp2[0], r.lp2[1], r.lp2[2], r.lp2[3])) {
                a = r.lp1[0]; b = r.lp1[1]; c = r.lp1[2]; d = r.lp1[3];
                InterlockedIncrement(&g_retuned);
            }
        }
        if ((cls == 0x09 || cls == 0x89) && Same(in, 30.f, 750.f, 450.f, 2.f) && g_mission0) {
            c = 15.f;   // LP1 uAk09::actMode4 0x00758DA0: models 9 / 0x89 hold 15 frames when the mission number is 0
            InterlockedIncrement(&g_m0Dongo);
        }
        if (scale > 0.05f && scale < 20.f && scale != 1.f) {
            a /= scale;
            d /= scale;
            InterlockedIncrement(&g_scaled);
        }
    }
    oIceAct(self, edx, a, b, c, d);
}

// Dead3 2026-12-22 (parity m01-EN02: LP1's frozen Dongo lies on its belly, ours froze standing). The uAk00 death act
// (LP1 0x007343E0 case 0 / LP2 uAk00::vfunc_96 case 0 = 0x00A002A0) plays the fall motion 0x75 (0x72) at step 0; LP1
// leaves step 1 for the ice carcass act (4, 0xE) only when motion layer 0 has finished (+0x328 bit 0); LP2 leaves it at
// once when byte +0x1F14 is 0 (else on its motion end, +0x2A8 & 5), and its ice act stops the motion layers: the body
// froze in the pose it had. On LP1 stages step 1 waits for the motion's end as LP1 (at most Lp1DongoFallWait s, 8).
// [LP1Test] Lp1DongoFall=1.
constexpr uintptr_t kAk00Death = 0x00A002A0;
using Death_t = void(__fastcall*)(u8* self);
Death_t oAk00Death;
int g_fall = 1;
float g_fallMax = 8.f;
volatile LONG g_fallWaits, g_fallTimeouts;
std::unordered_map<u8*, ULONGLONG> g_fallSince;
SRWLOCK g_fallLock = SRWLOCK_INIT;
void __fastcall hkAk00Death(u8* self) {
    uint8_t step = 0, quick = 0, done = 0;
    if (g_fall > 0 && Rd(self + 0x1B, &step) && step == 1 && Rd(self + 0x1F14, &quick) && quick == 0 &&
        Rd(self + 0x2A8, &done) && (done & 5) == 0 && Lp1BossStageUp()) {
        const ULONGLONG now = GetTickCount64();
        AcquireSRWLockExclusive(&g_fallLock);
        if (g_fallSince.size() > 256) g_fallSince.clear();
        auto it = g_fallSince.find(self);
        if (it == g_fallSince.end()) { it = g_fallSince.emplace(self, now).first; InterlockedIncrement(&g_fallWaits); }
        const bool wait = (now - it->second) < (ULONGLONG)(g_fallMax * 1000.f);
        if (!wait) { g_fallSince.erase(it); InterlockedIncrement(&g_fallTimeouts); }
        ReleaseSRWLockExclusive(&g_fallLock);
        if (wait) return;   // LP1: stay in step 1 until the fall motion has ended
    } else if (step != 1) {
        AcquireSRWLockExclusive(&g_fallLock); g_fallSince.erase(self); ReleaseSRWLockExclusive(&g_fallLock);
    }
    oAk00Death(self);
}

void OnLoad(const char* stage) {
    InterlockedExchange(&g_mission0, Lp1MissionNumber() == 0 ? 1 : 0);   // LP1 stage word bits 20..23 (s223 only in M0-2)
    Lp1MissionLog("akdeath: %s: LP1 ice-death arguments: calls unscaled %ld, LP1 class numbers %ld, Mission 0 Dongo holds %ld, uAk00 falls waited %ld (timeouts %ld)",
                  stage, (long)g_scaled, (long)g_retuned, (long)g_m0Dongo, (long)g_fallWaits, (long)g_fallTimeouts);
    AcquireSRWLockExclusive(&g_fallLock); g_fallSince.clear(); ReleaseSRWLockExclusive(&g_fallLock);
}
void OnUnload(const char*) { InterlockedExchange(&g_mission0, 0); }
const Lp1StageHook kHook = {"akdeath: LP1 Akrid ice death arguments (Foes)", nullptr, OnLoad, nullptr, nullptr, OnUnload};

}  // namespace

void Lp1AkDeathInstall() {
    static bool done;
    if (done) return;
    done = true;
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    g_on = GetPrivateProfileIntW(L"LP1Test", L"Lp1AkridIce", 1, ini.c_str());
    if (g_on > 0)
        HookCode((void*)kIceAct, (void*)hkIceAct, (void**)&oIceAct,
                 "uCharacterBase::vfunc_321 0x009CA1D0 (LP1 Akrid ice death arguments, Foes)");
    g_fall = GetPrivateProfileIntW(L"LP1Test", L"Lp1DongoFall", 1, ini.c_str());   // Dead3 2026-12-22
    { wchar_t v[32] = {}; GetPrivateProfileStringW(L"LP1Test", L"Lp1DongoFallWait", L"8", v, 32, ini.c_str());
      g_fallMax = (float)_wtof(v); if (!(g_fallMax > 0.f && g_fallMax <= 30.f)) g_fallMax = 8.f; }
    if (g_fall > 0)
        HookCode((void*)kAk00Death, (void*)hkAk00Death, (void**)&oAk00Death,
                 "uAk00 death act 0x00A002A0 (step 1 waits for the fall motion as LP1, Dead3)");
    Lp1MissionAddHook(&kHook);
    Log("lp1 akdeath: [LP1Test] Lp1AkridIce=%d Lp1DongoFall=%d (%.1f s)", g_on, g_fall, g_fallMax);
}
