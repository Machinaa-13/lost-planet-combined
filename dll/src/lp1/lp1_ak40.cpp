// LP1's s111 boss uAk40 as a whole class (Foes, 2026-12-02: the "whole-class pilot"). Notes: notes\lp1-missions.md
// "uAk40 as a whole class (Foes)", notes\engine\lp1.md "uAk40 death act: LP2's freeze step stops the motion (Foes)",
// notes\lp1-rules\units.md uAk40, shared Foes.md "Whole-class pilot".
//
// LP2 still runs LP1's uAk40 / uAk15 / cThinkEmAk40 / cThinkEmAk15 code (68 LP1 functions, 57 with an LP2 twin; every
// changed twin read side by side, list in Foes.md). What LP2 changed and what this file puts back, on LP1 stages only:
//
// 1. The death act froze. LP1's death act (4, '@') 0x007A19E0 (= LP2 uAk40::actDropFromCeiling 0x00A721C0) calls
//    0x007031B0 every update from step 1 to 5: LP1's freeze step only moves the ice amount (+0x16F4 to 0.3) on its
//    timer (+0x173C). LP2's twin FUN_009C9ED0 (fastcall ECX = unit, plain RET, AL) also zeroes the 8 motion-layer speeds
//    (+0x2C8 + 0x100 i) once its timer has run out - and in step 1 the timer is still 0 (the dying call 0x00A6E340 that
//    arms it comes at step 2), so the thrash motion 0x90 stood at frame 2 for the whole step (door memwatch on +0x2C8:
//    343 writes of 0 from 0x009C9F6D <- 0x00A7237D). LP1's step 2 waits for that motion's end (+0x328 bit 0 = motion
//    layer 0 state "finished"; LP2 +0x2A8 & 5), which ours never saw: Hive2's BossLandAfter lent it after 0.3 s (LP1:
//    3.64 s, the rest of motion 0x90's 200 frames). Fix: called from the death act, the layer speeds are put back after
//    LP2's step, so the motion plays out and the step ends on its own. [LP1Test] Ak40MotionKeep=1.
// 2. Code-driven sounds LP2 dropped (LP1 trace work\scratch\foes\boss_lp1_a.json, LP1n): at step 1 -> 2 the dying call
//    (LP1 0x0079F500 -> slot 326 0x0079E730) plays AK_COMMON_00 0x1C (0x23 when +0xBEC bit 6), attached; at (4, 'A')
//    step 6's requestAction plays AK_1500 0x55 and the dead call (slot 327 0x0079E7A0) AK_COMMON_00 0x1D (0x24). LP2
//    plays its own (dropped AK_COMMON) or nothing. Ours: polled per frame from the act word (+0x18), played at the unit
//    through lp1_unitsfx's class banks (uAk40 row: se0 AK_1500, se3 AK_COMMON_00). [LP1Test] Ak40Se=1.
// 3. Code effects (Foes2, 2026-12-03): of LP1's dying / step-3 / dead effects (0x7000017 / 0x9000009, 0x7000030,
//    0x8000028 / 29 / 0xA000010 / 11) only 0x7000030 = effect\sl_AK\ak15e1 group 1 exists in s111's pack (m10_s110);
//    LP1 makes the others from sets that aren't loaded there, i.e. not at all. LP2 makes none. Ours: ak15e1 group 1
//    (lp1-port\lp1_ak40_fx.py -> lpc\fx\ak40\) on the boss at the death act's step 3, as LP1's 0x007A19E0.
//    [LP1Test] Ak40Fx=1.
#include "../lpc.h"
#include "mission.h"
#include "../lp2_locks.h"
#include <intrin.h>
#include <cstdio>
#include <cstring>
#include <string>
#include <unordered_map>

#pragma intrinsic(_ReturnAddress)

bool Lp1BossStageUp();                                                   // lp1_boss.cpp
bool Lp1UnitSfxPlayClass(void* unit, int slot, int req, const float* pos);   // lp1_unitsfx.cpp (game thread)
bool Lp1FxLoadResList(const char* rel);                                  // lp1_fx.cpp
void* Lp1FxSpawnOn(const char* efl, void* parent, int joint);

namespace {

using u8 = uint8_t;
constexpr uintptr_t kFreezeStep = 0x009C9ED0;                 // LP2 twin of LP1 0x007031B0
constexpr uintptr_t kDeathAct = 0x00A721C0, kDeathActEnd = 0x00A73600;   // uAk40::actDropFromCeiling (its 4 calls)
constexpr uintptr_t kAk40Vtable = 0x014331C8;
constexpr uintptr_t kIceAct = 0x009CA1D0, kIceActEnd = 0x009CA6D5;   // uCharacterBase::vfunc_321 (Dead3: its freeze step call 0x009CA378)
constexpr uintptr_t kPlanetUnit = 0x018D0CD0;
constexpr int kAkridLine = 23;
constexpr int kLayers = 8;

using FreezeStep_t = uint32_t(__fastcall*)(u8* unit);
FreezeStep_t oFreezeStep;
int g_keep = 1, g_se = 1, g_fx = 1;
std::string g_fxStep3;           // Foes2: the effect list for the death act's step 3 ("" = none / not converted)
long g_fxSpawned, g_fxFail;
volatile LONG g_kept, g_keptCalls, g_iceKept;
int g_iceKeep = 0;   // Dead3 2026-12-10: [LP1Test] Lp1IceMotionKeep (WIP, untested: default off)
long g_dying, g_dead, g_seFail;

template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// Foes3 2026-12-04 (parity s111-EN04, the carcass shard look: LP1 pale glassy see-through, ours opaque chalk white).
// LP1n read of the uOm4023 carcass (work\scratch\foes3\carc_lp1.json): mIceTransparency 0.3, mNormalWrap 2.8, fresnel
// 0 / 0, specular power 70, env map power 2.5, normal bias 0. Ours' (LP2's own class, same freeze code): the same fresnel /
// specular / env map / bias, but freeze work mTransparency 0.7 and mNormalWrap 1.0. The two freeze steps differ only in
// the end value: LP1 0x007031B0 ramps mIceTransparency 0 -> 0.3 (1.0 with +0xBEC bit 6), LP2 0x009C9ED0 ramps 0 -> 0.7
// and ends at 0.7 (0.85 with +0xCC0 bit 6). LP1's 2.8 comes from the class's freeze-init virtual (0x00703020 reads
// mNormalWrap from vtable +0x488); LP2's uOm4023 gives 1.0. On LP1 stages the carcass gets LP1's two values after every
// freeze step. [LP1Test] Ak40CarcassLook=1.
constexpr uintptr_t kOm4023Vtable = 0x01559880;
int g_carcLook = 1;
// Dead1 2026-12-09 (s111-EN04 still "silver" after the two values above): the freeze work's mCorrectColor (+0x70..0x78,
// LP2 default 0.41 / 0.41 / 0.46) tints the ice grey-blue. Same-pose shots 19.5 s after the kill (LP1u c1 vs LP2b oc_*):
// LP1 luma 188, chroma 0.352 / 0.327 / 0.321 (pale warm white); ours with LP2's colour 134, 0.336 / 0.329 / 0.336 (grey
// silver); with LP1's mTransmit 0.8 / 0.9 / 1.0 written there 164, 0.319 / 0.335 / 0.346 (bluer); with 1 / 1 / 1 194,
// 0.343 / 0.331 / 0.326 (pale white). The two fields don't mean the same thing; 1.0 matches. [LP1Test] Ak40CarcassWhite
// (0 = leave LP2's).
float g_carcWhite = 1.f;
volatile LONG g_carcFixed;
void CarcassLook(u8* self) {
    u8* fw = nullptr;
    float tm = 0.f, tmax = 0.f;
    uint32_t st = 0, kind = 0;
    if (!Rd(self + 0x1D88, &fw) || !fw || !Rd(fw + 4, &kind) || kind != 0 || !Rd(fw + 0x64, &tm) || !Rd(fw + 0x68, &tmax)) return;
    Rd(self + 0xCC0, &st);
    const float top = (st & 0x40) ? 1.f : 0.3f;
    float v = tm <= 0.f || tmax <= 0.f ? top : (1.f - tm / tmax) * top;
    __try {
        *(float*)(fw + 0x6C) = v; *(float*)(self + 0x1EE8) = 2.8f;
        if (g_carcWhite > 0.f) { float* cc = (float*)(fw + 0x70); cc[0] = cc[1] = cc[2] = g_carcWhite; }   // Dead1 2026-12-09
    } __except (EXCEPTION_EXECUTE_HANDLER) { return; }
    InterlockedIncrement(&g_carcFixed);
}

uint32_t __fastcall hkFreezeStep(u8* self) {
    uintptr_t ret = (uintptr_t)_ReturnAddress();
    uintptr_t vt = 0;
    if (g_carcLook > 0 && Rd(self, &vt) && vt == kOm4023Vtable && Lp1BossStageUp()) {
        uint32_t r = oFreezeStep(self);
        CarcassLook(self);
        return r;
    }
    // Dead3 2026-12-10 (parity m01-EN02: LP1's frozen Dongo lies on its belly, ours froze standing): the common ice
    // carcass act (LP1 0x00703250 = LP2 uCharacterBase::vfunc_321 0x009CA1D0) runs the freeze step every update; LP1's
    // step requests no motion and leaves the speeds alone, so the death motion of the act before plays out under the
    // ice. LP2's slows the 8 layers by the freeze progress and zeroes them: the body stops in the pose it died in.
    // On LP1 stages, Akrid (type byte 3) in that act keep their speeds. [LP1Test] Lp1IceMotionKeep (WIP, default 0).
    uint32_t type = 0;
    const bool iceAct = g_iceKeep > 0 && ret >= kIceAct && ret < kIceActEnd && Rd(self + 0x1C, &type) && (type >> 24) == 3 &&
                        Lp1BossStageUp();
    if (!iceAct && (g_keep <= 0 || ret < kDeathAct || ret >= kDeathActEnd || !Rd(self, &vt) || vt != kAk40Vtable || !Lp1BossStageUp()))
        return oFreezeStep(self);
    float sp[kLayers];
    bool have = true;
    for (int i = 0; i < kLayers && have; i++) have = Rd(self + 0x2C8 + 0x100 * i, &sp[i]);
    uint32_t r = oFreezeStep(self);
    if (have) {
        InterlockedIncrement(&g_keptCalls);
        for (int i = 0; i < kLayers; i++) {
            float now = 0.f;
            if (Rd(self + 0x2C8 + 0x100 * i, &now) && now != sp[i]) {
                __try { *(float*)(self + 0x2C8 + 0x100 * i) = sp[i]; } __except (EXCEPTION_EXECUTE_HANDLER) {}
                if (i == 0) InterlockedIncrement(iceAct ? &g_iceKept : &g_kept);
            }
        }
    }
    return r;
}

// ---------------------------------------------------------------- sounds (game thread, mission frame)
struct Seen { uint32_t act = 0; unsigned tick = 0; };
std::unordered_map<u8*, Seen> g_seen;
unsigned g_tick;

void Play(u8* u, int slot, int req, const char* what, long* count) {
    float p[3];
    if (!Rd(u + 0x30, &p[0]) || !Rd(u + 0x34, &p[1]) || !Rd(u + 0x38, &p[2])) return;
    if (Lp1UnitSfxPlayClass(u, slot, req, p)) { if (count) ++*count; }
    else if (++g_seFail <= 5) Lp1MissionLog("ak40: %s: slot %d request 0x%X not played (no uAk40 row / bank)", what, slot, req);
}

void OnFrame(const char*, double, float) {
    if (g_se <= 0 && g_fx <= 0) return;
    g_tick++;
    u8* su = nullptr;
    u8* u = nullptr;
    if (!Rd((void*)kPlanetUnit, &su) || !su || !Rd(su + 0x20 + kAkridLine * 0x18 + 0xC, &u)) return;
    for (int guard = 0; u && guard < 8192; guard++) {
        uintptr_t vt = 0;
        uint32_t w = 0;
        if (Rd(u, &vt) && vt == kAk40Vtable && Rd(u + 0x18, &w)) {
            Seen& s = g_seen[u];
            uint32_t was = s.act;
            s.act = w; s.tick = g_tick;
            u8 m0 = (u8)(was >> 8), a0 = (u8)(was >> 16), r0 = (u8)(was >> 24);
            u8 m1 = (u8)(w >> 8), a1 = (u8)(w >> 16), r1 = (u8)(w >> 24);
            uint32_t st = 0;
            Rd(u + 0xCC0, &st);   // LP1 +0xBEC (bit 6: in the air)
            bool air = (st >> 6) & 1;
            if (g_fx > 0 && !g_fxStep3.empty() && was && m0 == 4 && a0 == '@' && r0 < 3 && m1 == 4 && a1 == '@' && r1 == 3) {
                if (Lp1FxSpawnOn(g_fxStep3.c_str(), u, 0)) g_fxSpawned++;
                else if (++g_fxFail <= 3) Lp1MissionLog("ak40: death step 3 effect %s not spawned", g_fxStep3.c_str());
            }
            if (g_se > 0 && was && m0 == 4 && a0 == '@' && r0 == 1 && m1 == 4 && a1 == '@' && r1 >= 2)
                Play(u, 3, air ? 0x23 : 0x1C, "dying (LP1 slot 326)", &g_dying);
            if (g_se > 0 && was && m0 == 4 && a0 == '@' && m1 == 4 && a1 == 'A') {
                Play(u, 0, 0x55, "death step 6 (LP1 0x007A19E0)", nullptr);
                Play(u, 3, air ? 0x24 : 0x1D, "dead (LP1 slot 327)", &g_dead);
            }
        }
        u8* nx = nullptr;
        if (!Rd(u + 0xC, &nx)) break;
        u = nx;
    }
    for (auto it = g_seen.begin(); it != g_seen.end();) it = it->second.tick == g_tick ? std::next(it) : g_seen.erase(it);
}

void LoadFx() {   // Foes2: lpc\fx\ak40\ak40_fx.txt ("death3 <efl>" + res lines)
    static bool tried;
    if (tried) return;
    tried = true;
    const char* list = "lpc\\fx\\ak40\\ak40_fx.txt";
    std::wstring file = g_gameDir + L"\\nativePC\\lpc\\fx\\ak40\\ak40_fx.txt";
    FILE* f = _wfopen(file.c_str(), L"rb");
    if (!f) { Log("lp1 ak40: %ls missing (python lp1-port\\lp1_ak40_fx.py): no LP1 death effect", file.c_str()); return; }
    char line[512], a[64], b[260];
    while (fgets(line, sizeof line, f))
        if (sscanf_s(line, "%63s %259s", a, (unsigned)sizeof a, b, (unsigned)sizeof b) == 2 && !strcmp(a, "death3")) g_fxStep3 = b;
    fclose(f);
    Lp1FxLoadResList(list);
}

void OnLoad(const char* stage) {
    g_seen.clear();
    if (g_fx > 0) LoadFx();
    Lp1MissionLog("ak40: %s: death-act motion kept %ld times (%ld calls), LP1 dying / dead sounds %ld / %ld, death effects %ld, carcass LP1 look %ld, Akrid ice-act motion kept %ld so far", stage,
                  (long)g_kept, (long)g_keptCalls, g_dying, g_dead, g_fxSpawned, (long)g_carcFixed, (long)g_iceKept);
}
void OnUnload(const char*) { g_seen.clear(); }

const Lp1StageHook kHook = {"ak40: LP1 uAk40 death act motion + sounds (Foes)", nullptr, OnLoad, OnFrame, nullptr, OnUnload};

}  // namespace

void Lp1Ak40Install() {
    static bool done;
    if (done) return;
    done = true;
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    g_keep = GetPrivateProfileIntW(L"LP1Test", L"Ak40MotionKeep", 1, ini.c_str());
    g_iceKeep = GetPrivateProfileIntW(L"LP1Test", L"Lp1IceMotionKeep", 0, ini.c_str());   // Dead3 2026-12-10 (WIP: off until tested)
    g_se = GetPrivateProfileIntW(L"LP1Test", L"Ak40Se", 1, ini.c_str());
    g_fx = GetPrivateProfileIntW(L"LP1Test", L"Ak40Fx", 1, ini.c_str());
    g_carcLook = GetPrivateProfileIntW(L"LP1Test", L"Ak40CarcassLook", 1, ini.c_str());   // Foes3 2026-12-04
    { wchar_t v[32] = {}; GetPrivateProfileStringW(L"LP1Test", L"Ak40CarcassWhite", L"1.0", v, 32, ini.c_str());   // Dead1 2026-12-09
      g_carcWhite = (float)_wtof(v); if (!(g_carcWhite >= 0.f && g_carcWhite <= 2.f)) g_carcWhite = 1.f; }
    if (g_keep > 0 || g_carcLook > 0 || g_iceKeep > 0)
        HookCode((void*)kFreezeStep, (void*)hkFreezeStep, (void**)&oFreezeStep,
                 "freeze step 0x009C9ED0 (uAk40 death act keeps its motion as LP1 0x007031B0, Foes)");
    Lp1MissionAddHook(&kHook);
    Log("lp1 ak40: [LP1Test] Ak40MotionKeep=%d Ak40Se=%d Lp1IceMotionKeep=%d", g_keep, g_se, g_iceKeep);
}
