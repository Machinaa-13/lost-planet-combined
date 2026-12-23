// Scene switches and intro skip.
// sPlanetArea::vfunc_09 (0x0083C6D0, __thiscall, arg = MtDTI* of the next scene) is the scene switch; every
// switch is logged.
// The logos are the aLogo scene, a small state machine in aLogo::vfunc_07 (0x008ACFB0, per-frame update) on
// cArea::mRno (+0x04): steps 1-5 show the Capcom / MT Framework / Dolby / NVIDIA / Intel logos, step 6 does the
// real start-up work (Flash/menu setup, game manager state) and then switches to aTitle. Bypassing aLogo
// leaves the main menu black, so LPC.ini [General] SkipIntros=1 does what the game's own benchmark mode does:
// jump from the logo steps straight to step 6.
#include "lpc.h"
#include "dev/construct_profile.h"   // Forge9m 2026-12-22: CProfileGateScene

using ChangeScene_t = void(__fastcall*)(void* self, void* edx, BYTE* dti);
static ChangeScene_t oChangeScene;
using LogoUpdate_t = void(__fastcall*)(BYTE* self, void* edx);
static LogoUpdate_t oLogoUpdate;
static bool g_skip, g_logged;

static const char* DtiName(BYTE* dti) {
    __try { return dti ? *(const char**)(dti + 4) : "(null)"; } __except (EXCEPTION_EXECUTE_HANDLER) { return "?"; }
}

static char g_scene[64] = "(start-up)";
static char g_area[64] = "(start-up)";  // like g_scene, but an aEvent cutscene keeps the area it plays in
const char* CurrentScene() { return g_scene; }
const char* CurrentArea() { return g_area; }

static volatile long g_sceneSwitches;  // Tailor 2026-11-02: ui_loadout.cpp tells a reload from a pause
long SceneSwitchCount() { return g_sceneSwitches; }
static void __fastcall hkChangeScene(void* self, void* edx, BYTE* dti) {
    // Forge9m 2026-12-22: a Construct profile keeps you on the map: no results / game over (and no aEvent in EMPTY)
    if (CProfileGateScene(DtiName(dti), true)) return;
    g_sceneSwitches++;
    Log("scene: %s", DtiName(dti));
    if (const char* n = DtiName(dti)) {
        strncpy_s(g_scene, n, _TRUNCATE);
        if (strcmp(n, "aEvent") != 0) strncpy_s(g_area, n, _TRUNCATE);  // the area loads its schedulers during aEvent
    }
    oChangeScene(self, edx, dti);
}

static void __fastcall hkLogoUpdate(BYTE* self, void* edx) {
    BYTE& step = *(self + 0x04);  // cArea::mRno, low byte = state machine step
    if (g_skip && step >= 1 && step <= 5) {
        if (!g_logged) { Log("intros: logo step %u -> 6 (skip logos, keep start-up work)", step); g_logged = true; }
        step = 6;
    }
    oLogoUpdate(self, edx);
}

void IntroInstall() {
    g_skip = GetPrivateProfileIntW(L"General", L"SkipIntros", 1, (g_gameDir + L"\\LPC.ini").c_str()) != 0;
    HookCode((void*)0x0083C6D0, (void*)hkChangeScene, (void**)&oChangeScene, "scene switch 0x0083C6D0");
    HookCode((void*)0x008ACFB0, (void*)hkLogoUpdate, (void**)&oLogoUpdate, "aLogo update 0x008ACFB0");
    Log("intros: %s", g_skip ? "skipped (SkipIntros=1)" : "shown");
}
