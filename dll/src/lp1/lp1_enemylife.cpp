// LP1's enemy life per difficulty on LP1 stages (EnemyLife, 2026-12-23). Notes: notes\engine\ai-and-think.md
// "Difficulty: what LP1 changes per level", row "Enemy life".
//
// LP1 uCharacter::vfunc_05 0x00704890 (every character class's setup: Akrid, humans, VS via uVitalSuit::setupFromUserData,
// objects, shells) multiplies life and max life of a unit with control status 3 (+0xD86, the computer's side) by
// 0x009A32A0: Easy x0.7, Normal x1, Hard x1.15, Extreme x1.35 (once, at setup).
// LP2 does the same step in uCharacterBase::vfunc_05 0x009BDA50 -> 0x009B9360 (control status +0xCD0 == 3) with its own
// factors: cInfoGame::scaleEnemyLife 0x00F73950 (thiscall(this = cInfoGame part, float life, unit), RET 8) picks a
// factor by its difficulty (+0x200: 0 Normal, 1 Hard, 2 Extreme, 3 Easy), by boss flag / kill category (human, VS, Akrid)
// and the Akrid's 0x17F77 attribute; the factors are runtime data (0x01851xxx, filled at load).
// On LP1 stages this answers with LP2's NORMAL factor for the unit (asked with a cInfoGame copy whose difficulty byte
// is Normal) times LP1's factor for the level: Normal stays what lp1_tough.cpp was calibrated on, the other levels get
// LP1's ratios instead of LP2's. Once per unit, wherever it is made (spawns, continues: every unit setup asks it).
// lp1_tough.cpp's time-to-kill and co-op factors come on top of the max this gives, as before.
// [LP1Test] EnemyLifeLevel=1 (0 = LP2's factors).
#include "../lpc.h"
#include "mission.h"
#include "lp1_enemylife.h"
#include <cstdio>
#include <cmath>
#include <unordered_map>

bool Lp1BossStageUp();   // lp1_boss.cpp: an LP1 stage is up

namespace {

using u8 = uint8_t;
constexpr uintptr_t kInfoManager = 0x01852238;   // sInfoManager*; cInfoGame mDifficulty at +0x5E0
constexpr float kLp1[4] = {0.7f, 1.f, 1.15f, 1.35f};   // LP1 0x009A32A0, level 0 Easy .. 3 Extreme

int g_on = 1;
volatile LONG g_units;
volatile LONG g_late;   // lives set outside setup that took the factor through Lp1EnemyLifeTake
float g_last[3];   // last unit: life in, LP2's own answer, ours
SRWLOCK g_lock = SRWLOCK_INIT;
std::unordered_map<u8*, float> g_fresh;   // unit -> life max we answered, not yet taken by lp1_tough (Lp1EnemyLifeTake)

template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
// LP2 difficulty (3 Easy, 0 Normal, 1 Hard, 2 Extreme) -> LP1 level 0..3; -1 unknown
int Level() {
    u8* info = nullptr;
    u8 d = 0;
    if (!Rd((void*)kInfoManager, &info) || !info || !Rd(info + 0x5E0, &d)) return -1;
    switch (d) { case 3: return 0; case 0: return 1; case 1: return 2; case 2: return 3; default: return -1; }
}

using Scale_t = float(__fastcall*)(void* self, void* edx, float life, u8* unit);
Scale_t oScale;
float __fastcall hkScale(void* self, void* edx, float life, u8* unit) {
    float lp2 = oScale(self, edx, life, unit);
    int lv = Level();
    if (g_on <= 0 || !unit || lv < 0 || !Lp1BossStageUp()) return lp2;
    alignas(16) u8 normal[0x210] = {};   // the function reads only +0x200 of its cInfoGame part
    normal[0x200] = 0;                    // LP2 Normal
    float base = oScale(normal, nullptr, life, unit);
    float r = base * kLp1[lv];
    g_last[0] = life; g_last[1] = lp2; g_last[2] = r;
    InterlockedIncrement(&g_units);
    AcquireSRWLockExclusive(&g_lock);
    g_fresh[unit] = r;
    ReleaseSRWLockExclusive(&g_lock);
    return r;
}

void OnLoad(const char* stage) {
    int lv = Level();
    Lp1MissionLog("enemy life: %s: LP1 level %d: x%.2f of LP2's Normal life (so far %ld units)", stage, lv,
                  lv < 0 ? 1.f : kLp1[lv], g_units);
}
const Lp1StageHook kHook = {"enemy life: LP1 factor per level", nullptr, OnLoad, nullptr, nullptr, nullptr};

}  // namespace

int Lp1EnemyLifeOn() { return g_on; }
void Lp1EnemyLifeSetOn(int v) { g_on = v ? 1 : 0; Log("lp1 enemy life: %s (units made from now on)", g_on ? "LP1's factors" : "LP2's factors"); }
long Lp1EnemyLifeUnits() { return g_units + g_late; }
float Lp1EnemyLifeLast(int i) { return i >= 0 && i < 3 ? g_last[i] : 0.f; }
// lp1_tough asks with a unit's life max when it first sees the unit and when the max changed later. LP2's uAk0B sets
// its class life (24) itself, after setup and again at its group's wake, not through scaleEnemyLife (run2: Sepias 18 on
// every level). Answer 1 if the max is still what hkScale answered for this unit (already scaled: no stacking), else
// LP1's factor for the level, for enemies (control status +0xCD0 == 3, as LP1 0x00704890 asks +0xD86 == 3).
// Off (LP2's rule): 1, as LP2 does there.
float Lp1EnemyLifeTake(void* unit, float lifeMax) {
    float ours = -1.f;
    AcquireSRWLockExclusive(&g_lock);
    auto it = g_fresh.find((u8*)unit);
    if (it != g_fresh.end()) { ours = it->second; g_fresh.erase(it); }
    ReleaseSRWLockExclusive(&g_lock);
    int lv = Level();
    u8 ctl = 0;
    if (g_on <= 0 || lv < 0 || !Lp1BossStageUp() || !Rd((u8*)unit + 0xCD0, &ctl) || ctl != 3) return 1.f;
    if (ours >= 0.f && std::fabs(ours - lifeMax) < 0.01f) return 1.f;
    InterlockedIncrement(&g_late);
    return kLp1[lv];
}

void Lp1EnemyLifeInstall() {
    static bool done;
    if (done) return;
    done = true;
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    g_on = GetPrivateProfileIntW(L"LP1Test", L"EnemyLifeLevel", 1, ini.c_str());
    HookCode((void*)0x00F73950, (void*)hkScale, (void**)&oScale, "cInfoGame::scaleEnemyLife 0x00F73950 (LP1 enemy life per level, EnemyLife)");
    Lp1MissionAddHook(&kHook);
    Log("lp1 enemy life: [LP1Test] EnemyLifeLevel=%d", g_on);
}
