// LP1 stages without visible cast shadows: the stage's light-space shadow off (Map111, 2026-12-02; parity s111-VI22).
//
// Real LP1 s111 (LP1r, Map111's route tour, 2026-12-02): no unit casts a visible shadow anywhere in the hive: the
// player, the uAk01 spiders standing on the lit bridge, the flying uAk0B Trilids, the boss over the chamber floor
// (work\scratch\map111\crop_lp1_r09_12.jpg, sheets\). LP1's s111 uShadow has mShadowColor alpha 0.40 (s104 0.375,
// s223 0.65) and LP1's lightmapped hive floor shows nothing of it. Ours: LP2's uInGameLightSpaceShadow (aArea_1_08's,
// line 6) darkens LP1's lightmapped floor to near black (engine\rendering.md "Shadows on LP1's lightmapped ground come
// out near-black"): hard black Trilid / spider / boss silhouettes all over the hive (crop_r09.jpg, cp2, r18).
//
// Rule: on the LP1 stages listed in [LP1Look] NoStageShadow (default "s111") the shadow unit's move + draw bits
// (+4 0x400 | 0x800) are cleared while the stage runs (as lp1_demo.cpp's StageShadowOff does under a cut-scene) and
// given back when the stage goes away (aArea_1_08 is shared by every LP1 stage). A/B in LP2c: bits off = no shadow
// map, no dark shapes on the floor; nothing else in the frame changes (ab\sh3.jpg).
// Door: read ini:LP1Look.NoStageShadow; the shadow unit's mFlags (units --class uInGameLightSpaceShadow).
#include "../lpc.h"
#include "../liveunit.h"
#include "mission.h"
#include <cstring>
#include <string>

namespace {

typedef unsigned char u8;
constexpr DWORD kPlanetUnit = 0x018D0CD0;     // LP2 sPlanetUnit (move lines at +0x20, 0x18 each, first unit +0xC)
constexpr int kShadowLine = 6;                // uInGameLightSpaceShadow's move line (lp1_demo.cpp)
constexpr DWORD kShadowVtbl = 0x01388378;     // uInGameLightSpaceShadow vtable (function-map dti_classes.csv)
constexpr DWORD kBits = 0x400 | 0x800;        // cUnit +4: moves / draws

template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool WrU(void* p, DWORD v) { __try { *(DWORD*)p = v; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; } }

std::string g_list = "s111";   // [LP1Look] NoStageShadow: stage codes, any separator
bool g_active = false;         // the loaded stage is in the list
LiveUnit g_unit;               // the shadow unit we switched off
DWORD g_cleared = 0;           // the bits we cleared (given back)
unsigned g_frames = 0;

bool Listed(const char* stage) {
    return stage && *stage && strstr(g_list.c_str(), stage) != nullptr;
}

u8* FindShadow() {
    u8* pu = nullptr;
    if (!Rd((const void*)kPlanetUnit, &pu) || !pu) return nullptr;
    u8* u = nullptr;
    Rd(pu + 0x20 + 0x18 * kShadowLine + 0xC, &u);
    for (int guard = 0; u && guard < 4096; guard++) {
        DWORD vt = 0, f = 0;
        if (Rd(u, &vt) && vt == kShadowVtbl && Rd(u + 4, &f) && ((f & 7) == 1 || (f & 7) == 2)) return u;
        u8* nx = nullptr;
        if (!Rd(u + 0xC, &nx)) break;
        u = nx;
    }
    return nullptr;
}

void GiveBack(const char* why) {
    if (u8* u = g_unit.get()) {
        DWORD f = 0;
        if (g_cleared && Rd(u + 4, &f)) WrU(u + 4, f | g_cleared);
        Log("lp1 stage shadow: back on (%s)", why);
    }
    g_unit.clear();
    g_cleared = 0;
}

void OnLoad(const char* stage) {
    g_active = Listed(stage);
    g_frames = 0;
    if (!g_active) GiveBack("stage not listed");
}

void OnFrame(const char* stage, double, float) {
    if (!g_active) return;
    if ((g_frames++ & 15) != 0) return;   // a few times a second is enough (a demo / reload may give the bits back)
    u8* u = g_unit.getQuick();
    if (!u) {
        g_unit.clear();
        g_cleared = 0;
        u = FindShadow();
        if (!u) return;
        g_unit.set(u);
    }
    DWORD f = 0;
    if (!Rd(u + 4, &f) || !(f & kBits)) return;
    if (WrU(u + 4, f & ~kBits)) {
        if (!g_cleared) Log("lp1 stage shadow: off on %s ([LP1Look] NoStageShadow=%s; LP1 shows no cast shadows here)",
                            stage, g_list.c_str());
        g_cleared |= f & kBits;
    }
}

void OnUnload(const char*) {
    g_active = false;
    GiveBack("stage unload");
}

const Lp1StageHook kHook = {"stage shadow", nullptr, OnLoad, OnFrame, nullptr, OnUnload};

}  // namespace

void Lp1StageShadowInstall() {
    static bool done;
    if (done) return;
    done = true;
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    wchar_t buf[256] = {};
    GetPrivateProfileStringW(L"LP1Look", L"NoStageShadow", L"s111", buf, 256, ini.c_str());
    char a[256] = {};
    WideCharToMultiByte(CP_UTF8, 0, buf, -1, a, sizeof(a), nullptr, nullptr);
    g_list = a;
    Lp1MissionAddHook(&kHook);
    Log("lp1 stage shadow: LP2's light-space shadow off on [%s] ([LP1Look] NoStageShadow)", g_list.c_str());
}
