// Target marks (and, switched on, ground weapons) drawn solid on LP1 stages, as LP1 draws them (SnowCover2 2026-11-28; Chris, s104: "some
// snow stuff isn't covering some items"; parity s104-OB10 / OB09). Header: lp1_pickuplook.h.
//
// LP2 fades a weapon lying on the ground (and a target mark) with the camera's distance: uCharacter +0x1188 f32[3]
// mFinalTransparency (one per viewport) falls below 1 as the camera comes close (s104 p01, camera 2.9 m from a uWp30:
// 0.656; 1.3 m: an outline only; 16 m: 1.0). uCharacter::vfunc_09 0x009B1F00 (the draw) copies it into uBaseModel
// +0x1A0 mTransparency through FUN_009AAF50 (thiscall (draw view), RET 4: mTransparency = mFinalTransparency[view +0x134])
// for units, or FUN_009A8080 (same, RET 4; mFinalTransparency * +0x1FE4) for objects (category 6), and FUN_009AAF90
// skips the draw below 0.0005. Blended over LP1's bright snow that is the pale, see-through ghost. LP1 draws its
// pickups and marks solid at any distance.
// Ours: on LP1 stages, right before those copies, a uOm7003 (and, only when switched on, a ground weapon: unit +0x1F
// category 4, no owner +0x20D8) gets mFinalTransparency = 1 for every viewport. Held weapons, characters and everything
// on LP2's own chapters keep LP2's fade.
// Chris (2026-11-28): "I would keep pickups like LP2": ground weapons keep LP2's pickup look (its fade, no LP1 bracket).
// [LP1Test] MarkSolid=1 (target marks solid as LP1; 0 = LP2's fade), PickupSolid=0 (1 = ground weapons solid as LP1);
// both read again at every LP1 stage load.
// Door: lp1.pickupSolid (draws made solid since the start: marks, and weapons when switched on).
#include "../lpc.h"
#include "mission.h"
#include "lp1_pickuplook.h"

bool Lp1BossStageUp();   // lp1_boss.cpp: an LP1 stage is up (aArea_1_08 + an LP1 table set)

namespace {

using u8 = unsigned char;
constexpr uintptr_t kCopyFadeUnit = 0x009AAF50, kCopyFadeObject = 0x009A8080;
constexpr uintptr_t kMarkVtable = 0x015A3948;   // uOm7003
using CopyFade_t = void(__fastcall*)(u8* self, void* edx, void* view);
CopyFade_t oCopyFadeUnit, oCopyFadeObject;
int g_marks = 1, g_weapons = 0;
volatile long g_solid = 0;
bool g_stage;   // an LP1 stage is up (set from the stage hook; the draw runs on the game thread too)

template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

void Solid(u8* u) {
    __try {
        float* f = (float*)(u + 0x1188);
        if (f[0] < 1.f || f[1] < 1.f || f[2] < 1.f) {
            f[0] = f[1] = f[2] = 1.f;
            if (g_solid < 0x7FFFFFFF) InterlockedIncrement(&g_solid);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

bool Wanted(u8* u, bool object) {
    if (!g_stage) return false;
    if (object) {
        uintptr_t vt = 0;
        return g_marks && Rd(u, &vt) && vt == kMarkVtable;
    }
    if (!g_weapons) return false;
    u8 cat = 0; void* owner = nullptr;
    return Rd(u + 0x1F, &cat) && cat == 4 && Rd(u + 0x20D8, &owner) && !owner;
}

void __fastcall hkCopyFadeUnit(u8* self, void* edx, void* view) {
    if (Wanted(self, false)) Solid(self);
    oCopyFadeUnit(self, edx, view);
}
void __fastcall hkCopyFadeObject(u8* self, void* edx, void* view) {
    if (Wanted(self, true)) Solid(self);
    oCopyFadeObject(self, edx, view);
}

void ReadIni() {
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    g_marks = GetPrivateProfileIntW(L"LP1Test", L"MarkSolid", 1, ini.c_str());
    g_weapons = GetPrivateProfileIntW(L"LP1Test", L"PickupSolid", 0, ini.c_str());
}

void OnLoad(const char*) {
    ReadIni();
    g_stage = Lp1BossStageUp();
}
void OnFrame(const char*, double, float) { g_stage = Lp1BossStageUp(); }
void OnUnload(const char*) { g_stage = false; }
const Lp1StageHook kHook = {"pickuplook", nullptr, OnLoad, OnFrame, nullptr, OnUnload};

}  // namespace

bool Lp1PickupLookDoorGet(const char* name, double* v) {
    if (!strcmp(name, "solid")) { *v = (double)g_solid; return true; }
    return false;
}

void Lp1PickupLookInstall() {
    static bool done;
    if (done) return;
    done = true;
    ReadIni();
    HookCode((void*)kCopyFadeUnit, (void*)hkCopyFadeUnit, (void**)&oCopyFadeUnit,
             "FUN_009AAF50 unit fade copy (LP1 stages: ground weapons solid, SnowCover2)");
    HookCode((void*)kCopyFadeObject, (void*)hkCopyFadeObject, (void**)&oCopyFadeObject,
             "FUN_009A8080 object fade copy (LP1 stages: target marks solid, SnowCover2)");
    Lp1MissionAddHook(&kHook);
    Log("lp1 pickup look: [LP1Test] MarkSolid=%d (target marks solid near the camera, as LP1), PickupSolid=%d (ground "
        "weapons; 0 = LP2's pickup look, Chris 2026-11-28)", g_marks, g_weapons);
}
