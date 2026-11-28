// Picking up guns on LP1 stages (Pickup 2026-11-26, Chris: "you should be allowed to pick up guns").
//
// Every LP1 stage borrows aArea_1_08, and Capcom gave 1_08 / 1_14 (episode 1, area 8 or 14) a special machine-gun rule:
// - uWeapon::addBullets 0x00C7AA20 (thiscall (short n), RET 4): a shot (n < 0) takes a round off the magazine
//   (+0x20FC) but not off the rounds you carry (+0x20FE) when the weapon is model 0x30 (MG) or 0x41 (VS gatling):
//   an endless MG.
// - uWeapon::needsAmmo 0x00C7ACC0 (thiscall, no args, plain RET) returns false at once for a held 0x30 / 0x41.
//   uFighter::vfunc_65 0x009DB4C0 (the pick-up offer, mpBtnActWep +0x1FA8), cThink::pickUpWeapon 0x00902220 and
//   cThink::vfunc_96 0x0090AE20 (the pick-up itself) only take a pickup of a weapon you already carry when needsAmmo
//   says yes. So on LP1 stages no MG pickup was ever offered while you had an MG (the stage's own nor a dead squad
//   soldier's, lp1_squaddrop.cpp).
// LP1 (LostPlanetDX10): finite MG rounds (300 at the Mission 1 start), and a same-weapon pickup is offered whenever
// you carry fewer rounds than the weapon's maximum (uWp1b::vfunc_124 0x006C3530: +0x1920 < param +0x34); taking it
// moves your rounds onto the picked-up gun, capped at the maximum (0x006C3550; cThink vfunc_28 0x006C7140 case 2).
// LP2 outside 1_08 does the same move (cThink::vfunc_96: pickup.addBullets(your rounds), yours zeroed, then the swap)
// but offers it only when at least one whole magazine is missing (rounded up to magazines, 0x00C7ACC0).
// Ours, on LP1 stages only (aArea_1_08 with LP1 tables loaded; LP2's own 1_08 / 1_14 chapters keep Capcom's rule):
// - addBullets: the MG (0x30) carried by a player or an AI partner (weapon side +0xCD0 = 1) loses the round from what
//   you carry too, as everywhere else in LP2 (and in LP1). Not when LP2's own unlimited-ammo state of the owner is on
//   (+0x2194 owner: +0xD84 bit 21 and +0x20EF, the case 0x30 test in addBullets). The VS gatling (0x41) is unchanged.
// - needsAmmo: LP1's rule for every weapon LP2 tests by rounds (not LP2's special models 0x0C / 0x1A..0x23 / 0x34):
//   carried rounds (+0x20FE) < maximum (vfunc +0x5F8 (-1), the value LP2's own test uses); unlimited (param +0x34 =
//   -1) never. So a same-weapon pickup is offered as soon as you have fired a round; taking it gives you its gun with
//   both stocks together, up to the maximum (LP2's own merge, the same as LP1's).
// - Grenade pickups: LP1's grenade is uWp08, placed by the stages' ObjSets (the converter keeps it) and by our squad
//   drops; LP2 never offered a uWp08 pickup in our tests (and would put it into the hand slot: only 0x15..0x23 go to the
//   grenade slot 4). cObjSetControl::spawnWpPickup 0x00F82580 (cdecl (rec), plain RET) makes it a uWp15, LP2's hand
//   grenade, by the record's model byte +0x1A (put back after the call), the way spawnWp 0x00F82BD0 itself remaps
//   LP2's old models. lp1_squaddrop.cpp swaps a dead soldier's uWp08 for a uWp15 the same way.
// Measured (LP2w, s223): MG parameters +0x30 400 / +0x32 50 (magazine) / +0x34 1000 (maximum carried); you start with
// 350, a uWp30 pickup holds 400; 28 rounds in 3 s of fire now leave what you carry (350 -> 322); taking a pickup with
// 278 gave 678. As in LP2 1-1, the gun you put down lies there again with 400 rounds (LP2's own pick-up does that).
// No setting ([LP1Test] PickupRules=0 turns it all off, dev only). Door: lp1.pickupMgRounds / pickupOffers /
// pickupGrenades (counters), rc.press 9 (test: pick up), lp1_log lines "pickups: ...". Notes: notes\engine\lp1.md "Picking up guns on LP1 stages (Pickup)".
#include "../lpc.h"
#include "mission.h"
#include "lp1_pickups.h"
#include "../lp2_locks.h"
#include <cstdio>

bool Lp1BossStageUp();   // lp1_boss.cpp: an LP1 stage is up (aArea_1_08 + an LP1 table set)

namespace {

using u8 = unsigned char;
constexpr uintptr_t kAddBullets = 0x00C7AA20, kNeedsAmmo = 0x00C7ACC0, kSpawnWpPickup = 0x00F82580;
using AddBullets_t = unsigned(__fastcall*)(u8* w, void* edx, int n);   // thiscall (short), RET 4; EAX whole
using NeedsAmmo_t = char(__fastcall*)(u8* w, void* edx);             // thiscall, plain RET
using SpawnWpPickup_t = u8*(__cdecl*)(u8* rec);
AddBullets_t oAddBullets;
NeedsAmmo_t oNeedsAmmo;
SpawnWpPickup_t oSpawnWpPickup;
int g_on = 1;
volatile long g_mgRounds = 0, g_offers = 0, g_grenades = 0;

template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// The callers (e.g. 0x00C7CE40, after a shot) keep using ECX (the weapon) after the call: LP2's build knows
// addBullets leaves ECX / EDX alone, so the detour is a naked thunk that saves both around our C part.
unsigned __stdcall AddBulletsC(u8* w, int n32) {
    short n = (short)n32;
    if (!g_on || n >= 0 || !Lp1BossStageUp()) return oAddBullets(w, nullptr, n32);
    short mag = 0, carried = 0;
    u8 model = 0, side = 0;
    bool fix = Rd(w + 0x1E, &model) && model == 0x30 && Rd(w + 0xCD0, &side) && side == 1 &&
               Rd(w + 0x20FC, &mag) && Rd(w + 0x20FE, &carried) && mag >= 1 && carried >= 1;
    if (fix) {   // LP2's own unlimited state of the owner (addBullets case 0x30) stays unlimited
        u8* owner = nullptr; unsigned fl = 0; u8 inf = 0;
        if (Rd(w + 0x2194, &owner) && owner && Rd(owner + 0xD84, &fl) && (fl >> 21 & 1) && Rd(owner + 0x20EF, &inf) && inf)
            fix = false;
    }
    unsigned r = oAddBullets(w, nullptr, n32);
    short after = 0;
    if (fix && Rd(w + 0x20FE, &after) && after == carried) {   // 1_08's rule kept them: take the round off
        int v = after + n;
        __try { *(short*)(w + 0x20FE) = (short)(v < 0 ? 0 : v); } __except (EXCEPTION_EXECUTE_HANDLER) {}
        InterlockedIncrement(&g_mgRounds);
    }
    return r;
}
__declspec(naked) void hkAddBullets() {
    __asm {
        push ecx
        push edx
        push dword ptr [esp + 12]   // n (the caller's argument, above our two pushes and the return address)
        push ecx                    // the weapon
        call AddBulletsC            // stdcall: pops its 8 bytes, result in EAX
        pop edx
        pop ecx
        ret 4
    }
}

char __fastcall hkNeedsAmmo(u8* w, void* edx) {
    if (!g_on || !Lp1BossStageUp()) return oNeedsAmmo(w, edx);
    u8 model = 0;
    if (!Rd(w + 0x1E, &model)) return oNeedsAmmo(w, edx);
    if (model == 0x0C || model == 0x34 || (model >= 0x1A && model <= 0x23) || model == 0x41)
        return oNeedsAmmo(w, edx);   // LP2's special models: its own test (1_08 doesn't touch these but 0x41)
    u8* par = nullptr; short unl = 0, carried = 0, max = 0;
    if (!Rd(w + 0x2184, &par) || !par || !Rd(par + 0x34, &unl) || unl == -1 || !Rd(w + 0x20FE, &carried)) return 0;
    bool ok = false;
    Lp2LockSnap snap;
    __try {
        max = ((short(__fastcall*)(u8*, void*, int))(*(void***)w)[0x5F8 / 4])(w, nullptr, -1);
        ok = true;
    } __except (Lp2LockFault(GetExceptionCode(), snap, "lp1_pickups.cpp:hkNeedsAmmo")) { ok = false; }
    if (!ok) return oNeedsAmmo(w, edx);
    if (carried < max) { InterlockedIncrement(&g_offers); return 1; }
    return 0;
}

u8* __cdecl hkSpawnWpPickup(u8* rec) {
    u8 model = 0;
    if (!g_on || !rec || !Rd(rec + 0x1A, &model) || model != 0x08 || !Lp1BossStageUp()) return oSpawnWpPickup(rec);
    __try { rec[0x1A] = 0x15; } __except (EXCEPTION_EXECUTE_HANDLER) { return oSpawnWpPickup(rec); }
    u8* u = oSpawnWpPickup(rec);
    __try { rec[0x1A] = 0x08; } __except (EXCEPTION_EXECUTE_HANDLER) {}
    if (u) InterlockedIncrement(&g_grenades);
    return u;
}

// The HUD (AmmoHud 2026-11-28, Chris on s104: "it says I have infinite ammo here but it seems like I don't"): LP2's
// weapon panel feed 0x00ED51D0 (uIdCockpitGFx, the cockpit slot colours +0x97.. / +0xAC.. that LP2's Flash HUD and
// our ui_hud.cpp read) gives a held model 0x30 or 0x41 colour 6 ("unlimited", drawn as the infinity sign) in
// aArea_1_08 / 1_14, from the same Capcom rule: right slots at 0x00ED571A (CMP AL,0x30 / JZ / CMP AL,0x41), left
// slots at 0x00ED5BB0. On LP1 stages the 0x30 of both compares becomes 0xFF (no weapon has model 0xFF), so the MG
// gets its normal colours and count; the VS gatling (0x41) keeps its infinity sign. Put back outside LP1 stages.
constexpr uintptr_t kHudCmp[2] = {0x00ED571A, 0x00ED5BB0};   // 3C 30 (CMP AL,0x30)
bool g_hudPatched = false;
long g_hudPatches = 0;
bool PatchHud(bool on) {
    const u8 want = on ? 0xFF : 0x30;
    for (uintptr_t a : kHudCmp) {   // (a swapped-in module finds its predecessor's bytes: already right is fine)
        u8 op = 0, imm = 0;
        if (!Rd((void*)a, &op) || !Rd((void*)(a + 1), &imm) || op != 0x3C || (imm != 0x30 && imm != 0xFF)) {
            Log("lp1 pickups: HUD patch at %08X: bytes %02X %02X, not the expected compare: left alone", (unsigned)a, op, imm);
            return false;
        }
    }
    for (uintptr_t a : kHudCmp) {
        if (*(volatile u8*)(a + 1) == want) continue;
        DWORD old = 0;
        if (!VirtualProtect((void*)(a + 1), 1, PAGE_EXECUTE_READWRITE, &old)) return false;
        *(volatile u8*)(a + 1) = want;
        VirtualProtect((void*)(a + 1), 1, old, &old);
    }
    FlushInstructionCache(GetCurrentProcess(), (void*)kHudCmp[0], kHudCmp[1] - kHudCmp[0] + 2);
    g_hudPatched = on;
    if (on) InterlockedIncrement(&g_hudPatches);
    return true;
}

// The patch follows the stage at every panel update (the mission runtime's unload doesn't run when you go to an LP2
// chapter): a naked pre-hook on 0x00ED51D0 (callers may keep registers across it) saves ECX / EDX, syncs, jumps on.
void* oPanel = nullptr;
bool g_hudFailed = false;
void __stdcall SyncHud() {
    bool want = Lp1BossStageUp();
    if (want != g_hudPatched && !g_hudFailed && !PatchHud(want)) g_hudFailed = true;
}
__declspec(naked) void hkPanel() {
    __asm {
        push ecx
        push edx
        call SyncHud
        pop edx
        pop ecx
        jmp dword ptr [oPanel]
    }
}

void OnLoad(const char* stage) {
    if (!g_on) return;
    bool hud = PatchHud(true);
    Lp1MissionLog("pickups: %s: MG rounds counted %ld, same-weapon offers %ld, uWp08 grenade pickups made as uWp15 %ld "
                  "(so far); HUD MG count %s", stage, g_mgRounds, g_offers, g_grenades,
                  hud ? "shown (1_08 infinity sign off for the MG)" : "PATCH FAILED (infinity sign stays)");
}
const Lp1StageHook kHook = {"pickups", nullptr, OnLoad, nullptr, nullptr, nullptr};

}  // namespace

bool Lp1PickupsDoorGet(const char* name, double* v) {
    if (!strcmp(name, "mgRounds")) { *v = (double)g_mgRounds; return true; }
    if (!strcmp(name, "offers")) { *v = (double)g_offers; return true; }
    if (!strcmp(name, "grenades")) { *v = (double)g_grenades; return true; }
    if (!strcmp(name, "hudPatched")) { *v = g_hudPatched ? 1 : 0; return true; }   // AmmoHud 2026-11-28
    return false;
}

void Lp1PickupsInstall() {
    static bool done;
    if (done) return;
    done = true;
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    g_on = GetPrivateProfileIntW(L"LP1Test", L"PickupRules", 1, ini.c_str());
    if (g_on) {
        HookCode((void*)kAddBullets, (void*)hkAddBullets, (void**)&oAddBullets, "uWeapon::addBullets 0x00C7AA20 (LP1 MG rounds, Pickup)");
        HookCode((void*)kNeedsAmmo, (void*)hkNeedsAmmo, (void**)&oNeedsAmmo, "uWeapon::needsAmmo 0x00C7ACC0 (LP1 pickups, Pickup)");
        HookCode((void*)kSpawnWpPickup, (void*)hkSpawnWpPickup, (void**)&oSpawnWpPickup,
                 "cObjSetControl::spawnWpPickup 0x00F82580 (uWp08 -> uWp15 on LP1 stages, Pickup)");
        HookCode((void*)0x00ED51D0, (void*)hkPanel, &oPanel, "LP2 weapon panel feed 0x00ED51D0 (MG infinity sign on LP1 stages, AmmoHud)");
        Lp1MissionAddHook(&kHook);
    }
    Log("lp1 pickups: [LP1Test] PickupRules=%d (LP1 stages: finite MG rounds, LP1's same-weapon pickup rule, uWp08 pickups as uWp15)", g_on);
}
