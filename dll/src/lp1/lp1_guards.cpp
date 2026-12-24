// Guards for LP1 content running on LP2's engine (Forge, 2026-11-02). Installed by Lp1MissionInstall().
//
// sHavok's body setters (all thiscall on sHavok, `body` an hkpRigidBody-owning object whose hkpEntity sits at +0xE0)
// call the entity's vtable through body +0xE0:
//   0x008085C0 (vec*, body)           RET 8    slot +0x44   angular velocity (Doorpush 2026-12-23, Names1)
//   0x00808670 (vec*, body)           RET 8    slot +0x40   linear velocity (was named setBodyPosition)
//   0x00808720 (vec*, body)           RET 8    slot +0x4C   linear impulse
//   0x008087D0 (vec*, body)           RET 8    slot +0x54
//   0x00808880 (vec*, vec*, x, body)  RET 0x10 slot +0x58
//   0x00808260 removeBody (BYTE** pBody) RET 4: world->removeEntity(*pBody) then *pBody = 0
// LP1's s111 boss uAk40 (a class LP2 never places; LP2 model ak15) hands them a "body" whose +0xE0 is not an entity
// (it points at hkpMoppCode-side data: slot +0x40 is 0, slot +0x44 is string bytes): EIP 0 / EIP garbage about 1 s
// after the boss wakes (crashes 20261102-134703 and -183418, LP2m). The guard skips a call whose slot isn't code in the
// exe, logs the first few, and lets everything else run as before. [LP1Test] HavokBodyGuard=0 turns it off.
// Hive 2026-11-02: the cause was LP2's uAk15 rock rain (NaN rotations -> bodies freed inside addEntity), fixed in
// lp1_boss.cpp. The guard stays as a safety net and now acts on LP1 stages only (LP2's own content runs untouched).
#include "../lpc.h"

bool Lp1BossStageUp();   // lp1_boss.cpp (Hive 2026-11-02): an LP1 stage is up

namespace {

using Set2_t = void(__fastcall*)(void* self, void* edx, const float* v, BYTE* body);
using Set4_t = void(__fastcall*)(void* self, void* edx, const float* v, const float* w, int x, BYTE* body);
Set2_t oSet44, oSet40, oSet4C, oSet54;
Set4_t oSet58;
using Remove_t = void(__fastcall*)(void* self, void* edx, BYTE** pBody);
Remove_t oRemove;
volatile LONG g_skipped;

bool InExeCode(DWORD a) { return a >= 0x00401000 && a < 0x0135E000; }  // LP2DX11 .text (imports start at 0x0135E1E8)

bool BodyOk(BYTE* body, int slot) {
    if (!Lp1BossStageUp()) return true;   // Hive 2026-11-02: LP1 stages only
    __try {
        if (!body) return true;   // the originals check null themselves
        DWORD* vt = *(DWORD**)(body + 0xE0);
        if (!vt) return false;
        return InExeCode(vt[slot / 4]);
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

void Skip(BYTE* body, int slot) {
    LONG n = InterlockedIncrement(&g_skipped);
    if (n <= 5 || (n % 1000) == 0)
        Log("lp1 guard: sHavok body call (entity slot +0x%X) skipped for a non-entity body %p, %ld so far", slot, body, n);
}

#define GUARD2(slot, orig) \
    void __fastcall hk##slot(void* self, void* edx, const float* v, BYTE* body) { \
        if (!BodyOk(body, 0x##slot)) { Skip(body, 0x##slot); return; } \
        orig(self, edx, v, body); \
    }
GUARD2(44, oSet44)
GUARD2(40, oSet40)
GUARD2(4C, oSet4C)
GUARD2(54, oSet54)
void __fastcall hk58(void* self, void* edx, const float* v, const float* w, int x, BYTE* body) {
    if (!BodyOk(body, 0x58)) { Skip(body, 0x58); return; }
    oSet58(self, edx, v, w, x, body);
}

void __fastcall hkRemove(void* self, void* edx, BYTE** pBody) {
    // Hive 2026-11-02: without a world (sHavok +0x38) removeBody does nothing; at an area exit the world goes first
    // and takes its bodies with it, so the objects' later removeBody calls hold freed pointers: let the original no-op.
    DWORD world = 0;
    __try { world = *(DWORD*)((BYTE*)self + 0x38); } __except (EXCEPTION_EXECUTE_HANDLER) {}
    if (!world) {
        static volatile LONG quiet;
        BYTE* b = nullptr;
        __try { b = pBody ? *pBody : nullptr; } __except (EXCEPTION_EXECUTE_HANDLER) {}
        if (b && !BodyOk(b, 0x40) && InterlockedIncrement(&quiet) <= 3)
            Log("lp1 guard: removeBody of a freed body %p after the world is gone (the original does nothing)", b);
        oRemove(self, edx, pBody);
        return;
    }
    BYTE* body = nullptr;
    __try { body = pBody ? *pBody : nullptr; } __except (EXCEPTION_EXECUTE_HANDLER) { body = nullptr; }
    if (body && !BodyOk(body, 0x40)) {   // never added to the world as an entity: just forget it, as removeBody does
        Skip(body, 0);
        __try { *pBody = nullptr; } __except (EXCEPTION_EXECUTE_HANDLER) {}
        return;
    }
    oRemove(self, edx, pBody);
}

}  // namespace

long Lp1GuardSkips() { return g_skipped; }

void Lp1GuardsInstall() {
    static bool done;
    if (done) return;
    done = true;
    if (GetPrivateProfileIntW(L"LP1Test", L"HavokBodyGuard", 1, (g_gameDir + L"\\LPC.ini").c_str()) == 0) {
        Log("lp1 guard: off ([LP1Test] HavokBodyGuard=0)");
        return;
    }
    HookCode((void*)0x008085C0, (void*)hk44, (void**)&oSet44, "sHavok body setter 0x008085C0 (LP1 guard)");
    HookCode((void*)0x00808670, (void*)hk40, (void**)&oSet40, "sHavok::setBodyLinearVelocity 0x00808670 (LP1 guard)");
    HookCode((void*)0x00808720, (void*)hk4C, (void**)&oSet4C, "sHavok body setter 0x00808720 (LP1 guard)");
    HookCode((void*)0x008087D0, (void*)hk54, (void**)&oSet54, "sHavok body setter 0x008087D0 (LP1 guard)");
    HookCode((void*)0x00808880, (void*)hk58, (void**)&oSet58, "sHavok body setter 0x00808880 (LP1 guard)");
    HookCode((void*)0x00808260, (void*)hkRemove, (void**)&oRemove, "sHavok::removeBody 0x00808260 (LP1 guard)");
}
