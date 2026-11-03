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
#include <cstring>

#include "mission.h"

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
}

double NowS() {
    static LARGE_INTEGER f;
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return (double)c.QuadPart / (double)f.QuadPart;
}

// called from the boss's own per-frame act function (game update, any worker thread)
void BossDeathCheck(BYTE* self) {
    if (!g_deathFix || !Lp1StageUp()) return;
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
// BossDropEvery seconds of crawling (default 12) sets bit 0 for that one call, so LP2's own drop runs.
bool g_dropAssist = true;
float g_dropEvery = 12.f;
struct Crawl { BYTE* unit; double since; float life; BYTE rno; };
Crawl g_crawl[4];
volatile LONG g_drops;

bool WantDrop(BYTE* self, const char** why) {
    if (!g_dropAssist || !Lp1StageUp()) return false;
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
    if (!e) for (auto& c : g_crawl) if (!c.unit) { e = &c; e->unit = self; e->rno = 0xFF; break; }
    if (e) {
        if (rno == 2 && e->rno != 2) { e->since = now; e->life = life; }   // a new crawl
        if (rno == 2) {
            if (life < e->life - 0.5f) { go = true; *why = "hit"; }
            else if (now - e->since >= g_dropEvery) { go = true; *why = "timer"; }
            e->life = life;
        }
        e->rno = rno;
    }
    ReleaseSRWLockExclusive(&g_deadLock);
    return go;
}

void __fastcall hkAk40Act94(BYTE* self, void* edx) {
    BossDeathCheck(self);
    const char* why = nullptr;
    bool forced = false, had = false;
    if (WantDrop(self, &why)) {
        __try { had = (self[0xEB8] & 1) != 0; self[0xEB8] |= 1; forced = true; } __except (EXCEPTION_EXECUTE_HANDLER) {}
    }
    oAk40Act94(self, edx);
    if (forced) {
        __try { if (!had) self[0xEB8] &= (BYTE)~1; } __except (EXCEPTION_EXECUTE_HANDLER) {}
        BYTE rno = 0;
        __try { rno = self[0x1B]; } __except (EXCEPTION_EXECUTE_HANDLER) {}
        LONG k = InterlockedIncrement(&g_drops);
        if (k <= 20 || k % 50 == 0)
            Log("lp1 boss: uAk40 %p drop attack (%s), step now %u, %ld so far", self, why, rno, k);
    }
}
void __fastcall hkAk40Act96(BYTE* self, void* edx) { BossDeathCheck(self); oAk40Act96(self, edx); }

// game thread (mission frame): LP1's uAk40 death flag
void BossFrame(const char* stage, double, float) {
    if (InterlockedExchange(&g_flagWanted, 0)) {
        if (!Lp1MissionTest(13, 6)) Lp1MissionFlag(13, 6, 1, "hive: uAk40 dead (LP1's death flag, mission [5] 0x2000000)");
        Lp1MissionLog("hive: uAk40 at life 0 in %s: mission [5] 0x2000000 (LP1's uAk40 death flag)", stage);
    }
}
void BossUnload(const char*) {
    AcquireSRWLockExclusive(&g_deadLock);
    for (auto& d : g_dead) d.unit = nullptr;
    ReleaseSRWLockExclusive(&g_deadLock);
}
const Lp1StageHook kBossHook = {"hive boss", nullptr, nullptr, BossFrame, nullptr, BossUnload};

}  // namespace

bool Lp1BossStageUp() { return Lp1StageUp(); }   // lp1_guards.cpp
long Lp1BossDeathsForced() { return g_deathsForced; }
long Lp1BossRocksFixed() { return g_rocksFixed; }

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
    g_deathFix = GetPrivateProfileIntW(L"LP1Test", L"BossDeath", 1, ini.c_str()) != 0;
    wchar_t w[32] = {};
    GetPrivateProfileStringW(L"LP1Test", L"BossDeathDelay", L"3", w, 32, ini.c_str());
    g_deathDelay = (float)_wtof(w);
    if (!(g_deathDelay >= 0.f && g_deathDelay < 120.f)) g_deathDelay = 3.f;
    g_dropAssist = GetPrivateProfileIntW(L"LP1Test", L"BossDropAssist", 1, ini.c_str()) != 0;
    GetPrivateProfileStringW(L"LP1Test", L"BossDropEvery", L"12", w, 32, ini.c_str());
    g_dropEvery = (float)_wtof(w);
    if (!(g_dropEvery > 0.f && g_dropEvery < 600.f)) g_dropEvery = 12.f;
    if (g_deathFix || g_dropAssist) {
        HookCode((void*)0x00A747B0, (void*)hkAk40Act94, (void**)&oAk40Act94, "uAk40::vfunc_94 0x00A747B0 (LP1 boss death)");
        HookCode((void*)0x00A747C0, (void*)hkAk40Act96, (void**)&oAk40Act96, "uAk40::vfunc_96 0x00A747C0 (LP1 boss death)");
        Lp1MissionAddHook(&kBossHook);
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
