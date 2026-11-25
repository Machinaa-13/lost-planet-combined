// End0 2026-11-24: Mission 0's "VS only" rule after the gate rises (LP1 uControl 0x006AC470 / 0x006ABD40).
//
// LP1 (checked in real LP1, game\LP1u runs 1 and 3, 2026-11-08): once s223's gate is up in mission 0 (mission [5]
// 0x800000 = 13/8), a player on foot whose T-ENG is empty dies at once (life = 0) -> MISSION FAILED. The T-ENG-empty
// bit is unit +0xD90 bit 6 in LP1 (set by the energy drain 0x0070E4D0 when +0x1224 reaches 0); LP2 keeps the same bit at
// +0xD7C. The VS half of the rule (a VS whose pilot has no T-ENG throws him out) is LP2's own code too (0x008D8F30, the
// port of 0x006AC470), but LP2's area test for the on-foot half (0x008D7FD0) is always false, so LP2 never kills. This
// hook adds that half back on s223 only. Not with cheat god. [LP1Test] VsOnlyRule=1 (0 = off).
#include "../lpc.h"
#include "../dev/cheats.h"
#include "mission.h"
#include <cstdio>
#include <string>

namespace {

typedef unsigned char u8;
template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool SafeLife(u8* u, float* life) {   // uCharacterBase::getLife 0x009B6F80 (thiscall; life is stored XOR-ed)
    __try { *life = ((float(__fastcall*)(u8*, void*))0x009B6F80)(u, nullptr); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool SafeSetLife(u8* u, float v) {    // uCharacterBase::setLife 0x009B6FA0 (thiscall, RET 4)
    __try { ((void(__fastcall*)(u8*, void*, float))0x009B6FA0)(u, nullptr, v); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

int g_on = 1;
bool g_told = false;

void OnLoad(const char*) { g_told = false; }

void OnFrame(const char*, double, float) {
    if (!g_on || Lp1MissionNumber() != 0 || !Lp1MissionTest(13, 8)) return;   // 13/8: the gate is up
    u8* me = (u8*)Lp1MissionPlayer();
    u8 cat = 0;
    unsigned st = 0;
    float life = 0.f, energy = 0.f;
    if (!me || !Rd(me + 0x1F, &cat) || cat != 1) return;                     // on foot only
    // T-ENG empty: LP1 +0xD90 bit 6 = its drain saw +0x1224 at 0. LP2's drain doesn't set +0xD7C bit 6 on LP1 stages
    // (tested: mEnergy 0, bit clear), so the gauge itself (+0x18E4) counts too.
    Rd(me + 0x18E4, &energy);
    if (!(Rd(me + 0xD7C, &st) && (st & 0x40)) && !(energy <= 0.f)) return;
    if (!SafeLife(me, &life) || life <= 0.f) return;
    if (CheatGet("god")) {
        if (!g_told) { g_told = true; Lp1MissionLog("vs-only: on foot with no T-ENG after the gate (13/8): LP1 kills you here; cheat god keeps you"); }
        return;
    }
    if (SafeSetLife(me, 0.f))
        Lp1MissionLog("vs-only: on foot with no T-ENG (%.0f) after the gate rose (13/8): life %.0f -> 0 (LP1 0x006AC470)", energy, life);
}

const Lp1StageHook kHook = {"vs-only rule (End0)", "s223", OnLoad, OnFrame, nullptr, nullptr};

}  // namespace

void Lp1VsOnlyInstall() {
    static bool done;
    if (done) return;
    done = true;
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    g_on = GetPrivateProfileIntW(L"LP1Test", L"VsOnlyRule", 1, ini.c_str());
    Lp1MissionAddHook(&kHook);
    Log("lp1 vs-only: %s ([LP1Test] VsOnlyRule=%d): s223 mission 0, on foot with no T-ENG after 13/8 = death (LP1)", g_on ? "on" : "off", g_on);
}
