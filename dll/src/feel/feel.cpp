// Feel module: settings and install. LPC.ini keys are read with built-in defaults, so a missing key keeps the
// new (modern PC) behaviour; set a key to get the original game behaviour back.
#include "feel.h"
#include "rules.h"  // Stride2 2026-11-05
#include <cctype>
#include <cstdlib>
#include <cstring>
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
    s.vsStickLp1 = Flag(L"Feel", L"VsStickLp1", s.vsStickLp1);   // VsMove 2026-11-26
    s.aimScaleWithZoom = Flag(L"Mouse", L"AimScaleWithZoom", s.aimScaleWithZoom);
    s.yScale = Num(L"Mouse", L"VerticalScale", s.yScale);
    s.invertY = Flag(L"Mouse", L"InvertY", s.invertY);
    s.lockedReticle = _stricmp(Str(L"Feel", L"Reticle", L"Locked").c_str(), "Free") != 0;
    s.blurOff = !Flag(L"Feel", L"MotionBlur", !s.blurOff);
    s.quickTurnMK = Flag(L"Feel", L"QuickTurnMouseKeyboard", s.quickTurnMK);
    s.quickTurnPad = Flag(L"Feel", L"QuickTurnController", s.quickTurnPad);
    s.quickTurnTime = Num(L"Feel", L"QuickTurnTime", s.quickTurnTime);
    s.diagnostics = Flag(L"Feel", L"Diagnostics", s.diagnostics);
    s.vsTurnSound = Flag(L"Feel", L"VsTurnSound", s.vsTurnSound);  // Mods1 2026-12-24
    s.swapWhileMoving = Flag(L"Feel", L"SwapWhileMoving", s.swapWhileMoving);
    s.swapUpperBody = Flag(L"Feel", L"SwapUpperBody", s.swapUpperBody);
    s.swapUpperAnim = Flag(L"Feel", L"SwapUpperAnim", s.swapUpperAnim);
    s.swapUpperTeng = Flag(L"Feel", L"SwapUpperTeng", s.swapUpperTeng);
    s.swapInAir = Flag(L"Feel", L"SwapInAir", s.swapInAir);
    {  // Stride 2026-11-02: sprint (sprint.cpp); [Rules] Sprint=On/Off is a host rule (Modifiers screen)
        std::string r = Str(L"Rules", L"Sprint", L"On");
        s.sprint = !(_stricmp(r.c_str(), "Off") == 0 || r == "0");
        s.sprintKey = ParseKeyName(Str(L"Controls", L"SprintKey", L"LShift"), 0xA0);
        s.sprintPad = Flag(L"Controls", L"SprintPad", s.sprintPad);
        s.sprintSpeed = Num(L"Feel", L"SprintSpeed", s.sprintSpeed);
        if (!(s.sprintSpeed >= 0.5f && s.sprintSpeed <= 2.f)) s.sprintSpeed = 1.12f;
        s.crouchKey = ParseKeyName(Str(L"Controls", L"CrouchKey", L"C"), 'C');
        s.crouchToggle = Flag(L"Controls", L"CrouchToggle", s.crouchToggle);
        s.crouchRollDelay = Num(L"Controls", L"CrouchRollDelay", s.crouchRollDelay);  // Roll 2026-11-28
        if (!(s.crouchRollDelay >= 0.f && s.crouchRollDelay <= 2.f)) s.crouchRollDelay = 0.18f;
    }
    s.swapAfterRoll = Flag(L"Feel", L"SwapAfterRoll", s.swapAfterRoll);  // Roll 2026-11-28
    {  // Snap 2026-11-02: reload canceling / grapple mid-air (reloadcancel.cpp); [Rules] ActiveReload is a host rule
        s.reloadCancel = Flag(L"Feel", L"ReloadCancel", s.reloadCancel);
        s.reloadCancelPoint = Num(L"Feel", L"ReloadCancelPoint", s.reloadCancelPoint);
        if (s.reloadCancelPoint < 0.f || s.reloadCancelPoint > 1.f) s.reloadCancelPoint = 0.6f;
        s.reloadThroughJump = Flag(L"Feel", L"ReloadThroughJump", s.reloadThroughJump);
        s.grappleInAir = Flag(L"Feel", L"GrappleInAir", s.grappleInAir);
        std::string r = Str(L"Rules", L"ActiveReload", L"1");
        s.activeReload = !(_stricmp(r.c_str(), "Off") == 0 || r == "0");
    }
    {  // Stride2 2026-11-03: omni sprint, free camera, grapple range / chain (sprint.cpp, grapple.cpp)
        s.sprintOmni = Flag(L"Feel", L"SprintOmni", s.sprintOmni);
        s.cameraFree = Flag(L"Feel", L"CameraFree", s.cameraFree);
        s.grappleRange = Num(L"Feel", L"GrappleRange", s.grappleRange);
        if (!(s.grappleRange > 0.f && s.grappleRange <= 10000.f)) s.grappleRange = 1.75f;
        s.grappleChain = Flag(L"Feel", L"GrappleChain", s.grappleChain);
        s.sprintSwap = Flag(L"Feel", L"SprintSwap", s.sprintSwap);  // round 6
        s.grappleShoot = Flag(L"Feel", L"GrappleShoot", s.grappleShoot);
        ReadMovementRules(s, IniPath().c_str());  // Stride2 2026-11-05: [Rules] movement rules win (feelules.h)
    }
    {  // Visor 2026-11-05: first-person camera (firstperson.cpp)
        s.firstPerson = Flag(L"Feel", L"FirstPerson", s.firstPerson);
        s.fpKey = ParseKeyName(Str(L"Controls", L"FirstPersonKey", L"B"), 'B');
        s.fpFov = Num(L"Camera", L"FOVFirstPerson", s.fpFov);
        if (!(s.fpFov >= 0.f && s.fpFov <= 150.f)) s.fpFov = 0.f;
        s.fpCfgFov = Num(L"Camera", L"FOV", 0.f);
        s.fpUp = Num(L"Feel", L"FirstPersonUp", s.fpUp);
        s.fpForward = Num(L"Feel", L"FirstPersonForward", s.fpForward);
        s.fpBlend = Num(L"Feel", L"FirstPersonBlend", s.fpBlend);
        s.fpSmooth = Num(L"Feel", L"FirstPersonSmooth", s.fpSmooth);
        s.fpNear = Num(L"Feel", L"FirstPersonNear", s.fpNear);
        s.fpBody = Flag(L"Feel", L"FirstPersonBody", s.fpBody != 0) ? 1 : 0;
        s.fpHideBack = Flag(L"Feel", L"FirstPersonHideBack", s.fpHideBack != 0) ? 1 : 0;
        // Visor2 2026-11-06: steady eye, viewmodel offsets, Vital Suit FOV
        s.fpBob = Num(L"Feel", L"FirstPersonBob", s.fpBob);
        if (!(s.fpBob >= 0.f && s.fpBob <= 1.f)) s.fpBob = 0.15f;
        s.fpSteady = Num(L"Feel", L"FirstPersonSteady", s.fpSteady);
        if (!(s.fpSteady >= 0.f && s.fpSteady <= 2.f)) s.fpSteady = 0.18f;
        s.fpViewX = Num(L"Feel", L"FirstPersonViewX", s.fpViewX);
        s.fpViewY = Num(L"Feel", L"FirstPersonViewY", s.fpViewY);
        s.fpViewZ = Num(L"Feel", L"FirstPersonViewZ", s.fpViewZ);
        s.fovVS = Num(L"Camera", L"FOVVitalSuit", Num(L"Camera", L"FOVVehicle", s.fovVS));
        if (!(s.fovVS >= 0.f && s.fovVS <= 150.f)) s.fovVS = 0.f;
        s.fovSwitch = Num(L"Camera", L"FOVSwitchTime", s.fovSwitch);
        if (!(s.fovSwitch >= 0.f && s.fovSwitch <= 5.f)) s.fovSwitch = 0.3f;
        s.lp1CamStyle = Num(L"Camera", L"Lp1CameraStyle", 0.f) >= 0.5f ? 1 : 0;  // Optic 2026-11-08: LP1 camera on LP1 stages
    }
    {  // Post2 2026-11-06: data posts (datapost.cpp), personal settings
        s.dataPostHold = Flag(L"Feel", L"DataPostHold", s.dataPostHold);
        s.dataPostHoldRate = Num(L"Feel", L"DataPostHoldRate", s.dataPostHoldRate);
        if (!(s.dataPostHoldRate >= 1.f && s.dataPostHoldRate <= 15.f)) s.dataPostHoldRate = 10.f;
        s.dataPostStandFirm = Flag(L"Feel", L"DataPostStandFirm", s.dataPostStandFirm);
        s.holdToMash = Flag(L"Feel", L"HoldToMash", s.holdToMash);
    }
    if (s.sensFoot <= 0.f) s.sensFoot = 0.05f;
    if (s.sensAim <= 0.f) s.sensAim = s.sensFoot;
    if (s.sensVS <= 0.f) s.sensVS = s.sensFoot;
    if (s.quickTurnTime < 0.f || s.quickTurnTime > 5.f) s.quickTurnTime = 0.f;
    Log("feel: RawMouse=%d Sensitivity=%.4f Aim=%.4f VS=%.4f AimScaleWithZoom=%d VerticalScale=%.2f InvertY=%d | "
        "Reticle=%s MotionBlur=%d QuickTurn M/K=%d pad=%d time=%.3fs",
        s.rawMouse, s.sensFoot, s.sensAim, s.sensVS, s.aimScaleWithZoom, s.yScale, s.invertY,
        s.lockedReticle ? "Locked" : "Free", !s.blurOff, s.quickTurnMK, s.quickTurnPad, s.quickTurnTime);
}

// Stride 2026-11-02: key names for [Controls] keys (same forms as ui_emote.cpp's, plus the modifier keys)
int ParseKeyName(const std::string& s, int def) {
    if (s.empty()) return def;
    struct { const char* n; int vk; } names[] = {
        {"LShift", VK_LSHIFT}, {"RShift", VK_RSHIFT}, {"Shift", VK_SHIFT}, {"LCtrl", VK_LCONTROL},
        {"RCtrl", VK_RCONTROL}, {"Ctrl", VK_CONTROL}, {"LAlt", VK_LMENU}, {"RAlt", VK_RMENU}, {"Alt", VK_MENU},
        {"Space", VK_SPACE}, {"Tab", VK_TAB}, {"CapsLock", VK_CAPITAL}, {"Mouse3", VK_MBUTTON},
        {"Mouse4", VK_XBUTTON1}, {"XButton1", VK_XBUTTON1}, {"Mouse5", VK_XBUTTON2}, {"XButton2", VK_XBUTTON2},
        {"None", 0}, {"Off", 0}};
    for (auto& n : names)
        if (!_stricmp(s.c_str(), n.n)) return n.vk;
    if ((s[0] == 'F' || s[0] == 'f') && s.size() > 1 && isdigit((unsigned char)s[1])) {
        int n = atoi(s.c_str() + 1);
        if (n >= 1 && n <= 24) return VK_F1 + n - 1;
    }
    if (s.size() == 1 && isalnum((unsigned char)s[0])) return toupper((unsigned char)s[0]);
    char* e = nullptr;
    long v = strtol(s.c_str(), &e, 0);
    return (e && *e == 0 && v > 0 && v < 256) ? (int)v : def;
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
    int32_t raw = *(int32_t*)(m + 0x2C);
    // VsMove2 2026-11-26: dev door dev.mouseRaw = whole raw counts in this frame's sMouse lX (as DirectInput's read puts
    // them there, x the scale). A background copy's sMouse never reads DirectInput (sMouse::vfunc_06 0x00693320 skips
    // readDirectInput while the app isn't active), so the test counts go in here, where every camera update reads them.
    if (g_set.devMouseRaw != 0) { raw += (int32_t)(g_set.devMouseRaw * scale); g_set.mouseReads++; }
    *dx = (float)raw / scale;
    *dy = (float)*(int32_t*)(m + 0x30) / scale;
    if (g_set.devMouseDx != 0.f) { *dx += g_set.devMouseDx; g_set.devMouseDx = 0.f; }  // Stride: dev door dev.turn
    if (g_set.devMouseDy != 0.f) { *dy += g_set.devMouseDy; g_set.devMouseDy = 0.f; }  // Stride2: dev door dev.turnY
    return true;
}

}  // namespace feel

void FeelInstall() {
    feel::LoadSettings();
    feel::MouseInstall();
    feel::VsTurnInstall();  // Mods1 2026-12-24
    feel::QuickTurnInstall();
    feel::BlurInstall();
    feel::SwapMoveInstall();
    feel::SprintInstall();  // Stride 2026-11-02
    feel::FirstPersonInstall();  // Visor 2026-11-05
    feel::DataPostInstall();  // Post2 2026-11-06
    feel::HoldMashInstall();  // Mods1 2026-12-23
    feel::Lp1CameraInstall();  // Optic 2026-11-08
}
