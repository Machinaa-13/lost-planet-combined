// Frame-rate safe values (Turbo3, 2026-12-23). Notes: notes\engine\mt-core.md "Values per call instead of per time".
//
// LP2 runs a variable time step (sMain::mDeltaTime, 1.0 = 1/29.97 s) and nearly all its code multiplies by it. A few
// functions add or blend a fixed value once per call instead, so they run 2x / 4x as fast at 120 / 240 fps. Each of
// them reads that value with one instruction from a constant in the exe. Here that instruction reads a float of ours
// instead, which is set once per frame, right after the game settled mDeltaTime (updateTrueDeltaTime 0x008535E0, before
// any unit moves): the exe's own value at 60 fps, and the value that gives the same speed at every other frame rate.
//   Linear   value x k           (k = this frame's time / a 60 fps frame's time)
//   Decay    value ^ k           ("x 0.95 per call")
//   Share    1 - (1 - value)^k   ("closes this share of the gap per call")
//   PlusOne  the Sepia's step: per call dir x ((4.5 - 1) x dt + 1), the "+ 1" has no dt; see Value()
// The AI's aim (cVirtualCursor::moveCursor 0x00FBF460, once per frame for every AI soldier) closes a share of the gap to
// its target per call too, but the share is rate x skill and comes from a table: a wrapper sets the rate for each call.
// Within 3 % of 60 fps k is exactly 1, so 60 fps stays bit for bit the game's own.
// [General] FpsSafe=1 (0 = the exe's values, live through the door field fps.safe).
#include "lpc.h"
#include "mods.h"   // Mods1 2026-12-23
#include <cmath>
#include <cstring>

namespace {

constexpr uintptr_t kUpdateDelta = 0x008535E0;   // sPlanetMain::updateTrueDeltaTime, ECX = sPlanetMain, plain RET
constexpr float kFps = 29.97f, kRef = kFps / 60.f;   // mFps; a 60 fps frame in the game's time units

enum Kind { Linear, Decay, Share, PlusOne };
struct Site {
    uintptr_t at;      // the operand (a 4-byte address) inside the instruction
    uint32_t constAt;  // the exe constant it reads
    float value;       // that constant
    Kind kind;
    const char* what;
};
const Site kSites[] = {
    {0x00A3A33F, 0x014280B4, 4.5f, PlusOne, "uAk0B 0x00A3A2B0 step towards the surface (Sepia)"},
    {0x00961BFE, 0x01366A64, 1.f, Linear, "cThinkEmAk62 slot 142 timer 0x00961AF0"},
    {0x00C69C09, 0x016F7FC4, -0.1f, Linear, "uHuman slot 625 energy lost inside uAk62 0x00C69AC0"},
    {0x00C5E418, 0x0136AED8, 5.f, Linear, "uHuman slot 458 wire, ground below 0x00C5E160"},
    {0x00C5E430, 0x01366A64, 1.f, Linear, "uHuman slot 458 wire 0x00C5E160"},
    {0x00A14A2C, 0x016F7D30, 0.95f, Decay, "uAk05 flinch push 0x00A149A0"},
    {0x00A2183B, 0x014247CC, 0.104719758f, Linear, "uAk08 tackle turn 0x00A217C0"},
    {0x00A1EBD7, 0x017BAC3C, 0.0174532924f, Linear, "uAk08 flight turn 0x00A1E890"},
    {0x00A1F59F, 0x017BAC4C, 0.174532935f, Linear, "uAk08 flight upright 0x00A1F280"},
    {0x00E1630B, 0x01615D9C, 4.2f, Linear, "uShell11 fall 0x00E16210"},
    {0x00FBF695, 0x016F7FDC, 0.8f, Share, "AI aim, target far away 0x00FBF460"},
    {0x00FBF77E, 0x016F7D90, 6.f, Linear, "AI aim, most per call at a near target 0x00FBF460"},
};
constexpr int kCount = sizeof(kSites) / sizeof(kSites[0]);

float g_val[kCount];
int g_on = 1, g_patched;
float g_k = 1.f;

using Fn_t = void(__fastcall*)(uint8_t* self);
Fn_t oUpdateDelta;

// cVirtualCursor::moveCursor, thiscall (uHuman* unit, think), RET 8. Cursor +0x04 mSpdRate (share per call), +0x1C "far":
// when dt x distance is more than this, 0.8 of the gap is closed at once. 0x00FC05F0 loads both from a table every frame.
constexpr uintptr_t kMoveCursor = 0x00FBF460;
using MoveCursor_t = void(__fastcall*)(uint8_t* cur, void* edx, uint8_t* unit, void* think);
MoveCursor_t oMoveCursor;
using IsAssist_t = char(__fastcall*)(void* gm);                                   // sGameManager::isSoloAssistOn
using AssistRule_t = char(__fastcall*)(void* gm, void* edx, int who, int rule);   // getSoloAssistRule, RET 8

float Value(const Site& s, float dt, float k) {
    if (k == 1.f) return s.value;
    switch (s.kind) {
        case Linear: return s.value * k;
        case Decay: return powf(s.value, k);
        case Share: return 1.f - powf(1.f - s.value, k);
        // per call (c - 1) dt + 1; at 60 fps that is a speed of (c - 1) + 1 / ref. The same speed at dt needs
        // (c' - 1) dt + 1 = ((c - 1) + 1 / ref) dt, so c' = c + 1 / ref - 1 / dt
        case PlusOne: return s.value + 1.f / kRef - 1.f / dt;
    }
    return s.value;
}

void Update(float dt) {
    float k = 1.f;
    if (g_on && dt > 1e-4f && dt < 8.f) {   // dt 0 = the door's pause: no unit moves, keep the exe's values
        k = dt / kRef;
        if (fabsf(k - 1.f) < 0.03f) k = 1.f;
    }
    if (k == g_k) return;
    g_k = k;
    for (int i = 0; i < kCount; i++) g_val[i] = Value(kSites[i], dt, k);
}

void __fastcall hkUpdateDelta(uint8_t* self) {   // the main thread, before the move pass: no unit job runs now
    oUpdateDelta(self);
    float dt = 0.f;
    memcpy(&dt, self + 0x68, 4);   // sMain::mDeltaTime
    Update(dt);
}

// The soldier's aim skill 0..1 as moveCursor works it out (0x00FBF478..0x00FBF4F1).
float AimSkill(const uint8_t* unit) {
    float a = 1.f;
    if (unit[0x1F] == 1) a = unit[0x242C] * 0.01f;
    if (a > 1.f) a = 1.f;
    void* gm = *(void**)0x018520C0;
    if (a > 0.5f && gm && ((IsAssist_t)0x007E8080)(gm) && ((AssistRule_t)0x007E80E0)(gm, nullptr, 0, 0xE)) a = 0.5f;
    return a;
}

void __fastcall hkMoveCursor(uint8_t* cur, void* edx, uint8_t* unit, void* think) {   // unit jobs (may be parallel): locals only
    ModsAimSpread(cur, unit);   // Mods1 2026-12-23: ENEMY AIM
    const float k = g_k;
    if (k == 1.f || !cur || !unit) { oMoveCursor(cur, edx, unit, think); return; }
    float* rate = (float*)(cur + 4);
    float* farD = (float*)(cur + 0x1C);
    const float rate0 = *rate, far0 = *farD, skill = AimSkill(unit), share = rate0 * skill;
    if (share > 0.f && share < 1.f) *rate = (1.f - powf(1.f - share, k)) / skill;
    if (far0 > 1.f) *farD = far0 * k > 1.001f ? far0 * k : 1.001f;   // compared with dt x distance; > 1 = in use
    oMoveCursor(cur, edx, unit, think);
    *rate = rate0;
    *farD = far0;
}

bool Patch(int i) {
    const Site& s = kSites[i];
    __try {
        if (*(uint32_t*)s.at != s.constAt || *(float*)(uintptr_t)s.constAt != s.value) {
            Log("fpssafe: 0x%08X doesn't read %g from 0x%08X: not patched (%s)", (unsigned)s.at, s.value, s.constAt, s.what);
            return false;
        }
        DWORD old;
        if (!VirtualProtect((void*)s.at, 4, PAGE_EXECUTE_READWRITE, &old)) return false;
        *(uint32_t*)s.at = (uint32_t)(uintptr_t)&g_val[i];
        VirtualProtect((void*)s.at, 4, old, &old);
        FlushInstructionCache(GetCurrentProcess(), (void*)s.at, 4);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

}  // namespace

bool FpsSafeDoorGet(const char* n, double* v) {   // door fps.safe / fps.factor / fps.sites
    if (!strcmp(n, "safe")) *v = g_on;
    else if (!strcmp(n, "factor")) *v = g_k;
    else if (!strcmp(n, "sites")) *v = g_patched;
    else return false;
    return true;
}
bool FpsSafeDoorSet(double v) { g_on = v != 0; return true; }

void FpsSafeInstall() {   // main.cpp, after the exe check
    g_on = GetPrivateProfileIntW(L"General", L"FpsSafe", 1, (g_gameDir + L"\\LPC.ini").c_str());
    for (int i = 0; i < kCount; i++) g_val[i] = kSites[i].value;
    if (!HookCode((void*)kUpdateDelta, (void*)hkUpdateDelta, (void**)&oUpdateDelta, "updateTrueDeltaTime 0x008535E0 (FpsSafe)")) return;
    for (int i = 0; i < kCount; i++) g_patched += Patch(i);
    HookCode((void*)kMoveCursor, (void*)hkMoveCursor, (void**)&oMoveCursor, "cVirtualCursor::moveCursor 0x00FBF460 (FpsSafe)");
    Log("fpssafe: [General] FpsSafe=%d, %d of %d fixed values per call now follow the frame time", g_on, g_patched, kCount);
}
