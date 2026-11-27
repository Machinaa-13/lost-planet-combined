// The uOm862e family's timers on LP1's clock (Crumble2, 2026-11-26; parity s111-WC02 / s111-OB02, s104-OB03).
//
// LP1 uOm862e::vfunc_59 (0x008DD570): the falling rock / its pieces count their life timer (+0xB9C) down by
// sPlanetMain +0x68 per update (LP1's frame step: 60 fps frames), and at 0 request action 4 = the break (vfunc_63
// 0x008DF0A0: the pieces, s111's OM_8633 12). LP2's port uOm862e::vfunc_92 (0x00D562D0, thiscall, no args) counts the
// same timer (+0xB80) down by the unit's dt (+0x14: 30 fps frames), so on LP1 stages every rock and piece lived twice as
// long: s111's boss rocks broke ~6.7 s after their spawn (Hive2, LP2m) where LP1's break 2.8-5.7 s (game\LP1o,
// work\scratch\crumble2b\lp1_s111*), and the pieces lingered and broke later in clusters. Hooked: on LP1 stages, a
// running rock (+0x208C != 0) loses (scale - 1) x dt more before LP2's own update; [LP1Test] RockClock=2 (1 = LP2's).
// Door: `mission rocks` (read: updates, extra ticks).
#include "../lpc.h"
#include "../door/json.h"
#include "mission.h"
#include <atomic>
#include <cmath>
#include <string>
#include <vector>

using door::Json;

namespace {

typedef unsigned char u8;
template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
template <class T> bool Wr(void* p, const T& v) {
    __try { *(T*)p = v; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

float g_scale = 2.f;
std::atomic<bool> g_lp1{false};
std::atomic<long> g_updates{0}, g_ticks{0};
bool g_hooked = false;

using Upd_t = void(__fastcall*)(u8* self, void* edx);
Upd_t g_orig = nullptr;
void __fastcall hkRockUpdate(u8* self, void* edx) {
    if (g_lp1.load() && g_scale != 1.f) {
        int state = 0;
        float t = 0.f, dt = 0.f;
        void* body = nullptr;
        // only a running rock with its body made (LP2 makes the body, then counts, in the same update)
        if (Rd(self + 0x208C, &state) && state != 0 && Rd(self + 0xB50, &body) && body && Rd(self + 0xB80, &t) &&
            Rd(self + 0x14, &dt) && std::isfinite(t) && t > 0.f && dt > 0.f && dt < 8.f) {
            Wr(self + 0xB80, t - dt * (g_scale - 1.f));
            g_ticks++;
        }
        g_updates++;
    }
    g_orig(self, edx);
}

void OnLoad(const char*) { g_lp1 = true; }
void OnUnload(const char*) { g_lp1 = false; }
const Lp1StageHook kHook = {"rock clock (Crumble2)", nullptr, OnLoad, nullptr, nullptr, OnUnload};

}  // namespace

void Lp1RocksInstall() {
    static bool done;
    if (done) return;
    done = true;
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    wchar_t b[32];
    GetPrivateProfileStringW(L"LP1Test", L"RockClock", L"2", b, 32, ini.c_str());
    g_scale = (float)_wtof(b);
    if (!(g_scale > 0.f) || g_scale > 8.f) g_scale = 1.f;
    if (g_scale != 1.f)
        g_hooked = HookCode((void*)0x00D562D0, (void*)hkRockUpdate, (void**)&g_orig, "uOm862e::vfunc_92 0x00D562D0 (LP1 rock clock, Crumble2)");
    Lp1MissionAddHook(&kHook);
    Log("lp1 rocks: uOm862e family timers x%.2f on LP1 stages ([LP1Test] RockClock) %s", g_scale,
        g_scale == 1.f ? "(off)" : g_hooked ? "hooked" : "NOT HOOKED");
}

Json Lp1RocksJson() {
    Json j = Json::Object();
    j["ok"] = true;
    j["scale"] = g_scale;
    j["hooked"] = g_hooked;
    j["lp1_stage"] = g_lp1.load();
    j["updates"] = (double)g_updates.load();
    j["extra_ticks"] = (double)g_ticks.load();
    return j;
}
