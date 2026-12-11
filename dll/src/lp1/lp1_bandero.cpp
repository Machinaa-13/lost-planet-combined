// Bandero's pistol: LP1's demo-only wp0b made a real weapon (Bandero, 2026-12-10; Chris's request).
// Notes: notes\engine\weapons.md "Bandero's pistol (uWp0C variant 0x0B)". Data: lp1-port\lp1_bandero.py.
//
// LP1 has the pistol only in cut-scenes (Bandero's `wp0b_HandGun` in d60x01 ...; no class, no sound). LP2's handgun
// uWp0C (0x040C0000, resident: aPowerOn) is the same body family (LP1 wp09 = LP2 wp0c frame), so Bandero's pistol is
// LP2's uWp0C with the unit-type variant byte (+0x1C, the low byte createUnitById 0x009AB870 stores and uWp0C never
// reads) = 0x0B. LP2's own uWp0C code runs it: hold / aim / reload motions, the shot, the HUD. What we change, only on
// units with variant 0x0B (LP2's handgun is untouched):
// - parameters: uWeapon +0x2180 = 3 rows x 0x54 (player / online-or-LP1 / enemy; uWp0C's are 0x018799E0, set by
//   vfunc_404), +0x2184 = the row in use (vfunc_339 / vfunc_403 pick it from +0x2180). Ours: a copy of LP2's rows with
//   Bandero's numbers (BuildRows) in +0x2180, then vfunc_403(1) refills the magazine / rounds from them.
// - damage: the shot is a uShell00 row 0x27 / 0x28 / 0x29 (WP0C_HM_BULLET / _BT / _EM; uWp0C::vfunc_356 0x00C91F20
//   -> 0x00DEED20 -> uShell00::vfunc_99 0x00DEE220, which points shell +0xD54 at 0x018946E8 + row x 0x58 and hands it
//   to the hit setup 0x00F9ED70). While a Bandero shot is made, rows 0x27..0x29 hold Bandero's numbers (one shot at a
//   time, restored at once), and the shell keeps pointing at our own copy (+0xD54) for its hits.
// - look: the model lpc\wp\wp0b\wp0b (LP1's wp0b on wp0c's 5 joints) through setModel (vtable +0x44, mpModel +0xE0).
// - sound: the shot SE (0x00834940 (bank, request 1 own / 0x15 + 0x16 others, unit, pos, 0)) comes from our bank
//   lpc\voice\sound\WP_0B_SUPP (LP2's handgun waves made into a suppressed shot); every other SE stays LP2's.
// - name: "Bandero's Pistol" (HUD, loadout, Construct); arsenal: an LP1 weapon (host rule ARSENAL "LP2 only" = never
//   given). Not placed anywhere in LP1's campaign (M0/M1 parity): only the loadout, Construct's library and door give.
// Switch: [LP1Test] Bandero=1 (default). Door: lp1.bandero* fields.
#include "../lpc.h"
#include "mission.h"
#include "lp1_bandero.h"
#include "lp1_teng.h"   // HostRule (ARSENAL)
#include "../lp2_locks.h"
#include <atomic>
#include <cstdio>
#include <cstring>
#include <string>

namespace {

using u8 = unsigned char;

template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
template <class T> bool Wr(void* p, T v) {
    __try { *(T*)p = v; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

constexpr uintptr_t kVtWp0C = 0x01529640;
constexpr uintptr_t kWp0CRows = 0x018799E0;       // uWp0C's 3 parameter rows (filled from global_prop_WP.gpr)
constexpr uintptr_t kShellRows = 0x018946E8;      // uShell00 hit rows, 0x58 each
constexpr int kShotRow = 0x27;                    // WP0C_HM_BULLET, +1 _BT (online), +2 _EM (enemy)
constexpr int kRowSize = 0x54, kShellRowSize = 0x58;
constexpr int kTypeId = 0x1C, kModel = 0xE0, kRows = 0x2180, kRow = 0x2184, kOwner = 0x2194;
constexpr int kShellRowPtr = 0xD54;   // uShell00: its hit row (vfunc_99: 0x018946E8 + mShellType x 0x58)
constexpr u8 kVariant = 0x0B;
BYTE* const kModelDti = (BYTE*)0x018E16D0;
BYTE* const kSreqDti = (BYTE*)0x018E19F0;
BYTE* const kSpacDti = (BYTE*)0x018E241C;
BYTE** const kPlanetResource = (BYTE**)0x018D0CCC;
const char* const kModelPath = "lpc\\wp\\wp0b\\wp0b";
const char* const kBankPath = "lpc\\voice\\sound\\WP_0B_SUPP";

using GetResource_t = BYTE*(__fastcall*)(BYTE* self, void* edx, BYTE* dti, const char* path, uint32_t flags);
using SetModel_t = void(__fastcall*)(void* self, void* edx, void* model);
using Refill_t = void(__fastcall*)(u8* w, void* edx, int param);       // uWeapon::vfunc_403 0x00C86160, RET 4
using Plain_t = void(__fastcall*)(u8* w, void* edx);
using ShellMake_t = u8*(__fastcall*)(u8* shell, void* edx, void* a1, void* a2, void* a3, void* a4, int a5, int a6);
// 0x00834940 is __thiscall on sSound (ECX = *0x0185289C, used by 0x00833000 as the listener set) and RET 0x14:
// hooked as __fastcall with the unused EDX (a cdecl hook loses ECX: AV in 0x00576EE0, LP2y 2026-12-10 15:27 / 15:45)
using Se_t = int(__fastcall*)(void* sound, void* edx, void* bank, int req, void* unit, void* pos, int flag);
using Spend_t = void(__fastcall*)(u8* w, void* edx);   // 0x00C7CE40 spendShot (weapon in ECX, plain RET)

int g_on = 1;
volatile long g_adopted = 0, g_fires = 0, g_shells = 0, g_se = 0, g_models = 0, g_noModel = 0;
BYTE* g_model = nullptr;      // our own references (getResource), kept for the session
BYTE* g_bank = nullptr;
bool g_modelTried = false, g_bankTried = false;

// ---- Bandero's numbers (proposal and reasons: notes\engine\weapons.md "Bandero's pistol"); fixed here, not an ini
// or host setting, so nobody can tune it past the handgun's class. Relative to LP2's handgun rows at run time.
struct Stats {
    float damage = 1.25f;        // shot row +0x00 x: a heavier round from the long slide (2 hits where the handgun needs 3 on light targets)
    float interval = 1.35f;      // row +0x1A (frames between shots) x: deliberate, no spam
    int magazine = 12;           // row +0x32
    int reserve = 48;            // row +0x34: carried, magazine included (4 magazines)
    int pickup = 36;             // row +0x30: what a fresh one comes with
    float reload = 1.15f;        // row +0x36 (frames) x: the suppressor's weight
} const kStats;

u8 g_rows[3 * kRowSize];
u8 g_shot[3 * kShellRowSize];
bool g_rowsBuilt = false, g_shotBuilt = false;
SRWLOCK g_shotLock = SRWLOCK_INIT;   // one Bandero shot set-up at a time (no C++ unwinding next to __try)

BYTE* RawGet(BYTE* dti, const char* path) {
    Lp2LockSnap snap;
    __try { BYTE* sr = *kPlanetResource; return sr ? ((GetResource_t)0x0049FE10)(sr, nullptr, dti, path, 1) : nullptr; }
    __except (Lp2LockFault(GetExceptionCode(), snap, "lp1_bandero.cpp:RawGet")) { return nullptr; }
}
bool NativeFile(const std::string& rel) {
    std::wstring w(rel.begin(), rel.end());
    DWORD a = GetFileAttributesW((g_gameDir + L"\\nativePC\\" + w).c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}
void LoadModel() {
    if (g_modelTried) return;
    g_modelTried = true;
    if (NativeFile(std::string(kModelPath) + ".mod")) g_model = RawGet(kModelDti, kModelPath);
    Log("lp1 bandero: model %s %s", kModelPath, g_model ? "loaded" : "MISSING (run lp1-port\\lp1_bandero.py; LP2's handgun look stays)");
}
void LoadBank() {
    if (g_bankTried) return;
    g_bankTried = true;
    if (NativeFile(std::string(kBankPath) + ".spc") && NativeFile(std::string(kBankPath) + ".srq") && RawGet(kSpacDti, kBankPath))
        g_bank = RawGet(kSreqDti, kBankPath);
    Log("lp1 bandero: suppressed shot bank %s %s", kBankPath, g_bank ? "loaded" : "MISSING (LP2's handgun shot stays)");
}

short Clamp16(float v, short lo, short hi) { return (short)(v < lo ? lo : v > hi ? hi : (short)(v + 0.5f)); }

bool BuildRows() {
    if (g_rowsBuilt) return true;
    u8 src[3 * kRowSize];
    __try { memcpy(src, (const void*)kWp0CRows, sizeof src); } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    if (!*(short*)(src + 0x32)) return false;     // LP2's global properties not in yet
    memcpy(g_rows, src, sizeof src);
    for (int i = 0; i < 3; i++) {
        u8* r = g_rows + i * kRowSize;
        short iv = *(short*)(r + 0x1A);
        *(short*)(r + 0x1A) = Clamp16(iv * kStats.interval, iv, 600);
        *(short*)(r + 0x32) = (short)kStats.magazine;
        if (*(short*)(r + 0x34) != -1) *(short*)(r + 0x34) = (short)kStats.reserve;   // -1 = unlimited (LP2's enemy row): kept
        *(short*)(r + 0x30) = (short)kStats.pickup;
        short rl = *(short*)(r + 0x36);
        *(short*)(r + 0x36) = Clamp16(rl * kStats.reload, rl, 600);
    }
    g_rowsBuilt = true;
    const u8* r = g_rows;
    Log("lp1 bandero: rows from LP2's handgun: interval %d -> %d, magazine %d -> %d, max %d -> %d, pickup %d -> %d, reload %d -> %d",
        *(short*)(src + 0x1A), *(short*)(r + 0x1A), *(short*)(src + 0x32), *(short*)(r + 0x32), *(short*)(src + 0x34),
        *(short*)(r + 0x34), *(short*)(src + 0x30), *(short*)(r + 0x30), *(short*)(src + 0x36), *(short*)(r + 0x36));
    return true;
}
bool BuildShot() {
    if (g_shotBuilt) return true;
    u8 src[3 * kShellRowSize];
    __try { memcpy(src, (const void*)(kShellRows + kShotRow * kShellRowSize), sizeof src); }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    if (!(*(float*)src > 0.f)) return false;
    memcpy(g_shot, src, sizeof src);
    for (int i = 0; i < 3; i++) *(float*)(g_shot + i * kShellRowSize) *= kStats.damage;
    g_shotBuilt = true;
    Log("lp1 bandero: shot rows from WP0C_HM_BULLET: damage %.2f / %.2f / %.2f -> %.2f / %.2f / %.2f", *(float*)src,
        *(float*)(src + kShellRowSize), *(float*)(src + 2 * kShellRowSize), *(float*)g_shot,
        *(float*)(g_shot + kShellRowSize), *(float*)(g_shot + 2 * kShellRowSize));
    return true;
}

bool IsWp0C(const void* w) { uintptr_t vt = 0; return w && Rd(w, &vt) && vt == kVtWp0C; }
bool IsBandero(const void* w) { u8 v = 0; return IsWp0C(w) && Rd((const u8*)w + kTypeId, &v) && v == kVariant; }

bool SetModel(u8* w, BYTE* m) {
    Lp2LockSnap snap;
    __try { ((SetModel_t)(*(void***)w)[0x44 / 4])(w, nullptr, m); return true; }
    __except (Lp2LockFault(GetExceptionCode(), snap, "lp1_bandero.cpp:SetModel")) { return false; }
}
void Adopt(u8* w) {
    if (!g_on || !IsWp0C(w)) return;
    Wr<u8>(w + kTypeId, kVariant);
    u8* rows = nullptr;
    if (BuildRows() && Rd(w + kRows, &rows) && rows != g_rows) {
        Wr<u8*>(w + kRows, g_rows);
        Lp2LockSnap snap;
        __try { ((Refill_t)0x00C86160)(w, nullptr, 1); }   // row in use + magazine / rounds from our rows
        __except (Lp2LockFault(GetExceptionCode(), snap, "lp1_bandero.cpp:Refill")) {}
        long n = InterlockedIncrement(&g_adopted);
        if (n <= 3 || n % 50 == 0) Log("lp1 bandero: weapon %p is Bandero's pistol (%ld so far)", w, n);
    }
    LoadModel();
    BYTE* cur = nullptr;
    if (g_model && Rd(w + kModel, &cur) && cur != g_model) {
        if (SetModel(w, g_model)) InterlockedIncrement(&g_models);
    } else if (!g_model) InterlockedIncrement(&g_noModel);
}

// ---- hooks (all on uWp0C's own functions or filtered to a Bandero shot)
Plain_t oInit = nullptr, oReset = nullptr, oFire = nullptr;
ShellMake_t oShell = nullptr;
Se_t oSe = nullptr;
__declspec(thread) u8* t_firing = nullptr;   // the Bandero weapon whose vfunc_356 runs on this thread

void __fastcall hkInit(u8* w, void* edx) {   // uWp0C::vfunc_52 0x00C91EC0: first set-up (type id is in by now)
    oInit(w, edx);
    if (IsBandero(w)) Adopt(w);
}
void __fastcall hkReset(u8* w, void* edx) {  // uWp0C::vfunc_339 0x00C91F00: (re)spawn / drop reset
    oReset(w, edx);
    if (IsBandero(w)) Adopt(w);
}
void __fastcall hkFire(u8* w, void* edx) {   // uWp0C::vfunc_356 0x00C91F20: one shot (shell, SEs)
    if (!g_on || !IsBandero(w)) { oFire(w, edx); return; }
    Adopt(w);   // cheap when done; catches a unit adopted before the model / rows could load
    InterlockedIncrement(&g_fires);
    LoadBank();
    BuildShot();
    t_firing = w;
    oFire(w, edx);
    t_firing = nullptr;
}
u8* __fastcall hkShell(u8* sh, void* edx, void* a1, void* a2, void* a3, void* a4, int type, int a6) {
    int row = (type & 0xFF) - kShotRow;
    if (!t_firing || !g_shotBuilt || row < 0 || row > 2) return oShell(sh, edx, a1, a2, a3, a4, type, a6);
    // Bandero's numbers in LP2's rows for the set-up only (it copies the hit parameters), LP2's back at once
    AcquireSRWLockExclusive(&g_shotLock);
    u8 save[3 * kShellRowSize];
    u8* live = (u8*)(kShellRows + kShotRow * kShellRowSize);
    u8* r = nullptr;
    bool swapped = false;
    __try {
        memcpy(save, live, sizeof save);
        memcpy(live, g_shot, sizeof save);
        swapped = true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    Lp2LockSnap snap;
    __try { r = oShell(sh, edx, a1, a2, a3, a4, type, a6); }
    __except (Lp2LockFault(GetExceptionCode(), snap, "lp1_bandero.cpp:Shell")) { r = nullptr; }
    if (swapped) { __try { memcpy(live, save, sizeof save); } __except (EXCEPTION_EXECUTE_HANDLER) {} }
    ReleaseSRWLockExclusive(&g_shotLock);
    if (r) {
        u8* p = nullptr;
        if (Rd(r + kShellRowPtr, &p) && p == live + row * kShellRowSize) Wr<u8*>(r + kShellRowPtr, g_shot + row * kShellRowSize);
        InterlockedIncrement(&g_shells);
    }
    return r;
}
// ---- rounds: LP2's handgun never runs dry. uWeapon::spendShot 0x00C7CE40 (after every shot: addBullets(-row +0x4E,
// or -1 with row byte +5 bit 1; skipped in LP2's own no-spend cases) -> uWeapon::addBullets 0x00C7AA20 takes the round
// off the magazine (+0x20FC) and, for every model but 0x0C / 0x4E / 0x65 / 0x6E, off the carried rounds (+0x20FE,
// magazine included). Bandero's pistol is model 0x0C, so after LP2's spend we take what left the magazine off the
// carried rounds too, as every other LP2 weapon does. Callers keep using ECX after the call (lp1_pickups.cpp's
// finding for addBullets): a naked thunk keeps ECX / EDX.
Spend_t oSpend = nullptr;
volatile long g_spent = 0;
void __stdcall SpendC(u8* w) {
    short mag0 = 0, car0 = 0;
    bool b = g_on && IsBandero(w);
    if (b) { __try { mag0 = *(short*)(w + 0x20FC); car0 = *(short*)(w + 0x20FE); } __except (EXCEPTION_EXECUTE_HANDLER) { b = false; } }
    oSpend(w, nullptr);
    if (!b) return;
    __try {
        short mag1 = *(short*)(w + 0x20FC), car1 = *(short*)(w + 0x20FE);
        int d = mag0 - mag1;
        if (d > 0 && car1 == car0 && car0 > 0) {
            *(short*)(w + 0x20FE) = (short)(car0 - d < 0 ? 0 : car0 - d);
            InterlockedAdd(&g_spent, d);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}
__declspec(naked) void hkSpend() {
    __asm {
        push ecx
        push edx
        push ecx            // the weapon
        call SpendC         // stdcall: pops its 4 bytes
        pop edx
        pop ecx
        ret
    }
}

int __fastcall hkSe(void* sound, void* edx, void* bank, int req, void* unit, void* pos, int flag) {
    if (t_firing && unit == t_firing && g_bank && (req == 1 || req == 0x15 || req == 0x16)) {
        InterlockedIncrement(&g_se);
        return oSe(sound, edx, g_bank, req, unit, pos, flag);
    }
    return oSe(sound, edx, bank, req, unit, pos, flag);
}

}  // namespace

bool Lp1BanderoIs(const void* w) { return g_on && IsBandero(w); }
bool Lp1BanderoIsId(uint32_t id) { return id == kBanderoId; }
void Lp1BanderoAdopt(void* w) { Adopt((u8*)w); }
bool Lp1BanderoAllowed() {
    if (!g_on) return false;
    // the UI lists ask every frame and LocalRule reads LPC.ini: once a second is enough (a rule change shows within 1 s)
    static std::atomic<ULONGLONG> s_at{0};
    static std::atomic<bool> s_ok{true};
    ULONGLONG now = GetTickCount64();
    if (now - s_at.load() < 1000) return s_ok.load();
    std::string v = HostRule("Arsenal");
    for (auto& c : v) c = (char)tolower((unsigned char)c);
    s_ok = v.find("lp2") == std::string::npos;   // Full / LP1 only: yes; LP2 only: an LP1 weapon, no
    s_at = now;
    return s_ok.load();
}
bool Lp1BanderoDoorGet(const char* name, double* v) {
    if (!strcmp(name, "on")) { *v = g_on; return true; }
    if (!strcmp(name, "adopted")) { *v = (double)g_adopted; return true; }
    if (!strcmp(name, "fires")) { *v = (double)g_fires; return true; }
    if (!strcmp(name, "spent")) { *v = (double)g_spent; return true; }
    if (!strcmp(name, "shells")) { *v = (double)g_shells; return true; }
    if (!strcmp(name, "se")) { *v = (double)g_se; return true; }
    if (!strcmp(name, "models")) { *v = (double)g_models; return true; }
    if (!strcmp(name, "model")) { *v = g_model ? 1 : 0; return true; }
    if (!strcmp(name, "bank")) { *v = g_bank ? 1 : 0; return true; }
    if (!strcmp(name, "allowed")) { *v = Lp1BanderoAllowed() ? 1 : 0; return true; }
    if (!strcmp(name, "damage")) { *v = g_shotBuilt ? *(float*)g_shot : 0; return true; }
    if (!strcmp(name, "magazine")) { *v = g_rowsBuilt ? *(short*)(g_rows + 0x32) : 0; return true; }
    return false;
}

void Lp1BanderoInstall() {
    static bool done;
    if (done) return;
    done = true;
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    g_on = GetPrivateProfileIntW(L"LP1Test", L"Bandero", 1, ini.c_str());
    if (g_on) {
        HookCode((void*)0x00C91EC0, (void*)hkInit, (void**)&oInit, "uWp0C::vfunc_52 0x00C91EC0 (Bandero's pistol set-up)");
        HookCode((void*)0x00C91F00, (void*)hkReset, (void**)&oReset, "uWp0C::vfunc_339 0x00C91F00 (Bandero's pistol reset)");
        HookCode((void*)0x00C91F20, (void*)hkFire, (void**)&oFire, "uWp0C::vfunc_356 0x00C91F20 (Bandero's pistol shot)");
        HookCode((void*)0x00DEED20, (void*)hkShell, (void**)&oShell, "uShell00 make 0x00DEED20 (Bandero's pistol shot rows)");
        HookCode((void*)0x00834940, (void*)hkSe, (void**)&oSe, "unit SE request 0x00834940 (Bandero's suppressed shot)");
        HookCode((void*)0x00C7CE40, (void*)hkSpend, (void**)&oSpend, "uWeapon::spendShot 0x00C7CE40 (Bandero's carried rounds)");
    }
    Log("lp1 bandero: [LP1Test] Bandero=%d (uWp0C variant 0x0B = %s)", g_on, kBanderoName);
}
