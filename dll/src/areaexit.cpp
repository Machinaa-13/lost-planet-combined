// Area change: LP2 calls into freed memory (Cine14, 2026-12-23). Notes: notes\engine\areas-and-loading.md "Area schedulers".
//
// An area's uGlobalScheduler (move line 8) starts six uPlanetSchedulers (light, filter, scenery, effect, object, sound; move line
// 5) and keeps their addresses at +0x44. When the area goes, all units are deleted in one frame, line by line: the six first, then
// the global one, whose destructor 0x008B8C00 ends each of the six that still says it lives. LP2 clears addresses of dying units
// (vfunc_13, sPlanetUnit::threadJob 0x008674D0), but only in units that aren't dying themselves, so here all six are stale. That
// goes well while nobody has used the freed memory; what lay there twice (LP2g 20261222-172122, LP2r 20261223-182356) said "alive"
// and had 20.0 for a vtable: call to address 0. Here a scheduler takes itself out of the list when it is deleted.
// [General] AreaExitSafe=1 (0 = LP2's own behaviour; door area.exitSafe).
#include "lpc.h"
#include <cstring>

namespace {

constexpr uintptr_t kLoad = 0x008B91C0;       // uGlobalScheduler::vfunc_05: makes the six; ECX = this, plain RET
constexpr uintptr_t kGlobalDtor = 0x008B8C00; // uGlobalScheduler::dtorBody; ECX = this, plain RET
constexpr uintptr_t kChildDtor = 0x008C48F0;  // uPlanetScheduler::dtor(byte free); ECX = this, RET 4
constexpr int kSlots = 6, kList = 0x44;

struct Owner {   // a living uGlobalScheduler
    uint8_t* unit;
    uint8_t* child[kSlots];
    bool gone[kSlots];   // that child is deleted
    bool held[kSlots];   // test: deleted, but its memory not freed yet
} g_owner[4];
int g_on = 1;
unsigned g_exits, g_stale, g_reused, g_poisoned;
int g_poison;   // test (door area.exitPoison): see hkChildDtor

void(__fastcall* oLoad)(uint8_t*, void*);
void(__fastcall* oGlobalDtor)(uint8_t*, void*);
void*(__fastcall* oChildDtor)(uint8_t*, void*, uint8_t);

uint8_t** Slot(uint8_t* unit, int i) { return (uint8_t**)(unit + kList + 4 * i); }

void __fastcall hkLoad(uint8_t* unit, void* edx) {
    oLoad(unit, edx);
    Owner* o = nullptr;
    for (Owner& x : g_owner) if (x.unit == unit) o = &x;
    for (Owner& x : g_owner) if (!o && !x.unit) o = &x;
    if (!o) { Log("areaexit: WARNING: more than 4 global schedulers alive"); return; }
    *o = {unit};
    for (int i = 0; i < kSlots; ++i) o->child[i] = *Slot(unit, i);
}

void FreeUnit(uint8_t* p) {   // as the end of a unit's destructor: the object heap's vfunc_06
    uint8_t* heap = *(uint8_t**)0x0184FBDC;
    ((void(__thiscall*)(void*, void*))(*(void***)heap)[6])(heap, p);
}

// Test: with area.exitPoison 1 the deleted scheduler's memory gets the first two words found in both crashes (20.0, 1) and
// is freed only after its owner is gone, so LP2 meets the crash's situation at every area change.
void* __fastcall hkChildDtor(uint8_t* child, void* edx, uint8_t free) {
    bool hold = false;
    for (Owner& o : g_owner) {
        if (!o.unit) continue;
        for (int i = 0; i < kSlots; ++i) {
            if (o.child[i] != child || o.gone[i] || *Slot(o.unit, i) != child) continue;
            o.gone[i] = true;
            if (g_on) *Slot(o.unit, i) = nullptr;
            if (g_poison && (free & 1)) hold = o.held[i] = true;
        }
    }
    void* ret = oChildDtor(child, edx, hold ? (uint8_t)(free & ~1) : free);
    if (hold) { ((uint32_t*)child)[0] = 0x41A00000; ((uint32_t*)child)[1] = 1; ++g_poisoned; }
    return ret;
}

// what LP2 would have found in the freed memory: does it still say "alive" (state 1 or 2)?
bool SaysAlive(uint8_t* p, uint32_t* first) {
    __try { *first = *(uint32_t*)p; uint32_t s = *(uint32_t*)(p + 4) & 7; return s == 1 || s == 2; }
    __except (EXCEPTION_EXECUTE_HANDLER) { *first = 0; return false; }
}

void __fastcall hkGlobalDtor(uint8_t* unit, void* edx) {
    uint8_t* held[kSlots] = {};
    for (Owner& o : g_owner) {
        if (o.unit != unit) continue;
        ++g_exits;
        for (int i = 0; i < kSlots; ++i) {
            uint32_t first;
            if (!o.gone[i]) continue;
            g_stale += *Slot(unit, i) == o.child[i];
            if (o.held[i]) held[i] = o.child[i];
            if (held[i] || !SaysAlive(o.child[i], &first)) continue;
            ++g_reused;
            Log("areaexit: area scheduler %d (%p) was deleted and its memory used again (first word 0x%08X): %s", i, o.child[i],
                first, g_on ? "LP2 would have crashed here" : "LP2 calls it now (AreaExitSafe=0)");
        }
        o = Owner{};   // Squad7 2026-12-24: the children too (crash_warploop's sweep: g_owner +0x4..+0x18 held them after the free)
    }
    oGlobalDtor(unit, edx);
    for (uint8_t* p : held) if (p) FreeUnit(p);
}

}  // namespace

bool AreaExitDoorGet(const char* n, double* v) {   // door area.*
    if (!strcmp(n, "safe")) *v = g_on;
    else if (!strcmp(n, "exits")) *v = g_exits;
    else if (!strcmp(n, "stale")) *v = g_stale;
    else if (!strcmp(n, "reused")) *v = g_reused;
    else if (!strcmp(n, "poison")) *v = g_poison;
    else if (!strcmp(n, "poisoned")) *v = g_poisoned;
    else return false;
    return true;
}
bool AreaExitDoorSet(double v) { g_on = v != 0; return true; }
bool AreaExitPoisonSet(double v) { g_poison = v != 0; return true; }

void AreaExitInstall() {   // main.cpp, after the exe check
    g_on = GetPrivateProfileIntW(L"General", L"AreaExitSafe", 1, (g_gameDir + L"\\LPC.ini").c_str());
    bool ok = HookCode((void*)kLoad, (void*)hkLoad, (void**)&oLoad, "uGlobalScheduler::vfunc_05 0x008B91C0 (AreaExitSafe)") &&
              HookCode((void*)kChildDtor, (void*)hkChildDtor, (void**)&oChildDtor, "uPlanetScheduler::dtor 0x008C48F0 (AreaExitSafe)") &&
              HookCode((void*)kGlobalDtor, (void*)hkGlobalDtor, (void**)&oGlobalDtor, "uGlobalScheduler::dtorBody 0x008B8C00 (AreaExitSafe)");
    Log("areaexit: [General] AreaExitSafe=%d%s", g_on, ok ? "" : ", WARNING: not all hooks are in");
}
