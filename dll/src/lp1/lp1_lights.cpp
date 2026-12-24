// LP1 lighting and look at run time (Lumen2, 2026-11-03). notes\lp1-look.md "s223 lighting and effects (Lumen2)".
// Door: lights units <class>      live units of a class (address, move line) for raw reads / writes
#include "../door/door_internal.h"
#include "../lpc.h"
#include "../liveunit.h"
#include "../lp2_locks.h"   // Hang 2026-11-25: Lp2LockSnap / Lp2LockFault
#include <string>
#include <vector>

namespace {

uint8_t* LineFirst(int line) {
    __try {
        uint8_t* su = *(uint8_t**)0x018D0CD0;  // g_sPlanetUnit: move lines at +0x20, 0x18 each, first unit +0xC
        return su ? *(uint8_t**)(su + 0x20 + line * 0x18 + 0xC) : nullptr;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return nullptr; }
}
uint8_t* NextUnit(uint8_t* u) {
    __try { return *(uint8_t**)(u + 0xC); } __except (EXCEPTION_EXECUTE_HANDLER) { return nullptr; }
}
const char* UnitClass(uint8_t* obj) {
    Lp2LockSnap lp2snap20;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try {
        using GetDTI_t = uint8_t*(__fastcall*)(void*, void*);
        uint8_t* dti = ((GetDTI_t)(*(void***)obj)[4])(obj, nullptr);
        return dti ? *(const char**)(dti + 4) : "?";
    } __except (Lp2LockFault(GetExceptionCode(), lp2snap20, "lp1_lights.cpp:20")) { return "?"; }
}

}  // namespace

// every live unit of a class (all move lines); class "" = all
void Lp1LightsFind(const char* cls, std::vector<std::pair<uint8_t*, int>>& out) {
    for (int line = 0; line < 64; line++)
        for (uint8_t* u = LineFirst(line); u; u = NextUnit(u))
            if (!cls || !*cls || !_stricmp(UnitClass(u), cls)) out.push_back({u, line});
}

// ---------------------------------------------------------------- [LP1Look] Brightness (Lumen2, 2026-11-04)
// LP2's exposure is 1 / (uToneMapControl mMidGray +0xBC x adapted luminance clamped to mMinLuminance +0xC0 ..
// mMaxLuminance +0xC4) (measured: mToneMapFactor +0x94). On LP1 stages the user's brightness divides the stage's
// own middle grey (from its Filter scheduler), so 1.0 = the look matched to real LP1, 1.2 = 20 % brighter.
namespace {
float g_bright = -1.f;           // < 0: not read yet
LiveRef g_tm;                    // the uToneMapControl we last saw (LiveUnit 2026-11-30: LiveRef, only compared: a new
                                 // area's tone map at the old address re-takes its base)
float g_base, g_written;         // its data middle grey, and what we wrote
unsigned g_tick;

float ReadBrightness() {
    wchar_t b[32];
    GetPrivateProfileStringW(L"LP1Look", L"Brightness", L"1.0", b, 32, (g_gameDir + L"\\LPC.ini").c_str());
    float v = (float)_wtof(b);
    return (v >= 0.25f && v <= 4.f) ? v : 1.f;
}
}  // namespace

float Lp1LookBrightness() {
    if (g_bright < 0.f) g_bright = ReadBrightness();
    return g_bright;
}
void Lp1LookSetBrightness(float b) {   // Settings > DISPLAY "LP1 BRIGHTNESS" (writes the ini itself); live next frames
    if (b >= 0.25f && b <= 4.f) g_bright = b;
}

// game thread, every frame (dev\warp.cpp, next to Lp1SceneryFrame)
void Lp1LightsFrame() {
    if (++g_tick % 15) return;
    if (!Lp1TablesLoaded()) { g_tm = nullptr; return; }
    if ((g_tick % 600) == 0) g_bright = ReadBrightness();   // door "write ini:LP1Look.Brightness" applies within 10 s
    float bright = Lp1LookBrightness();
    uint8_t* tm = nullptr;
    for (uint8_t* u = LineFirst(6); u; u = NextUnit(u))
        if (!_stricmp(UnitClass(u), "uToneMapControl")) { tm = u; break; }
    if (!tm) { g_tm = nullptr; return; }
    __try {
        float& mg = *(float*)(tm + 0xBC);
        if (tm != g_tm || mg != g_written) {   // new area, or the scheduler wrote its own value
            g_tm = tm;
            g_base = mg;
            if (!(g_base > 0.f && g_base < 10.f)) { g_tm = nullptr; return; }
        }
        float want = g_base * bright;
        if (mg != want) mg = want;
        g_written = want;
    } __except (EXCEPTION_EXECUTE_HANDLER) { g_tm = nullptr; }
}

namespace door {

Json LightsCommand(const std::vector<std::string>& args, const std::string& agent) {
    auto arg = [&](size_t i) { return i < args.size() ? args[i] : std::string(); };
    std::string sub = Lower(arg(0));
    if (sub == "units") {
        std::vector<std::pair<uint8_t*, int>> us;
        Lp1LightsFind(arg(1).c_str(), us);
        Json j = Json::Object(); j["ok"] = true;
        Json a = Json::Array();
        for (auto& [u, line] : us) {
            char b[96];
            _snprintf_s(b, _TRUNCATE, "0x%08X line %d %s", (unsigned)(uintptr_t)u, line, UnitClass(u));
            a.push(Json(b));
        }
        j["units"] = a;
        return j;
    }
    if (sub == "shadows") {   // Lumen10 2026-12-02: LP1 shadow lights (lp1_shadowlights.cpp)
        std::string Lp1ShadowLightsStatus();
        Json j = Json::Object(); j["ok"] = true; j["status"] = Lp1ShadowLightsStatus();
        if (args.size() >= 4) {   // Doors1 2026-12-23: every light that reaches units (0x2000), for an object centred at x y z
            float Lp1ShadowLightsAt(const uint8_t* light, int kind, const float* p, uint32_t* own);
            const float p[3] = {(float)atof(args[1].c_str()), (float)atof(args[2].c_str()), (float)atof(args[3].c_str())};
            static const char* kCls[] = {"uInfiniteLight", "uHemiSphereLight", "uPointLight"};
            Json a = Json::Array();
            for (int k = 0; k < 3; k++) {
                std::vector<std::pair<uint8_t*, int>> us;
                Lp1LightsFind(kCls[k], us);
                for (auto& [u, line] : us) {
                    uint32_t own = 0;
                    float keep = Lp1ShadowLightsAt(u, k, p, &own);
                    if (keep < 0.f || !(*(uint32_t*)(u + 0x28) & 0x2000)) continue;
                    char b[96];
                    _snprintf_s(b, _TRUNCATE, "0x%08X %s own 0x%X keeps %.4f", (unsigned)(uintptr_t)u, kCls[k], own, keep);
                    a.push(Json(b));
                }
            }
            j["lights"] = a;
        }
        return j;
    }
    Json e = Json::Object(); e["ok"] = false; e["error"] = "lights units <class> | shadows [x y z]";
    return e;
}

}  // namespace door
