// Doors 2026-11-25 (Play's s223 playthrough; parity s223-OB08): our HUD doesn't list a data post of an ObjSet group that
// hasn't woken (LP1 hasn't made it).
//
// LP1's s223 ObjSet has two uOm7100 records at (13200, 72, -55138): group 60 (the first run) and group 70 (the restart
// variant, woken by the s223 load script's 14/3 only on a restart after 13/10). LP1 makes a group's units at its wake,
// so only one post exists. LP2 makes every record at the load; lp1_viscull.cpp (Flicker2) hides an object of an unwoken
// group. Measured in game\LP2b (posttest.py, 10 Hz action taps next to both, with and without a capture gate): only the
// group-60 post captures; the group-70 one stays at mNowOccupiesLevel -1, which LP2's own uOm7100::vfunc_66 0x00D00BE0
// ("can this character work this post": +0x20D0 <= level) already refuses. So nothing to gate in the game; only our
// compass (ui_hud.cpp) and Tab map (ui_tab.cpp) listed it as a second post.
// [LP1Test] PostWakeGate=1.
#include "../lpc.h"
#include "mission.h"
#include <string>

namespace {

typedef unsigned char u8;
constexpr DWORD kPlanetMain = 0x018D08AC;   // g_sMain; mEnemySetFlag[4] at +0x14680 = group woken

template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

int g_on = 1;

bool GroupWoken(int g) {
    u8* pm = nullptr; unsigned w = 0;
    return Rd((void*)kPlanetMain, &pm) && pm && Rd(pm + 0x14680 + (g >> 5) * 4, &w) && (w & (0x80000000u >> (g & 31))) != 0;
}

}  // namespace

// true = an LP1-stage object of a group > 0 that LP1 hasn't made yet (its group hasn't woken); the same test as
// lp1_viscull's Asleep (group byte +0xCD1; 42 = s104's roof pieces, lp1_final's). Any thread.
bool Lp1PostAsleep(const void* unit) {
    if (!g_on || !unit || Lp1MissionStage().empty()) return false;
    u8 g = 0;
    if (!Rd((const u8*)unit + 0xCD1, &g)) return false;
    return g != 0 && g != 0xFF && g != 42 && g < 128 && !GroupWoken(g);
}

void Lp1PostGateInstall() {
    g_on = GetPrivateProfileIntW(L"LP1Test", L"PostWakeGate", 1, (g_gameDir + L"\\LPC.ini").c_str());
    Log("lp1 postgate: %s ([LP1Test] PostWakeGate=%d: the HUD skips data posts of groups that haven't woken)", g_on ? "on" : "off", g_on);
}
