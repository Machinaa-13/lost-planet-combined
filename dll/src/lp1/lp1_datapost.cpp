// LP1 data posts without LP2's goal outline (Map223, 2026-12-02; s223 review pairs r21 / r23 / r24 / cp1 in
// work\scratch\map223\review\pairs: LP1 draws its posts plain, ours had a white silhouette around every post, near or
// far, through the whole city).
//
// The outline is LP2's: uCharacter::vfunc_05 0x009B3690 calls FUN_009B35F0, which gives every object whose type id is
// 0x0671xxxx (uOm71xx: data posts) outline style 3 (+0xCEE mOutlineFilterUniqueId = FUN_007E5600(3) = 3 * 64 + 1 = 193).
// The uCharacter ctor 0x009AB1F0 leaves the id at -1 (= no outline). On LP1 stages each mission frame puts uOm71xx
// units back to -1 (+0xCEE, and +0xCE6 Org, so FUN_009ADF20's clear rule can't bring 193 back). LP2 chapters keep it.
// [LP1Test] Lp1DataPostOutline=0 (1 = keep LP2's outline). [Feel] ObjectiveMarkers=1 (the V1 "objective markers" Modern
// feel toggle; default 0 = LP1) also keeps it: the outline is LP2's objective marker. Both read at every LP1 stage load.
//
// Not done (Map223.md): LP1's post also glows amber (lit cap and panels: LP1's om7100xx effects, sl_OM om710001..13);
// ours keeps LP2's blue lamp effect. The textures are not it: LP1's om7100 BM / MM average the same as LP2's
// (checked: BM-00 61 54 51 vs 61 53 51), and a texture swap on the resident model changed nothing visible.
#include "../lpc.h"
#include "mission.h"

namespace {

typedef unsigned char u8;
constexpr uintptr_t kPlanetUnit = 0x018D0CD0;
constexpr int kTypeId = 0x1C, kOutlineId = 0xCEE, kOutlineOrg = 0xCE6;
int g_outline = 0;      // 1 = keep LP2's outline
long g_cleared = 0;
bool g_logged;

template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

bool IsPost(u8* u) {   // FUN_009B35F0's test: category 6, model byte 0x71
    DWORD fl = 0, id = 0;
    if (!Rd(u + 4, &fl) || ((fl & 7) != 1 && (fl & 7) != 2) || !Rd(u + kTypeId, &id)) return false;
    return (id >> 24) == 6 && ((id >> 16) & 0xFF) == 0x71;
}

void OnFrame(const char*, double, float) {
    if (g_outline) return;
    u8* su = nullptr;
    if (!Rd((void*)kPlanetUnit, &su) || !su) return;
    for (int line = 0; line < 48; line++) {
        u8* u = nullptr;
        Rd(su + 0x20 + line * 0x18 + 0xC, &u);
        for (int n = 0; u && n < 8192; n++) {
            short id = -1;
            if (IsPost(u) && Rd(u + kOutlineId, &id) && id != -1) {
                __try { *(short*)(u + kOutlineId) = -1; *(short*)(u + kOutlineOrg) = -1; } __except (EXCEPTION_EXECUTE_HANDLER) {}
                g_cleared++;
                if (!g_logged) { g_logged = true; Lp1MissionLog("map223: data post %p: LP2 outline %d cleared (LP1 has none)", u, id); }
            }
            if (!Rd(u + 0xC, &u)) break;
        }
    }
}
void ReadIni() {
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    g_outline = GetPrivateProfileIntW(L"LP1Test", L"Lp1DataPostOutline", 0, ini.c_str()) ||
                GetPrivateProfileIntW(L"Feel", L"ObjectiveMarkers", 0, ini.c_str());
}
void OnLoad(const char*) { ReadIni(); }
void OnUnload(const char*) { g_logged = false; }
const Lp1StageHook kHook = {"map223: LP1 data posts", nullptr, OnLoad, OnFrame, nullptr, OnUnload};

}  // namespace

long Lp1DataPostOutlinesCleared() { return g_cleared; }

void Lp1DataPostInstall() {
    static bool done;
    if (done) return;
    done = true;
    g_outline = GetPrivateProfileIntW(L"LP1Test", L"Lp1DataPostOutline", 0, (g_gameDir + L"\\LPC.ini").c_str());
    Lp1MissionAddHook(&kHook);
    Log("lp1 data posts: LP2 goal outline %s on LP1 stages ([LP1Test] Lp1DataPostOutline)", g_outline ? "kept" : "cleared");
}
