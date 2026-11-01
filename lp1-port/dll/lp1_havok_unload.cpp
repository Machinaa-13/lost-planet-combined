// DRAFT (job 06, Permafrost) for the main session to integrate into work\dll\src\ (new file).
//
// Fixes the crash when leaving an area that uses one of our generated Havok floors (lpc\havokdata\hav<stage>.hkx,
// work\lp1-port\lp1_hkx.py): access violation in Havok's broadphase (0x01254170, called from the phantom removal
// 0x010685F0 inside the world teardown 0x01069760), seen in aCampaignResult right after 1-08 cleared.
//
// Cause. The game loads an area Havok file per sPlanetHavok slot (0x0084BD60 / 0x0084B950 -> 0x00809E00):
// it adds physicsData->systems[0] to the world (all its bodies) but remembers only rigidBodies[0] in the slot
// (slot = this + 0x64 + 16 * i: +4 body, +8 rHkCollision resource, +0xC second resource). On unload
// (0x0084BA40 for one slot, 0x0084B8E0 for all 0x100 slots, called from aAreaEpisodeBase::vfunc_08 0x0087C340)
// it removes only that body (0x00808260) and then releases the resource, which frees the packfile memory the
// bodies live in. LP2's own area files have exactly one body, so that is enough for them. Ours have up to ~1000
// (one fixed body per 64-triangle chunk, because the game has no MOPP compiler): bodies 1..n-1 stay in the world
// pointing at freed memory, and the next broadphase update writes through them.
//
// Fix. Before the game unloads a slot, remove the other bodies of our files too. lp1_hkx.py marks its files:
// body 0's name is "lpc<n>" (n = body count) and the bodies follow each other in the packfile data, 0x230 bytes
// apart (0x220 hkpRigidBody + 16-byte name). Capcom's files are named "hav" and are left alone.
//
// Hooks (both __thiscall, ret 4; checked in the bytes):
//   0x0084BA40  void sPlanetHavok::unloadSlot(int slot)
//   0x0084B8E0  void sPlanetHavok::unloadAll(int unused)
// Called: 0x00808260  void sHavok::removeBody(hkpRigidBody** body)  (__thiscall, ret 4; removes the entity from
//         the world under the sHavok lock and clears *body; does nothing if the world is gone)
//
// Integration: add `void Lp1HavokInstall();` to lpc.h and call it from main.cpp next to Lp1RedirectInstall().
// Always on (it only acts on files carrying the marker).
#include "lpc.h"
#include <cstdint>
#include <cstdlib>
#include <cstring>

namespace {

using Unload_t = void(__fastcall*)(BYTE* self, void* edx, int arg);
using RemoveBody_t = void(__fastcall*)(BYTE* self, void* edx, BYTE** body);
Unload_t oUnloadSlot, oUnloadAll;
const RemoveBody_t RemoveBody = (RemoveBody_t)0x00808260;

const uint32_t kSlotBase = 0x68;     // this + 0x64 + 16 * slot + 4 = the slot's rigid body
const uint32_t kSlotStride = 0x10;
const int kSlots = 0x100;
const uint32_t kBodyStride = 0x230;  // lp1_hkx.BODY_STRIDE
const uint32_t kNameOffset = 0x74;   // hkpWorldObject::m_name (const char*)

// Number of bodies in one of our files, or 0 if this isn't one.
int OurBodyCount(BYTE* body0) {
    __try {
        const char* name = *(const char**)(body0 + kNameOffset);
        if (!name || strncmp(name, "lpc", 3)) return 0;
        int n = atoi(name + 3);
        return (n > 1 && n <= 8192) ? n : 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

bool LooksLikeSibling(BYTE* body0, BYTE* b) {
    __try {
        if (*(void**)b != *(void**)body0) return false;            // same vtable (hkpRigidBody)
        const char* name = *(const char**)(b + kNameOffset);
        return name && !strcmp(name, "hav");
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void RemoveSiblings(BYTE* self, int slot) {
    BYTE* body0 = *(BYTE**)(self + kSlotBase + kSlotStride * slot);
    if (!body0) return;
    int n = OurBodyCount(body0);
    if (!n) return;
    int removed = 0;
    for (int i = 1; i < n; i++) {
        BYTE* b = body0 + kBodyStride * i;
        if (!LooksLikeSibling(body0, b)) {
            Log("lp1 havok: slot %d body %d doesn't look like ours, stopping", slot, i);
            break;
        }
        BYTE* p = b;
        RemoveBody(self, nullptr, &p);
        removed++;
    }
    Log("lp1 havok: slot %d: removed %d of %d extra floor bodies before unload", slot, removed, n - 1);
}

void __fastcall hkUnloadSlot(BYTE* self, void* edx, int slot) {
    if (slot >= 0 && slot < kSlots) RemoveSiblings(self, slot);
    oUnloadSlot(self, edx, slot);
}

void __fastcall hkUnloadAll(BYTE* self, void* edx, int arg) {
    for (int s = 0; s < kSlots; s++) RemoveSiblings(self, s);
    oUnloadAll(self, edx, arg);
}

}  // namespace

void Lp1HavokInstall() {
    HookCode((void*)0x0084BA40, (void*)hkUnloadSlot, (void**)&oUnloadSlot, "sPlanetHavok unload slot 0x0084BA40");
    HookCode((void*)0x0084B8E0, (void*)hkUnloadAll, (void**)&oUnloadAll, "sPlanetHavok unload all 0x0084B8E0");
}
