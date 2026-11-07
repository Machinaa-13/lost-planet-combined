// Movement host rules (Stride2, 2026-11-05; Chris: "every movement feature switchable in Modifiers, all on").
// Read from LPC.ini [Rules] (the campaign lobby's MODIFIERS panel, ui_menu.cpp), with the older personal [Feel] key
// as the fallback when the rule isn't written yet, so existing LPC.ini files keep working. Included by feel.cpp (at
// start, host) and sprint.cpp (again whenever LPC.ini changes, live), so there is no host / module seam call.
// CameraFree stays a personal [Feel] setting (Settings > CAMERA > AUTO-CENTER): it only changes your own view, the
// way FOV and sensitivity do, so a host has no reason to set it for everyone.
#pragma once
#include "feel.h"
#include <cwchar>
#include <cstdlib>

namespace feel {

// "On"/"Off"/"1"/"0" in [Rules] key; absent -> [Feel] fallback key (if given) -> def
inline bool RuleOn(const wchar_t* ini, const wchar_t* key, const wchar_t* feelKey, bool def) {
    wchar_t w[32];
    GetPrivateProfileStringW(L"Rules", key, L"", w, 32, ini);
    if (!w[0] && feelKey) {
        GetPrivateProfileStringW(L"Feel", feelKey, L"", w, 32, ini);
        if (!w[0]) return def;
    } else if (!w[0]) {
        return def;
    }
    if (!_wcsicmp(w, L"Off") || !wcscmp(w, L"0") || !_wcsicmp(w, L"false")) return false;
    if (!_wcsicmp(w, L"On") || !wcscmp(w, L"1") || !_wcsicmp(w, L"true")) return true;
    return _wtof(w) != 0.0;
}
inline float RuleNum(const wchar_t* ini, const wchar_t* key, const wchar_t* feelKey, float def) {
    wchar_t w[32];
    GetPrivateProfileStringW(L"Rules", key, L"", w, 32, ini);
    if (!w[0] && feelKey) GetPrivateProfileStringW(L"Feel", feelKey, L"", w, 32, ini);
    if (!w[0]) return def;
    if (!_wcsicmp(w, L"Off")) return 0.f;
    return (float)_wtof(w);
}

inline void ReadMovementRules(Settings& s, const wchar_t* ini) {
    s.sprintOmni = RuleOn(ini, L"SprintOmni", L"SprintOmni", true);
    s.sprintSwap = RuleOn(ini, L"SprintSwap", L"SprintSwap", true);
    float st = RuleNum(ini, L"SprintTeng", nullptr, 0.f);   // free by default (Chris 11-06: revert the sprint cost)
    s.sprintTeng = st >= 0.f && st <= 1000.f ? st : 0.f;
    s.lp2Dash = RuleOn(ini, L"LP2Dash", nullptr, false);
    float gr = RuleNum(ini, L"GrappleRange", L"GrappleRange", 1.75f);
    s.grappleRange = gr > 0.f && gr <= 20000.f ? gr : 1.75f;
    s.grappleInAir = RuleOn(ini, L"GrappleInAir", L"GrappleInAir", true);
    s.grappleChain = RuleOn(ini, L"GrappleChain", L"GrappleChain", true);
    s.grappleAfterFlip = RuleOn(ini, L"GrappleAfterFlip", nullptr, true);
    s.doubleRoll = RuleOn(ini, L"DoubleRoll", nullptr, true);
    s.reloadCancel = RuleOn(ini, L"ReloadCancel", L"ReloadCancel", true);
    s.reloadThroughJump = RuleOn(ini, L"ReloadThroughJump", L"ReloadThroughJump", true);
    bool swm = RuleOn(ini, L"SwapWhileMoving", L"SwapWhileMoving", true);
    s.swapWhileMoving = swm;
    s.swapUpperBody = swm && RuleOn(ini, L"SwapWhileMoving", L"SwapUpperBody", true);
    s.grappleShoot = RuleOn(ini, L"GrappleShoot", L"GrappleShoot", false);
}

}  // namespace feel
