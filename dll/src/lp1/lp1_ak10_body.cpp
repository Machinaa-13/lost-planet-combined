// LP1 uAk10's (Green Eye's) two Havok body spheres in LP2's Havok (Break3, 2026-12-10; parity s223-WC04).
// API: lp1_ak10.h (Lp1Ak10BodyMake / Lp1Ak10BodyKey / Lp1Ak10BodyDrop, called from lp1_ak10.cpp's unit step).
// Notes: notes\engine\physics-havok.md "The Green Eye's body spheres (Break3)".
//
// LP1's uAk10::setup (call at 0x0077E7CF) runs FUN_0067F7A0 (sPlanetMain 0x00CD2EB0): two sphere bodies through
// FUN_00665040 (sHavok, locked) -> FUN_00662FC0 (hkpSphereShape FUN_00A51430, cinfo FUN_00662D10, add FUN_00662970):
//   +0x315160: radius 950 cm at joint 0 x (0, 484, 0)      material 0xD, descriptor +0x38 = 500 (mass), the rest
//   +0x315164: radius 500 cm at joint 0x33 x (0, 420, 0)   LP1's defaults (0.1, 0.05, 0.5, 0.4, filter 0x100)
// each set keyframed (FUN_00661050(1, body) = sHavok::setMotionType). Every update uAk10::vfunc_21 (call 0x00774BAA)
// runs FUN_0067F9D0: both bodies hard-keyframed (FUN_006610D0 -> hkpKeyFrameUtility::applyHardKeyFrame FUN_00A81510,
// position x 0.01 (m), the unit's quaternion +0x40, inverse time 29.97 = 0x41EFC25B) to the same joint points. Removed
// (FUN_0067F660) by the carcass switch uAk10::vfunc_327 and the dtor. One pair per sPlanetMain, not per unit.
// The bodies are what throws the NEVEC pieces under the Green Eye (LP1 game\LP1o 2026-12-10: skipping the keyframe call
// removes the kick; see the note). Nothing in uOm8604's code or the stomp's own volume does it.
//
// LP2 (same calls): descriptor init 0x00806090 (HavokInfo, same 0x50-byte layout as LP1's 0x0065FAB0), sphere body
// 0x0080AA40 (thiscall sHavok (radius cm, descriptor), RET 8; = LP1's 0x00662FC0 without the lock), setMotionType
// 0x00808A90 (thiscall (1, body), RET 8), applyHardKeyFrame 0x0111C6B0 (cdecl (pos m, quat, invDt, body); LP2's copy
// has no callers), removeBody 0x00808260. Our wrappers take sHavok's lock (+4 when +0x1C or 0x018DE3A5) and set
// +0x6911 as LP2's own wrappers do.
// Switch: [LP1Test] Ak10Spheres=1 (0 = no bodies; the NEVEC pieces then only fall).
#include "../lpc.h"
#include "lp1_ak10.h"
#include "../lp2_locks.h"   // Lp2LockSnap / Lp2LockFault
#include <cstring>
#include <string>

namespace {

typedef unsigned char u8;
constexpr uintptr_t kHavokPtr = 0x01852190;
constexpr uintptr_t kInfoInit = 0x00806090, kSphereBody = 0x0080AA40, kSetMotion = 0x00808A90, kHardKey = 0x0111C6B0,
                    kRemoveBody = 0x00808260;
constexpr DWORD kLockFlag = 0x018DE3A5;
constexpr float kInvDt = 29.97f;   // LP1 0x41EFC25B

using InfoInit_t = void(__fastcall*)(void* info);
using SphereBody_t = void*(__fastcall*)(void* hk, void* edx, float radius, void* info);
using SetMotion_t = void(__fastcall*)(void* hk, void* edx, int type, void* body);
using HardKey_t = void(__cdecl*)(const float* pos, const float* quat, float invDt, void* body);
using RemoveBody_t = void(__fastcall*)(void* hk, void* edx, void** body);

struct Sphere { int joint; float up, radius, mass; };
const Sphere kSph[2] = {{0, 484.f, 950.f, 500.f}, {0x33, 420.f, 500.f, 500.f}};

bool g_on = true, g_read;
bool g_atJoints = false;   // [LP1Test] Ak10SpheresAtJoints=1: make them at the joints (no fly-in; not LP1)
SRWLOCK g_lock = SRWLOCK_INIT;
void* g_body[2];
void* g_world;       // sHavok +0x38 when the pair was made (a new world = the old pair is gone with it)
long g_made, g_keys, g_drops;

template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
u8* Hk() { u8* hk = nullptr; return Rd((void*)kHavokPtr, &hk) ? hk : nullptr; }
void* World(u8* hk) { void* w = nullptr; return hk && Rd(hk + 0x38, &w) ? w : nullptr; }

void ReadIni() {
    if (g_read) return;
    g_read = true;
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    g_on = GetPrivateProfileIntW(L"LP1Test", L"Ak10Spheres", 1, ini.c_str()) != 0;
    g_atJoints = GetPrivateProfileIntW(L"LP1Test", L"Ak10SpheresAtJoints", 0, ini.c_str()) != 0;
}

// LP1 0x00662A00 (by joint id) -> LP2 remap +0x258, joints +0x254 (0x90 each, world rows +0x50..+0x8C):
// world point of (0, up, 0) in the joint's frame
bool JointPoint(u8* u, int id, float up, float out[3]) {
    u8* remap = nullptr; u8* J = nullptr; u8 idx = 0xFF;
    if (!Rd(u + 0x258, &remap) || !Rd(u + 0x254, &J) || !remap || !J || !Rd(remap + (id & 0xFF), &idx) || idx == 0xFF) return false;
    float m[16];
    for (int i = 0; i < 16; i++) if (!Rd(J + idx * 0x90 + 0x50 + 4 * i, &m[i])) return false;
    for (int i = 0; i < 3; i++) out[i] = m[4 + i] * up + m[12 + i];
    return out[0] == out[0] && out[1] == out[1] && out[2] == out[2];
}

// sHavok's lock + busy flag around f (as LP2's 0x00808670 / 0x00808A90)
template <class F> bool Locked(u8* hk, const char* where, F f) {
    bool lock = false, ok = false;
    Lp2LockSnap snap;
    __try {
        u8 g = 0;
        Rd((void*)kLockFlag, &g);
        lock = *(hk + 0x1C) != 0 || g != 0;
        if (lock) EnterCriticalSection((LPCRITICAL_SECTION)(hk + 4));
        *(hk + 0x6911) = 1;
        f();
        *(hk + 0x6911) = 0;
        if (lock) LeaveCriticalSection((LPCRITICAL_SECTION)(hk + 4));
        ok = true;
    } __except (Lp2LockFault(GetExceptionCode(), snap, where)) {
        __try { *(hk + 0x6911) = 0; if (lock) LeaveCriticalSection((LPCRITICAL_SECTION)(hk + 4)); } __except (EXCEPTION_EXECUTE_HANDLER) {}
    }
    return ok;
}

void* MakeOne(u8* hk, const Sphere& s, const float pos[3]) {
    __declspec(align(16)) u8 info[0x60] = {};
    void* body = nullptr;
    Locked(hk, "lp1_ak10_body.cpp:MakeOne", [&]() {
        ((InfoInit_t)kInfoInit)(info);
        float* f = (float*)info;
        f[4] = pos[0]; f[5] = pos[1]; f[6] = pos[2];   // +0x10 position (cm)
        *(DWORD*)(info + 0x30) = 0;                    // flags (LP1 param_6 = 0)
        *(DWORD*)(info + 0x34) = 0xD;                  // material
        f[0x38 / 4] = s.mass;
        f[0x3C / 4] = 0.1f; f[0x40 / 4] = 0.05f; f[0x44 / 4] = 0.5f; f[0x48 / 4] = 0.4f;
        *(DWORD*)(info + 0x4C) = 0x100;                // filter info (LP1's default)
        body = ((SphereBody_t)kSphereBody)(hk, nullptr, s.radius, info);
    });
    if (!body) return nullptr;
    Lp2LockSnap snap;
    __try { ((SetMotion_t)kSetMotion)(hk, nullptr, 1, body); }   // 1 = keyframed (takes the lock itself)
    __except (Lp2LockFault(GetExceptionCode(), snap, "lp1_ak10_body.cpp:setMotion")) {}
    return body;
}

void RemoveAll(u8* hk) {
    for (auto& b : g_body) {
        if (!b) continue;
        Lp2LockSnap snap;
        __try { ((RemoveBody_t)kRemoveBody)(hk, nullptr, &b); } __except (Lp2LockFault(GetExceptionCode(), snap, "lp1_ak10_body.cpp:remove")) {}
        b = nullptr;
    }
}

}  // namespace

void Lp1Ak10BodyMake(void* unit) {
    ReadIni();
    if (!g_on || !unit) return;
    u8* u = (u8*)unit;
    u8* hk = Hk();
    void* world = World(hk);
    if (!world) return;
    AcquireSRWLockExclusive(&g_lock);
    // LP1 overwrites the pair without removing it (each uAk10's setup); we keep one pair
    if (g_world == world) RemoveAll(hk);
    g_body[0] = g_body[1] = nullptr;
    g_world = world;
    // LP1 makes them in the unit's set-up, before its joints are posed: FUN_00662A00 hands back the identity, so both
    // start at the world origin, (0, 484 / 420, 0) cm (LP1o 2026-12-10: the pair flew in from ~(0, 5, -3) m), and the
    // first hard keyframes send them to the Green Eye at Havok's velocity cap (199 m/s measured): 594 m in ~3 s, through
    // whatever lies on the way in. That flight is the s223-WC04 kick of the NEVEC pieces (~2.8 s after the break).
    for (int i = 0; i < 2; i++) {
        float p[3] = {0.f, kSph[i].up, 0.f};
        if (g_atJoints) JointPoint(u, kSph[i].joint, kSph[i].up, p);
        g_body[i] = MakeOne(hk, kSph[i], p);
    }
    g_made++;
    void* b0 = g_body[0]; void* b1 = g_body[1];
    ReleaseSRWLockExclusive(&g_lock);
    Log("ak10 body: LP1's Havok spheres made (r 9.5 m for joint 0, r 5 m for joint 0x33, keyframed, %s): %p %p",
        g_atJoints ? "at the joints" : "at the origin as LP1", b0, b1);
}

void Lp1Ak10BodyKey(void* unit) {
    if (!g_on || !unit) return;
    u8* u = (u8*)unit;
    u8* hk = Hk();
    void* world = World(hk);
    AcquireSRWLockExclusive(&g_lock);
    if (!world || world != g_world || (!g_body[0] && !g_body[1])) { ReleaseSRWLockExclusive(&g_lock); return; }
    __declspec(align(16)) float q[4] = {0, 0, 0, 1};
    for (int i = 0; i < 4; i++) Rd(u + 0x40 + 4 * i, &q[i]);
    for (int i = 0; i < 2; i++) {
        void* b = g_body[i];
        __declspec(align(16)) float p[4] = {0, 0, 0, 0};
        if (!b || !JointPoint(u, kSph[i].joint, kSph[i].up, p)) continue;
        p[0] *= 0.01f; p[1] *= 0.01f; p[2] *= 0.01f;
        Locked(hk, "lp1_ak10_body.cpp:key", [&]() { ((HardKey_t)kHardKey)(p, q, kInvDt, b); });
    }
    g_keys++;
    ReleaseSRWLockExclusive(&g_lock);
}

void Lp1Ak10BodyDrop(bool worldAlive) {
    AcquireSRWLockExclusive(&g_lock);
    bool had = g_body[0] || g_body[1];
    u8* hk = Hk();
    if (worldAlive && had && World(hk) == g_world) RemoveAll(hk);
    g_body[0] = g_body[1] = nullptr;
    g_world = nullptr;
    if (had) g_drops++;
    ReleaseSRWLockExclusive(&g_lock);
    if (had) Log("ak10 body: LP1's Havok spheres %s", worldAlive ? "removed" : "forgotten (world gone)");
}

bool Lp1Ak10BodyState(void* out[2], long* made, long* keys) {
    AcquireSRWLockShared(&g_lock);
    if (out) { out[0] = g_body[0]; out[1] = g_body[1]; }
    if (made) *made = g_made;
    if (keys) *keys = g_keys;
    bool any = g_body[0] || g_body[1];
    ReleaseSRWLockShared(&g_lock);
    return any;
}

// body i's centre in cm (LP2 hkpRigidBody +0x140 = the motion's centre of mass in world space, m: 0x0111C6B0 reads it)
bool Lp1Ak10BodyPos(int i, float out[3]) {
    bool ok = false;
    AcquireSRWLockShared(&g_lock);
    void* b = i == 0 || i == 1 ? g_body[i] : nullptr;
    if (b) {
        float m[3];
        ok = Rd((u8*)b + 0x140, &m[0]) && Rd((u8*)b + 0x144, &m[1]) && Rd((u8*)b + 0x148, &m[2]);
        if (ok) for (int k = 0; k < 3; k++) out[k] = m[k] * 100.f;
    }
    ReleaseSRWLockShared(&g_lock);
    return ok;
}
