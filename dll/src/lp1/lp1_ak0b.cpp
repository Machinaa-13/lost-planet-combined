// LP1's Sepia (uAk0B) as a whole class on LP1 stages (Foes, 2026-12-02; parity s104-EN08). Notes: notes\engine\lp1.md
// "Sepia (uAk0B): LP1's AI script on LP2's interpreter (Foes)", shared Foes.md.
//
// Trace (s104, by the group-5 nests, 60 s, LP1n vs LP2e, AI partners off): LP1's Sepias idle (0, 0), back off (2, 8),
// wander (2, 0) / (2, 5) and bite (1, 0..2); ours mostly (0, 2) and (2, 9) and bit with (1, 3..5), acts LP1 never
// uses. Cause: LP2's cThinkEmAk0B runs LP2's own Sepia script. What this file does, LP1 stages only:
//  1. The script. work\lp1-port\lp1_ak0b_ai.py copies LP1's cThinkScript functions for models 0xB / 0x8B (main
//     0x00C7B1B0, pre 0x00C7B194, targeted 0x00C7B498; LP1 cThinkEmAk0B slots 45 / 43) from the player's own LP1 exe
//     into lpc\akrid\ak0b_think.bin. LP2's script runner FUN_00936090 (thiscall ctx, a, unit, table; RET 0xC; every
//     think uses it) is handed LP1's tables where LP2 passes its Sepia tables 0x0177CF70 / 0x0177D2A4 / 0x0177D2F8.
//     Same bytecode format; LP2's class conditions 0..8 = LP1's (0 / 2 / 3 / 4 / 7 read side by side; 1 = "the player
//     fighter is attacking" in both, LP2 tests its acts where LP1 asks two fighter slots).
//  2. Condition 0x60000060 (LP1 cThink::condition 0x006CAC10 -> 0x006C4B30: within arg cm of mInitPos, LP1 +0xD60 =
//     LP2 +0xC50) is gone from LP2's cThink::vfunc_30_condition 0x00913C10 (thiscall think, unit, cond, arg; RET 0xC;
//     LP2 has no case for it: 0). Answered here; LP1's Sepia script asks it 3 times (the leash home).
//  3. Act (2, 8), the back-off: LP1 0x0076BA60 plays motion 1 at -2x or motion 2 at -4x speed (random), LP2's
//     0x00A41AE0 motion 7 at 1x. Its first step is redone with LP1's motion. (Acts (1, 0..2), (2, 5), (2, 9) play the
//     same motions in both; (2, 0) is a medium twin; mode 0 is uAkrid's in both.)
// 4. LP2's AI system: cThinkEnemy::vfunc_133 0x00989B30 sends an Akrid's think to LP2's AI (mode 0x88, slot 142) when
//    think +0x21F0 is set; LP2's Sepia never ran a script on LP1 stages (watched: slots 134 / 137 0 calls). The Sepia's
//    think keeps the script path (flag cleared), so 1-3 engage.
// Result (s104, same 60 s test, LP1n / ours before / ours now): act entries (0, 0) 52 / 11 / 15, (1, 0..2) 91 / 43 / 52,
// (2, 8) 31 / 0 / 17, (0, 2) 24 / 74 / 7, (2, 9) 11 / 72 / 6, (1, 3..5) 0 / 40 / 0; AK_0B00 93: 44 / 21 / 53, 92: 56 /
// 39 / 58, 105: 13 / 39 / 9, 100: 24 / 40 / 20. Left: LP1's (2, 5) wander (10) not seen yet.
// [LP1Test] Lp1Ak0BAi=1 (0 = LP2's Sepia). Data: python lp1-port\lp1_ak0b_ai.py.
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
constexpr uintptr_t kRunScript = 0x00936090, kCondition = 0x00913C10, kBackOff = 0x00A41AE0;
constexpr uintptr_t kLp2Main = 0x0177CF70, kLp2Pre = 0x0177D2A4, kLp2Tgt = 0x0177D2F8;
constexpr uintptr_t kThinkTick = 0x00989B30;     // cThinkEnemy::vfunc_133 (thiscall think, a, unit; RET 8): picks the mode
constexpr uintptr_t kVtThinkAk0B = 0x013E09C0;   // cThinkEmAk0B

using Run_t = uint32_t(__fastcall*)(u8* ctx, void* edx, void* a, u8* unit, uintptr_t table);
using Cond_t = uint32_t(__fastcall*)(u8* think, void* edx, u8* unit, uint32_t cond, uint32_t arg);
using Act_t = void(__fastcall*)(u8* unit);
using Tick_t = void(__fastcall*)(u8* think, void* edx, void* a, u8* unit);
Tick_t oTick;
volatile LONG g_scriptMode;
using PlayMot_t = void(__fastcall*)(u8* self, void* edx, unsigned motion, float blend, float start, float speed, unsigned attr);
Run_t oRun;
Cond_t oCond;
Act_t oBackOff;
int g_on = 1;
u8* volatile g_buf = nullptr;
uintptr_t g_root[3];
volatile LONG g_swaps, g_conds, g_backs;
bool g_loadTried;

template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool RdV3(const void* p, float* out) {
    __try { memcpy(out, p, 12); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

bool LoadScript() {
    std::wstring path = g_gameDir + L"\\nativePC\\lpc\\akrid\\ak0b_think.bin";
    FILE* f = _wfopen(path.c_str(), L"rb");
    if (!f) { Log("lp1 ak0b: %ls missing (python lp1-port\\lp1_ak0b_ai.py): LP2's Sepia script stays", path.c_str()); return false; }
    std::vector<u8> b;
    u8 tmp[4096];
    size_t n;
    while ((n = fread(tmp, 1, sizeof tmp, f)) > 0) b.insert(b.end(), tmp, tmp + n);
    fclose(f);
    auto u32 = [&](size_t o, uint32_t* v) { if (o + 4 > b.size()) return false; memcpy(v, &b[o], 4); return true; };
    uint32_t ver = 0, nroot = 0, nrel = 0, size = 0;
    if (b.size() < 12 || memcmp(b.data(), "AK0B", 4) || !u32(4, &ver) || ver != 1 || !u32(8, &nroot) || nroot != 3) {
        Log("lp1 ak0b: %ls: bad header", path.c_str());
        return false;
    }
    uint32_t roots[3];
    for (int i = 0; i < 3; i++) u32(12 + 4 * i, &roots[i]);
    size_t o = 24;
    if (!u32(o, &nrel)) return false;
    o += 4;
    std::vector<uint32_t> rel(nrel);
    for (uint32_t i = 0; i < nrel; i++) if (!u32(o + 4 * i, &rel[i])) return false;
    o += 4 * nrel;
    if (!u32(o, &size) || o + 4 + size != b.size()) { Log("lp1 ak0b: %ls: bad size", path.c_str()); return false; }
    o += 4;
    // never freed: LP2's interpreter keeps the pointers in its script context
    u8* buf = (u8*)VirtualAlloc(nullptr, size, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!buf) return false;
    memcpy(buf, &b[o], size);
    for (uint32_t r : rel) {
        if (r + 4 > size) { VirtualFree(buf, 0, MEM_RELEASE); return false; }
        uint32_t v;
        memcpy(&v, buf + r, 4);
        if (v >= size) { VirtualFree(buf, 0, MEM_RELEASE); return false; }
        uint32_t abs = (uint32_t)(uintptr_t)(buf + v);
        memcpy(buf + r, &abs, 4);
    }
    for (int i = 0; i < 3; i++) g_root[i] = (uintptr_t)(buf + roots[i]);
    g_buf = buf;
    Log("lp1 ak0b: LP1's Sepia script loaded (%u bytes, %u calls relocated) at %p", size, nrel, buf);
    return true;
}

// LP2's cThinkEnemy::vfunc_133 sends an Akrid's think to LP2's AI system (mThinkMode +0x220 = 0x88 -> slot 142, the
// cThinkEmAk0B callbacks 0x0095A8A0 / 0x0095A910) when the think's flag +0x21F0 is set; LP1 has no such path: its
// cThinkEmAk0B always runs its script (modes 0x82..0x85 -> slots 134..137 -> FUN_00936090 with the tables). On LP1
// stages the Sepia's think keeps the script path: flag cleared, an 0x88 mode put back to 0x85 (run the script).
void __fastcall hkTick(u8* think, void* edx, void* a, u8* unit) {
    uintptr_t vt = 0;
    if (g_on > 0 && g_buf && think && Rd(think, &vt) && vt == kVtThinkAk0B && Lp1BossStageUp()) {
        u8 flag = 0, mode = 0;
        if (Rd(think + 0x21F0, &flag) && flag) { __try { think[0x21F0] = 0; } __except (EXCEPTION_EXECUTE_HANDLER) {} }
        if (Rd(think + 0x220, &mode) && mode == 0x88) {
            __try { think[0x220] = 0x85; } __except (EXCEPTION_EXECUTE_HANDLER) {}
            InterlockedIncrement(&g_scriptMode);
        }
    }
    oTick(think, edx, a, unit);
}

uint32_t __fastcall hkRun(u8* ctx, void* edx, void* a, u8* unit, uintptr_t table) {
    if (g_on > 0 && g_buf && (table == kLp2Main || table == kLp2Pre || table == kLp2Tgt) && Lp1BossStageUp()) {
        table = table == kLp2Main ? g_root[0] : table == kLp2Pre ? g_root[1] : g_root[2];
        InterlockedIncrement(&g_swaps);
    }
    return oRun(ctx, edx, a, unit, table);
}

uint32_t __fastcall hkCond(u8* think, void* edx, u8* unit, uint32_t cond, uint32_t arg) {
    if (cond == 0x60000060 && g_on > 0 && unit && Lp1BossStageUp()) {
        float p[3], h[3];
        if (RdV3(unit + 0x30, p) && RdV3(unit + 0xC50, h)) {   // LP1 +0xD60 mInitPos = LP2 uCharacter mInitPos +0xC50
            InterlockedIncrement(&g_conds);
            float dx = p[0] - h[0], dy = p[1] - h[1], dz = p[2] - h[2];
            return sqrtf(dx * dx + dy * dy + dz * dz) < (float)arg ? 1u : 0u;
        }
    }
    return oCond(think, edx, unit, cond, arg);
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

void OnLoad(const char* stage) {
    if (!g_loadTried) { g_loadTried = true; LoadScript(); }
    Lp1MissionLog("ak0b: %s: LP1 Sepia script %s; script runs on it %ld, home-leash answers %ld, LP1 back-offs %ld, AI-system turns sent back to the script %ld",
                  stage, g_buf ? "on" : "off", (long)g_swaps, (long)g_conds, (long)g_backs, (long)g_scriptMode);
}
const Lp1StageHook kHook = {"ak0b: LP1's Sepia AI (Foes)", nullptr, OnLoad, nullptr, nullptr, nullptr};

}  // namespace

void Lp1Ak0BInstall() {
    static bool done;
    if (done) return;
    done = true;
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    g_on = GetPrivateProfileIntW(L"LP1Test", L"Lp1Ak0BAi", 1, ini.c_str());
    if (g_on > 0) {
        HookCode((void*)kRunScript, (void*)hkRun, (void**)&oRun, "think script runner 0x00936090 (LP1's Sepia script, Foes)");
        HookCode((void*)kThinkTick, (void*)hkTick, (void**)&oTick, "cThinkEnemy::vfunc_133 0x00989B30 (Sepia keeps LP1's script path, Foes)");
        HookCode((void*)kCondition, (void*)hkCond, (void**)&oCond, "cThink::vfunc_30_condition 0x00913C10 (LP1 condition 0x60000060, Foes)");
        HookCode((void*)kBackOff, (void*)hkBackOff, (void**)&oBackOff, "uAk0B act (2, 8) 0x00A41AE0 (LP1's back-off motion, Foes)");
    }
    Lp1MissionAddHook(&kHook);
    Log("lp1 ak0b: [LP1Test] Lp1Ak0BAi=%d", g_on);
}
