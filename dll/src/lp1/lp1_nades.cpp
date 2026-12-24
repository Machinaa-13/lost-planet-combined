// LP1's hand grenades count throws on LP1 stages (Nades, 2026-12-23; Mods1 found it: the first throw took the count from
// 10 to 0). Notes: notes\engine\weapons.md "Hand grenade counts on LP1 stages (Nades)".
//
// LP2 counts grenades in units: uWeapon::spendShot 0x00C7CE40 takes the parameter row's ShotCost (+0x4E; uWp15 100) off
// +0x20FC / +0x20FE per throw and the HUD shows units / cost, rounded up. LP1 (uWp08, rows 0x00CB0440 / 0x00CB0188) counts
// throws: 10 in a start set and in a pickup, 20 at most, 1 per throw. lp1_loadout.cpp wrote LP1's 10 as LP2 units: one throw.
//
// So on LP1 stages with [Rules] Loadout = Game, a uWp15 of your side takes copies of LP2's rows with cost 1 / start 10 /
// magazine 20 / most 20 (LP2 has such rows itself: its score attack grenades cost 1). Everything that hands out grenades
// goes through uWeapon slot 404 setupFromParam 0x00C77ED0 (thiscall (rows, flag), RET 8): start set, Retry, pickups, a
// squad member's drop, partners. LP2's tables are never written. The enemy's row (the third) stays LP2's.
// Leaving the LP1 stages: your grenades go back to LP2's row, each throw as LP2's cost (Lp1NadesToLp2).
// [LP1Test] GrenadeThrows=1 (0 = LP2's units, the bug). Door lp1.loadoutThrows (your throws left, -1 = none).
#include "../lpc.h"
#include "mission.h"
#include "lp1_loadout.h"
#include "lp1_nades.h"
#include <cstring>

bool Lp1BossStageUp();   // lp1_boss.cpp: an LP1 stage is up

namespace {
using u8 = unsigned char;
template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
template <class T> bool Wr(void* p, T v) {
    __try { *(T*)p = v; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
constexpr uintptr_t kSetup = 0x00C77ED0;
constexpr uintptr_t kRows[5] = {0x0187BFB8, 0x01888AA0, 0x0187CCE0, 0x01883D08, 0x0187BEB8};   // uWp15 variants 0..4
constexpr int kRowSize = 0x54, kNum = 0x30, kReload = 0x32, kMost = 0x34, kCost = 0x4E;
constexpr int kBase = 0x2180, kRow = 0x2184, kMag = 0x20FC, kCarried = 0x20FE;
constexpr short kStart = 10, kMax = 20;   // LP1's uWp08 rows (offline and online), +0x30 / +0x34

bool g_on = true, g_hooked;
u8 g_rows[5][3 * kRowSize];   // you / online / enemy
bool g_have[5];
long g_given;

int Table(uintptr_t rows) {
    for (int i = 0; i < 5; i++) if (rows == kRows[i]) return i;
    return -1;
}
int Mine(uintptr_t rows) {
    for (int i = 0; i < 5; i++) if (rows == (uintptr_t)g_rows[i]) return i;
    return -1;
}
u8* RowsFor(int t) {
    if (!g_have[t]) {
        __try { memcpy(g_rows[t], (void*)kRows[t], sizeof g_rows[t]); } __except (EXCEPTION_EXECUTE_HANDLER) { return nullptr; }
        for (int i = 0; i < 2; i++) {
            u8* r = g_rows[t] + i * kRowSize;
            *(short*)(r + kNum) = kStart; *(short*)(r + kReload) = kMax; *(short*)(r + kMost) = kMax; *(short*)(r + kCost) = 1;
        }
        g_have[t] = true;
    }
    return g_rows[t];
}
bool Active() { return g_on && g_hooked && Lp1BossStageUp() && Lp1LoadoutRuleGame(); }

using Setup_t = void(__fastcall*)(u8* w, void* edx, uintptr_t rows, int flag);
Setup_t oSetup;
void __fastcall hkSetup(u8* w, void* edx, uintptr_t rows, int flag) {
    const int t = Table(rows);
    if (t >= 0 && Active())
        if (u8* mine = RowsFor(t)) { rows = (uintptr_t)mine; InterlockedIncrement(&g_given); }
    oSetup(w, edx, rows, flag);
}

// uWp15's own answers for start count / most / cost (slots 381 / 382 / 383: 0x00C9FC60 plain RET, 0x00C9FCE0 and 0x00C9FD70
// (int), RET 4) read LP2's tables by variant, not the row in use; the HUD's number and the pickup offer ask them.
u8* OwnRow(u8* w) {
    uintptr_t base = 0; u8* row = nullptr;
    return w && Rd(w + kBase, &base) && Mine(base) >= 0 && Rd(w + kRow, &row) ? row : nullptr;
}
using Get0_t = short(__fastcall*)(u8* w, void* edx);
using Get1_t = short(__fastcall*)(u8* w, void* edx, int who);
Get0_t oNum;
Get1_t oMost, oCost;
short __fastcall hkNum(u8* w, void* edx) { u8* r = OwnRow(w); return r ? *(short*)(r + kNum) : oNum(w, edx); }
short __fastcall hkMost(u8* w, void* edx, int who) { u8* r = OwnRow(w); return r ? *(short*)(r + kMost) : oMost(w, edx, who); }
short __fastcall hkCost(u8* w, void* edx, int who) { u8* r = OwnRow(w); return r ? *(short*)(r + kCost) : oCost(w, edx, who); }
}  // namespace

// A grenade of yours that was made before the LP1 stage was up still has LP2's row: give it ours, its units as throws
// (rounded up, as LP2's HUD shows them).
void Lp1NadesAdopt(void* weapon) {
    u8* w = (u8*)weapon;
    uintptr_t base = 0, row = 0;
    if (!w || !Active() || !Rd(w + kBase, &base) || !Rd(w + kRow, &row)) return;
    int t = Table(base);
    short cost = 0, n = 0;
    if (!Rd(w + kCarried, &n)) return;
    if (t < 0) {   // our row already: more than the most = LP2's units, written from its player record at a spawn
        t = Mine(base);
        if (t < 0 || n <= kMax) return;
        row = kRows[t] + (row - base);
        base = kRows[t];
    }
    if (row < base || row >= base + 2 * kRowSize) return;
    u8* mine = RowsFor(t);
    if (!mine || !Rd((void*)(row + kCost), &cost)) return;
    if (cost < 1) cost = 1;
    int thr = n > 0 ? (n + cost - 1) / cost : 0;
    if (thr > kMax) thr = kMax;
    Wr(w + kBase, (uintptr_t)mine);
    Wr(w + kRow, (uintptr_t)mine + (row - base));
    Wr<short>(w + kCarried, (short)thr);
    Wr<short>(w + kMag, (short)thr);
    Log("lp1 nades: a grenade with LP2's %d units (%d a throw) now has %d throws", n, cost, thr);
}

void Lp1NadesToLp2(void* weapon) {
    u8* w = (u8*)weapon;
    uintptr_t base = 0, row = 0;
    if (!w || !Rd(w + kBase, &base) || !Rd(w + kRow, &row)) return;
    const int t = Mine(base);
    if (t < 0) return;
    const uintptr_t lp2 = kRows[t] + (row - base);
    short cost = 0, most = 0, n = 0;
    if (!Rd((void*)(lp2 + kCost), &cost) || !Rd((void*)(lp2 + kMost), &most) || !Rd(w + kCarried, &n)) return;
    int units = n * cost;
    if (units > most) units = most;
    Wr(w + kBase, kRows[t]);
    Wr(w + kRow, lp2);
    Wr<short>(w + kCarried, (short)units);
    Wr<short>(w + kMag, (short)units);
}

// LP2 writes your counts into its player record before our unload hook runs, so an LP2 area gives you a new uWp15 with
// the throws as units (measured: 8 units = one throw). The first frame it shows up there, it gets the units.
static int g_left = 0;
static ULONGLONG g_leftAt;
void Lp1NadesLeft(int throws) { g_left = throws; g_leftAt = GetTickCount64(); }
void Lp1NadesFrame(void* bodyp) {
    if (g_left <= 0 || !bodyp) return;
    if (GetTickCount64() - g_leftAt > 120000) { g_left = 0; return; }
    if (Active()) return;   // an LP1 stage that counts throws; with Loadout = Custom the units are right on LP1 stages too
    for (int i = 0; i < 8; i++) {
        u8* w = nullptr;
        uintptr_t base = 0, row = 0;
        short n = 0, cost = 0, most = 0;
        if (!Rd((u8*)bodyp + 0x1688 + 4 * i, &w) || !w || !Rd(w + kBase, &base) || Table(base) < 0) continue;
        if (!Rd(w + kRow, &row) || !Rd(w + kCarried, &n) || n != g_left) continue;
        if (!Rd((void*)(row + kCost), &cost) || !Rd((void*)(row + kMost), &most) || cost < 2) continue;
        const int units = n * cost > most ? most : n * cost;
        Wr<short>(w + kCarried, (short)units);
        Wr<short>(w + kMag, (short)units);
        Log("lp1 nades: %d throws from the LP1 stage are %d units here", n, units);
        g_left = 0;
        return;
    }
}

int Lp1NadesThrows(void* weapon) {   // -1 = no grenade
    u8* w = (u8*)weapon;
    u8* row = nullptr;
    u8 model = 0;
    short n = 0, cost = 0;
    if (!w || !Rd(w + 0x1E, &model) || model != 0x15 || !Rd(w + kRow, &row) || !row || !Rd(w + kCarried, &n) || !Rd(row + kCost, &cost)) return -1;
    if (cost < 1) cost = 1;
    return n > 0 ? (n + cost - 1) / cost : 0;
}

void Lp1NadesInstall() {
    static bool done;
    if (done) return;
    done = true;
    g_on = GetPrivateProfileIntW(L"LP1Test", L"GrenadeThrows", 1, (g_gameDir + L"\\LPC.ini").c_str()) != 0;
    if (!g_on) { Log("lp1 nades: off ([LP1Test] GrenadeThrows=0)"); return; }
    g_hooked = HookCode((void*)kSetup, (void*)hkSetup, (void**)&oSetup, "uWeapon::vfunc_404 setupFromParam 0x00C77ED0 (LP1 grenade counts, Nades)");
    HookCode((void*)0x00C9FC60, (void*)hkNum, (void**)&oNum, "uWp15::vfunc_381 start count 0x00C9FC60 (Nades)");
    HookCode((void*)0x00C9FCE0, (void*)hkMost, (void**)&oMost, "uWp15::vfunc_382 most 0x00C9FCE0 (Nades)");
    HookCode((void*)0x00C9FD70, (void*)hkCost, (void**)&oCost, "uWp15::vfunc_383 cost per throw 0x00C9FD70 (Nades)");
}
