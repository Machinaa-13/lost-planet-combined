// Developer cheats (Chris's wishlist, job 08 E): god mode and infinite T-ENG for your own character.
// LPC.ini [Dev] God=0/1, InfiniteEnergy=0/1 set the start state (needs [Dev] Enabled=1); the F11 overlay and the
// door (CheatSet / CheatGet) switch them live. Offline / host only in spirit: in co-op this only touches your copy.
//
// Fields (uCharacterBase createProperty page "Life & Energy", work\structure\class_fields.csv):
//   mLifeMax +0x18D4 (f32); mLife is an accessor: getter 0x009B6F80 / setter 0x009B6FA0 (__thiscall, float, RET 4).
//     The value at +0x18D8 is stored XORed with a key at (*(BYTE**)0x01852850) + 0x1F58 (sNetRuleMediator), and the
//     setter then calls the character's vfunc +0x230(life), so we always go through the game's own getter / setter.
//   mEnergyMax +0x18E0, mEnergy +0x18E4 (plain f32): the thermal energy (T-ENG) gauge.
//   (mMutekiTimer +0xD04 = the game's invulnerability timer; not used: it may change how hits look.)
// God mode: the setter hook keeps your character's life from going down (a one-hit kill never lands), and the camera
// update tops up the followed unit to mLifeMax. "Your character" for the hook = the unit the camera follows, plus the
// last human you were on foot as, so the pilot is covered inside a Vital Suit too.
#include "lpc.h"
#include "cheats.h"
#include "photo.h"
#include "../ui/ui_ingame.h"  // Atrium 2026-11-02: StatsLifeChanged
#include "../ui/ui.h"  // Vista 2026-11-02: UiHudLifeChanged (HUD damage numbers)

namespace {

constexpr int kCamModel = 0x200;  // uCtrlCamera::mpModel
constexpr int kLifeMax = 0x18D4, kEnergyMax = 0x18E0, kEnergy = 0x18E4;

using GetLife_t = float(__thiscall*)(BYTE*);
using SetLife_t = void(__fastcall*)(BYTE*, void*, float);
const GetLife_t GetLife = (GetLife_t)0x009B6F80;
SetLife_t oSetLife;

volatile bool g_god, g_energy;
BYTE* g_cam;    // the unit the camera follows (last update)
BYTE* g_human;  // the last on-foot character (category byte +0x1F != 2)

bool Mine(BYTE* s) { return s && (s == g_cam || s == g_human); }

volatile bool g_dev;       // dev tools on (cheats usable); the hook may also be installed for the HUD alone
volatile bool g_statsLife; // Atrium 2026-11-02: [UI] NewPause: damage dealt per player (ui_stats.cpp)
volatile bool g_hudLife;   // Vista 2026-11-02: [UI] NewHud + DamageNumbers: tell the HUD about life changes

void __fastcall hkSetLife(BYTE* s, void* edx, float v) {
    float before = -1.f;
    if ((g_god && Mine(s)) || g_hudLife || g_statsLife) {
        __try {
            float cur = GetLife(s);
            before = cur;
            if (g_god && Mine(s) && v < cur) v = cur;
        } __except (EXCEPTION_EXECUTE_HANDLER) {}
    }
    oSetLife(s, edx, v);
    if (g_hudLife && before >= 0.f && v < before) UiHudLifeChanged(s, before, v);  // Vista: damage numbers
    if (g_statsLife && before >= 0.f && v < before) StatsLifeChanged(s, before, v);  // Atrium: damage per player
}

void Refill(BYTE* s) {
    if (!s) return;
    if (g_god) {
        float max = *(float*)(s + kLifeMax);
        if (max > 0.f && GetLife(s) < max) oSetLife(s, nullptr, max);
    }
    if (g_energy) {
        float max = *(float*)(s + kEnergyMax);
        if (max > 0.f && *(float*)(s + kEnergy) < max) *(float*)(s + kEnergy) = max;
    }
}

bool Flag(const wchar_t* key) {
    return GetPrivateProfileIntW(L"Dev", key, 0, (g_gameDir + L"\\LPC.ini").c_str()) != 0;
}

}  // namespace

void CheatsInstall() {
    // Vista 2026-11-02: the same setter hook also feeds the HUD's damage numbers ([UI] NewHud=1 DamageNumbers=1)
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    g_hudLife = GetPrivateProfileIntW(L"UI", L"NewHud", 1, ini.c_str()) != 0 &&
                GetPrivateProfileIntW(L"UI", L"DamageNumbers", 1, ini.c_str()) != 0;
    g_statsLife = GetPrivateProfileIntW(L"UI", L"NewPause", 0, ini.c_str()) != 0;  // Atrium 2026-11-02
    g_dev = DevEnabled();
    if (!g_dev && !g_hudLife && !g_statsLife) return;
    if (g_dev) {
        g_god = Flag(L"God");
        g_energy = Flag(L"InfiniteEnergy");
    }
    HookCode((void*)0x009B6FA0, (void*)hkSetLife, (void**)&oSetLife, "uCharacterBase set mLife 0x009B6FA0 (god mode, HUD damage numbers)");
    Log("cheats: god %d, infinite T-ENG %d, HUD damage numbers %d", g_god, g_energy, g_hudLife);
}

void CheatsFrame(void* ctrlCamera) {  // camera update (rebuild.cpp), main thread
    if (!oSetLife || !ctrlCamera || !g_dev) return;
    PhotoGameFrame();  // photo mode switches that must run on the game thread
    __try {
        BYTE* m = *(BYTE**)((BYTE*)ctrlCamera + kCamModel);
        // g_human is only compared in the setter hook, never written through: it may be gone after leaving a VS
        if (m != g_cam) { g_cam = m; if (!m) g_human = nullptr; else if (m[0x1F] != 2) g_human = m; }
        if (g_god || g_energy) Refill(g_cam);
    } __except (EXCEPTION_EXECUTE_HANDLER) { g_cam = g_human = nullptr; }
}

bool CheatSet(const char* name, bool on) {
    if (!oSetLife || !g_dev) return false;  // dev tools off
    if (!_stricmp(name, "god")) g_god = on;
    else if (!_stricmp(name, "energy") || !_stricmp(name, "infinite-energy")) g_energy = on;
    else return false;
    Log("cheats: %s %s", name, on ? "on" : "off");
    return true;
}

bool CheatGet(const char* name) {
    if (!_stricmp(name, "god")) return g_god;
    if (!_stricmp(name, "energy") || !_stricmp(name, "infinite-energy")) return g_energy;
    return false;
}

bool CheatsAvailable() { return oSetLife != nullptr && g_dev; }
