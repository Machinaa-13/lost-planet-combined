// Feel module: settings and install. LPC.ini keys are read with built-in defaults, so a missing key keeps the
// new (modern PC) behaviour; set a key to get the original game behaviour back.
#include "feel.h"
#include <cstdlib>
#include <string>

namespace feel {

#ifndef LPC_MODULE  // lpc_game.dll uses the host's copy (feel.h)
Settings g_set;
#endif

static std::wstring IniPath() { return g_gameDir + L"\\LPC.ini"; }

static std::string Str(const wchar_t* sec, const wchar_t* key, const wchar_t* def) {
    wchar_t w[128];
    GetPrivateProfileStringW(sec, key, def, w, 128, IniPath().c_str());
    char a[128];
    WideCharToMultiByte(CP_UTF8, 0, w, -1, a, sizeof(a), nullptr, nullptr);
    std::string s(a);
    size_t c = s.find(';');  // allow trailing comments
    if (c != std::string::npos) s.resize(c);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t')) s.pop_back();
    return s;
}
static float Num(const wchar_t* sec, const wchar_t* key, float def) {
    wchar_t d[32];
    swprintf_s(d, L"%g", def);
    std::string s = Str(sec, key, d);
    return s.empty() ? def : (float)atof(s.c_str());
}
static bool Flag(const wchar_t* sec, const wchar_t* key, bool def) { return Num(sec, key, def ? 1.f : 0.f) != 0.f; }

void LoadSettings() {
    Settings& s = g_set;
    s.rawMouse = Flag(L"Mouse", L"RawMouse", s.rawMouse);
    s.sensFoot = Num(L"Mouse", L"Sensitivity", s.sensFoot);
    s.sensAim = Num(L"Mouse", L"AimSensitivity", s.sensAim);
    s.sensVS = Num(L"Mouse", L"VSSensitivity", s.sensVS);
    s.aimScaleWithZoom = Flag(L"Mouse", L"AimScaleWithZoom", s.aimScaleWithZoom);
    s.yScale = Num(L"Mouse", L"VerticalScale", s.yScale);
    s.invertY = Flag(L"Mouse", L"InvertY", s.invertY);
    s.lockedReticle = _stricmp(Str(L"Feel", L"Reticle", L"Locked").c_str(), "Free") != 0;
    s.blurOff = !Flag(L"Feel", L"MotionBlur", !s.blurOff);
    s.quickTurnMK = Flag(L"Feel", L"QuickTurnMouseKeyboard", s.quickTurnMK);
    s.quickTurnPad = Flag(L"Feel", L"QuickTurnController", s.quickTurnPad);
    s.quickTurnTime = Num(L"Feel", L"QuickTurnTime", s.quickTurnTime);
    s.diagnostics = Flag(L"Feel", L"Diagnostics", s.diagnostics);
    s.swapWhileMoving = Flag(L"Feel", L"SwapWhileMoving", s.swapWhileMoving);
    s.swapUpperBody = Flag(L"Feel", L"SwapUpperBody", s.swapUpperBody);
    s.swapUpperAnim = Flag(L"Feel", L"SwapUpperAnim", s.swapUpperAnim);
    s.swapUpperTeng = Flag(L"Feel", L"SwapUpperTeng", s.swapUpperTeng);
    s.swapInAir = Flag(L"Feel", L"SwapInAir", s.swapInAir);
    if (s.sensFoot <= 0.f) s.sensFoot = 0.05f;
    if (s.sensAim <= 0.f) s.sensAim = s.sensFoot;
    if (s.sensVS <= 0.f) s.sensVS = s.sensFoot;
    if (s.quickTurnTime < 0.f || s.quickTurnTime > 5.f) s.quickTurnTime = 0.f;
    Log("feel: RawMouse=%d Sensitivity=%.4f Aim=%.4f VS=%.4f AimScaleWithZoom=%d VerticalScale=%.2f InvertY=%d | "
        "Reticle=%s MotionBlur=%d QuickTurn M/K=%d pad=%d time=%.3fs",
        s.rawMouse, s.sensFoot, s.sensAim, s.sensVS, s.aimScaleWithZoom, s.yScale, s.invertY,
        s.lockedReticle ? "Locked" : "Free", !s.blurOff, s.quickTurnMK, s.quickTurnPad, s.quickTurnTime);
}

double Now() {
    static LARGE_INTEGER f;
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return (double)c.QuadPart / (double)f.QuadPart;
}

bool MouseCounts(float* dx, float* dy) {
    uint8_t* m = PlanetMouse();
    if (!m) return false;
    float scale = *(float*)(m + 0x9C);
    if (!(scale > 0.f)) scale = 1.f;
    *dx = (float)*(int32_t*)(m + 0x2C) / scale;
    *dy = (float)*(int32_t*)(m + 0x30) / scale;
    return true;
}

}  // namespace feel

void FeelInstall() {
    feel::LoadSettings();
    feel::MouseInstall();
    feel::QuickTurnInstall();
    feel::BlurInstall();
    feel::SwapMoveInstall();
}
