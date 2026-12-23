// LP1 bosses on LP2's engine (Hive, 2026-11-02): the real s111 boss uAk40 and its Havok pieces.
//
// Root cause of the uAk40 crashes (wake, fight, death, area exit): LP2's left-over rock rain of uAk15 (uAk40's parent).
// uAk15::vfunc_485 0x00A74450 spawns a falling rock uOm862e (record 0x017BE530) every ~1 s with a random rotation
// q = (x, y, z, sqrt(1 - x*x - y*y - z*z)), x/y/z uniform in [0, 1): about half the time the sqrt is of a negative,
// and the whole quaternion is NaN. uOm862e::vfunc_52 0x00D56A50 (the rock's set-up) builds its Havok body from it:
// NaN transform -> NaN AABB -> the broadphase border (hkpWorld cinfo border mode 2 = remove entity) takes the body
// straight out again inside hkpWorld::addEntity 0x010683C0 (0x0108C230 -> 0x01096A30 -> removeEntity 0x01068510),
// and the factory's own removeReference then frees it. The rock keeps the freed pointer at +0xB50: Havok calls on
// it (velocity setters, removeBody in vfunc_96 when the rock breaks, the dtor) write into freed / reused memory
// (crashes in 0x0108DE70, 0x01068510, EIP 0). Fragments (uOm8634, capsule bodies) inherit the NaN.
// Fix: before the rock's set-up, a non-finite or non-unit rotation is replaced by a random yaw (LP1 stages only).
// [LP1Test] BossRockFix=0 turns it off.
//
// Death: LP2's uAk40 has no death of its own at life 0. Its act (2, '@') is the drop from the ceiling (uAk40::vfunc_96
// 0x00A747C0 -> 0x00A721C0: fall, land, get up, crawl), and only its last step requests act (4, 'A') through
// uCharacter::vfunc_58 0x009A9D70 (RET 8). 'A' (0x00A6E290) is the real death: it spawns the carcass (uOm4023, record
// 0x017BE690, via vfunc_324 0x00A72750), counts the kill (0x008D7A00) and, 120 frames later, removes the unit
// (uCharacterBase::vfunc_56: unit +0x18 = 2). On an LP1 floor the drop never "lands" (it waits in step 2 for the ground
// bits +0x2A8 & 5), so the dead boss lay there alive. Fix: life <= 0 for BossDeathDelay seconds (default 3) and the
// act isn't 'A' -> request (4, 'A') from the boss's own update, as LP2's code does; LP1's death flag mission [5]
// 0x2000000 (KIND 13 NO 6: opens s111's door uOm8300) is set at the same time. [LP1Test] BossDeath=0 turns it off. Diagnostics: [LP1Test] BossDiag=1 logs every body the compound / capsule
// factories return (0x0080E310 RET 0x28, 0x0080CE00 RET 0x2C) and every add that leaves the body out of the world.
#include "../lpc.h"
#include <intrin.h>
#include <cmath>
#include <cctype>
#include <cstring>
#include <algorithm>
#include <vector>
#include <string>

#include "mission.h"
#include "../lp2_locks.h"   // Hang 2026-11-25: Lp2LockSnap / Lp2LockFault
unsigned AreaExitCount();   // dev\warp.cpp (Map111 2026-12-02)
#include "../dev/cheats.h"   // VsMove2 2026-11-28: CheatGet("notarget")

bool Lp1TablesLoaded();   // lp1_redirect.cpp

namespace {

using Compound_t = BYTE*(__fastcall*)(void* self, void* edx, DWORD a1, DWORD a2, DWORD a3, DWORD a4, DWORD a5, DWORD a6,
                                     DWORD a7, DWORD a8, DWORD a9, DWORD a10);
using Capsule_t = BYTE*(__fastcall*)(void* self, void* edx, DWORD a1, DWORD a2, DWORD a3, DWORD a4, DWORD a5, DWORD a6,
                                    DWORD a7, DWORD a8, DWORD a9, DWORD a10, DWORD a11);
Compound_t oCompound;
Capsule_t oCapsule;
using AddEntity_t = BYTE*(__fastcall*)(BYTE* world, void* edx, BYTE* entity, DWORD activation);
AddEntity_t oAddEntity;
using RemoveEntity_t = void(__fastcall*)(BYTE* world, void* edx, BYTE* result, BYTE* entity);
RemoveEntity_t oRemoveEntity;
thread_local BYTE* t_adding;
volatile LONG g_queued;
bool g_diag;
bool g_rockFix = true;
volatile LONG g_rocksFixed;
using Setup_t = void(__fastcall*)(BYTE* self, void* edx);
Setup_t oRockSetup;
Setup_t oAk40Act94, oAk40Act96;    // uAk40::vfunc_94 0x00A747B0 / vfunc_96 0x00A747C0 (thiscall, plain RET)
using ReqAct_t = void(__fastcall*)(BYTE* self, void* edx, int group, int act);   // uCharacter::vfunc_58, RET 8
using GetLife_t = float(__thiscall*)(BYTE*);                                     // 0x009B6F80
const GetLife_t GetLife = (GetLife_t)0x009B6F80;
constexpr DWORD kAk40Vtable = 0x014331C8;
bool g_deathFix = true;
float g_deathDelay = 3.f;
struct DeadBoss { BYTE* unit; double since; bool requested; };
DeadBoss g_dead[8];
SRWLOCK g_deadLock = SRWLOCK_INIT;
volatile LONG g_deathsForced;
volatile LONG g_flagWanted;    // set from the unit's update (worker thread), applied on the game thread
volatile LONG g_logged;

void Describe(const char* what, BYTE* body, void* ret, DWORD layout, const float* pos) {
    if (InterlockedIncrement(&g_logged) > 400) return;
    DWORD vt = 0, mvt = 0, world = 0; WORD rc = 0;
    __try {
        if (body) { vt = *(DWORD*)body; rc = *(WORD*)(body + 6); world = *(DWORD*)(body + 8); mvt = *(DWORD*)(body + 0xE0); }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    float p[3] = {};
    __try { if (pos) { p[0] = pos[0]; p[1] = pos[1]; p[2] = pos[2]; } } __except (EXCEPTION_EXECUTE_HANDLER) {}
    DWORD off = 0;
    const char* sym = SymbolNear((DWORD)ret, &off);
    Log("lp1 boss diag: %s -> body %p vt %08X rc %u world %08X motion vt %08X thread %lu layout %08X at %.0f %.0f %.0f (from %s+0x%X)", what, body, vt,
        rc, world, mvt, GetCurrentThreadId(), layout, p[0], p[1], p[2], sym ? sym : "?", off);
}

BYTE* __fastcall hkCompound(void* self, void* edx, DWORD a1, DWORD a2, DWORD a3, DWORD a4, DWORD a5, DWORD a6, DWORD a7,
                            DWORD a8, DWORD a9, DWORD a10) {
    BYTE* b = oCompound(self, edx, a1, a2, a3, a4, a5, a6, a7, a8, a9, a10);
    Describe("compound 0x0080E310", b, _ReturnAddress(), a2, (const float*)a4);
    return b;
}
BYTE* __fastcall hkCapsule(void* self, void* edx, DWORD a1, DWORD a2, DWORD a3, DWORD a4, DWORD a5, DWORD a6, DWORD a7,
                           DWORD a8, DWORD a9, DWORD a10, DWORD a11) {
    BYTE* b = oCapsule(self, edx, a1, a2, a3, a4, a5, a6, a7, a8, a9, a10, a11);
    Describe("capsule 0x0080CE00", b, _ReturnAddress(), 0, (const float*)a6);
    return b;
}

// hkpWorld::addEntity 0x010683C0 (thiscall world, entity, activation; RET 8): with the world's critical-operations
// lock (+0x90) held it only queues the add (0x010680B0) and returns null, without a reference on the entity.
BYTE* __fastcall hkAddEntity(BYTE* world, void* edx, BYTE* entity, DWORD activation) {
    int lock = 0, pend = 0;
    __try { lock = *(int*)(world + 0x90); pend = *(int*)(world + 0x88); } __except (EXCEPTION_EXECUTE_HANDLER) {}
    if (lock && InterlockedIncrement(&g_queued) <= 200) {
        WORD rc = 0;
        __try { rc = *(WORD*)(entity + 6); } __except (EXCEPTION_EXECUTE_HANDLER) {}
        DWORD off = 0;
        const char* sym = SymbolNear((DWORD)_ReturnAddress(), &off);
        Log("lp1 boss diag: addEntity QUEUED (world %p lock %d pending %d) entity %p rc %u thread %lu (from %s+0x%X)", world,
            lock, pend, entity, rc, GetCurrentThreadId(), sym ? sym : "?", off);
    }
    BYTE* prev = t_adding;
    t_adding = entity;
    BYTE* r = oAddEntity(world, edx, entity, activation);
    t_adding = prev;
    DWORD w2 = 0; WORD rc2 = 0;
    __try { w2 = *(DWORD*)(entity + 8); rc2 = *(WORD*)(entity + 6); } __except (EXCEPTION_EXECUTE_HANDLER) {}
    if (!lock && !w2 && InterlockedIncrement(&g_queued) <= 200) {
        DWORD off = 0;
        const char* sym = SymbolNear((DWORD)_ReturnAddress(), &off);
        float pos[3] = {}, rot[12] = {};
        __try { memcpy(pos, entity + 0x120, 12); memcpy(rot, entity + 0xF0, 48); } __except (EXCEPTION_EXECUTE_HANDLER) {}
        Log("lp1 boss diag:   rot %g %g %g | %g %g %g | %g %g %g", rot[0], rot[1], rot[2], rot[4], rot[5], rot[6], rot[8], rot[9], rot[10]);
        Log("lp1 boss diag: addEntity: entity %p NOT in the world after the add (rc %u, pos %.2f %.2f %.2f m) thread %lu (from %s+0x%X)",
            entity, rc2, pos[0], pos[1], pos[2], GetCurrentThreadId(), sym ? sym : "?", off);
    }
    return r;
}

// hkpWorld::removeEntity 0x01068510 (thiscall world, bool* result, entity; RET 8)
void __fastcall hkRemoveEntity(BYTE* world, void* edx, BYTE* result, BYTE* entity) {
    if (t_adding && InterlockedIncrement(&g_queued) <= 200) {
        char line[900]; int k = 0;
        DWORD off = 0; const char* sym = SymbolNear((DWORD)_ReturnAddress(), &off);
        k += _snprintf_s(line + k, sizeof(line) - k, _TRUNCATE, " ret %s+0x%X; stack:", sym ? sym : "?", off);
        DWORD* sp = (DWORD*)_AddressOfReturnAddress();
        int found = 0;
        for (int i = 1; i < 400 && found < 10 && k < 860; i++) {
            DWORD v = 0;
            __try { v = sp[i]; } __except (EXCEPTION_EXECUTE_HANDLER) { break; }
            if (v < 0x00401000 || v >= 0x0135E000) continue;
            sym = SymbolNear(v, &off);
            k += _snprintf_s(line + k, sizeof(line) - k, _TRUNCATE, " [%d]%08X %s+0x%X", i, v, sym ? sym : "?", off);
            found++;
        }
        Log("lp1 boss diag: removeEntity %p DURING the add of %p:%s", entity, t_adding, line);
    }
    oRemoveEntity(world, edx, result, entity);
}


bool Lp1StageUp() { const char* a = CurrentArea(); return Lp1TablesLoaded() && a && strcmp(a, "aArea_1_08") == 0; }  // LP1 stages borrow 1-08

bool Finite4(const float* v) { return std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2]) && std::isfinite(v[3]); }

// uOm862e::vfunc_52 0x00D56A50 (thiscall, no args, plain RET): the rock's set-up; also runs for its fragments
// (uOm8633 / uOm8634 inherit it). Unit +0x30 position (cm), +0x40 rotation quaternion (x, y, z, w).
extern "C" void Lp1FxTwinRockSetup(void* unit);   // Parity6 2026-12-06: lp1_fxtwin.cpp (LP1 om863300 at the set-up)
void __fastcall hkRockSetup(BYTE* self, void* edx) {
    if (g_rockFix && Lp1StageUp()) {
        __try {
            float* q = (float*)(self + 0x40);
            float n = q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3];
            if (!Finite4(q) || n < 0.98f || n > 1.02f) {
                // a random yaw, from the unit's address (the spawner's own random draw is gone)
                DWORD h = (DWORD)(UINT_PTR)self * 2654435761u;
                float a = (float)(h >> 8) * (6.2831853f / 16777216.f);
                q[0] = 0.f; q[1] = sinf(a * 0.5f); q[2] = 0.f; q[3] = cosf(a * 0.5f);
                LONG k = InterlockedIncrement(&g_rocksFixed);
                if (k <= 5 || k % 100 == 0)
                    Log("lp1 boss: rock %p (uOm862e family) had a bad rotation (LP2's uAk15 rock spawner 0x00A74450): "
                        "set to a yaw of %.0f deg, %ld so far", self, a * 57.29578f, k);
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {}
    }
    oRockSetup(self, edx);
    if (Lp1StageUp()) Lp1FxTwinRockSetup(self);   // LP1 0x008DE050: om863300 for a user word with 0x4000000
}

double NowS() { return LpcTestNow(); }   // Turbo 2026-11-29: QPC seconds; game time under the door's test-only `time speed` (lpc.h)

// ---- LP1's own death (Hive2 2026-11-24, [LP1Test] BossDeath=2, the default now)
// Real LP1 (game\LP1r, work\scratch\hive2\lp1\): at life 0 uAk40 runs its death act (4, '@') (LP1 0x007A19E0 = LP2
// uAk40::actDropFromCeiling 0x00A721C0, the same steps): thrash (motion 0x90), land (0x91), 0x92, ~9 s of flailing,
// then it flies up to its home point on the hive ceiling (+0x520) and turns into the ice carcass there
// ((4, 'A') = uAk40::actDie 0x00A6E290: carcass uOm4023 via vfunc +0x510, unit hidden, 120 frames later
// requestMissionClear + removal). LP1: carcass 19.3 s after the kill at (-1421, 3774, -34098), mission clear 4.0 s
// after the carcass (23.3 s after the kill); the carcass breaks and its pieces fall from the ceiling.
// On our LP1 floor step 2 never sees its landing bits (+0x2A8 & 5), so the act stood still (Hive's BossDeath=1 then
// forced (4, 'A') after 3 s: the carcass lay on the floor and the clear came 1 s after life 0). Now: step 2 gets the
// landing bit for one call once the boss has waited there BossLandAfter s (0.3), so LP2's/LP1's own steps 3..6 run.
// Step 6 (fly home) ends when it lands or is within 10 m of home; if anything stalls, (4, 'A') is forced after
// BossDeathMax s (45). The clear: LP2's actDie step 1 calls 0x008D7A00 (sInfoManager kill count) where LP1 calls
// requestMissionClear; that call (return 0x00A6E2E2) now requests our mission clear, and mission.cpp's boss watch
// keeps the dying boss "present" (Lp1BossDying) so the clear doesn't come 1 s after life 0 any more.
int g_deathMode = 2;
float g_landAfter = 0.3f, g_deathMax = 45.f;
// Regress1 2026-12-08 (s111-FL06 / m01-FL01: Mission 1 cleared 49 s after a kill at the wake, LP1 23.6 s).
// The death act's flight: step 4 (0x00A721C0 case 4) counts +0x23A0 from 270 (9 s) while mHitFlag (+0xEB8) & 0xC is 0,
// else counts +0x2450 (8) and moves on with +0x23A0 left over; step 5 (turn to mTargetPos +0x1480, fly) ends on
// mHitFlag bit 0 (a feet contact) or +0x23A0 <= 0 - and nothing counts +0x23A0 in step 5. LP1 0x007A19E0 is the
// same code, but LP1's flight registers no contact (LP1q quick kill, work\scratch\regress1\lp1\quickkill_q02.json:
// +0xFF8 = 0 for the whole 9 s step 4, which ends on its timer; step 5 ends at once; (4, 'A') 19.27 s, clear 23.58 s).
// Ours touches our s111 collision 0.8 s into step 4 (bit 2), and step 5 then hung pinned at y ~2500 with bit 2 set
// and never bit 0 (4 of 5 kills at the wake; a kill after the drop flies elsewhere and lands). Fix: in step 5, the
// step-4 timer goes on counting, so steps 4 + 5 never take longer than LP1's full flight; a feet contact still ends
// step 5 sooner, as in LP1. [LP1Test] BossFlightTimer=0 = LP2's code (then only BossDeathMax ends a hung step 5).
bool g_flightTimer = true;
volatile LONG g_flightOuts;
struct Dying { BYTE* unit; double since, stepSince; BYTE rno; bool forced, landed, flightOut; };
Dying g_dying[4];
volatile LONG g_clearWanted, g_landAssists;
using KillCount_t = void(__fastcall*)(BYTE* info, void* edx);
KillCount_t oKillCount;
constexpr DWORD kRetActDieClear = 0x00A6E2E2;   // uAk40::actDie step 1: CALL 0x008D7A00, then vfunc +0xE0 (removal)

void __fastcall hkKillCount(BYTE* info, void* edx) {
    if ((DWORD)(UINT_PTR)_ReturnAddress() == kRetActDieClear && g_deathMode == 2 && Lp1StageUp())
        InterlockedExchange(&g_clearWanted, 1);
    oKillCount(info, edx);
}

Dying* DyingOf(BYTE* self, bool make) {
    for (auto& d : g_dying) if (d.unit == self) return &d;
    if (!make) return nullptr;
    for (auto& d : g_dying) if (!d.unit) { d = Dying{}; d.unit = self; return &d; }
    static unsigned rr;   // all slots taken (reloads without an unload): reuse one
    Dying& d = g_dying[rr++ % 4]; d = Dying{}; d.unit = self; return &d;
}

// around the boss's group-4 act (vfunc_96): returns true when the landing bit was lent for this call
bool DeathActAssist(BYTE* self, bool* lent) {
    *lent = false;
    if (g_deathMode != 2 || !Lp1StageUp()) return false;
    DWORD vt = 0; BYTE state = 0, grp = 0, act = 0, rno = 0; float life = 1.f;
    __try {
        vt = *(DWORD*)self;
        if (vt != kAk40Vtable) return false;
        state = self[0x18]; grp = self[0x19]; act = self[0x1A]; rno = self[0x1B];
        life = GetLife(self);
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    if (grp != 4 || state != 1 || life > 0.f) return false;
    double now = NowS();
    bool force = false, lend = false;
    AcquireSRWLockExclusive(&g_deadLock);
    Dying* d = DyingOf(self, true);
    if (d) {
        if (!d->since) { d->since = now; d->stepSince = now; d->rno = rno; d->forced = false; d->landed = false;
                         InterlockedExchange(&g_flagWanted, 1); }
        if (rno != d->rno) {
            d->rno = rno; d->stepSince = now;
            float p[3] = {};
            __try { memcpy(p, self + 0x30, 12); } __except (EXCEPTION_EXECUTE_HANDLER) {}
            Log("lp1 boss: uAk40 %p death act (4, '%c') step %u at %.1f s after life 0, at %.0f %.0f %.0f", self, act, rno,
                now - d->since, p[0], p[1], p[2]);
        }
        if (act == '@' && rno == 2 && now - d->stepSince >= g_landAfter) lend = true;
        // Regress1 2026-12-08: step 5 keeps counting step 4's flight timer (+0x23A0); see g_flightTimer
        if (act == '@' && rno == 5 && g_flightTimer) {
            __try {
                float* t = (float*)(self + 0x23A0);
                const float dt = *(const float*)(self + 0x14);
                if (*t > 0.f && dt > 0.f && dt < 30.f) {
                    *t -= dt;
                    if (*t <= 0.f && !d->flightOut) {
                        d->flightOut = true;
                        InterlockedIncrement(&g_flightOuts);
                        Log("lp1 boss: uAk40 %p death act (4, '@') step 5: no feet contact (mHitFlag bit 0) before step 4's "
                            "flight timer ran out (%.1f s after step 5 began): step 5 ends as after a full step-4 flight (LP1)",
                            self, now - d->stepSince);
                    }
                }
            } __except (EXCEPTION_EXECUTE_HANDLER) {}
        }
        if (act == '@' && !d->forced && now - d->since >= g_deathMax) { d->forced = true; force = true; }
    }
    ReleaseSRWLockExclusive(&g_deadLock);
    if (lend) {
        __try { *lent = (self[0x2A8] & 1) == 0; self[0x2A8] |= 1; } __except (EXCEPTION_EXECUTE_HANDLER) {}
        if (InterlockedIncrement(&g_landAssists) <= 3)
            Log("lp1 boss: uAk40 %p death act (4, '@') step 2 waited %.1f s for its landing bits (+0x2A8 & 5, LP1's floor "
                "never gives them): landing bit lent for one call; LP1's own death steps go on", self, g_landAfter);
    }
    if (force) {
        Lp2LockSnap lp2snap258;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
        __try { ((ReqAct_t)(*(DWORD**)self)[58])(self, nullptr, 4, 'A'); } __except (Lp2LockFault(GetExceptionCode(), lp2snap258, "lp1_boss.cpp:258")) {}
        InterlockedIncrement(&g_deathsForced);
        Log("lp1 boss: uAk40 %p still in its death act (4, '@') step %u after %.0f s: (4, 'A') forced (carcass here)", self, rno, g_deathMax);
    }
    return lend;
}

// called from the boss's own per-frame act function (game update, any worker thread)
void BossDeathCheck(BYTE* self) {
    if (g_deathMode != 1 || !Lp1StageUp()) return;
    float life = 1.f;
    BYTE act = 0, rno = 0, state = 0, grp = 0;
    DWORD vt = 0;
    __try {
        vt = *(DWORD*)self;
        life = GetLife(self);
        state = self[0x18]; grp = self[0x19]; act = self[0x1A]; rno = self[0x1B];
    } __except (EXCEPTION_EXECUTE_HANDLER) { return; }
    if (vt != kAk40Vtable) return;
    bool dying = grp == 4 && act == 'A';   // (1, 'A') is one of uAk15's ground acts, not the death
    AcquireSRWLockExclusive(&g_deadLock);
    DeadBoss* e = nullptr;
    DeadBoss* free = nullptr;
    for (auto& d : g_dead) {
        if (d.unit == self) e = &d;
        else if (!d.unit && !free) free = &d;
    }
    if (life > 0.f || state != 1) {            // alive again (a new unit at this address) or already going
        if (e && life > 0.f) e->unit = nullptr;
        ReleaseSRWLockExclusive(&g_deadLock);
        return;
    }
    double now = NowS();
    if (!e && free) {   // first seen dead: LP1's death flag at once (the clear panel follows 1 s later)
        free->unit = self; free->since = now; free->requested = false; e = free;
        InterlockedExchange(&g_flagWanted, 1);
    }
    bool go = e && !e->requested && !dying && now - e->since >= g_deathDelay;
    if (go) e->requested = true;
    ReleaseSRWLockExclusive(&g_deadLock);
    if (!go) return;
    __try {
        ReqAct_t req = (ReqAct_t)(*(DWORD**)self)[58];
        req(self, nullptr, 4, 'A');
    } __except (EXCEPTION_EXECUTE_HANDLER) { Log("lp1 boss: uAk40 %p death request faulted", self); return; }
    InterlockedIncrement(&g_deathsForced);
    Log("lp1 boss: uAk40 %p at life %.0f for %.1f s, act (%u, 0x%02X) step %u -> LP2's death act (4, 'A'): carcass, then removal",
        self, life, g_deathDelay, grp, act, rno);
}

// ---- the ceiling phase (Hive 2026-11-03, from Chris's play: "it keeps rolling along the ceiling")
// uAk40's act (2, '@') is uAk40::vfunc_94 -> 0x00A718E0 (LP1's 0x0079EB00, the same code): step 0 turns it upright
// and starts the crawl motion 0x3F, step 1 a timer, step 2 crawls on the ceiling (vfunc_484 ray casts, the rock rain
// every 30 s) and only drops onto the nearest player when unit +0xEB8 bit 0 is set (LP1: +0xFF8 bit 0). Steps 3..6:
// move over the target, drop (motion 0x45), land (0x46), stand, then vfunc_69(0x100, 0). On LP2 that bit never
// comes from gunfire, so the boss crawled for the whole fight. Drop assist: in step 2, a life loss (any hit) or
// BossDropEvery seconds of crawling (default 3.6 s, LP1 measured by Hive2; was 12) sets bit 0 for that one call, so LP2's own drop runs.
bool g_dropAssist = true;
float g_dropEvery = 3.6f;   // Hive2 2026-11-24: LP1 measured 3.6 s of crawling before the first drop (was 12)
struct Crawl { BYTE* unit; double since; float life; BYTE rno; int drops; unsigned exits; };   // drops / exits: Map111 2026-12-02
Crawl g_crawl[4];
volatile LONG g_drops;
volatile LONG g_dropLent;   // Board3: frames the drop bit was lent but the drop didn't start

// Roar1 2026-12-10: the drop distance. Step 3 of the ceiling act drops the boss once cThink::findNearestPlayer's
// distance is under 13 m (LP2 call 0x00A72076 in 0x00A718E0 = LP1 0x0079EB00 step 3, the same test). LP1's search
// 0x00710C60 answers the true 3D distance (unit +0x30 to +0x30). LP2's 0x009AF120 answers a weighted one: x 0.5 for
// nearly every player (x 0.8 more in one state), so ours dropped in step 3's first frame from ~28 m (LP1: after
// crawling to 13 m), landed 10-24 m from you facing ~95 deg away, and the roar after the landing (cThinkEmAk15's
// watcher 0x01780B98: facing within 6 deg, in range, 4 in 5) came late or not at all. Ours: that one call goes through
// CeilNearest, which keeps LP2's pick and answers its true distance, on LP1 stages. [LP1Test] BossDropDistance=1.
constexpr uintptr_t kCeilNearestSite = 0x00A72076, kFindNearestPlayer = 0x009AF120;
bool g_dropDist = true;
volatile LONG g_dropDistFixed;
using FindNearest_t = BYTE*(__cdecl*)(BYTE* searcher, float* dist, char mustSee, int mode);
BYTE* __cdecl CeilNearest(BYTE* s, float* d, char see, int mode) {
    BYTE* r = ((FindNearest_t)kFindNearestPlayer)(s, d, see, mode);   // through any hook on it (dev notarget)
    if (!r || !d || !g_dropDist || !Lp1StageUp()) return r;
    float was = 0.f, t = 0.f;
    __try {
        const float* a = (const float*)(s + 0x30);
        const float* c = (const float*)(r + 0x30);
        float dx = a[0] - c[0], dy = a[1] - c[1], dz = a[2] - c[2];
        t = std::sqrt(dx * dx + dy * dy + dz * dz);
        was = *d;
        *d = t;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return r; }
    if (InterlockedIncrement(&g_dropDistFixed) <= 3)
        Log("lp1 boss: uAk40 %p drop distance %.0f cm (LP2's weighted %.0f; LP1 drops under 1300)", s, t, was);
    return r;
}
bool PatchCallSite(uintptr_t at, uintptr_t expectTo, void* to) {
    __try {
        if (*(BYTE*)at != 0xE8 || at + 5 + *(int32_t*)(at + 1) != expectTo) return false;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    int32_t rel = (int32_t)((uintptr_t)to - (at + 5));
    DWORD old = 0;
    if (!VirtualProtect((void*)at, 5, PAGE_EXECUTE_READWRITE, &old)) return false;
    memcpy((void*)(at + 1), &rel, 4);
    VirtualProtect((void*)at, 5, old, &old);
    FlushInstructionCache(GetCurrentProcess(), (void*)at, 5);
    return true;
}

bool WantDrop(BYTE* self, const char** why) {
    if (!g_dropAssist || !Lp1StageUp()) return false;
    // VsMove2 2026-11-28: the dev cheat notarget (tests) keeps the boss off you too: the assist dropped it onto a VS
    // under test every 3.6 s (vs_turn_carry's stop slide 96 cm in a train smoke, act 0x0103 knock).
    // Map111 2026-12-02: but real LP1 drops it ONCE with its notarget on too (Board3, LP1u: 3.6 s into the crawl, then
    // never back up): under notarget the timer drop runs once per boss unit (no hit drops, no repeats), so tours and
    // tests see the boss on the floor after its wake as LP1's do.
    const bool noTarget = CheatGet("notarget") != 0;
    DWORD vt = 0; float life = 0.f; BYTE grp = 0, act = 0, rno = 0;
    __try {
        vt = *(DWORD*)self;
        if (vt != kAk40Vtable) return false;
        grp = self[0x19]; act = self[0x1A]; rno = self[0x1B];
        life = GetLife(self);
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    if (grp != 2 || act != '@' || !(life > 0.f)) return false;
    double now = NowS();
    bool go = false;
    AcquireSRWLockExclusive(&g_deadLock);
    Crawl* e = nullptr;
    for (auto& c : g_crawl) if (c.unit == self) { e = &c; break; }
    if (!e) for (auto& c : g_crawl) if (!c.unit) { e = &c; e->unit = self; e->rno = 0xFF; e->drops = 0; break; }
    // Hive2 2026-11-24: the slots were never freed: after 4 boss units (reloads / warps) no new one ever dropped
    if (!e) { static unsigned rr; e = &g_crawl[rr++ % 4]; e->unit = self; e->rno = 0xFF; e->drops = 0; }
    // Map111 2026-12-02: a boss of another area instance at a reused address is a new boss (its one notarget drop)
    if (e && e->exits != AreaExitCount()) { e->exits = AreaExitCount(); e->drops = 0; e->rno = 0xFF; }
    if (e) {
        if (rno == 2 && e->rno != 2) { e->since = now; e->life = life; }   // a new crawl
        if (e->rno == 3 && rno == 4 && ++e->drops == 1 && noTarget)       // Map111 2026-12-02: a drop started (step 3 -> 4: motion 0x45)
            Log("lp1 boss: uAk40 %p dropped from the ceiling under notarget (LP1's one drop)", self);
        if (rno == 2) {
            if (noTarget) {   // Map111 2026-12-02: LP1's one drop under notarget
                if (e->drops == 0 && now - e->since >= g_dropEvery) { go = true; *why = "timer (notarget: once)"; }
            } else if (life < e->life - 0.5f) { go = true; *why = "hit"; }
            else if (now - e->since >= g_dropEvery) { go = true; *why = "timer"; }
            e->life = life;
        }
        e->rno = rno;
    }
    ReleaseSRWLockExclusive(&g_deadLock);
    return go;
}

// Map111 2026-12-02: this boss's one notarget drop hasn't started yet (WantDrop's slot)
bool NoTargetDropOpen(BYTE* self) {
    bool open = false;
    AcquireSRWLockExclusive(&g_deadLock);
    for (auto& c : g_crawl) if (c.unit == self) { open = c.drops == 0 && c.exits == AreaExitCount(); break; }
    ReleaseSRWLockExclusive(&g_deadLock);
    return open;
}

void __fastcall hkAk40Act94(BYTE* self, void* edx) {
    BossDeathCheck(self);
    {   // Hive2 2026-11-24: alive again in a group-2 act (a new boss at a reused address): forget an old death entry
        AcquireSRWLockExclusive(&g_deadLock);
        if (Dying* d = DyingOf(self, false)) d->unit = nullptr;
        ReleaseSRWLockExclusive(&g_deadLock);
    }
    const char* why = nullptr;
    bool forced = false, had = false;
    if (WantDrop(self, &why)) {
        __try { had = (self[0xEB8] & 1) != 0; self[0xEB8] |= 1; forced = true; } __except (EXCEPTION_EXECUTE_HANDLER) {}
    }
    // Map111 2026-12-02: LP1 drops the boss once under notarget too; LP2's step 3 drops only when
    // cThink::findNearestPlayer finds you within 13 m (notarget answers "nobody"): for that first drop the boss's
    // own searches see you (this call only; steps 2-3 of its ceiling act)
    bool bypass = false;
    __try { bypass = CheatGet("notarget") && self[0x19] == 2 && self[0x1A] == '@' && (self[0x1B] == 2 || self[0x1B] == 3) && NoTargetDropOpen(self); }
    __except (EXCEPTION_EXECUTE_HANDLER) { bypass = false; }
    if (bypass) CheatNoTargetBypass(true);
    oAk40Act94(self, edx);
    if (bypass) {
        CheatNoTargetBypass(false);
        // notarget still means nobody keeps you as a target: step 3 writes you into mpTarget[0] (+0x1194) every
        // frame to move over you; it is cleared again after the call (the drop itself needs only the distance)
        __try { if (*(BYTE**)(self + 0x1194) == (BYTE*)Lp1MissionPlayer()) *(BYTE**)(self + 0x1194) = nullptr; }
        __except (EXCEPTION_EXECUTE_HANDLER) {}
    }
    if (forced) {
        __try { if (!had) self[0xEB8] &= (BYTE)~1; } __except (EXCEPTION_EXECUTE_HANDLER) {}
        BYTE rno = 0;
        __try { rno = self[0x1B]; } __except (EXCEPTION_EXECUTE_HANDLER) {}
        // Board3 2026-11-28: count a drop only when it starts (step 2 -> 3). The bit is lent every frame until then, and
        // the old count of lent frames read as "28,900 drop attacks" in one session (VsMove2) where the boss dropped once
        // per crawl; frames the drop didn't start are counted apart.
        if (rno != 2) {
            LONG k = InterlockedIncrement(&g_drops);
            if (k <= 20 || k % 50 == 0)
                Log("lp1 boss: uAk40 %p drop attack (%s), step now %u, %ld so far (%ld frames lent without a drop)", self, why, rno, k, g_dropLent);
        } else {
            InterlockedIncrement(&g_dropLent);
        }
    }
}
void __fastcall hkAk40Act96(BYTE* self, void* edx) {
    BossDeathCheck(self);
    bool lent = false;
    DeathActAssist(self, &lent);
    oAk40Act96(self, edx);
    if (lent) { __try { self[0x2A8] &= (BYTE)~1; } __except (EXCEPTION_EXECUTE_HANDLER) {} }
}

// ---- hidden until its wake (Hive2 2026-11-24, [LP1Test] BossHideAsleep=1)
// LP1 creates a group's units when the group wakes (s111 group 6 = uAk40 at zone s0); LP2 creates every ObjSet record
// at the stage load, so our boss hung from the hive ceiling, drawn, before its wake (Eye s111 #2). Real LP1
// (game\LP1r, shot work\scratch\hive2\lp1 h2_boss_prewake): only the holes. Ours: its Draw bit (+4 0x800) is off
// until LP2's group-6 wake bit (sPlanetMain mEnemySetFlag +0x14680) comes, then on again.
bool g_hideAsleep = true;
bool g_iceLight = false;                // [LP1Test] BossIceLight (default 0: tested, blown out)
constexpr DWORD kOm4023Vtable = 0x01559880;
volatile LONG g_iceLit;
constexpr DWORD kPlanetMain = 0x018D08AC, kPlanetUnit = 0x018D0CD0;
constexpr int kEnemySetFlag = 0x14680;
std::vector<BYTE*> g_hiddenBoss;
// Roar2 2026-12-10: the pose LP2 made it with (the ObjSet record: (-222, 3134, -30680), yaw 180). LP1 creates the boss at
// the wake, so its ceiling act starts from that pose; ours ran (fell and was pushed out of the wall) while hidden and
// started the crawl from (-258, 3411, -31110) instead of LP1's (-460, 3241, -31090). [LP1Test] BossHoldAsleep=1
struct HeldPose { BYTE* u; float pos[3], quat[4]; };
std::vector<HeldPose> g_held;
bool g_holdAsleep = true;
constexpr int kPosOfs = 0x30, kQuatOfs = 0x40, kOldPosOfs = 0xC20, kJumpSpdOfs = 0x17BC + 8;   // uCoord mPos / mQuat, uCharacter mOldPos, cJump mSpd
void HoldPose(const HeldPose& h) {
    __try {
        float* pos = (float*)(h.u + kPosOfs); float* old = (float*)(h.u + kOldPosOfs); float* q = (float*)(h.u + kQuatOfs);
        for (int i = 0; i < 3; i++) pos[i] = old[i] = h.pos[i];
        for (int i = 0; i < 4; i++) q[i] = h.quat[i];
        *(float*)(h.u + kJumpSpdOfs) = 0.f;
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}
bool g_hideScanned;
double g_stageAt;
template <class T> bool RdT(const void* p, T* out) { __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; } }
bool RdArr(const void* p, float* out, int n) { __try { for (int i = 0; i < n; i++) out[i] = ((const float*)p)[i]; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; } }
bool WrU(void* p, DWORD v) { __try { *(DWORD*)p = v; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; } }
bool GroupWoken(int g) {
    BYTE* pm = nullptr; DWORD w = 0;
    return RdT((void*)kPlanetMain, &pm) && pm && RdT(pm + kEnemySetFlag + (g >> 5) * 4, &w) && (w & (0x80000000u >> (g & 31))) != 0;
}
template <class F> void EachUnit(F f) {
    BYTE* su = nullptr;
    if (!RdT((void*)kPlanetUnit, &su) || !su) return;
    for (int line = 0; line < 48; line++) {
        BYTE* u = nullptr;
        RdT(su + 0x20 + line * 0x18 + 0xC, &u);
        for (int n = 0; u && n < 8192; n++) {
            DWORD fl = 0;
            if (RdT(u + 4, &fl) && ((fl & 7) == 1 || (fl & 7) == 2)) f(u);
            BYTE* next = nullptr;
            if (!RdT(u + 0xC, &next)) break;
            u = next;
        }
    }
}
void HideAsleepBoss(const char* stage, double now) {
    if (!g_hideAsleep || strcmp(stage, "s111") != 0) return;
    if (!g_stageAt) g_stageAt = now;
    bool woke = GroupWoken(6);
    if (!woke) {
        // LP2 makes the units a few frames after our stage load: look until it is there (and again if LP2 redraws it)
        int n = 0;
        EachUnit([&](BYTE* u) {
            DWORD vt = 0, fl = 0; BYTE g = 0xFF;
            if (!RdT(u, &vt) || vt != kAk40Vtable || !RdT(u + 4, &fl) || !(fl & 0x800)) return;
            RdT(u + 0xCD1, &g);
            if (g != 6) return;
            if (WrU(u + 4, fl & ~0x800u)) {
                if (std::find(g_hiddenBoss.begin(), g_hiddenBoss.end(), u) == g_hiddenBoss.end()) {
                    g_hiddenBoss.push_back(u);
                    HeldPose h{u};
                    if (g_holdAsleep && RdArr(u + kPosOfs, h.pos, 3) && RdArr(u + kQuatOfs, h.quat, 4)) {
                        g_held.push_back(h);
                        Lp1MissionLog("hive2: s111's uAk40 held at its set pose (%.0f %.0f %.0f) until group 6 wakes (LP1 creates it then)",
                                      h.pos[0], h.pos[1], h.pos[2]);
                    }
                }
                n++;
            }
        });
        for (auto& h : g_held) HoldPose(h);
        if (n && !g_hideScanned) {
            g_hideScanned = true;
            Lp1MissionLog("hive2: s111's uAk40 made at the load by LP2 is hidden until group 6 wakes (LP1 creates it at the wake, zone s0)");
        }
        return;
    }
    if (g_hiddenBoss.empty()) return;
    for (auto& h : g_held) {
        DWORD vt = 0;
        if (RdT(h.u, &vt) && vt == kAk40Vtable) HoldPose(h);
    }
    if (!g_held.empty()) Lp1MissionLog("hive2: s111 group 6 woke: uAk40 starts from its set pose (%.0f %.0f %.0f)", g_held[0].pos[0], g_held[0].pos[1], g_held[0].pos[2]);
    g_held.clear();
    int n = 0;
    for (BYTE* u : g_hiddenBoss) {
        DWORD vt = 0, fl = 0;
        if (RdT(u, &vt) && vt == kAk40Vtable && RdT(u + 4, &fl) && ((fl & 7) == 1 || (fl & 7) == 2) && WrU(u + 4, fl | 0x800u)) n++;
    }
    g_hiddenBoss.clear();
    Lp1MissionLog("hive2: s111 group 6 woke: uAk40 drawn again (%d)", n);
}

// game thread (mission frame): LP1's uAk40 death flag, the clear from its actDie, the pre-wake hide
void BossFrame(const char* stage, double now, float) {
    if (InterlockedExchange(&g_flagWanted, 0)) {
        if (!Lp1MissionTest(13, 6)) Lp1MissionFlag(13, 6, 1, "hive: uAk40 dead (LP1's death flag, mission [5] 0x2000000)");
        Lp1MissionLog("hive: uAk40 at life 0 in %s: mission [5] 0x2000000 (LP1's uAk40 death flag)%s", stage,
                      g_deathMode == 2 ? "; LP1's own death act runs (carcass on the ceiling, clear 4 s later)" : "");
    }
    if (InterlockedExchange(&g_clearWanted, 0))
        Lp1MissionRequestClear("hive2: uAk40 actDie 0x00A6E290 step 1 (LP1 requestMissionClear 4 s after the carcass)");
    if (stage) HideAsleepBoss(stage, now);
    {   // Regress1 2026-12-08: step 5 ended by step 4's flight timer (scenarios read the mission log)
        static LONG seenOut;
        LONG o = g_flightOuts;
        if (o != seenOut) { seenOut = o; Lp1MissionLog("regress1: uAk40 death step 5 ended by step 4's flight timer (no feet contact; LP1's flight has none), %ld so far", o); }
    }
    {   // Hive2: the drop assist runs on a worker thread; its count goes to the mission log here (scenarios read it)
        static LONG seen;
        LONG d = g_drops;
        if (d != seen) { seen = d; Lp1MissionLog("hive2: uAk40 drop attack on you (drop assist after %.1f s of crawling or a hit; %ld so far)", g_dropEvery, d); }
    }
    // Hive2 2026-11-24: the ice carcass uOm4023 (uOmBossDieIce) is lit by the LP1 stage's light group 0x2000 (LP1's
    // hemisphere x 1.5, env_mod.py), which turns LP2's ice shader into polished chrome; LP1's shards are matte white.
    // As Kin2's frozen Akrid (lp1_akrid.cpp IceFrame): LP2's character rig 0x10000 instead. [LP1Test] BossIceLight=1.
    // Tested (LP2m 17:22, shot 20261124-172258): the shards glow blown-out white with bloom, further from LP1's matte
    // white than the stage light's chrome: default 0. The carcass shading stays an open item (LP2's ice shader).
    if (g_iceLight && stage && !strcmp(stage, "s111")) {
        EachUnit([&](BYTE* u) {
            DWORD vt = 0, grp = 0;
            if (RdT(u, &vt) && vt == kOm4023Vtable && RdT(u + 0x14C, &grp) && (grp & 0x2000)) {
                WrU(u + 0x14C, (grp & ~0x2000u) | 0x10000u);
                if (InterlockedIncrement(&g_iceLit) == 1) Lp1MissionLog("hive2: uAk40's ice carcass uOm4023 %p lit by LP2's character rig (0x10000), not the stage's 0x2000", u);
            }
        });
    }
}
void BossUnload(const char*) {
    AcquireSRWLockExclusive(&g_deadLock);
    for (auto& d : g_dead) d.unit = nullptr;
    for (auto& d : g_dying) d.unit = nullptr;
    for (auto& c : g_crawl) c.unit = nullptr;   // Hive2
    ReleaseSRWLockExclusive(&g_deadLock);
    g_hiddenBoss.clear();
    g_held.clear();
    g_hideScanned = false;
    g_stageAt = 0;
    g_iceLit = 0;
}
const Lp1StageHook kBossHook = {"hive boss", nullptr, nullptr, BossFrame, nullptr, BossUnload};

}  // namespace

bool Lp1BossStageUp() { return Lp1StageUp(); }   // lp1_guards.cpp
// Hive2 2026-11-24: LP1's textures for the rock rain's rocks (and, switched, the boss / its ice carcass): tables made by
// work\lp1-port\lp1_boss.py under lpc\boss\; lp1_redirect.cpp appends them to every LP1 table set ("" = off / missing)
std::string Lp1BossTables() {
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    std::string out;
    const char* skin = "lpc\\boss\\redirect_lp1_skin.txt";
    std::wstring w(skin, skin + strlen(skin));
    if (GetPrivateProfileIntW(L"LP1Test", L"BossLp1Skin", 0, ini.c_str()) &&
        GetFileAttributesW((g_gameDir + L"\\nativePC\\" + w).c_str()) != INVALID_FILE_ATTRIBUTES)
        out = skin;
    return out;
}
// lp1_redirect.cpp (Lp1SetTable): a stage's own extra table after its tables, "" = none. tables = the stage's set,
// e.g. "lpc\redirect_env_full_s111.txt;..." -> lpc\boss\redirect_s111.txt (s111: the rain rocks' LP1 skin)
std::string Lp1BossStageTable(const std::string& tables) {
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    if (!GetPrivateProfileIntW(L"LP1Test", L"BossLp1Rocks", 1, ini.c_str())) return "";
    size_t i = tables.find("_s");
    while (i != std::string::npos) {
        if (i + 5 <= tables.size() && isdigit((unsigned char)tables[i + 2]) && isdigit((unsigned char)tables[i + 3]) &&
            isdigit((unsigned char)tables[i + 4])) {
            std::string t = "lpc\\boss\\redirect_" + tables.substr(i + 1, 4) + ".txt";
            std::wstring w(t.begin(), t.end());
            if (GetFileAttributesW((g_gameDir + L"\\nativePC\\" + w).c_str()) != INVALID_FILE_ATTRIBUTES) return t;
            return "";
        }
        i = tables.find("_s", i + 1);
    }
    return "";
}
// mission.cpp's boss watch (Hive2 2026-11-24): a uAk40 at life 0 that is still running LP1's death act counts as
// present (not on the boss bar), so the clear waits for its actDie as in LP1
bool Lp1BossDying(void* unit) {
    if (g_deathMode != 2 || !unit) return false;
    BYTE* u = (BYTE*)unit;
    DWORD vt = 0, fl = 0;
    __try {
        vt = *(DWORD*)u; fl = *(DWORD*)(u + 4);
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    return vt == kAk40Vtable && ((fl & 7) == 1 || (fl & 7) == 2);
}
long Lp1BossDeathsForced() { return g_deathsForced; }
long Lp1BossRocksFixed() { return g_rocksFixed; }

void Lp1Ak40Install();     // lp1_ak40.cpp (Foes)
void Lp1AkDeathInstall();  // lp1_akdeath.cpp (Foes)
void Lp1AkTengInstall();   // lp1_akteng.cpp (Dead4)
void Lp1AkReactInstall();  // lp1_akreact.cpp (Foes)
void Lp1Ak0BInstall();     // lp1_ak0b.cpp (Foes)
void Lp1BossInstall() {
    static bool done;
    if (done) return;
    done = true;
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    g_diag = GetPrivateProfileIntW(L"LP1Test", L"BossDiag", 0, ini.c_str()) != 0;
    g_rockFix = GetPrivateProfileIntW(L"LP1Test", L"BossRockFix", 1, ini.c_str()) != 0;
    if (g_rockFix)
        HookCode((void*)0x00D56A50, (void*)hkRockSetup, (void**)&oRockSetup, "uOm862e::vfunc_52 0x00D56A50 (LP1 boss rock fix)");
    else
        Log("lp1 boss: rock fix off ([LP1Test] BossRockFix=0)");
    g_deathMode = GetPrivateProfileIntW(L"LP1Test", L"BossDeath", 2, ini.c_str());   // Hive2: 2 = LP1's own death
    g_deathFix = g_deathMode != 0;
    g_hideAsleep = GetPrivateProfileIntW(L"LP1Test", L"BossHideAsleep", 1, ini.c_str()) != 0;
    g_holdAsleep = GetPrivateProfileIntW(L"LP1Test", L"BossHoldAsleep", 1, ini.c_str()) != 0;   // Roar2 2026-12-10
    g_iceLight = GetPrivateProfileIntW(L"LP1Test", L"BossIceLight", 0, ini.c_str()) != 0;
    wchar_t w[32] = {};
    GetPrivateProfileStringW(L"LP1Test", L"BossLandAfter", L"8", w, 32, ini.c_str());
    g_landAfter = (float)_wtof(w);
    if (!(g_landAfter >= 0.f && g_landAfter < 30.f)) g_landAfter = 8.f;
    // Foes 2026-12-02: 8 s = a fallback only. The "landing bit" is motion layer 0's "finished" state (LP1 +0x328 bit 0):
    // with lp1_ak40.cpp keeping the death motion running, step 2 ends when motion 0x90 ends (LP1: 3.64 s), as LP1.
    g_flightTimer = GetPrivateProfileIntW(L"LP1Test", L"BossFlightTimer", 1, ini.c_str()) != 0;   // Regress1 2026-12-08
    GetPrivateProfileStringW(L"LP1Test", L"BossDeathMax", L"45", w, 32, ini.c_str());
    g_deathMax = (float)_wtof(w);
    if (!(g_deathMax > 1.f && g_deathMax < 600.f)) g_deathMax = 45.f;
    if (g_deathMode == 2)
        HookCode((void*)0x008D7A00, (void*)hkKillCount, (void**)&oKillCount, "sInfoManager 0x008D7A00 (uAk40 actDie: LP1's mission clear)");
    GetPrivateProfileStringW(L"LP1Test", L"BossDeathDelay", L"3", w, 32, ini.c_str());
    g_deathDelay = (float)_wtof(w);
    if (!(g_deathDelay >= 0.f && g_deathDelay < 120.f)) g_deathDelay = 3.f;
    g_dropAssist = GetPrivateProfileIntW(L"LP1Test", L"BossDropAssist", 1, ini.c_str()) != 0;
    GetPrivateProfileStringW(L"LP1Test", L"BossDropEvery", L"3.6", w, 32, ini.c_str());
    g_dropEvery = (float)_wtof(w);
    if (!(g_dropEvery > 0.f && g_dropEvery < 600.f)) g_dropEvery = 3.6f;
    g_dropDist = GetPrivateProfileIntW(L"LP1Test", L"BossDropDistance", 1, ini.c_str()) != 0;   // Roar1 2026-12-10
    if (g_dropDist)
        Log("lp1 boss: ceiling drop distance %s (0x%08X; [LP1Test] BossDropDistance)",
            PatchCallSite(kCeilNearestSite, kFindNearestPlayer, (void*)CeilNearest) ? "LP1's (true 3D)" : "NOT patched (call site differs)",
            (unsigned)kCeilNearestSite);
    Lp1Ak40Install();                // Foes 2026-12-02: uAk40 whole-class pilot (lp1_ak40.cpp)
    Lp1AkDeathInstall();             // Foes 2026-12-02: LP1's Akrid ice-death arguments (lp1_akdeath.cpp)
    Lp1AkTengInstall();              // Dead4 2026-12-22: LP1's Akrid T-ENG timing (lp1_akteng.cpp)
    Lp1AkReactInstall();             // Foes 2026-12-02: no Akrid reactions to Green Eye knocks (lp1_akreact.cpp)
    Lp1Ak0BInstall();                // Foes 2026-12-02: LP1's Sepia AI script (lp1_ak0b.cpp)
    Lp1MissionAddHook(&kBossHook);   // Hive2 2026-11-24: always (the pre-wake hide runs from it too)
    if (g_deathFix || g_dropAssist) {
        HookCode((void*)0x00A747B0, (void*)hkAk40Act94, (void**)&oAk40Act94, "uAk40::vfunc_94 0x00A747B0 (LP1 boss death)");
        HookCode((void*)0x00A747C0, (void*)hkAk40Act96, (void**)&oAk40Act96, "uAk40::vfunc_96 0x00A747C0 (LP1 boss death)");
    } else {
        Log("lp1 boss: death fix and drop assist off ([LP1Test] BossDeath=0, BossDropAssist=0)");
    }
    if (g_diag) {
        HookCode((void*)0x0080E310, (void*)hkCompound, (void**)&oCompound, "sHavok compound body 0x0080E310 (LP1 boss diag)");
        HookCode((void*)0x010683C0, (void*)hkAddEntity, (void**)&oAddEntity, "hkpWorld::addEntity 0x010683C0 (LP1 boss diag)");
        HookCode((void*)0x01068510, (void*)hkRemoveEntity, (void**)&oRemoveEntity, "hkpWorld::removeEntity 0x01068510 (LP1 boss diag)");
        HookCode((void*)0x0080CE00, (void*)hkCapsule, (void**)&oCapsule, "sHavok capsule body 0x0080CE00 (LP1 boss diag)");
    }
}
