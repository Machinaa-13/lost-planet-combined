// LP1 cartridge cases (uOm8201) from hand weapons on LP1 stages (Gloss, 2026-11-24; parity s223-OB09 / s104-OB02).
// Notes: notes\lp1-missions.md "Mirror floors and cartridge cases (Gloss)", notes\engine\weapons.md "Cartridge cases".
//
// What LP1 does (LostPlanetDX10.exe): uOm8201 (uOm82XX, explicit type 0x06820100, 17 kinds by +0x17D0) is a spent
// cartridge case: thrown from the weapon's ejection joint, it spins, bounces up to 6 times on a virtual floor (or the
// real one), and is removed (per-kind table 0x00CB2E40: offset, velocity, bounces, life 200, resist, gravity, spin).
// Spawned by `spawnCartridge` 0x0087B120 (cdecl (kind, joint matrix, mode, param)): a uOm8201 from the set record
// 0x00CB3280 through createFromSetRecord 0x009ABCB0. The weapons: each shot arms uWeapon::vfunc_362 (mCartridgeNum
// +0x194D = 1, interval 1 frame), the weapon update 0x00847E70 counts it down and calls vfunc_349 = eject:
// uWp01 machine gun kind 0, uWp02 rifle kind 0, uWp05 shotgun kind 16 (0x10), VS guns uWp41 / 44 / 45 / 50 kinds 1-12
// (several per shot). The s223 tour (Parity run1): 261 cases from the squad's machine guns, one per shot (0.11 s apart),
// falling 1.5 m to the floor and gone ~0.5 s later.
//
// LP2 kept all of it: uOm8201 (same class and the same 17-kind table at 0x017D4540, byte-identical), spawnCartridge
// 0x00D0C870 (cdecl (weapon, kind, matrix, mode, float), callers clean 0x14; set record 0x017D4B80), mCartridgeNum
// +0x2138 and the eject slot 358 (LP1 349). But LP2's own hand weapons (uWp30..34, uWpCategory) eject through
// uWpCategory::vfunc_358 0x00CC5000 (plain RET; switch on weapon +0x1C to slots 510..516), which spawn LP2's own case
// *effects* (uWp30: effect 0x96 / 0x72), never a uOm8201; LP2 ships an empty uOm8201.arc.
//
// Ours: on LP1 stages, uWpCategory::vfunc_358 for uWp30 (LP1's uWp01 machine gun), uWp32 (uWp02 rifle) and uWp31
// (uWp05 shotgun) does LP1's eject instead, from the joint uWeapon::shared_c9c5e0 uses (index byte at *(+0x258),
// joint array +0x254, 0x90 each, matrix +0x50). Other weapons and LP2 stages: LP2's own eject.
// The case's look: LP1's models (lp1_casing.py -> lpc\model\om\om8201 / om8206 / om8202, lpc\model\sh\sh17). NOT
// through uOm8201's own class resources: redirecting model\om\om8201\om8201 lets its loader 0x00D0B7F0 succeed at
// the area load, and LP2z then crashed 0.3 s later every time (aAreaEpisodeBase::loadArea -> g_sPlanetFlash vfunc 12
// on a bad pointer; never seen with the class left without models). So spawnCartridge is done here (the same steps
// as 0x00D0C870: set record 0x017D4B80 -> cObjSetControl::spawnOm 0x00F82970, kind +0x2060, setup 0x00D0B990
// (thiscall(matrix), RET 4), +0xD7C |= 0x40000000, mode +0x2062, param +0x2070) and the new unit gets LP1's model
// with uPlanetModel::vfunc_17 (+0x44), loaded once (textures first, getResource flag 1) like lp1_squadlook.cpp.
// [LP1Test] Lp1Casings=1 (0 = LP2's case effects). LPC.log: the first case and every 100th.
#include "../lpc.h"
#include "mission.h"
#include "../lp2_locks.h"   // Hang 2026-11-25: Lp2LockSnap / Lp2LockFault
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

bool Lp1TablesLoaded();   // lp1_redirect.cpp

namespace {

typedef unsigned char u8;
using Eject_t = void(__fastcall*)(u8* weapon);
using SpawnOm_t = char(__cdecl*)(void* rec, void** unit, int a3, int a4, int a5);
using Setup_t = void(__fastcall*)(void* unit, void* edx, void* matrix);
using GetRes_t = void*(__fastcall*)(void* self, void* edx, void* dti, const char* path, uint32_t flags);
using SetModel_t = void(__fastcall*)(void* self, void* edx, void* model);

Eject_t oEject = nullptr;
constexpr uintptr_t kVtWp30 = 0x01543140, kVtWp31 = 0x01543AC8, kVtWp32 = 0x01544458;
constexpr uintptr_t kSetRecord = 0x017D4B80, kSpawnOm = 0x00F82970, kSetup = 0x00D0B990, kConfig = 0x018529E4;
int g_on = 1;
volatile long g_spawned = 0, g_failed = 0, g_lp2 = 0, g_nomodel = 0;

// LP2 uOm8201's model per kind (loadResources 0x00D0B7F0 / vfunc_41 0x00D0B870)
const char* const kModels[4] = {"lpc\\model\\om\\om8201\\om8201", "lpc\\model\\om\\om8206\\om8206",
                                "lpc\\model\\om\\om8202\\om8202", "lpc\\model\\sh\\sh17\\sh17"};
void* g_model[4] = {};
// Squad7 team/locks 2026-12-24: hkEject runs on LP2's move workers (5 threads seen), not the game thread: 0 not tried,
// 1 loading (one thread loads, no lock held while it calls getResource), 2 done. The mission frame loads them at the
// stage load (game thread), so a first burst no longer drops cases while the first shot's thread loads.
volatile LONG g_modelState[4] = {};
int ModelGroup(int kind) {
    switch (kind) {
    case 4: case 5: case 6: case 16: return 1;
    case 8: case 9: case 10: case 11: case 12: return 2;
    case 14: case 15: return 3;
    default: return 0;
    }
}

template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

void* SafeRes(void* dti, const char* path) {
    Lp2LockSnap lp2snap75;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try {
        void* sr = *(void**)0x018D0CCC;
        return sr ? ((GetRes_t)0x0049FE10)(sr, nullptr, dti, path, 1) : nullptr;
    } __except (Lp2LockFault(GetExceptionCode(), lp2snap75, "lp1_casings.cpp:75")) { return nullptr; }
}
std::vector<std::string> ModelTextures(const char* model) {   // the .mod's texture list (header +0x1C count, +0x2C offset)
    std::vector<std::string> out;
    std::wstring file = g_gameDir + L"\\nativePC\\" + std::wstring(model, model + strlen(model)) + L".mod";
    FILE* f = _wfopen(file.c_str(), L"rb");
    if (!f) return out;
    unsigned char h[0x80] = {};
    if (fread(h, 1, sizeof(h), f) == sizeof(h) && !memcmp(h, "MOD", 3)) {
        unsigned n = *(unsigned*)(h + 0x1C), off = *(unsigned*)(h + 0x2C);
        if (n < 64 && !fseek(f, (long)off, SEEK_SET))
            for (unsigned i = 0; i < n; i++) { char b[65] = {}; if (fread(b, 1, 64, f) != 64) break; out.push_back(b); }
    }
    fclose(f);
    return out;
}
void* Model(int g) {   // any thread; loaded once per session (we keep the reference)
    if (g_modelState[g] == 2) return g_model[g];
    if (InterlockedCompareExchange(&g_modelState[g], 1, 0) == 0) {
        struct Done { int g; ~Done() { MemoryBarrier(); g_modelState[g] = 2; } } done{g};
        // No .mod on disk (lp1_casing.py not run into this copy): don't even ask getResource for it.
        std::wstring file = g_gameDir + L"\\nativePC\\" + std::wstring(kModels[g], kModels[g] + strlen(kModels[g])) + L".mod";
        if (GetFileAttributesW(file.c_str()) == INVALID_FILE_ATTRIBUTES) {
            Log("lp1 casings: model %s MISSING (run lp1_casing.py); cases of this kind are skipped", kModels[g]);
            return nullptr;
        }
        for (const std::string& t : ModelTextures(kModels[g])) SafeRes((void*)0x018E16B0, t.c_str());   // rTexture
        g_model[g] = SafeRes((void*)0x018E16D0, kModels[g]);                                            // rModel
        Log("lp1 casings: model %s %s", kModels[g], g_model[g] ? "loaded" : "MISSING (run lp1_casing.py)");
        return g_model[g];
    }
    return g_modelState[g] == 2 ? g_model[g] : nullptr;   // another thread is loading it right now
}
void OnLoad(const char*) {   // game thread (mission frame): load the case models before the first shot asks
    if (g_on && Lp1TablesLoaded())
        for (int g = 0; g < 4; g++) Model(g);
}
const Lp1StageHook kHook = {"casings: case models", nullptr, OnLoad, nullptr, nullptr, nullptr};

// LP1 kind for an LP2 hand weapon (LP2 vtable), -1 = not an LP1 case ejector
int Lp1Kind(u8* w) {
    uintptr_t vt = 0;
    if (!Rd(w, &vt)) return -1;
    if (vt == kVtWp30 || vt == kVtWp32) return 0;     // machine gun (LP1 uWp01) / rifle (uWp02)
    if (vt == kVtWp31) return 0x10;                   // shotgun (LP1 uWp05)
    return -1;
}

void* EjectMatrix(u8* w) {
    u8* idxp = nullptr; u8 idx = 0xFF; u8* joints = nullptr;
    if (!Rd(w + 0x258, &idxp) || !idxp || !Rd(idxp, &idx) || idx == 0xFF) return nullptr;
    if (!Rd(w + 0x254, &joints) || !joints) return nullptr;
    return joints + idx * 0x90 + 0x50;
}

// 0x00D0C870's steps, returning the unit (0x00D0C870 itself returns only a bool)
u8* SpawnCase(u8* w, int kind, void* m) {
    Lp2LockSnap lp2snap122;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try {
        u8* cfg = *(u8**)kConfig;
        int net = cfg ? *(int*)(cfg + 0x30) : 0;
        if (net == 4) return nullptr;
        if (w && net != 1 && *(u8*)(w + 0xCD0) != 1) return nullptr;
        unsigned rec[0x48];
        memcpy(rec, (const void*)kSetRecord, sizeof(rec));
        void* unit = nullptr;
        if (((SpawnOm_t)kSpawnOm)(rec, &unit, 0, -1, -1) != 1 || !unit) return nullptr;
        u8* u = (u8*)unit;
        u[0x2060] = (u8)kind;
        ((Setup_t)kSetup)(u, nullptr, m);
        *(unsigned*)(u + 0xD7C) |= 0x40000000;
        u[0x2062] = 0;
        *(float*)(u + 0x2070) = 0.0f;
        if (net > 1) *(unsigned*)(u + 0xCD8) &= 0xFFFFFEF3;
        return u;
    } __except (Lp2LockFault(GetExceptionCode(), lp2snap122, "lp1_casings.cpp:122")) { return nullptr; }
}
bool SetModel(void* unit, void* model) {
    Lp2LockSnap lp2snap142;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try { ((SetModel_t)(*(void***)unit)[0x44 / 4])(unit, nullptr, model); return true; } __except (Lp2LockFault(GetExceptionCode(), lp2snap142, "lp1_casings.cpp:142")) { return false; }
}

void __fastcall hkEject(u8* w) {
    if (g_on && Lp1TablesLoaded()) {
        int kind = Lp1Kind(w);
        if (kind >= 0) {
            // Fail-safe (Tough2): a uOm8201 without a model crashes the game shortly after it spawns (LP2 ships an
            // empty uOm8201.arc), so the model comes first and a missing model skips the case.
            void* mdl = Model(ModelGroup(kind));
            if (!mdl) {
                long k = InterlockedIncrement(&g_nomodel);
                if (k == 1 || k % 100 == 0) Log("lp1 casings: kind %d skipped (no model), %ld so far", kind, k);
                return;
            }
            void* m = EjectMatrix(w);
            u8* u = m ? SpawnCase(w, kind, m) : nullptr;
            long n;
            if (u) {
                n = InterlockedIncrement(&g_spawned);
                if (!SetModel(u, mdl)) InterlockedIncrement(&g_nomodel);
            } else {
                n = InterlockedIncrement(&g_failed);
            }
            if (n == 1 || n % 100 == 0)
                Log("lp1 casings: kind %d from %p: spawned %ld failed %ld without model %ld (LP2 ejects %ld)", kind, w,
                    g_spawned, g_failed, g_nomodel, g_lp2);
            return;                                   // LP1 has no case effect on top
        }
    }
    InterlockedIncrement(&g_lp2);
    oEject(w);
}

}  // namespace

// Turbo3 2026-12-23: cases made since the start (door `mission tough throw`: cases_made). The door's unit_spawned events
// miss some: a case is freed and the next one gets its address before the door's next scan (91 of 100 seen)
long Lp1CasingsMade() { return g_spawned; }

void Lp1CasingsInstall() {
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    g_on = GetPrivateProfileIntW(L"LP1Test", L"Lp1Casings", 1, ini.c_str());
    if (g_on) HookCode((void*)0x00CC5000, (void*)hkEject, (void**)&oEject,
                       "uWpCategory::vfunc_358 0x00CC5000 (LP1 cartridge cases uOm8201)");
    if (g_on) Lp1MissionAddHook(&kHook);   // team/locks
    Log("lp1 casings: [LP1Test] Lp1Casings=%d", g_on);
}
