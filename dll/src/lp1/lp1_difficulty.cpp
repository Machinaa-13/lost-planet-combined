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
#include "../lpc.h"
#include "mission.h"
#include "lp1_difficulty.h"
#include <cstdio>

bool Lp1BossStageUp();   // lp1_boss.cpp: an LP1 stage is up

namespace {

using u8 = uint8_t;
constexpr uintptr_t kInfoManager = 0x01852238;   // sInfoManager*; cInfoGame mDifficulty at +0x5E0

int g_senses = 1;
volatile LONG g_scaled, g_angles, g_forced;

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
    if (!On() || r == -1) return r;
    int lv = Level();
    if (lv < 0 || lv == 1) return r;
    InterlockedIncrement(&g_scaled);
    return (int)((float)r * Factor(lv));
}
unsigned short __fastcall hkAngle(void* self, void* edx, unsigned v, int z) {
    unsigned short r = oAngle(self, edx, v, z);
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
bool ExtremeYes(char flag, char last) {
    if (flag != 1 || last != 0 || !On() || Level() != 3) return false;
    InterlockedIncrement(&g_forced);
    return true;
}
char __fastcall hkView(void* self, void* edx, void* p2, float* p3, float* p4, char flag, char p6, char p7) {
    if (ExtremeYes(flag, p7)) return 1;
    return oView(self, edx, p2, p3, p4, flag, p6, p7);
}
char __fastcall hkDetect(void* self, void* edx, float* p2, float* p3, char flag, char p5, float* p6, float p7) {
    if (ExtremeYes(flag, p5)) return 1;
    return oDetect(self, edx, p2, p3, flag, p5, p6, p7);
}
char __fastcall hkHear(void* self, void* edx, float* p2, float* p3, unsigned char p4, char flag, char p6) {
    if (ExtremeYes(flag, p6)) return 1;
    return oHear(self, edx, p2, p3, p4, flag, p6);
}

void OnLoad(const char* stage) {
    if (g_senses <= 0) return;
    int lv = Level();
    Lp1MissionLog("difficulty: %s: LP1 level %d: enemy senses x%.1f%s (so far: %ld ranges / %ld angles scaled, %ld Extreme senses)",
                  stage, lv, lv < 0 ? 1.f : Factor(lv), lv == 3 ? ", Extreme: enemies sense you outright" : "",
                  g_scaled, g_angles, g_forced);
}
const Lp1StageHook kHook = {"difficulty: LP1 enemy senses per level", nullptr, OnLoad, nullptr, nullptr, nullptr};

}  // namespace

// door: lp1.diff* (fields.cpp)
bool Lp1DifficultyDoorGet(const char* what, double* v) {
    if (!strcmp(what, "level")) { *v = Level(); return true; }
    if (!strcmp(what, "senses")) { *v = g_senses; return true; }
    if (!strcmp(what, "factor")) { int l = Level(); *v = l < 0 ? 1.0 : Factor(l); return true; }
    if (!strcmp(what, "scaled")) { *v = (double)(g_scaled + g_angles); return true; }
    if (!strcmp(what, "forced")) { *v = (double)g_forced; return true; }
    return false;
}

void Lp1DifficultyInstall() {
    static bool done;
    if (done) return;
    done = true;
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    g_senses = GetPrivateProfileIntW(L"LP1Test", L"DifficultySenses", 1, ini.c_str());
    if (g_senses > 0) {
        HookCode((void*)0x00F74360, (void*)hkRange, (void**)&oRange, "cInfoGame sense range scale 0x00F74360 (LP1 difficulty, Diff1)");
        HookCode((void*)0x00F73F80, (void*)hkAngle, (void**)&oAngle, "cInfoGame sense angle scale 0x00F73F80 (LP1 difficulty, Diff1)");
        HookCode((void*)0x00F5A420, (void*)hkView, (void**)&oView, "cCharParam::inViewRange 0x00F5A420 (LP1 Extreme, Diff1)");
        HookCode((void*)0x00F5A660, (void*)hkDetect, (void**)&oDetect, "cCharParam::inDetectionRange 0x00F5A660 (LP1 Extreme, Diff1)");
        HookCode((void*)0x00F5A780, (void*)hkHear, (void**)&oHear, "cCharParam hearing 0x00F5A780 (LP1 Extreme, Diff1)");
        Lp1MissionAddHook(&kHook);
    }
    Log("lp1 difficulty: [LP1Test] DifficultySenses=%d", g_senses);
}
