// Steps3 2026-12-08: LP1's T-ENG pickup landing (m01-VI14, om700005 per pickup).
//
// LP1 uOm7000 (pickup) on landing: stateFall 0x008758D0 -> landed 0x00875850 starts a 7-frame resize animation to the
// same size (resizeAnim 0x00872160, mSynchroFlag +0x1140 |= 2) before requestAction(0, 1). uOm7000::vfunc_53 0x00871D90
// makes om700005 (0x50000F6 + size) one frame after each mSynchroFlag bit-1 set, so a pickup that lands makes two
// more: when the animation starts and when it ends (LP1 s223 references: 3 per pickup without merges, +0.2 s birth,
// +0.6 / +0.85 s after the landing; 3.3-3.8 per pickup over a tour). LP2's stateFall 0x00CF75A0 requests (0, 1) with no
// resize (ours 1.6 per pickup). Here: on an LP1 stage, when a pickup seen in stateFall enters stateWait 0x00CF7800
// (the request (0, 1) takes effect a frame later), the same call LP2 makes for a
// pickup's life expiry, startScaleAnim 0x00CF5A10 (frames 7, size = the current target +0x20C4 / +0x20C8, sync bit on),
// with the start size set to the target (LP1: no visible change). LP2's own uOm7000::vfunc_53 0x00CF6DE0 then asks
// Ewaiting at both edges and lp1_fxtwin.cpp turns those into om700005 by size, as at birth.
// [LP1Test] TengLanding=1 (0 = LP2 as before).
#include "../door/door_internal.h"
#include "../lpc.h"
#include "mission.h"
#include <cstdint>
#include <set>
#include <string>

namespace {
using u8 = unsigned char;
using Fall_t = void(__fastcall*)(u8* self, void* edx);
using ScaleAnim_t = void(__thiscall*)(u8* self, float frames, float sx, float sy, char sync);   // RET 0x10
Fall_t g_origFall = nullptr, g_origWait = nullptr;
SRWLOCK g_lock = SRWLOCK_INIT;
std::set<void*> g_fell;   // pickups seen falling (stateFall), until their stateWait entry
ScaleAnim_t const kScaleAnim = (ScaleAnim_t)0x00CF5A10;
bool g_on = true, g_loaded = false;
volatile long g_landings = 0, g_anims = 0;

template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (1) { return false; }
}

void __fastcall hkFall(u8* self, void* edx) {   // uOm7000::stateFall (rno2 0 of uOm7000::vfunc_92)
    g_origFall(self, edx);
    if (!g_on || !g_loaded) return;
    AcquireSRWLockExclusive(&g_lock);   // LP2's landing request (0, 1) takes effect next frame: stateWait's entry
    if (g_fell.size() < 4096) g_fell.insert(self);
    ReleaseSRWLockExclusive(&g_lock);
}

void __fastcall hkWait(u8* self, void* edx) {   // uOm7000::stateWait (rno2 1): entry (rno3 0) after a fall = landed
    u8 r3 = 0xFF;
    bool landed = false;
    if (g_on && g_loaded && Rd(self + 0x1B, &r3) && r3 == 0) {
        AcquireSRWLockExclusive(&g_lock);
        landed = g_fell.erase(self) != 0;
        ReleaseSRWLockExclusive(&g_lock);
    }
    g_origWait(self, edx);
    if (!landed) return;
    InterlockedIncrement(&g_landings);
    float tx = 0, ty = 0;
    if (!Rd(self + 0x20C4, &tx) || !Rd(self + 0x20C8, &ty) || !(tx > 0.f) || !(ty > 0.f)) return;
    __try {
        kScaleAnim(self, 7.f, tx, ty, 1);
        *(float*)(self + 0x20BC) = tx;   // from = to: LP1's resize to the same size shows nothing
        *(float*)(self + 0x20C0) = ty;
        InterlockedIncrement(&g_anims);
    } __except (1) {}
}

void OnLoad(const char*) {
    AcquireSRWLockExclusive(&g_lock); g_fell.clear(); ReleaseSRWLockExclusive(&g_lock);
    g_loaded = true; InterlockedExchange(&g_landings, 0); InterlockedExchange(&g_anims, 0); }
void OnUnload(const char* stage) {
    if (g_loaded && g_on) Log("lp1 tengland: %s unloaded: %ld pickup landings, %ld LP1 landing resizes", stage, g_landings, g_anims);
    g_loaded = false;
}
const Lp1StageHook kHook = {"T-ENG landing (Steps3)", nullptr, OnLoad, nullptr, nullptr, OnUnload};
}   // namespace

void Lp1TengLandInstall() {
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    g_on = GetPrivateProfileIntW(L"LP1Test", L"TengLanding", 1, ini.c_str()) != 0;
    if (g_on && (!HookCode((void*)0x00CF75A0, (void*)hkFall, (void**)&g_origFall, "uOm7000::stateFall (LP1 T-ENG landing)") ||
                 !HookCode((void*)0x00CF7800, (void*)hkWait, (void**)&g_origWait, "uOm7000::stateWait (LP1 T-ENG landing)"))) g_on = false;
    Lp1MissionAddHook(&kHook);
    Log("lp1 tengland: LP1's pickup landing resize %s ([LP1Test] TengLanding)", g_on ? "on" : "off");
}

door::Json Lp1TengLandStatus() {   // door snowfeel status "teng_landing"
    door::Json j = door::Json::Object();
    j["on"] = g_on; j["loaded"] = g_loaded; j["landings"] = (double)g_landings; j["resizes"] = (double)g_anims;
    return j;
}
