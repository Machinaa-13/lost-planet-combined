// LP1's difficulty rules that LP2 dropped (Diff1, 2026-12-09; parity package P9, rows m01-EN01 / s104-FL10).
// Notes: notes\engine\ai-and-think.md "Difficulty: what LP1 changes per level (Diff1)".
//
// 1. Enemy senses scale with the level. LP1 cCharParam's sight / detection / hearing tests (LP1 0x0099F3C0 view,
//    0x0099F570 detection, 0x0099F640 hearing) pass the sensor's cone angle (+0x16C) through 0x009A3440 and its ranges
//    (+0x168 / +0x170 / +0x18C) through 0x009A34A0 when the sensor is an enemy (flag = unit +0xD86 == 3): Easy x0.8,
//    Normal x1, Hard x2, Extreme x2 (-1 = no range stays -1). On Extreme the three tests also answer "yes" outright
//    for an enemy sensor unless the last argument is set (view: arg 6, detection: arg 4, hearing: arg 5).
//    LP2 kept the same functions and arguments (cCharParam::inViewRange 0x00F5A420 RET 0x18, inDetectionRange
//    0x00F5A660 RET 0x18, hearing 0x00F5A780 RET 0x14, all thiscall) but its scalers 0x00F73F80 (angle, u16) and
//    0x00F74360 (range) just return the value (thiscall on cInfoGame, RET 8), and the Extreme answer is gone. So on
//    LP1 stages our Akrid saw and heard at Normal's reach on every level. Hooks put LP1's rule back on LP1 stages.
//    [LP1Test] DifficultySenses=1 (0 = LP2's: Normal reach everywhere).
// 3. Enemy shell aim scatter. LP1 uShellEffectAD (0x00919EB0, table 0x00CB9260) and uShellModelBB / B6 (0x00943E60,
//    table 0x00CB979C) move the aim point 300 cm in a random direction when (rand & 15) > table[level], tables
//    [4, 8, 12, 16] by LP1 level (Easy misses 11 in 16, Extreme never). LP2 kept both (uShellAD 0x00E3AE60 table
//    0x017E1368, uShellBB / B6 / D5 / DB via 0x00E3CFD0 table 0x017E1478, thiscall(shell, float* aim) RET 4) with the
//    same values, but indexes them by LP2's difficulty value (0 Normal, 1 Hard, 2 Extreme, 3 Easy): on LP1 stages Easy
//    got Extreme's aim (16, never misses) and Normal got Easy's (4). On LP1 stage load both tables become
//    [8, 12, 16, 4] (LP2 index order); any other stage gets LP2's own values back. [LP1Test] DifficultyAim=1.
#include "../lpc.h"
#include "mission.h"
#include "lp1_difficulty.h"
#include "../mods.h"   // Mods1 2026-12-23: ENEMY SENSES
#include <cstdio>

bool Lp1BossStageUp();   // lp1_boss.cpp: an LP1 stage is up

namespace {

using u8 = uint8_t;
constexpr uintptr_t kInfoManager = 0x01852238;   // sInfoManager*; cInfoGame mDifficulty at +0x5E0

int g_senses = 1;
int g_aim = 1;
volatile LONG g_aimCalls, g_aimMiss;   // LP2 scatter calls / shots moved off target, since the game started
constexpr uintptr_t kAimTables[2] = {0x017E1368, 0x017E1478};   // uShellAD, uShellBB/B6/D5/DB
DWORD g_aimOrig[2][4];
bool g_aimSaved, g_aimLp1;
volatile LONG g_scaled, g_angles, g_forced;
volatile LONG g_calls[3], g_enemy[3];   // view / detect / hear: calls, calls by an enemy sensor (flag 1)

template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// LP2 difficulty (3 Easy, 0 Normal, 1 Hard, 2 Extreme) -> LP1 level (0 Easy .. 3 Extreme); -1 unknown
int Level() {
    u8* info = nullptr;
    u8 d = 0;
    if (!Rd((void*)kInfoManager, &info) || !info || !Rd(info + 0x5E0, &d)) return -1;
    switch (d) { case 3: return 0; case 0: return 1; case 1: return 2; case 2: return 3; default: return -1; }
}
bool On() { return g_senses > 0 && Lp1BossStageUp(); }
float Factor(int level) { return level == 0 ? 0.8f : level >= 2 ? 2.f : 1.f; }   // LP1 0x009A3440 / 0x009A34A0

// thiscall (ECX = cInfoGame), 2 args, RET 8
using Range_t = int(__fastcall*)(void* self, void* edx, int v, int z);
using Angle_t = unsigned short(__fastcall*)(void* self, void* edx, unsigned v, int z);
Range_t oRange;
Angle_t oAngle;
int __fastcall hkRange(void* self, void* edx, int v, int z) {
    int r = oRange(self, edx, v, z);
    if (r == -1) return r;
    float mod = ModsSenseRange();   // Mods1 2026-12-23: ENEMY SENSES, both campaigns
    if (mod != 1.f) r = (int)((float)r * mod);
    if (!On()) return r;
    int lv = Level();
    if (lv < 0 || lv == 1) return r;
    InterlockedIncrement(&g_scaled);
    return (int)((float)r * Factor(lv));
}
unsigned short __fastcall hkAngle(void* self, void* edx, unsigned v, int z) {
    unsigned short r = oAngle(self, edx, v, z);
    float mod = ModsSenseAngle();   // Mods1 2026-12-23
    if (mod != 1.f && r != 0x1000) {   // exactly 0x1000 = sees all round (the callers compare for it): never scaled, never made
        int a = (int)((float)r * mod);
        if (a == 0x1000) a++;
        r = (unsigned short)(r <= 0x7FFF && a > 0x7FFF ? 0x7FFF : a > 0xFFFF ? 0xFFFF : a);
    }
    if (!On()) return r;
    int lv = Level();
    if (lv < 0 || lv == 1) return r;
    InterlockedIncrement(&g_angles);
    return (unsigned short)(int)((float)r * Factor(lv));   // LP1 truncates to int, the caller keeps 16 bits
}

// Extreme: an enemy sensor (flag 1) whose last argument is 0 senses you outright (LP1 0x0099F3C0 / F570 / F640)
using View_t = char(__fastcall*)(void* self, void* edx, void* p2, float* p3, float* p4, char flag, char p6, char p7);
using Detect_t = char(__fastcall*)(void* self, void* edx, float* p2, float* p3, char flag, char p5, float* p6, float p7);
using Hear_t = char(__fastcall*)(void* self, void* edx, float* p2, float* p3, unsigned char p4, char flag, char p6);
View_t oView;
Detect_t oDetect;
Hear_t oHear;
bool ExtremeYes(int k, char flag, char last) {
    InterlockedIncrement(&g_calls[k]);
    if (flag == 1) InterlockedIncrement(&g_enemy[k]);
    if (flag != 1 || last != 0 || !On() || Level() != 3) return false;
    InterlockedIncrement(&g_forced);
    return true;
}
char __fastcall hkView(void* self, void* edx, void* p2, float* p3, float* p4, char flag, char p6, char p7) {
    if (ExtremeYes(0, flag, p7)) return 1;
    return oView(self, edx, p2, p3, p4, flag, p6, p7);
}
char __fastcall hkDetect(void* self, void* edx, float* p2, float* p3, char flag, char p5, float* p6, float p7) {
    if (ExtremeYes(1, flag, p5)) return 1;
    return oDetect(self, edx, p2, p3, flag, p5, p6, p7);
}
char __fastcall hkHear(void* self, void* edx, float* p2, float* p3, unsigned char p4, char flag, char p6) {
    if (ExtremeYes(2, flag, p6)) return 1;
    return oHear(self, edx, p2, p3, p4, flag, p6);
}

// thiscall(shell, float* aim) RET 4: count calls and moved aims (the table read is LP2's own)
using Aim_t = void(__fastcall*)(void* self, void* edx, float* aim);
Aim_t oAim[2];
void AimCount(float* aim, const float (&before)[3]) {
    InterlockedIncrement(&g_aimCalls);
    float a[3];
    if (aim && Rd(aim, &a[0]) && Rd(aim + 1, &a[1]) && Rd(aim + 2, &a[2]) &&
        (a[0] != before[0] || a[1] != before[1] || a[2] != before[2])) InterlockedIncrement(&g_aimMiss);
}
template <int K> void __fastcall hkAim(void* self, void* edx, float* aim) {
    float b[3] = {};
    if (aim) { Rd(aim, &b[0]); Rd(aim + 1, &b[1]); Rd(aim + 2, &b[2]); }
    oAim[K](self, edx, aim);
    AimCount(aim, b);
}
bool WriteTables(bool lp1) {
    if (!g_aimSaved) return false;
    static const DWORD kLp1[4] = {8, 12, 16, 4};   // LP2 index 0 Normal, 1 Hard, 2 Extreme, 3 Easy -> LP1 [4, 8, 12, 16]
    for (int t = 0; t < 2; t++) {
        DWORD old = 0;
        void* a = (void*)kAimTables[t];
        if (!VirtualProtect(a, 16, PAGE_READWRITE, &old)) return false;
        memcpy(a, lp1 ? kLp1 : g_aimOrig[t], 16);
        VirtualProtect(a, 16, old, &old);
    }
    g_aimLp1 = lp1;
    return true;
}

void OnUnload(const char*) {
    if (g_aimLp1) WriteTables(false);
}

void OnLoad(const char* stage) {
    if (g_aim > 0 && WriteTables(true))
        Lp1MissionLog("difficulty: %s: enemy shell aim tables 0x017E1368 / 0x017E1478 = LP1's by level (8 12 16 4)", stage);
    if (g_senses <= 0) return;
    int lv = Level();
    Lp1MissionLog("difficulty: %s: LP1 level %d: enemy senses x%.1f%s (so far: %ld ranges / %ld angles scaled, %ld Extreme senses)",
                  stage, lv, lv < 0 ? 1.f : Factor(lv), lv == 3 ? ", Extreme: enemies sense you outright" : "",
                  g_scaled, g_angles, g_forced);
}
const Lp1StageHook kHook = {"difficulty: LP1 enemy senses / aim per level", nullptr, OnLoad, nullptr, nullptr, OnUnload};

}  // namespace

// 2. Green Eye part lives on Easy: LP1 uAk10::setup 0x0077D990 multiplies all 32 part lives (0x00701E20 get / 0x00701CD0
//    set) by 0.8 when the level is Easy. Ours keeps LP1's part lives in lp1_tough.cpp ([Parts], Tough4) and asks this.
//    The uAk10 timed burst (ctor +0x2BE8 = 150 / 120 / 100 / 80 frames by level, vfunc_53 0x0077EB10) only runs after
//    cThinkEmAk10 command 0x11, which only script 3 (Mission 6's s224 fight) says: nothing in Missions 0 / 1.
float Lp1DifficultyPartLifeScale() { return Level() == 0 ? 0.8f : 1.f; }

// 4. Enemy damage (Diff2 2026-12-10): LP1 damageCore 0x00716950 passes a hit whose attacker is a unit with control
//    status 3 (an enemy itself: a body hit, not a shell or a weapon) through 0x009A33C0 (thiscall on cInfoGame+0x1F0):
//    x0.8 Easy, x1 Normal, x1.2 Hard, x1.5 Extreme. Real LP1 (s104 mound uAk00 on you): Normal
//    500, Extreme 450 / 450 / 1050 (= LP1's 300 / 300 / 700 x 1.5).
//    Vs9 2026-12-22: LP2 kept the rule: 0x00F73F90 (thiscall on cInfoGame+0x3E0, RET 8; one caller, the damage core
//    0x009D4CA6), for Akrid x1 Easy / 1 Normal / 1.5 Hard / 2 Extreme. Diff2's own scale came on top of it (Hard x1.8, Extreme
//    x3 in life really lost). Now LP2's function gives LP1's factor on LP1 stages, on any target, and nothing is added.
//    [LP1Test] DifficultyDamage=1 (0 = Normal's damage on every level).
int g_damage = 1;
float Lp1DifficultyEnemyDamageScale() {
    if (g_damage <= 0) return 1.f;
    switch (Level()) { case 0: return 0.8f; case 2: return 1.2f; case 3: return 1.5f; default: return 1.f; }
}
long g_damageHits;
long Lp1DifficultyDamageHits() { return g_damageHits; }
using DmgScale_t = int(__fastcall*)(void* self, void* edx, int dmg, u8* attacker);
DmgScale_t oDmgScale;
int __fastcall hkDmgScale(void* self, void* edx, int dmg, u8* attacker) {   // Vs9: LP2's own level scale = LP1's
    if (g_damage <= 0 || !attacker || Level() < 0 || !Lp1BossStageUp()) return oDmgScale(self, edx, dmg, attacker);
    if (Lp1ToughWeaponHit()) return dmg;   // LP1 scales a unit's own hit only (LP2 also a held weapon's, by its holder)
    float f = Lp1DifficultyEnemyDamageScale();
    if (f != 1.f) g_damageHits++;
    return (int)(dmg * f + 0.001f);   // whole points, as both games
}

// door: lp1.diff* (fields.cpp)
bool Lp1DifficultyDoorGet(const char* what, double* v) {
    if (!strcmp(what, "level")) { *v = Level(); return true; }
    if (!strcmp(what, "senses")) { *v = g_senses; return true; }
    if (!strcmp(what, "factor")) { int l = Level(); *v = l < 0 ? 1.0 : Factor(l); return true; }
    if (!strcmp(what, "scaled")) { *v = (double)(g_scaled + g_angles); return true; }
    if (!strcmp(what, "forced")) { *v = (double)g_forced; return true; }
    if (!strcmp(what, "calls")) { *v = (double)(g_calls[0] + g_calls[1] + g_calls[2]); return true; }
    if (!strcmp(what, "enemyCalls")) { *v = (double)(g_enemy[0] + g_enemy[1] + g_enemy[2]); return true; }
    if (!strcmp(what, "aimCalls")) { *v = (double)g_aimCalls; return true; }
    if (!strcmp(what, "aimMiss")) { *v = (double)g_aimMiss; return true; }
    if (!strcmp(what, "aimLp1")) { *v = g_aimLp1 ? 1 : 0; return true; }
    if (!strcmp(what, "aimTable")) {   // the threshold for the current difficulty (uShellBB table)
        u8* info = nullptr; u8 d = 0; DWORD t = 0;
        if (!Rd((void*)kInfoManager, &info) || !info || !Rd(info + 0x5E0, &d) || d > 3 || !Rd((void*)(kAimTables[1] + 4 * d), &t)) return false;
        *v = t; return true;
    }
    return false;
}

void Lp1DifficultyInstall() {
    static bool done;
    if (done) return;
    done = true;
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    g_senses = GetPrivateProfileIntW(L"LP1Test", L"DifficultySenses", 1, ini.c_str());
    g_aim = GetPrivateProfileIntW(L"LP1Test", L"DifficultyAim", 1, ini.c_str());
    g_damage = GetPrivateProfileIntW(L"LP1Test", L"DifficultyDamage", 1, ini.c_str());
    if (g_aim > 0) {
        bool ok = true;
        for (int t = 0; t < 2; t++) {
            ok = ok && Rd((void*)kAimTables[t], &g_aimOrig[t][0]) && Rd((void*)(kAimTables[t] + 4), &g_aimOrig[t][1]) &&
                 Rd((void*)(kAimTables[t] + 8), &g_aimOrig[t][2]) && Rd((void*)(kAimTables[t] + 12), &g_aimOrig[t][3]);
            ok = ok && g_aimOrig[t][0] == 4 && g_aimOrig[t][1] == 8 && g_aimOrig[t][2] == 12 && g_aimOrig[t][3] == 16;
        }
        g_aimSaved = ok;
        if (!ok) Log("lp1 difficulty: aim tables not LP2's [4 8 12 16]: left alone");
        HookCode((void*)0x00E3AE60, (void*)&hkAim<0>, (void**)&oAim[0], "uShellAD aim scatter 0x00E3AE60 (count, Diff1)");
        HookCode((void*)0x00E3CFD0, (void*)&hkAim<1>, (void**)&oAim[1], "uShellBB/B6 aim scatter 0x00E3CFD0 (count, Diff1)");
    }
    if (g_senses > 0 || g_aim > 0) Lp1MissionAddHook(&kHook);
    if (g_damage > 0) HookCode((void*)0x00F73F90, (void*)hkDmgScale, (void**)&oDmgScale, "cInfoGame enemy damage scale 0x00F73F90 (LP1 difficulty, Vs9)");
    {   // Mods1 2026-12-23: these two always (ENEMY SENSES works on both campaigns; LP1's level factor asks On())
        HookCode((void*)0x00F74360, (void*)hkRange, (void**)&oRange, "cInfoGame sense range scale 0x00F74360 (LP1 difficulty, Diff1)");
        HookCode((void*)0x00F73F80, (void*)hkAngle, (void**)&oAngle, "cInfoGame sense angle scale 0x00F73F80 (LP1 difficulty, Diff1)");
    }
    if (g_senses > 0) {
        HookCode((void*)0x00F5A420, (void*)hkView, (void**)&oView, "cCharParam::inViewRange 0x00F5A420 (LP1 Extreme, Diff1)");
        HookCode((void*)0x00F5A660, (void*)hkDetect, (void**)&oDetect, "cCharParam::inDetectionRange 0x00F5A660 (LP1 Extreme, Diff1)");
        HookCode((void*)0x00F5A780, (void*)hkHear, (void**)&oHear, "cCharParam hearing 0x00F5A780 (LP1 Extreme, Diff1)");
    }
    Log("lp1 difficulty: [LP1Test] DifficultySenses=%d DifficultyAim=%d DifficultyDamage=%d", g_senses, g_aim, g_damage);
}
