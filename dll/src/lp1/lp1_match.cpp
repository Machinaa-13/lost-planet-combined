// LP1 placement rules LP2 doesn't apply, found by Mirror's LP1-vs-ours comparison (Match, 2026-11-07).
// Notes: notes\lp1-missions.md "Matching Mirror's diffs (Match)"; shared Match.md.
//
// 1. Difficulty sets (record userData[15]).
//    LP1 gives every ObjSet record a difficulty mask in userData[15] (LP1 record +0x7C; LP2 record +0xB0, the OSF's
//    mUserData[15]). LP1's spawn test FUN_009AB110 (called for every Hm / Vs / Ak / Om / Wp record by
//    cObjSetControl's spawners, e.g. 0x009ABB10): mask 0 = always; otherwise bit (1 << level) must be set, level =
//    cInfoGame +0x1F4 (DAT_00CD2EF4 + 500): 0 Easy, 1 Normal, 2 Hard, 3 Extreme (not applied on stage kind 0xE).
//    Proof of the order: s104's 13 uOm7003 barrels are 4 sets (masks 1 / 2 / 4 / 8, 3-4 each at different places);
//    Mirror's Normal run had exactly the 3 mask-2 ones. uOm7100 T-ENG posts use 7 (none on Extreme: LP1 uOm7100
//    vfunc_52 also removes them on 3). Masks in all LP1 ObjSets: Ak 8 x46, 0xC x32, 7, 3, 4; Om 1 / 2 / 4 / 8 / 7;
//    Vs 3 / 7 / 8 / 0xC (survey: work\scratch\match\ud15_survey.py).
//    LP2 reads userData[15] itself on data posts (uOm7100 'appear later'), so lp1_osf.py clears it and moves the mask
//    to the record's spare byte +0xB4 (zero in every LP2 set).
//    LP2's spawners don't know the field, so our build placed every difficulty's set at once: s104 +1 uAk00 (group 2),
//    +1 uAk09 (group 44), 2 extra uAk0E nests in group 5 (more uAk0B), 10 extra barrels; s111 group 6 4 uAk09 with the
//    boss (all masks 8 / 0xC).
//    Fix: hooks on LP2's per-kind spawners (cdecl, plain RET; dev\spawn.cpp): Hm 0x00F825C0, Vs 0x00F83DB0,
//    Ak 0x00F82730, Om 0x00F82970, Wp 0x00F82BD0. On an LP1 stage a record whose mask doesn't allow the level returns
//    0 unspawned, like LP1. Level = LP2's difficulty (sInfoManager +0x5E0: 3 Easy, 0 Normal, 1 Hard, 2 Extreme).
//    Co-op (V1 enemy scaling): enemies (Hm, Ak) use level + CoopTiersPerPlayer x (players - 1), capped at Extreme and
//    at CoopTiersMax extra tiers, so more players get LP1's harder sets (more Akrid); objects, pickups and VS keep the
//    host's level. Players = humans = sGameManager mPlayerNum (+0x254, AI partners included: offline 4) minus
//    sNetRuleMediator aiSlot (+0x72, offline 3). Group 127 (dev spawns, never-triggered records) is
//    never gated.
//    [LP1Test] DifficultySets=1 (0 = LP2's way: every set), CoopTiersPerPlayer=1, CoopTiersMax=2,
//    CoopPlayers=0 (test override of the player count; 0 = live).
#include "../lpc.h"
#include "mission.h"
#include "../dev/construct_profile.h"   // Forge9m 2026-12-22: CProfileSpawnRefuse
#include <cstdio>
#include <cstring>

bool Lp1BossStageUp();   // lp1_boss.cpp: an LP1 stage is up (aArea_1_08 + an LP1 table set)
bool Lp1ObjWakeOn();                       // lp1_objwake.cpp (Objects 2026-11-26): objects of a group made at its wake
bool Lp1ObjWakeDefer(int kind, void* rec);
bool Lp1Wp03IsLp1Gun();                    // lp1_wp03.cpp: false = LP1's energy gun is placed as LP2's plasma gun

namespace {

using u8 = uint8_t;
using Spawn5_t = int(__cdecl*)(u8* rec, void* a, void* b, int c, int d);

constexpr uintptr_t kInfoManager = 0x01852238;   // sInfoManager*; cInfoGame mDifficulty at +0x5E0
constexpr uintptr_t kGameManager = 0x018520C0;   // sGameManager*; mPlayerNum +0x254
constexpr int kRecMask = 0xB4;                   // LP2 OSF record spare byte: LP1's userData[15] (lp1_osf.py)
constexpr uintptr_t kNetRule = 0x01852850;       // sNetRuleMediator*; aiSlot +0x72
constexpr int kRecGroup = 0x04;

int g_gate = 1, g_tiersPerPlayer = 1, g_tiersMax = 2, g_playersOverride = 0;
Spawn5_t oSpawn[5];
volatile LONG g_refused[5], g_allowed[5];
const char* const kKind[5] = {"Hm", "Vs", "Ak", "Om", "Wp"};

template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// LP2 difficulty (3 Easy, 0 Normal, 1 Hard, 2 Extreme) -> LP1 level (0 Easy .. 3 Extreme); -1 unknown
int Lp1Level() {
    u8* info = nullptr;
    u8 d = 0;
    if (!Rd((void*)kInfoManager, &info) || !info || !Rd(info + 0x5E0, &d)) return -1;
    switch (d) { case 3: return 0; case 0: return 1; case 1: return 2; case 2: return 3; default: return -1; }
}

int Players() {
    if (g_playersOverride > 0) return g_playersOverride;
    u8* gm = nullptr;
    u8* rule = nullptr;
    u8 n = 1, ai = 0;
    if (!Rd((void*)kGameManager, &gm) || !gm || !Rd(gm + 0x254, &n)) return 1;
    if (Rd((void*)kNetRule, &rule) && rule) Rd(rule + 0x72, &ai);
    int h = (int)n - (int)ai;                // versus sets 16; LP1 stages are campaign
    return h < 1 ? 1 : (h > 16 ? 16 : h);
}

int LevelFor(int kind, int level) {
    if (kind != 0 && kind != 2) return level;     // enemies (Hm, Ak) scale with co-op; objects / pickups / VS don't
    int extra = g_tiersPerPlayer * (Players() - 1);
    if (extra > g_tiersMax) extra = g_tiersMax;
    if (extra < 0) extra = 0;
    int l = level + extra;
    return l > 3 ? 3 : l;
}

// true = LP1 would not place this record at this level
bool Refused(int kind, u8* rec) {
    if (g_gate <= 0 || !rec || !Lp1BossStageUp()) return false;
    u8 mask = 0;
    int group = 0;
    if (!Rd(rec + kRecMask, &mask) || !Rd(rec + kRecGroup, &group)) return false;
    if (!mask || group == 127 || mask > 0xF) return false;   // 0 = every level; > 0xF: not ours
    int level = Lp1Level();
    if (level < 0) return false;
    return !(mask & (1u << LevelFor(kind, level)));
}

// EnemyGuns 2026-12-24: LP1's plasma gun (uWp06 "Plasma-Gun") is LP2's uWp32 variant 2: energy class, no rounds, same table
// layout, and its shell row is even called WP06_BULLET. Ours placed uWp34 variant 0 until then, which is LP2's Shield (it
// unfolds and never shoots). lp1_osf.py places uWp32 variant 2 now; here the records that still name LP1's class get it,
// written into the area's own copy as LP2's spawner does with old model numbers: pickups (+0x18: enable, category, model,
// sub, variant) uWp06, and uWp03 while the energy gun is off; held guns (Hm arms +0x120 / 125 / 12A) uWp06.
int g_plasma = 1;   // [LP1Test] PlasmaGun
constexpr uintptr_t kVtWp32 = 0x01544458, kPlasmaRow = 0x01880668;
using WpType_t = unsigned(__fastcall*)(u8* w, void* edx, unsigned who);
WpType_t oWpType = nullptr;

// uWpCategory::vfunc_423_getWeaponType 0x00CC4D40 (ret 4): which variant a uWp30..34 is. In a player's hands LP2 asks the
// player's own loadout, not the gun, so a picked-up plasma gun turned into the rifle at the next set-up; a gun on the ground is shown as the version the
// local player carries (vfunc_428 0x00CC7E00 asks with his number, writes the variant byte), a rifle again. On an LP1 stage a
// uWp32 made as variant 2 stays one: the row LP2 gave it (+0x2180) is the mark (the constructor sets the rifle's row).
unsigned __fastcall hkWpType(u8* w, void* edx, unsigned who) {
    unsigned t = oWpType(w, edx, who);
    if (g_plasma <= 0 || !Lp1BossStageUp()) return t;
    uintptr_t vt = 0, row = 0;
    u8 own = 0;
    if (!Rd(w, &vt) || vt != kVtWp32 || !Rd(w + 0x1C, &own) || !Rd(w + 0x2180, &row)) return t;
    return own == 2 || row == kPlasmaRow ? 2 : t;
}

void PlasmaGun(int kind, u8* rec) {
    if (g_plasma <= 0 || !rec || !Lp1BossStageUp()) return;
    __try {
        if (kind == 4) {
            u8* u = rec + 0x18;
            if (u[1] == 4 && (u[2] == 0x06 || (u[2] == 0x03 && !Lp1Wp03IsLp1Gun()))) { u[2] = 0x32; u[3] = 0; u[4] = 2; }
        } else if (kind == 0) {
            for (int o = 0x120; o <= 0x12A; o += 5) {
                u8* u = rec + o;
                if (u[0] == 1 && u[1] == 4 && u[2] == 0x06) { u[2] = 0x32; u[3] = 0; u[4] = 2; }
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

template <int K> int __cdecl hkSpawn(u8* rec, void* a, void* b, int c, int d) {
    if (CProfileSpawnRefuse(K, rec)) return 0;   // Forge9m 2026-12-22: Construct EMPTY: the level's own enemies / pickups / VS
    if (Refused(K, rec)) { InterlockedIncrement(&g_refused[K]); return 0; }
    PlasmaGun(K, rec);
    if (Lp1ObjWakeDefer(K, rec)) return 0;   // made later, at its group's wake (lp1_objwake.cpp)
    InterlockedIncrement(&g_allowed[K]);
    return oSpawn[K](rec, a, b, c, d);
}

void OnLoad(const char* stage) {
    if (g_gate <= 0) return;
    // the area load created every group (asleep) before this: report what the gate kept out
    char b[256];
    int n = snprintf(b, sizeof b, "match: %s: LP1 difficulty sets: level %d (LP1 0 Easy .. 3 Extreme), players %d -> enemies level %d; refused so far",
                     stage, Lp1Level(), Players(), Lp1Level() < 0 ? -1 : LevelFor(2, Lp1Level()));
    for (int k = 0; k < 5 && n > 0 && n < (int)sizeof b; k++) n += snprintf(b + n, sizeof b - n, " %s %ld", kKind[k], g_refused[k]);
    Lp1MissionLog("%s", b);
}

const Lp1StageHook kHook = {"match: LP1 difficulty sets (userData[15])", nullptr, OnLoad, nullptr, nullptr, nullptr};

}  // namespace

// ui_hud.cpp: this gun is LP1's plasma gun on an LP1 stage (its name; LP2's notice calls it by your loadout's version)
bool Lp1PlasmaIs(const void* w) {
    uintptr_t vt = 0;
    u8 own = 0;
    return w && g_plasma > 0 && Lp1BossStageUp() && Rd((u8*)w, &vt) && vt == kVtWp32 && Rd((u8*)w + 0x1C, &own) && own == 2;
}

// lp1_objwake.cpp: LP2's own spawner for a record (kind 3 Om / 4 Wp), past our gates; 0 = not made / no hook
int Lp1MatchSpawnOriginal(int kind, void* rec, void** unit) {
    if (kind < 0 || kind > 4 || !oSpawn[kind]) return 0;
    return oSpawn[kind]((u8*)rec, unit, nullptr, -1, -1);
}

void Lp1MatchInstall() {
    static bool done;
    if (done) return;
    done = true;
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    g_gate = GetPrivateProfileIntW(L"LP1Test", L"DifficultySets", 1, ini.c_str());
    g_tiersPerPlayer = GetPrivateProfileIntW(L"LP1Test", L"CoopTiersPerPlayer", 1, ini.c_str());
    g_tiersMax = GetPrivateProfileIntW(L"LP1Test", L"CoopTiersMax", 2, ini.c_str());
    g_playersOverride = GetPrivateProfileIntW(L"LP1Test", L"CoopPlayers", 0, ini.c_str());
    g_plasma = GetPrivateProfileIntW(L"LP1Test", L"PlasmaGun", 1, ini.c_str());
    {   // lp1_objwake.cpp uses the same hooks; Forge9m 2026-12-22: and Construct's EMPTY profile, so always hooked (pass-through when all are off)
        static const uintptr_t kAddr[5] = {0x00F825C0, 0x00F83DB0, 0x00F82730, 0x00F82970, 0x00F82BD0};
        void* hk[5] = {(void*)hkSpawn<0>, (void*)hkSpawn<1>, (void*)hkSpawn<2>, (void*)hkSpawn<3>, (void*)hkSpawn<4>};
        for (int k = 0; k < 5; k++) {
            char what[96];
            snprintf(what, sizeof what, "cObjSetControl spawn%s 0x%08X (LP1 difficulty sets, Match)", kKind[k], (unsigned)kAddr[k]);
            HookCode((void*)kAddr[k], hk[k], (void**)&oSpawn[k], what);
        }
        if (g_gate > 0) Lp1MissionAddHook(&kHook);
    }
    HookCode((void*)0x00CC4D40, (void*)hkWpType, (void**)&oWpType, "uWpCategory::getWeaponType 0x00CC4D40 (LP1's plasma gun stays one in your hands)");
    Log("lp1 match: [LP1Test] DifficultySets=%d CoopTiersPerPlayer=%d CoopTiersMax=%d CoopPlayers=%d",
        g_gate, g_tiersPerPlayer, g_tiersMax, g_playersOverride);
}
