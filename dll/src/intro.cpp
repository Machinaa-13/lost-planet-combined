// Scene switches and intro skip.
// sPlanetArea::vfunc_09 (0x0083C6D0, __thiscall, arg = MtDTI* of the next scene) is the scene switch:
// aPowerOn, aTitle, aDemo and aReset all switch to aLogo (the logo/intro sequence) through it.
// Every switch is logged. LPC.ini [General] SkipIntros=1 sends the startup logo / caution scenes straight to
// aTitle, only until the title has been reached once (the title's own idle demo loop is left alone).
#include "lpc.h"

constexpr DWORD kDtiLogo = 0x01855110, kDtiCaution = 0x01854D90, kDtiTitle = 0x01855294;

using ChangeScene_t = void(__fastcall*)(void* self, void* edx, BYTE* dti);
static ChangeScene_t oChangeScene;
static bool g_skip, g_reachedTitle;

static const char* DtiName(BYTE* dti) {
    __try { return dti ? *(const char**)(dti + 4) : "(null)"; } __except (EXCEPTION_EXECUTE_HANDLER) { return "?"; }
}

static void __fastcall hkChangeScene(void* self, void* edx, BYTE* dti) {
    BYTE* next = dti;
    if (g_skip && !g_reachedTitle && ((DWORD)dti == kDtiLogo || (DWORD)dti == kDtiCaution)) {
        next = (BYTE*)kDtiTitle;
        Log("scene: %s requested, skipping intros -> aTitle", DtiName(dti));
    } else {
        Log("scene: %s", DtiName(dti));
    }
    if ((DWORD)next == kDtiTitle) g_reachedTitle = true;
    oChangeScene(self, edx, next);
}

void IntroInstall() {
    g_skip = GetPrivateProfileIntW(L"General", L"SkipIntros", 1, (g_gameDir + L"\\LPC.ini").c_str()) != 0;
    HookCode((void*)0x0083C6D0, (void*)hkChangeScene, (void**)&oChangeScene, "scene switch 0x0083C6D0");
    Log("intros: %s", g_skip ? "skipped (SkipIntros=1)" : "shown");
}
