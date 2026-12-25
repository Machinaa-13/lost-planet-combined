// LP1's Energy Gun (uWp03) on LP1 stages: parity s111-OB03 (Wp03 2026-12-02).
//
// What LP1 has (LostPlanetDX10, own reads): uWp03 (size 0x19C0) charges while you hold the trigger and fires one homing
// energy shell (uShellEffect04) when you let go, at the target the lock-on search picked.
// - charge (vfunc_338 0x0084EA80 start / vfunc_339 0x0084EB60 per frame): timer +0xBA0 from 1 by the frame scale up to
//   90; level +0x193A = 1, 2 from 60 (2 s at 30 fps); effects 0x2000040 (start) / 0x2000041 (full), SE 10 (loop),
//   11 + 12 (full).
// - fire (vfunc_347 0x0084F0F0): only with a holder that is an enemy (team 3) or has T-ENG (+0x1224 != 0); shot row
//   = level 1: 0 / online 1 / enemy 2, level 2: 3 / 4 / 5 (table 0x00CB5D58, 0x50 per row: damage 200 / 80 / 80 and
//   750 / 450 / 500, life 180, speed 80 / 60, homing turn 60 deg per update, cone 90 / 120, re-aim every 3 updates);
//   costs T-ENG (vfunc_376 0x00843590): 2 (level 1) / 12 (level 2) offline.
// - lock-on (cThinkPlayer slot 56 0x006D4420 -> slot 58 0x006D10F0 -> slot 60 0x006D4E40): for the energy gun in the
//   hand, the target is the best enemy within the weapon's range (param +0x1C = 8000) and cone (+0x20 = 12 deg) from
//   the camera, scored by distance (< 5 / 15 / 30 / 50 m: 7 / 5 / 3 / 1) + angle (< 3 / 5 / 7 / 10 deg: 14 / 9 / 4 / 1).
// LP2 still has Capcom's own port of all of it: class uWp03 (0x04030000, vtable 0x01526958, fire vfunc_356 0x00C8DD70,
// charge 341 / 342 / 343 = LP1's 338 / 339 / 340) and the homing shell uShell04 (vfunc_99 0x00E01840, update vfunc_53
// 0x00E002C0; table "Shell04HitParamTbl[WP03_BULLET_LV1 ..]" 0x01896D28, 0x68 per row, filled from global_prop_SH),
// plus autoArc\uWp03.arc (model wp03, collision, vibration wp_Energy, effect provider wp03). LP2 itself never places
// it: cObjSetControl::spawnWp 0x00F82BD0 rewrites the record's model byte 3 / 6 -> 0x14 (uWp14) before it spawns it.
//
// But LP2's data for it is empty or retuned: the weapon param rows (life 0: it died on its first update), the lock-on
// score tables, its name, and its own effect provider names effects LP2 doesn't ship; LP2's lock picker has no model-3
// case; its fire has no T-ENG rule; it plays no SE.
//
// Ours, on LP1 stages (everything below is LP2's own uWp03 / uShell04 code running, with LP1's data and rules added):
// - placement: lp1_osf.py places LP1's uWp03 pickup as uWp03 and puts uWp03.arc into the stage's unit archive; here
//   spawnWp's index table (0x00F82C9C + model - 1: 0..4 = the five remaps, 5 = keep) keeps model 3. LP2 places no
//   model 3 / 6 record anywhere (all 243 of its ObjSets), so the patch changes nothing in LP2's chapters.
// - data: LP1's weapon param rows, lock score tables and shot rows written into LP2's (WriteTables).
// - lock-on: LP1's search after LP2's picker (hkPick); the shell homes on unit +0x16C0 / +0x16C4 (LP2's fire copies
//   them into the holder's lock list, as LP1).
// - shot: no T-ENG = no shot; cost 0.5 / 3 (hkFire).
// - look and sound: LP1's sets / SEs at LP2's provider requests (hkProvA / hkProvB), the trail on the shell
//   (hkShellUpd); LP1's full-size textures through lpc\wp03\redirect_wp03.txt (Lp1Wp03Tables); name "Energy Gun".
// - pickup look: LP2's (Chris's rule: ground weapons keep LP2's pickup presentation).
// Switches: [LP1Test] EnergyGun = 1 (default) LP2's uWp03 with LP1's rules; 0 = the stand-in: model 3 (and 6) become
// uWp34 (resident), never uWp14 (not loaded on LP1 stages: its resource check would wait forever, the uWp05 hang).
// [LP1Test] EnergyGunLook = 1 (default) LP1's effects / SEs / textures, 0 = LP2's. Host rule ARSENAL "LP2 only" = the
// stand-in too (an LP1 weapon). Door: lp1.wp03* fields. Notes: notes\engine\weapons.md "LP1's Energy Gun (Wp03)",
// notes\lp1-rules\damage.md "Energy gun (uWp03)", notes\lp1-missions.md "LP1's Energy Gun in s111 (Wp03)".
// Scenario: scenarios\suite\s111_energy_gun.py (tag energygun).
#include "../lpc.h"
#include "mission.h"
#include "lp1_wp03.h"
#include "lp1_teng.h"   // HostRule (the ARSENAL host rule)
#include "../lp2_locks.h"
#include "../liveunit.h"
#include "../lpc_lock.h"   // team/locks
#include <vector>
#include <string>
#include <cstdio>
#include <cstring>
#include <cstdint>

bool Lp1FxLoadResList(const char* rel);                      // lp1_fx.cpp
void* Lp1FxSpawnOn(const char* efl, void* parent, int joint);
bool Lp1FxUnitLive(void* u);
void Lp1FxEnd(void* u);
bool Lp1BossStageUp();                                       // lp1_boss.cpp: an LP1 stage is up

namespace {

using u8 = unsigned char;

int g_on = 1;
bool g_patched = false, g_tables = false;
volatile long g_locks = 0, g_fires = 0, g_dry = 0, g_cost = 0;
float g_lastCost = 0.f;
u8* g_lastTarget = nullptr;   // raw, log / door only

template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
template <class T> bool Wr(void* p, T v) {
    __try { *(T*)p = v; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

bool PatchByte(uintptr_t a, u8 expect1, u8 expect2, u8 want, const char* what) {
    u8 cur = 0;
    if (!Rd((void*)a, &cur) || (cur != expect1 && cur != expect2 && cur != want)) {
        Log("lp1 wp03: %s at %08X: byte %02X, not the expected %02X: left alone", what, (unsigned)a, cur, expect1);
        return false;
    }
    if (cur == want) return true;
    DWORD old = 0;
    if (!VirtualProtect((void*)a, 1, PAGE_EXECUTE_READWRITE, &old)) return false;
    *(volatile u8*)a = want;
    VirtualProtect((void*)a, 1, old, &old);
    FlushInstructionCache(GetCurrentProcess(), (void*)a, 1);
    return true;
}

// spawnWp 0x00F82BD0: MOVZX EAX,[ESI+1A]; DEC EAX; CMP EAX,0xE; JA keep; MOVZX EAX,[EAX+0xF82C9C]; JMP [EAX*4+0xF82C84]
// cases 0..4 write 0x10 / 0x12 / 0x14 / 0x13 / 0x11, case 5 = 0x00F82C62 (keep, call spawnWpPickup).
constexpr uintptr_t kIdxModel3 = 0x00F82C9C + 2;   // model 3 -> case 2 (0x14)
constexpr uintptr_t kImm14 = 0x00F82C55;           // MOV byte ptr [ESI+0x1A],0x14 (C6 46 1A 14): the immediate
constexpr uintptr_t kJmpTab = 0x00F82C84;

// lp1gun: model 3 stays (LP2's uWp03); else model 3 (and 6) become 0x34 = LP2's plasma gun uWp34 (resident), never
// uWp14 (not loaded on LP1 stages: its resource check would wait forever, the uWp05 hang)
bool g_lp1gun = true;
bool PatchSpawnWp(bool lp1gun) {
    uintptr_t keep = 0;
    if (!Rd((void*)(kJmpTab + 5 * 4), &keep) || keep != 0x00F82C62) {
        Log("lp1 wp03: spawnWp jump table case 5 = %08X, not 00F82C62 (another exe?): no patch", (unsigned)keep);
        return false;
    }
    bool ok = PatchByte(kIdxModel3, 2, 5, lp1gun ? 5 : 2, "spawnWp model 3 index") &&
              PatchByte(kImm14, 0x14, 0x34, lp1gun ? 0x14 : 0x34, "spawnWp 3 / 6 -> 0x14 immediate");
    if (ok) g_lp1gun = lp1gun;
    return ok;
}
// The ARSENAL host rule (Modifiers: Full / LP1 only / LP2 only; [Rules] Arsenal, a co-op guest gets the host's): the
// energy gun is an LP1 weapon, so "LP2 only" places LP2's plasma gun instead (uWp32 variant 2, lp1_match.cpp PlasmaGun; the closest LP2 weapon, the old
// stand-in). Read at install and once a second on LP1 stages: it applies to the pickups the next stage load makes.
bool WantLp1Gun() {
    if (!g_on) return false;
    std::string v = HostRule("Arsenal");
    for (auto& c : v) c = (char)tolower((unsigned char)c);
    return v.find("lp2") == std::string::npos;
}

// ---- LP2's uWp03 data that LP2's global_prop files never fill (all zero: the weapon's life 0 = it dies on its first
// update, no lock-on scores) and the shell rows LP2 retuned. Written with LP1's values (own reads of LostPlanetDX10,
// numbers only; layouts: notes\engine\weapons.md "LP1's Energy Gun (Wp03)").
constexpr uintptr_t kVtWp03 = 0x01526958;          // uWp03 vtable (LP2)
constexpr uintptr_t kWpParam = 0x018802E0;         // uWp03::MyDTI::newInstance -> vfunc_404(this, table, 1): 3 rows x 0x54
constexpr uintptr_t kDistTbl = 0x0188704C;         // uWp03 vfunc_52 0x00C8D9F0: weapon +0x2188 (4 x (limit, score))
constexpr uintptr_t kAngTbl = 0x01881738;          // weapon +0x218C
constexpr uintptr_t kShellTbl = 0x01896D28;        // "Shell04HitParamTbl[WP03_BULLET_LV1 ..LV2_EN]": 6 rows x 0x68

// LP1 uWp03 param record 0x00CAFA28 (3 rows x 0x4C: single / online / enemy) in LP2's 0x54 layout:
// +0x00 category 2 (LP1: 0 MG, 1 shotgun, 2 energy, 3 rocket, 4 rifle; LP2 the same numbers), +0x05 flags 0x09
// (bit 0x08 = lock-on weapon, LP1 0x006D4420 / LP2 0x0093F730), +0x17 2, +0x18 pellets 1, +0x1A 10 / 13 / 24 (shot
// interval), +0x1C lock range 8000, +0x20 lock cone 12 deg, +0x24 / +0x28 life 100000, +0x30 / +0x32 / +0x34 -1
// (pickup, magazine, maximum: no rounds, it runs on T-ENG), +0x36 reload 0, +0x3E 50, LP1 +0x40..+0x49 -> LP2 +0x42..
// +0x4B (LP2 inserted 2 bytes; checked on the MG / shotgun / rocket rows of both games). LP2-only +0x38 / +0x4C from
// LP2's own energy weapon uWp34 (0x0187E108).
void BuildWpRow(u8* r, short interval) {
    memset(r, 0, 0x54);
    *(uint32_t*)(r + 0x00) = 2;
    *(uint32_t*)(r + 0x04) = 0x00010900;
    *(uint32_t*)(r + 0x14) = 0x02000000;
    *(short*)(r + 0x18) = 1;
    *(short*)(r + 0x1A) = interval;
    *(float*)(r + 0x1C) = 8000.f;
    *(float*)(r + 0x20) = 12.f;
    *(uint32_t*)(r + 0x24) = 100000;
    *(uint32_t*)(r + 0x28) = 100000;
    *(uint32_t*)(r + 0x30) = 0xFFFFFFFF;
    *(uint32_t*)(r + 0x34) = 0x0000FFFF;
    *(uint32_t*)(r + 0x38) = 0x0000000F;
    *(uint32_t*)(r + 0x3C) = 0x00320000;
    *(uint32_t*)(r + 0x40) = 0x00010000;   // LP1 +0x40 01 00 -> LP2 +0x42
    *(uint32_t*)(r + 0x44) = 0x88B8D6D8;   // LP1 +0x42 0xD6D8, +0x44 0x88B8
    *(uint32_t*)(r + 0x48) = 0x0200000A;   // LP1 +0x46 0x000A, +0x48 00 02
    *(uint32_t*)(r + 0x4C) = 0x00000708;
}

// LP1 shot rows 0x00CB5D58 (0x50 each) -> LP2 rows (0x68): +0x00 damage (LP2 float, LP1 int / 10), +0x04..+0x1F the
// same, LP1 +0x20 (target word) -> +0x28, +0x24 (falloff k) -> +0x2C, LP2 +0x30 / +0x34 1.0, LP1 +0x28.. -> +0x40..
// (life in LP1 frames, hit radius, speed per frame, 0, 0, 0, homing turn deg per update, cone deg, re-aim frames).
struct ShotRow { int dmg; uint32_t w04, w08; float weak; uint32_t w18, w1C, target; float life, radius, speed, turn, cone, reaim; };
const ShotRow kShots[6] = {
    {200, 0x001E00C8, 0, 20.f, 0x00000001, 0x400, 0x02, 180.f, 15.f, 80.f, 60.f, 90.f, 3.f},    // level 1, you
    { 80, 0x001E003C, 0, 20.f, 0x00000001, 0x004, 0x02, 180.f, 15.f, 80.f, 60.f, 90.f, 3.f},    // level 1, online
    { 80, 0x001E003C, 0, 20.f, 0x00000001, 0x000, 0x02, 180.f, 15.f, 80.f, 60.f, 90.f, 3.f},    // level 1, enemy
    {750, 0x09C403E8, 0x00030003, 40.f, 0x00200001, 0x400, 0x20, 180.f, 35.f, 60.f, 60.f, 120.f, 3.f},   // level 2
    {450, 0x09C403E8, 0x00030003, 30.f, 0x00200001, 0x004, 0x20, 180.f, 35.f, 60.f, 60.f, 120.f, 3.f},
    {500, 0x09C403E8, 0x00030003, 30.f, 0x00200001, 0x000, 0x20, 180.f, 35.f, 80.f, 60.f, 120.f, 3.f},
};
void BuildShotRow(u8* r, const ShotRow& s) {
    memset(r, 0, 0x68);
    *(float*)(r + 0x00) = s.dmg / 10.f;
    *(uint32_t*)(r + 0x04) = s.w04;
    *(uint32_t*)(r + 0x08) = s.w08;
    *(float*)(r + 0x0C) = s.weak;
    *(uint32_t*)(r + 0x18) = s.w18;
    *(uint32_t*)(r + 0x1C) = s.w1C;
    *(uint32_t*)(r + 0x28) = s.target;
    *(float*)(r + 0x2C) = 0.f;
    *(float*)(r + 0x30) = 1.f;
    *(float*)(r + 0x34) = 1.f;
    *(float*)(r + 0x40) = s.life;
    *(float*)(r + 0x44) = s.radius;
    *(float*)(r + 0x48) = s.speed;
    *(float*)(r + 0x58) = s.turn;
    *(float*)(r + 0x5C) = s.cone;
    *(float*)(r + 0x60) = s.reaim;
}

bool WriteData(void* dst, const void* src, size_t n) {
    __try { if (memcmp(dst, src, n)) memcpy(dst, src, n); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

bool WriteTables() {
    u8 rows[3 * 0x54];
    const short interval[3] = {10, 13, 24};   // LP1 rows single / online / enemy (+0x1A)
    for (int i = 0; i < 3; i++) BuildWpRow(rows + i * 0x54, interval[i]);
    const float dist[8] = {500.f, 7.f, 1500.f, 5.f, 3000.f, 3.f, 5000.f, 1.f};   // LP1 0x00BBA748
    const float ang[8] = {3.f, 14.f, 5.f, 9.f, 7.f, 4.f, 10.f, 1.f};              // LP1 0x00BBA770
    u8 shots[6 * 0x68];
    for (int i = 0; i < 6; i++) BuildShotRow(shots + i * 0x68, kShots[i]);
    bool ok = WriteData((void*)kWpParam, rows, sizeof rows) && WriteData((void*)kDistTbl, dist, sizeof dist) &&
              WriteData((void*)kAngTbl, ang, sizeof ang) && WriteData((void*)kShellTbl, shots, sizeof shots);
    return ok;
}

// ---- lock-on: LP1 cThinkPlayer slot 56 0x006D4420 runs the energy gun's own search (slot 58 -> 60) every frame for a
// human holding it in the hand; LP2's port of that picker (cThinkPlayer::vfunc_48 0x0093F730, thiscall (unit), RET 4)
// has no case for model 3 (only 10 / 0x30 / 0x31 / 0x47), so the energy gun got the plain reticle target. After LP2's
// picker: cThinkPlayer::vfunc_155 0x0093F680 (thiscall (unit, weapon, float range), RET 0xC) = LP2's port of LP1's
// search (best enemy within range / cone, distance + angle scores, LP1's tables above), which sets unit +0x16C0 /
// +0x16C4 (target, node) and the weapon's own +0x16C0 / +0x16C4.
using Pick_t = void(__fastcall*)(u8* think, void* edx, u8* unit);
using Search_t = void(__fastcall*)(u8* think, void* edx, u8* unit, u8* weapon, float range);
Pick_t oPick = nullptr;
constexpr uintptr_t kPick = 0x0093F730;
constexpr int kHand = 0x1688, kOwner = 0x2194, kParam = 0x2184, kCharge = 0x2116, kCat = 0x1F, kSide = 0xCD0;
constexpr int kEnergy = 0x18E4, kLockUnit = 0x16C0;

bool IsWp03(u8* w) {
    uintptr_t vt = 0; u8 st = 0;
    return w && Rd(w, &vt) && vt == kVtWp03 && Rd(w + 4, &st) && ((st & 7) == 1 || (st & 7) == 2);
}

void PinArchive();   // below

void SweepCharges();   // below

void __fastcall hkPick(u8* think, void* edx, u8* unit) {
    oPick(think, edx, unit);
    if (!g_on || !unit) return;
    SweepCharges();   // every frame, also in LP2 chapters (the mission frame runs on LP1 stages only)
    u8 cat = 0; u8* w = nullptr; u8* par = nullptr; float range = 0.f; void** vt = nullptr;
    if (!Rd(unit + kCat, &cat) || cat != 1 || !Rd(unit + kHand, &w) || !IsWp03(w)) return;
    PinArchive();
    if (!Rd(w + kParam, &par) || !par || !Rd(par + 0x1C, &range) || !(range > 0.f) || !Rd(think, &vt) || !vt) return;
    Search_t search = (Search_t)vt[155];
    Lp2LockSnap snap;
    __try { search(think, nullptr, unit, w, range); }
    __except (Lp2LockFault(GetExceptionCode(), snap, "lp1_wp03.cpp:hkPick")) { return; }
    u8* t = nullptr;
    if (Rd(unit + kLockUnit, &t) && t) { if (t != g_lastTarget) InterlockedIncrement(&g_locks); g_lastTarget = t; }
    else g_lastTarget = nullptr;
}

// ---- the shot: LP1 fires only for a holder that is an enemy or has T-ENG (vfunc_347 0x0084F0F0, holder +0x1224 != 0)
// and charges it 2 (level 1) / 12 (level 2) T-ENG offline (uWeapon::vfunc_376 0x00843590, model 3; online 20 / 120)
// times its frame step: real LP1 on PC runs at its 120 Hz cap (step 0.25, lp1_teng.cpp), so a shot costs 0.5 / 3.0
// (measured on LP1b 2026-12-02: a level-2 shot took 2.9 T-ENG on top of the 3 / s drain). LP2's port
// (uWp03::vfunc_356 0x00C8DD70, thiscall, plain RET) fires always and has no model-3 cost (uWeapon::vfunc_418
// 0x00C78960).
using Fire_t = void(__fastcall*)(u8* w, void* edx);
Fire_t oFire = nullptr;
constexpr uintptr_t kFire = 0x00C8DD70;

void __fastcall hkFire(u8* w, void* edx) {
    if (!g_on) { oFire(w, edx); return; }
    WriteTables();   // cheap compare; the shell rows can be reloaded with LP2's global properties
    u8* h = nullptr; u8 side = 0, level = 0; float e = 0.f;
    Rd(w + kOwner, &h);
    Rd(w + kCharge, &level);
    bool human = h && Rd(h + kSide, &side) && side != 3 && Rd(h + kEnergy, &e);
    if (human && !(e > 0.f)) {
        // LP1 with no T-ENG: no shell, no flash, no sound; the weapon still leaves the shot state (phase 7, the
        // charge sounds stopped through slot 361 = LP1's 353).
        Wr<u8>(w + 0x21E0, 0);
        Wr<u8>(w + 0x1B, 7);
        void** vt = nullptr;
        if (Rd(w, &vt) && vt) {
            Lp2LockSnap snap;
            __try { ((void(__fastcall*)(u8*, void*))vt[0x5A4 / 4])(w, nullptr); }
            __except (Lp2LockFault(GetExceptionCode(), snap, "lp1_wp03.cpp:hkFire stop")) {}
        }
        InterlockedIncrement(&g_dry);
        return;
    }
    oFire(w, edx);
    InterlockedIncrement(&g_fires);
    if (human) {
        float cost = level >= 2 ? 3.f : 0.5f;   // LP1's 12 / 2 x its 120 Hz step
        float v = e - cost;
        Wr<float>(h + kEnergy, v < 0.f ? 0.f : v);
        g_lastCost = cost;
        InterlockedIncrement(&g_cost);
    }
}

// ---- LP1's effects and sounds (lpc\fx\wp03 + lpc\voice\sound\WP_0300P / SH_0403P from work\lp1-port\lp1_wp03.py).
// LP2's port asks its effect providers for them (FUN_00847050 thiscall (mgr; unit, idx, sub, info, flag), RET 0x14;
// FUN_00847270 (mgr; unit, idx, info, flag), RET 0x10): uWp03 0x40 sub 0 charge start / sub 1 charged, 0x41 sub
// level shot, 0x42 an extra muzzle effect; uShell04 types 0..5: 0x46 / 0x47 its trail, 0x48 / 0x49 the hit (surface
// vfunc_93, unit vfunc_94). LP2's own uWp03 provider names effects LP2 doesn't ship and the shell's are LP2's own
// green remakes (sh30 provider "shl_sh04_ikd_enegun_tama1/2", "hit_sh04_ikd_enegun_chaku1/2"), and LP2's port has no
// SE at all. On LP1 stages these requests make LP1's sets / SEs instead (see the moments in lp1_wp03.py's doc);
// LP2's are not made. [LP1Test] EnergyGunLook=0 keeps LP2's.

int g_look = 1;
volatile long g_fx = 0, g_se = 0, g_lp2fx = 0;
constexpr uintptr_t kVtShell04 = 0x01614990, kProvA = 0x00847050, kProvB = 0x00847270;
constexpr int kMuzzleJoint = 1;                 // LP1 weapon +0x1924 = 1 (uWp03 vfunc_52), LP2 mMuzzleJntNo +0x2102 = 1
constexpr int kShellType = 0x13D8;              // uShellBase mShellType (row 0..5)
using ProvA_t = void*(__fastcall*)(void* mgr, void* edx, u8* unit, int idx, int sub, float* info, int flag);
using ProvB_t = void*(__fastcall*)(void* mgr, void* edx, u8* unit, int idx, float* info, int flag);
ProvA_t oProvA = nullptr;
ProvB_t oProvB = nullptr;

const char* const kFx[8] = {"lpc\\fx\\wp03\\charge", "lpc\\fx\\wp03\\charged", "lpc\\fx\\wp03\\shot1", "lpc\\fx\\wp03\\shot2",
                            "lpc\\fx\\wp03\\tama1", "lpc\\fx\\wp03\\tama2", "lpc\\fx\\wp03\\hit1", "lpc\\fx\\wp03\\hit2"};
enum { FX_CHARGE, FX_CHARGED, FX_SHOT1, FX_SHOT2, FX_TAMA1, FX_TAMA2, FX_HIT1, FX_HIT2 };

// SEs: LP1's positional banks (lp1_objsfx.cpp's way: sSound 0x00577060 at a position, stop 0x005776E0 by owner)
BYTE** const kSound = (BYTE**)0x0185289C;
BYTE** const kPlanetResource = (BYTE**)0x018D0CCC;
BYTE* const kSreqDti = (BYTE*)0x018E19F0;
BYTE* const kSpacDti = (BYTE*)0x018E241C;
using GetResource_t = BYTE*(__fastcall*)(BYTE* self, void* edx, BYTE* dti, const char* path, uint32_t flags);
using SePlayAt_t = void(__fastcall*)(BYTE* snd, void* edx, BYTE* res, int req, int owner, const float* pos, int a5, int a6);
using SeStop_t = void(__fastcall*)(BYTE* snd, void* edx, BYTE* res, int req, int owner, int flag);
BYTE* g_bankWp = nullptr;   // our own references (getResource), kept for the session
BYTE* g_bankSh = nullptr;
BYTE* g_bankWater = nullptr;   // LP1's EF_WATER (lp1_se3d.py: lpc\voice\sound\EF_WATERP)
bool g_banksTried = false;

bool NativeFile(const std::string& rel) {
    std::wstring w(rel.begin(), rel.end());
    DWORD a = GetFileAttributesW((g_gameDir + L"\\nativePC\\" + w).c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}
BYTE* RawGet(BYTE* dti, const char* path) {
    Lp2LockSnap snap;
    __try { BYTE* sr = *kPlanetResource; return sr ? ((GetResource_t)0x0049FE10)(sr, nullptr, dti, path, 1) : nullptr; }
    __except (Lp2LockFault(GetExceptionCode(), snap, "lp1_wp03.cpp:RawGet")) { return nullptr; }
}
BYTE* LoadBank(const char* path) {
    if (!NativeFile(std::string(path) + ".spc") || !NativeFile(std::string(path) + ".srq") || !RawGet(kSpacDti, path)) return nullptr;
    return RawGet(kSreqDti, path);
}
// ---- carried across stages (Chris 2026-12-02: "i want guns to carry over, especially if were doing loadouts too";
// LP2 keeps a picked-up gun in your loadout record, LP1 would not). Only s111's unit archive has uWp03's files, so at
// the next stage (s104 ...) LP2's respawn made no gun: slot 0 empty, the record lost it. Once anyone holds a uWp03 we
// keep our own reference to LP2's arcLp2Xml\autoArc\uWp03 archive (model, collision, vibration, provider: 150 KB)
// for the rest of the session, as LP2 keeps its resident classes (the ScrList mType 39 handler loads archives the
// same way: getResource(rArchive, path, 1)).
BYTE* const kArchiveDti = (BYTE*)0x018E1030;   // rArchive::DTI
BYTE* g_pin = nullptr;
bool g_pinTried = false;
BYTE* RawGet(BYTE* dti, const char* path);
void PinArchive() {
    if (g_pinTried) return;
    g_pinTried = true;
    g_pin = RawGet(kArchiveDti, "arcLp2Xml\\autoArc\\uWp03");
    Log("lp1 wp03: arcLp2Xml\\autoArc\\uWp03 kept resident (carried to other stages): %s", g_pin ? "ok" : "FAILED");
}

void Banks() {
    if (g_banksTried) return;
    g_banksTried = true;
    g_bankWp = LoadBank("lpc\\voice\\sound\\WP_0300P");
    g_bankSh = LoadBank("lpc\\voice\\sound\\SH_0403P");
    g_bankWater = LoadBank("lpc\\voice\\sound\\EF_WATERP");
    Log("lp1 wp03: SE banks WP_0300P %s, SH_0403P %s", g_bankWp ? "ok" : "missing (lp1_wp03.py)", g_bankSh ? "ok" : "missing (lp1_wp03.py)");
}
void PlaySe(BYTE* bank, int req, const void* owner, const float* p) {
    if (!bank || !p) return;
    Lp2LockSnap snap;
    __try {
        BYTE* s = *kSound;
        if (!s) return;
        float q[4] = {p[0], p[1], p[2], 0.f};
        ((SePlayAt_t)0x00577060)(s, nullptr, bank, req, (int)(uintptr_t)owner, q, 0, 0);
        InterlockedIncrement(&g_se);
    } __except (Lp2LockFault(GetExceptionCode(), snap, "lp1_wp03.cpp:PlaySe")) {}
}
void StopSe(BYTE* bank, int req, const void* owner) {
    if (!bank) return;
    Lp2LockSnap snap;
    __try { BYTE* s = *kSound; if (s) ((SeStop_t)0x005776E0)(s, nullptr, bank, req, (int)(uintptr_t)owner, 1); }
    __except (Lp2LockFault(GetExceptionCode(), snap, "lp1_wp03.cpp:StopSe")) {}
}
bool Pos(const u8* u, float* p) {
    __try { p[0] = *(float*)(u + 0x30); p[1] = *(float*)(u + 0x34); p[2] = *(float*)(u + 0x38); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

bool g_resLoaded = false;
void* SpawnOn(int which, u8* parent, int joint) {
    if (!g_resLoaded) { g_resLoaded = true; Lp1FxLoadResList("lpc\\fx\\wp03\\wp03_fx.txt"); }
    void* fx = Lp1FxSpawnOn(kFx[which], parent, joint);
    if (fx) InterlockedIncrement(&g_fx);
    return fx;
}
// an effect at a world position, not parented (the shell's trail follows its shell from hkShellUpdate; a hit stays)
void* SpawnAt(int which, u8* around, const float* pos, const float* quat) {
    void* fx = SpawnOn(which, around, 0);
    if (!fx) return nullptr;
    __try {
        *(void**)((u8*)fx + 0x24) = nullptr;
        float* p = (float*)((u8*)fx + 0x30); p[0] = pos[0]; p[1] = pos[1]; p[2] = pos[2];
        if (quat) { float* q = (float*)((u8*)fx + 0x40); for (int i = 0; i < 4; i++) q[i] = quat[i]; }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    return fx;
}

struct Charge { LiveUnit wp; LiveUnit fx[2]; bool se10 = false, se12 = false; };
struct Trail { LiveUnit shell; LiveUnit fx; int water = -1; };   // water: -1 unknown, 0 above, 1 in
std::vector<Charge> g_charges;
std::vector<Trail> g_trails;
// Squad7 team/locks 2026-12-24: not game thread only. Provider requests (OnGun / OnShell), the shell update and the
// player think (hkPick -> SweepCharges) run on LP2's move workers (hook thread count: 5-6 threads each), OnFrame on the
// game thread: g_charges / g_trails only under g_chLock, effects and SEs ended / played after letting go of it.
LpcLock g_chLock;

void EndCharge(Charge& c) {
    for (LiveUnit& f : c.fx) if (u8* u = f.getQuick()) Lp1FxEnd(u);
    const void* owner = c.wp.raw();
    if (c.se10) StopSe(g_bankWp, 10, owner);
    if (c.se12) StopSe(g_bankWp, 12, owner);
    c.se10 = c.se12 = false;
}
Charge* ChargeOf(u8* w, bool make) {   // caller holds g_chLock; the pointer is good only while it does
    for (Charge& c : g_charges) if (c.wp.is(w)) return &c;
    if (!make) return nullptr;
    g_charges.push_back(Charge());
    g_charges.back().wp.set(w);
    return &g_charges.back();
}
// LP1 ends the charge effects with the weapon's synchro bit 2 (set every charging frame, vfunc_339) and stops SEs 10 /
// 12 in vfunc_353 (from the shot and from vfunc_340): here, once the weapon has left the charging phase (6)
void SweepCharges() {
    std::vector<Charge> endC;
    std::vector<LiveUnit> endT;
    {
        LpcHold h(g_chLock);
        for (size_t i = 0; i < g_charges.size();) {
            Charge& c = g_charges[i];
            u8* w = c.wp.getQuick();
            u8 phase = 0;
            if (w && Rd(w + 0x1B, &phase) && phase == 6) { i++; continue; }
            endC.push_back(c);
            g_charges.erase(g_charges.begin() + i);
        }
        for (size_t i = 0; i < g_trails.size();) {
            if (g_trails[i].shell.getQuick()) { i++; continue; }
            endT.push_back(g_trails[i].fx);
            g_trails.erase(g_trails.begin() + i);
        }
    }
    for (Charge& c : endC) EndCharge(c);
    for (LiveUnit& f : endT) if (u8* x = f.getQuick()) Lp1FxEnd(x);
}
// a copy of w's charge to end outside the lock; the kept one has nothing left to end (as EndCharge leaves it)
bool TakeCharge(u8* w, Charge* out) {
    LpcHold h(g_chLock);
    Charge* c = ChargeOf(w, false);
    if (!c) return false;
    *out = *c;
    c->fx[0].clear(); c->fx[1].clear();
    c->se10 = c->se12 = false;
    return true;
}

bool Ours(u8* unit, bool* shell) {
    uintptr_t vt = 0;
    if (!g_on || !g_look || !unit || !Rd(unit, &vt)) return false;
    if (vt == kVtWp03) { *shell = false; return true; }   // only LP1 stages place it; carried into an LP2 chapter it keeps LP1's look
    if (vt == kVtShell04) {
        u8 t = 0xFF;
        *shell = true;
        return Rd(unit + kShellType, &t) && t <= 5;   // rows 0..5 = uWp03's shots (LP2's own plasma gun uses 6..)
    }
    return false;
}

void OnGun(u8* w, int idx, int sub) {
    Banks();
    float p[3] = {};
    Pos(w, p);
    if (idx == 0x40 && sub == 0) {             // charge start (LP1 vfunc_338: 0x2000040, SE 10)
        void* f = SpawnOn(FX_CHARGE, w, kMuzzleJoint);
        PlaySe(g_bankWp, 10, w, p);
        LpcHold h(g_chLock);
        Charge* c = ChargeOf(w, true);
        if (f) c->fx[0].set(f);
        c->se10 = true;
    } else if (idx == 0x40 && sub == 1) {      // charged (vfunc_339: 0x2000041, SEs 11 + 12)
        void* f = SpawnOn(FX_CHARGED, w, kMuzzleJoint);
        PlaySe(g_bankWp, 11, w, p);
        PlaySe(g_bankWp, 12, w, p);
        LpcHold h(g_chLock);
        Charge* c = ChargeOf(w, true);
        if (f) c->fx[1].set(f);
        c->se12 = true;
    } else if (idx == 0x41) {                  // the shot (vfunc_347: 0x2000042 / 43, SE 0 / 1)
        Charge c;
        if (TakeCharge(w, &c)) EndCharge(c);
        SpawnOn(sub ? FX_SHOT2 : FX_SHOT1, w, kMuzzleJoint);
        PlaySe(g_bankWp, sub ? 1 : 0, w, p);
    }                                          // 0x42: LP2's extra muzzle effect, nothing in LP1
}
volatile long g_water = 0;
// LP1's water: pointInWater asks the stage's OceanWater (s104 / s131 at y -21000, s102 / s105 / s106 at -18000, s141):
// lpc\wp03\water.txt (lp1_wp03.py) = its rectangle and height per stage; a point under it is in water. LP2's own water
// test (below) covers LP2's areas (it reports nothing on LP1 stages: 1-08 has no water).
struct Water { char stage[8]; float x0, z0, x1, z1, y; };
std::vector<Water> g_waters;
bool g_watersRead = false;
bool Lp1InWater(const float* p, float* surface = nullptr) {
    if (!g_watersRead) {
        g_watersRead = true;
        std::wstring f = g_gameDir + L"\\nativePC\\lpc\\wp03\\water.txt";
        if (FILE* fh = _wfopen(f.c_str(), L"rb")) {
            char line[256];
            Water w = {};
            while (fgets(line, sizeof line, fh))
                if (sscanf_s(line, "water %7s %f %f %f %f %f", w.stage, (unsigned)sizeof w.stage, &w.x0, &w.z0, &w.x1, &w.z1, &w.y) == 6)
                    g_waters.push_back(w);
            fclose(fh);
        }
    }
    std::string st = Lp1MissionStage();
    for (const Water& w : g_waters)
        if (st == w.stage && p[0] >= w.x0 && p[0] <= w.x1 && p[2] >= w.z0 && p[2] <= w.z1) {
            if (surface) *surface = w.y;
            if (p[1] <= w.y) return true;
        }
    return false;
}
bool InWater(const float* p) {
    if (Lp1InWater(p)) return true;
    float q[4] = {p[0], p[1], p[2], 0.f};
    Lp2LockSnap snap;
    __try {   // thiscall on g_sGameManager (0x018520C0): uShell04::vfunc_94 loads ECX from it before the call
        void* gm = *(void**)0x018520C0;
        return gm && ((char(__fastcall*)(void*, void*, float*))0x007FCDE0)(gm, nullptr, q) != 0;
    }
    __except (Lp2LockFault(GetExceptionCode(), snap, "lp1_wp03.cpp:InWater")) { return false; }
}
void OnShell(u8* sh, int idx, const float* info) {
    Banks();
    u8 t = 0;
    Rd(sh + kShellType, &t);
    bool lv2 = t >= 3;
    if (idx == 0x46 || idx == 0x47) {          // its trail (LP1 0x0090B9F0: 0xB00001A / 1B on the shell)
        float p[3] = {}, q[4] = {0, 0, 0, 1};
        Pos(sh, p);
        Rd(sh + 0x40, &q[0]); Rd(sh + 0x44, &q[1]); Rd(sh + 0x48, &q[2]); Rd(sh + 0x4C, &q[3]);
        if (void* f = SpawnAt(lv2 ? FX_TAMA2 : FX_TAMA1, sh, p, q)) {
            Trail tr; tr.shell.set(sh); tr.fx.set(f);
            LpcHold h(g_chLock);
            g_trails.push_back(tr);
        }
    } else if ((idx == 0x48 || idx == 0x49) && info) {   // a hit (vfunc_42 / 43: sh0402 / sh0403, SH_0403 SE 0 / 1)
        float p[3] = {info[0], info[1], info[2]};
        SpawnAt(lv2 ? FX_HIT2 : FX_HIT1, sh, p, nullptr);
        PlaySe(g_bankSh, lv2 ? 1 : 0, sh, p);
        // LP1 vfunc_42 / 43: a hit in water (pointInWater 0x00657E20) also plays EF_WATER 0x1C. Ours asks LP2's own
        // water test (0x007FCDE0, thiscall on g_sGameManager (pos), RET 4: under the area's water surface), the one
        // uShell04 uses itself
        if (InWater(p)) { PlaySe(g_bankWater, 0x1C, sh, p); InterlockedIncrement(&g_water); }
        u8* tgt = nullptr;
        Rd(sh + 0x1194, &tgt);  // uCharacter mpTarget[0] (vfunc_99: the lock target it homes on)
        Lp1MissionLog("wp03: level-%d shell hit at (%.0f, %.0f, %.0f), %s (homing on %p)", lv2 ? 2 : 1, p[0], p[1], p[2],
                      idx == 0x48 || idx == 0x49 ? "surface or unit" : "?", tgt);
    }
}

void* __fastcall hkProvA(void* mgr, void* edx, u8* unit, int idx, int sub, float* info, int flag) {
    bool shell = false;
    if (!Ours(unit, &shell)) return oProvA(mgr, edx, unit, idx, sub, info, flag);
    if (!shell) OnGun(unit, idx, sub);
    else if (idx != 3) OnShell(unit, idx, info);
    else return oProvA(mgr, edx, unit, idx, sub, info, flag);   // idx 3: LP2's shield spark on a guarded unit
    InterlockedIncrement(&g_lp2fx);
    return nullptr;
}
void* __fastcall hkProvB(void* mgr, void* edx, u8* unit, int idx, float* info, int flag) {
    bool shell = false;
    if (!Ours(unit, &shell)) return oProvB(mgr, edx, unit, idx, info, flag);
    if (!shell) OnGun(unit, idx, 0);
    else OnShell(unit, idx, info);
    InterlockedIncrement(&g_lp2fx);
    return nullptr;
}

// uShell04::vfunc_53 0x00E002C0 (thiscall, plain RET, returns a state): after it, the shell's trail effect takes the
// shell's place and turn
using ShellUpd_t = int(__fastcall*)(u8* sh, void* edx);
ShellUpd_t oShellUpd = nullptr;
void FollowShell(u8* f, const u8* sh) {   // (own function: __try can't sit next to hkShellUpd's lock guards)
    __try { memcpy(f + 0x30, sh + 0x30, 12); memcpy(f + 0x40, sh + 0x40, 16); } __except (EXCEPTION_EXECUTE_HANDLER) {}
}
int __fastcall hkShellUpd(u8* sh, void* edx) {
    int r = oShellUpd(sh, edx);
    LiveUnit fx;
    int water = -1;
    {
        LpcHold h(g_chLock);
        auto t = g_trails.begin();
        while (t != g_trails.end() && !t->shell.is(sh)) ++t;
        if (t == g_trails.end()) return r;
        fx = t->fx; water = t->water;
    }
    if (u8* f = fx.getQuick()) FollowShell(f, sh);
    // LP1 vfunc_44: a shell crossing the water surface plays EF_WATER 0x14 at the surface + 20 and 0x1F at the surface
    // - 20 (and a splash effect, kind 9 through 0x0090B0B0: not made)
    float p[3] = {};
    if (Pos(sh, p)) {
        float surf = -1e30f;
        int in = Lp1InWater(p, &surf) ? 1 : 0;
        if (water == 0 && in == 1 && surf > -1e29f) {
            float a[3] = {p[0], surf + 20.f, p[2]}, b[3] = {p[0], surf - 20.f, p[2]};
            Banks();
            PlaySe(g_bankWater, 0x14, sh, a);
            PlaySe(g_bankWater, 0x1F, sh, b);
            InterlockedIncrement(&g_water);
        }
        LpcHold h(g_chLock);   // (Squad7 team/locks: the trail list may have changed while the SEs played)
        for (Trail& t : g_trails) if (t.shell.is(sh)) { t.water = in; break; }
    }
    return r;
}

// ---- its name: LP2's battle-message weapon name (uBattleMessage::formatLine -> 0x008B0570, stdcall (char* out, int id),
// RET 8: MsgCommon group 0x16 entry id, "UNKNOWN WEAPON" above 0xC9) has no entry for uWp03, so the pickup notice
// said "Equipped / UNKNOWN WEAPON" (and our HUD learned that as the gun's name). LP1's HUD calls it "Energy Gun", as
// LP2's own MsgCommon entry 3 of that group (LP2's homing machine gun of the same name): on LP1 stages, while you
// carry a uWp03, an unknown id is shown as entry 3.
using WpName_t = int(__stdcall*)(char* out, int id);
WpName_t oWpName = nullptr;
volatile long g_named = 0;
bool CarryWp03() {
    u8* me = nullptr;
    if (!Rd((void*)0x01852068, &me) || !me) return false;   // LP2's local player unit (lp1_teng.cpp)
    for (int i = 0; i < 8; i++) {
        u8* w = nullptr;
        if (Rd(me + kHand + 4 * i, &w) && IsWp03(w)) return true;
    }
    return false;
}
int __stdcall hkWpName(char* out, int id) {
    if (g_on && id > 0xC9 && CarryWp03()) {
        InterlockedIncrement(&g_named);
        return oWpName(out, 3);
    }
    return oWpName(out, id);
}

double g_ruleAt = 0;
void OnFrame(const char*, double now, float) {
    SweepCharges();
    if (now - g_ruleAt >= 1.0 || now < g_ruleAt) {
        g_ruleAt = now;
        bool want = WantLp1Gun();
        if (want != g_lp1gun && PatchSpawnWp(want))
            Lp1MissionLog("wp03: ARSENAL rule -> energy gun pickups from the next stage load: %s", want ? "LP1's (uWp03)" : "LP2's plasma gun (uWp34)");
    }
}
void OnUnload(const char*) {
    std::vector<Charge> endC;
    {
        LpcHold h(g_chLock);
        endC.swap(g_charges);
        g_trails.clear();   // their units go with the area
    }
    for (Charge& c : endC) EndCharge(c);
}

void OnLoad(const char* stage) {
    g_tables = WriteTables();
    Lp1MissionLog("wp03: %s: energy gun %s (spawnWp patch %s, LP1 tables %s); so far %ld lock-ons, %ld shots, %ld dry",
                  stage, g_lp1gun ? "LP2's uWp03 with LP1's rules" : "LP2's plasma gun uWp32/2 (EnergyGun=0 or ARSENAL LP2 only)", g_patched ? "on" : "FAILED",
                  g_tables ? "written" : "FAILED", g_locks, g_fires, g_dry);
}
const Lp1StageHook kHook = {"wp03", nullptr, OnLoad, OnFrame, nullptr, OnUnload};

}  // namespace

// lp1_redirect.cpp appends this to every LP1 table set: LP1's full-size wp03 textures on LP2's wp03 model
// ("" = [LP1Test] EnergyGun / EnergyGunLook off, or lp1_wp03.py not run)
std::string Lp1Wp03Tables() {
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    const char* t = "lpc\\wp03\\redirect_wp03.txt";
    std::wstring w(t, t + strlen(t));
    if (!GetPrivateProfileIntW(L"LP1Test", L"EnergyGun", 1, ini.c_str()) ||
        !GetPrivateProfileIntW(L"LP1Test", L"EnergyGunLook", 1, ini.c_str()) ||
        GetFileAttributesW((g_gameDir + L"\\nativePC\\" + w).c_str()) == INVALID_FILE_ATTRIBUTES)
        return "";
    return t;
}

bool Lp1Wp03IsLp1Gun() { return g_lp1gun; }   // lp1_match.cpp PlasmaGun: off = the energy gun's pickups become LP2's plasma gun (uWp32 variant 2)
bool Lp1Wp03Pin() { PinArchive(); return g_pin != nullptr; }

bool Lp1Wp03DoorGet(const char* name, double* v) {
    if (!strcmp(name, "on")) { *v = g_on; return true; }
    if (!strcmp(name, "patched")) { *v = g_patched ? 1 : 0; return true; }
    if (!strcmp(name, "lp1gun")) { *v = g_lp1gun ? 1 : 0; return true; }
    if (!strcmp(name, "tables")) { *v = g_tables ? 1 : 0; return true; }
    if (!strcmp(name, "locks")) { *v = (double)g_locks; return true; }
    if (!strcmp(name, "fires")) { *v = (double)g_fires; return true; }
    if (!strcmp(name, "dry")) { *v = (double)g_dry; return true; }
    if (!strcmp(name, "costs")) { *v = (double)g_cost; return true; }
    if (!strcmp(name, "lastCost")) { *v = g_lastCost; return true; }
    if (!strcmp(name, "fx")) { *v = (double)g_fx; return true; }
    if (!strcmp(name, "se")) { *v = (double)g_se; return true; }
    if (!strcmp(name, "lp2fx")) { *v = (double)g_lp2fx; return true; }
    if (!strcmp(name, "named")) { *v = (double)g_named; return true; }
    if (!strcmp(name, "pinned")) { *v = g_pin ? 1 : 0; return true; }
    if (!strcmp(name, "water")) { *v = (double)g_water; return true; }
    return false;
}

void Lp1Wp03Install() {
    static bool done;
    if (done) return;
    done = true;
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    g_on = GetPrivateProfileIntW(L"LP1Test", L"EnergyGun", 1, ini.c_str());
    g_patched = PatchSpawnWp(WantLp1Gun());
    if (g_on) {
        g_tables = WriteTables();
        HookCode((void*)kPick, (void*)hkPick, (void**)&oPick, "cThinkPlayer::vfunc_48 0x0093F730 (LP1 energy gun lock-on, Wp03)");
        HookCode((void*)kFire, (void*)hkFire, (void**)&oFire, "uWp03::vfunc_356 0x00C8DD70 (LP1 energy gun T-ENG rule, Wp03)");
        g_look = GetPrivateProfileIntW(L"LP1Test", L"EnergyGunLook", 1, ini.c_str());
        if (g_look) {
            HookCode((void*)kProvA, (void*)hkProvA, (void**)&oProvA, "effect provider request 0x00847050 (LP1 energy gun effects / SEs, Wp03)");
            HookCode((void*)kProvB, (void*)hkProvB, (void**)&oProvB, "effect provider request 0x00847270 (LP1 energy gun effects / SEs, Wp03)");
            HookCode((void*)0x00E002C0, (void*)hkShellUpd, (void**)&oShellUpd, "uShell04::vfunc_53 0x00E002C0 (LP1 energy shell trail, Wp03)");
        }
        HookCode((void*)0x008B0570, (void*)hkWpName, (void**)&oWpName, "battle message weapon name 0x008B0570 (Energy Gun, Wp03)");
    }
    Lp1MissionAddHook(&kHook);
    Log("lp1 wp03: [LP1Test] EnergyGun=%d (%s), spawnWp patch %s", g_on,
        g_on ? "LP1's energy gun pickups are LP2's uWp03" : "stand-in uWp34", g_patched ? "on" : "FAILED");
}
