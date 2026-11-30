// Grapple range and grapple chaining (Stride2, 2026-11-03). Chris: "I want the grapple range to be longer; if I'm
// jumping off of grappling, I want to be able to grapple again."
// Switches: LPC.ini [Feel] GrappleRange=1.75 (<= 10: times LP2's range; > 10: centimetres; 1 = LP2),
// [Feel] GrappleChain=1. Findings and numbers: notes\sprint.md "Round 5", notes\engine\units-and-characters.md.
//
// 1. Range. LP2's anchor (uWp00) range is the plain float constant 1100.0 at 0x0138A01C (11 m), shared with ~12 other
//    users (Akrid AI, VS code, the AI's grapple planning), so the constant itself stays. The anchor reads it at these
//    five instructions, and we point their memory operand at our own float (feel::g_set.grappleRangeCm, host memory,
//    so the pointer stays valid across lpc_game.dll reloads):
//    - 0x00ED6FDA reticle FUN_00ED69A0, human branch: "grapple point in range" (aim state 3) when
//      |hit - you| + 10 (0x017EB528) < range;
//    - 0x00C89D31 anchor shot start FUN_00C89AB0: the aim point is used when it is within 1.2 (0x017CEFF4) x range;
//    - 0x00C8A23F same function, flight: the hook retracts (vtable +0xE8 (0, 8)) when it is farther than range;
//    - 0x00C8AACA FUN_00C8A720 (the shot without an aim point): the same flight limit;
//    - 0x00C86303 uWp00 ctor: uWp00::mRange (+0x225C) = range (new anchors).
//    So the reticle hint and the real shot use the same number. The rope pull itself has no length limit.
// 2. Chain. LP2's grapple: (0, 0x25) fire + pull, (0, 0x26) arrive, then (0, 0x27) climb + (0, 0x28) LP2's own jump off
//    the top (motions 5 / 0x8C, then 0x0C landing), or the hang (mStatus 0x800000 + mUCharFlag2 bit 29, the brain's
//    hang step FUN_00928960) and a jump from it. Only the brain's on-foot step FUN_00928DE0 tries the grapple, only
//    on the ground, and Snap's GrappleInAir (reloadcancel.cpp) adds mid-air shots for jump / fall steps 3 / 4 / 0x0A.
//    The grapple jump (0x28) and the jump from a hang are other steps, and during 0x28 the brain's task step returns
//    first, so the on-foot step never runs: no second grapple. Ours: after the player brain's frame
//    (cThinkPlHm::vfunc_07 0x0093FA70), when your character is in one of those airborne steps, the grapple input is
//    pressed and the aim has a grapple point in range, we make the same shot call LP2's on-foot step makes
//    (FUN_00923AF0(think, unit, slot 6), through Snap's hook so a reload is cancelled as on the ground).
#include "feel.h"
#include "../liveunit.h"
#include "../lp2_locks.h"   // Hang 2026-11-25: Lp2LockSnap / Lp2LockFault
#include <cmath>
#include <cstring>

namespace feel {

constexpr uintptr_t kRangeConst = 0x0138A01C;  // f32 1100.0
struct Site { uintptr_t ins; const char* what; };
static const Site kSites[] = {
    {0x00ED6FDA, "reticle grapple-point test (human)"},
    {0x00C89D31, "anchor shot: aim point cap (x1.2)"},
    {0x00C8A23F, "anchor flight limit"},
    {0x00C8AACA, "anchor flight limit (no aim point)"},
    {0x00C86303, "uWp00 ctor mRange"},
};
static bool g_patched[5];

float GrappleRangeCm() {
    float r = g_set.grappleRange;
    float cm = r <= 10.f ? 1100.f * r : r;
    if (!(cm >= 100.f && cm <= 20000.f)) cm = 1100.f;
    return cm;
}

static void PatchSites() {
    g_set.grappleRangeCm = GrappleRangeCm();
    uint32_t ours = (uint32_t)(uintptr_t)&g_set.grappleRangeCm;
    for (int i = 0; i < 5; i++) {
        BYTE* p = (BYTE*)kSites[i].ins;
        int at = -1;
        for (int k = 2; k <= 5; k++)
            if (*(uint32_t*)(p + k) == kRangeConst || *(uint32_t*)(p + k) == ours) { at = k; break; }
        if (at < 0) { Log("feel: grapple range: %#x %s: operand not found, not patched", (unsigned)kSites[i].ins, kSites[i].what); continue; }
        DWORD old;
        if (!VirtualProtect(p + at, 4, PAGE_EXECUTE_READWRITE, &old)) continue;
        *(uint32_t*)(p + at) = ours;
        VirtualProtect(p + at, 4, old, &old);
        FlushInstructionCache(GetCurrentProcess(), p, 16);
        g_patched[i] = true;
    }
    int n = 0;
    for (bool b : g_patched) n += b;
    Log("feel: GrappleRange=%g -> %.0f cm (LP2: 1100 cm), %d of 5 anchor / reticle reads patched", g_set.grappleRange,
        g_set.grappleRangeCm, n);
}

// ---- chain
// LiveUnit 2026-11-30: a LiveRef (liveunit.h): null once its area instance ended (a new stage's unit at its address is not yours)
static LiveRef g_me;
static LiveRef g_think;        // (LiveUnit 2026-11-30: LiveRef) your brain (from the brain frame hook)
static double g_aimUntil;      // round 6b: aiming on the wire until (fire held + 0.6 s)
static double g_firedT, g_logT;
static bool g_pressWas;
using PlHmThink_t = char(__fastcall*)(BYTE* think, void* edx, void* ctx, BYTE* u);
static PlHmThink_t oPlHmThink;
using Shoot_t = short(__fastcall*)(void* ctx, void* edx, BYTE* think, BYTE* u, unsigned slot, int a4);

static BYTE* Record(BYTE* think) {
    uint8_t pl = think ? think[0x84] : 0xFF;
    return pl < 16 ? *(BYTE**)(0x01852080 + 4 * pl) : nullptr;
}
// the reticle's state-3 test (Snap's GrapplePoint in reloadcancel.cpp, with our range)
static bool PointInRange(BYTE* think, BYTE* u, float* dist) {
    BYTE* rec = Record(think);
    BYTE* a = rec ? *(BYTE**)(rec + 0x484) : nullptr;
    *dist = -1.f;
    if (!a || *(void**)(a + 0x204)) return false;
    if (!((*(uint32_t*)(a + 0x23C) & 0xC) || a[0x279])) return false;
    float* hit = (float*)(a + 0x140);
    float* p = (float*)(u + 0x30);
    float dx = hit[0] - p[0], dy = hit[1] - p[1], dz = hit[2] - p[2];
    *dist = sqrtf(dx * dx + dy * dy + dz * dz);
    return *dist + *(float*)0x017EB528 < g_set.grappleRangeCm;
}
// airborne steps the on-foot step (and so GrappleInAir) never sees: LP2's grapple jump (0x28) and the moves out of a
// hang (0x43 / 0x44 / 0x2B / 0x2C, the fly steps). Mode 0 only.
static bool ChainStep(BYTE* u) {
    if (u[0xB78] != 0) return false;
    switch (u[0xB79]) {
        case 0x28: case 0x2B: case 0x2C: case 0x43: case 0x44: return g_set.grappleChain;
        // Stride2 2026-11-05 (Chris: "when you grapple onto a T-tank ... allow grappling right after that backflip"):
        // a pull onto a surface the anchor sticks to with type 1 / 2 (tanks, overhangs: uWp00 mStickType +0x2250)
        // ends in LP2's flip off it, (0, 0x29): motion 0x8A in the air, then 0x0C landing, task 0x1C, so again the
        // on-foot step (the only grapple) never runs. [Rules] GrappleAfterFlip lets the chain fire there.
        case 0x29: return g_set.grappleAfterFlip;
    }
    return false;
}
// ---- round 6 (Stride2 2026-11-03): shoot while grappling ([Feel] GrappleShoot=1)
// LP2's shot decision for a weapon slot (cThinkPlayer::vfunc_38, reached through FUN_00923AF0(think, unit, slot, 0))
// refuses slot 0 unless the base motion's event bits (vtable +0x4A4(0) = unit +0x370) hold 0x10000000 ("may use the
// upper body") or unit +0xD80 bit 22; the upper-body drivers uHuman::vfunc_381 / vfunc_501 end a running shot the
// same way. And the brain only asks for shots in the on-foot step, in the anchor-out step while standing on the wire
// (0, 0x23) and in the hang step: not during the reel / climb / hop (brain task 0x1C: (0, 0x25 / 0x26 / 0x27 / 0x2C),
// LP2's hop (0, 0x28)). Ours: in all those grapple steps your character gets the bit for the shot call and the two
// upper-body drivers (reloadcancel.cpp hkShoot / AddAirBit, marked), and in the reel / hop steps we make the shot
// call the brain doesn't make, after its frame.
static bool GrappleStep(uint8_t step) {
    switch (step) {
        case 0x23: case 0x25: case 0x26: case 0x27: case 0x28: case 0x2B: case 0x2C:
        case 0x41: case 0x42: case 0x43: case 0x44: case 0x49: return true;
    }
    return false;
}
static bool ReelStep(uint8_t step) {  // the brain makes no shot call here
    return step == 0x25 || step == 0x26 || step == 0x27 || step == 0x28 || step == 0x2B || step == 0x2C;
}
// LP2's own shooting move at the end of a pull with the fire button held (cThinkHuman::vfunc_05 task 0x1C:
// (1, 0x0C) -> (1, 0x0D), and (1, 0x0E) / (1, 0x0F)): the wire aim covers it too
static bool WireAimState(BYTE* u);
bool GrappleShootState(BYTE* u) {
    return g_set.grappleShoot && u && u == g_me && u[0xB78] == 0 && GrappleStep(u[0xB79]);
}
static bool WireAimState(BYTE* u) {
    if (GrappleShootState(u)) return true;
    return g_set.grappleShoot && u && u == g_me && u[0xB78] == 1 && u[0xB79] >= 0x0C && u[0xB79] <= 0x0F;
}
static bool g_firePrev;
static void DevFire(BYTE* think) {  // dev door dev.fire: the fire button held (player record +0x3B8 / +0x3C0, 0x100)
    BYTE* rec = Record(think);
    bool on = g_set.devFire != 0;
    if (rec && on) {
        uint32_t bit = g_set.devFire == 2 ? 0x200 : 0x100;   // Tough 2026-11-24: 2 = the grenade button (map entry 8)
        *(uint32_t*)(rec + 0x3B8) |= bit;
        if (!g_firePrev) *(uint32_t*)(rec + 0x3C0) |= bit;
    }
    g_firePrev = on;
}

// ---- round 7 (Stride2 2026-11-05, Chris: "you are allowed to roll after another roll"): [Rules] DoubleRoll.
// LP2's roll is (0, 0x0D), motion 0x0D, 41 frames (1.37 s); the jump / roll gate FUN_009228D0 needs the base event
// window 0x40000000, which the roll motion only opens at frame 36, and the roll ends at about frame 36 too, so a
// roll press during the roll was simply lost (measured: presses at 0.7 / 0.95 / 1.1 s into a roll did nothing; only a
// press after the roll had ended rolled again). Ours: a roll press in the second half of a roll (frame >= 14) is kept
// for 0.6 s, and as soon as the roll's window opens or the roll has ended (standing / running), the next roll starts
// the way LP2's gate starts one: turn toward the stick (FUN_009BEDB0, limit 0x800), setEuler, request (0, 0x0D)
// through FUN_00901CC0, think vfunc +0xB4(unit, 1). Needs the stick pushed, like LP2's roll.
static double g_rollBuf;
bool DoubleRollPending() { return g_set.doubleRoll && g_rollBuf != 0 && Now() - g_rollBuf <= 0.6; }  // Roll 2026-11-28
static void DoubleRollAfter(void* ctx, BYTE* think, BYTE* u) {
    (void)ctx;
    if (!g_set.doubleRoll) { g_rollBuf = 0; return; }
    Lp2LockSnap lp2snap165;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try {
        bool rolling = u[0xB78] == 0 && u[0xB79] == 0x0D;
        float f = *(float*)(u + 0x2A0 + 0x18);
        bool pressed = ((char(__thiscall*)(BYTE*))(*(void***)think)[0x128 / 4])(think) != 0;  // cThinkPlayer::vfunc_74
        if (rolling && pressed && f >= 14.f && *(uint16_t*)(u + 0x2A0 + 4) == 0x0D) {
            if (!g_rollBuf) Log("feel: double roll: roll pressed at roll frame %.1f, kept", f);
            g_rollBuf = Now();
        }
        if (!g_rollBuf) return;
        if (Now() - g_rollBuf > 0.6) { g_rollBuf = 0; return; }
        bool window = rolling && (*(uint32_t*)(u + 0x370) & 0x40000000);
        bool free = u[0xB78] == 0 && u[0xB79] <= 2;
        if (!window && !free) return;
        if (*(uint32_t*)(u + 0xCC0) & 0x8000) { g_rollBuf = 0; return; }  // prone: LP2's own prone roll
        BYTE* rec = Record(think);
        uint32_t stick = rec ? *(uint32_t*)(rec + 0x430) : 0;
        if (stick < 12000) return;  // LP2's roll needs the stick pushed; keep waiting (0.6 s)
        float eul[4];
        float* e = ((float*(__thiscall*)(BYTE*, float*))(*(void***)u)[0xA0 / 4])(u, eul);
        if (e != eul) memcpy(eul, e, sizeof(eul));
        float target = *(float*)(think + 0x1C0);
        ((int(__thiscall*)(BYTE*, float*, const float*, int))0x009BEDB0)(u, &eul[1], &target, 0x800);  // turnYawToward, RET 0xC
        ((void(__thiscall*)(BYTE*, const float*))0x00677B00)(u, eul);
        ((void(__thiscall*)(BYTE*, BYTE*, int, int))0x00901CC0)(think, u, 0, 0x0D);
        ((void(__thiscall*)(BYTE*, BYTE*, int))(*(void***)think)[0xB4 / 4])(think, u, 1);
        g_rollBuf = 0;
        g_set.rollsChained++;
        Log("feel: double roll: next roll started (%s, frame %.1f)", rolling ? "in the roll's window" : "after the roll", f);
    } __except (Lp2LockFault(GetExceptionCode(), lp2snap165, "grapple.cpp:165")) { g_rollBuf = 0; }
}

static char __fastcall hkPlHmThink(BYTE* think, void* edx, void* ctx, BYTE* u) {
    if (u && u == g_me && think) __try { DevFire(think); } __except (EXCEPTION_EXECUTE_HANDLER) {}
    char r = oPlHmThink(think, edx, ctx, u);
    if (u && u == g_me && think) {  // round 6b: the fire button held on the wire keeps the aim twist on
        g_think = think;
        BYTE* rec = Record(think);
        if (rec && WireAimState(u) && (*(uint32_t*)(rec + 0x3B8) & 0x100)) g_aimUntil = Now() + 0.6;
        // LP2 remembers a fire press during the pull (think +0x148 bit 0) and at the arrival plays its own shooting
        // move (1, 0x0C) -> (1, 0x0D), which fires at its own target (measured: shots 90 deg off the camera on
        // average). With GrappleShoot you are already firing where you aim, so the pull goes on to LP2's climb / hop.
        if (GrappleShootState(u) && (u[0xB79] == 0x25 || u[0xB79] == 0x26)) think[0x148] &= ~1;
    }
    if (u && u == g_me && think && GrappleShootState(u) && ReelStep(u[0xB79]) && *(BYTE**)(u + 0x1688)) {
        Lp2LockSnap lp2snap209;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
        __try {
            short s = ((Shoot_t)0x00923AF0)(ctx, nullptr, think, u, 0, 0);  // reloadcancel.cpp hkShoot adds the bit
            if (s > 0) *(int*)(think + 0xA0) = 1;  // as LP2's own shot calls do (on-foot / anchor-out / hang steps)
        } __except (Lp2LockFault(GetExceptionCode(), lp2snap209, "grapple.cpp:209")) {}
    }
    if (u && u == g_me && think) DoubleRollAfter(ctx, think, u);  // round 7
    if (!(g_set.grappleChain || g_set.grappleAfterFlip) || !u || u != g_me || !think) return r;
    Lp2LockSnap lp2snap216;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try {
        BYTE* rec = Record(think);
        bool pressed = rec && (*(uint32_t*)(rec + 0x3C0) & 4);  // vfunc_38's slot-6 (anchor) press bit
        bool edge = pressed && !g_pressWas;
        g_pressWas = pressed;
        if (!edge) return r;
        uint8_t step = u[0xB79];
        bool status = (*(uint32_t*)(u + 0xCC0) & 0x800000) != 0;  // the anchor is out
        float d = -1.f;
        bool ok = PointInRange(think, u, &d);
        if (g_set.diagnostics && Now() - g_logT > 0.2) {
            g_logT = Now();
            Log("feel: grapple pressed (act %02X%02X, status %08X, %s): grapple point %s (%.0f cm, range %.0f)", u[0xB78],
                step, *(uint32_t*)(u + 0xCC0), ChainStep(u) ? "chain step" : "other", ok ? "in range" : "none", d,
                g_set.grappleRangeCm);
        }
        if (!ChainStep(u) || status || !ok || !*(BYTE**)(u + 0x1688 + 6 * 4) || Now() - g_firedT < 0.3) return r;
        short s = ((Shoot_t)0x00923AF0)(ctx, nullptr, think, u, 6, 0);  // hooked by reloadcancel.cpp (hkShoot)
        if (s > 0) {
            g_firedT = Now();
            g_set.grappleChains++;
        }
        Log("feel: grapple chain: fired from act %02X%02X -> %d (%.0f cm)", u[0xB78], step, s, d);
    } __except (Lp2LockFault(GetExceptionCode(), lp2snap216, "grapple.cpp:216")) {}
    return r;
}

// ---- round 6b (Chris, watching: "the gun has to point where the mouse is"): aim on the wire.
// On foot LP2 aims by turning the whole body toward the target (FUN_009B5B70) plus a pitch blend (uHuman::vfunc_532:
// aim pose 0x176 on layer 4, 0x17B up / 0x17C down on layer 5 weighted by mElevationAngle). On the wire the body
// follows the rope and can't turn, so the gun kept pointing along the body. Ours: right after the human's joint
// matrices are built (uHuman::vfunc_15 0x00C58540: neck look, then uPlanetModel::vfunc_15 local -> world; RET), while
// you are in a grapple step and shooting (fire held, and 0.6 s after), the chest and everything above it (joint
// indices 2..14 of the pl00 proxy: chest ID 9, neck / head, both arms, weapon points ID 20 / 21) are rotated about
// the chest so the gun's long axis (joint ID 20 = index 7, z row; the hand weapon hangs there with an identity local)
// points along the camera's aim, yaw about world up, then pitch. The weapon and the custom-part models update later
// in the frame (move lines 38 / 39 / 34 after PL_CHAR 13) and follow those joints. Eased in / out over 0.1 s.
struct V3 { float x, y, z; };
static V3 g_camDir = {0.f, 0.f, 1.f};      // camera aim direction (main thread, from the driven camera)
static volatile bool g_camDirOk;
static float g_aimW;                        // 0..1 blend weight
static double g_aimLastT;
static float g_aimLastYaw, g_aimLastPitch;  // diagnostics: last applied deltas (degrees)
// Rodrigues: v rotated about the unit axis k by the angle with cosine c, sine s
static V3 RotK(V3 v, V3 k, float c, float s) {
    float kd = k.x * v.x + k.y * v.y + k.z * v.z;
    V3 kx = {k.y * v.z - k.z * v.y, k.z * v.x - k.x * v.z, k.x * v.y - k.y * v.x};
    return {v.x * c + kx.x * s + k.x * kd * (1 - c), v.y * c + kx.y * s + k.y * kd * (1 - c), v.z * c + kx.z * s + k.z * kd * (1 - c)};
}
static V3 Norm(V3 v) {
    float l = sqrtf(v.x * v.x + v.y * v.y + v.z * v.z);
    return l > 1e-6f ? V3{v.x / l, v.y / l, v.z / l} : V3{0.f, 0.f, 0.f};
}
static float Clamp(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
// rotate the world matrices of joints [list] about pivot p: axis k, angle a
static void RotJoints(BYTE* J, const int* list, int n, V3 p, V3 k, float a) {
    if (fabsf(a) < 1e-5f) return;
    float c = cosf(a), s = sinf(a);
    for (int j = 0; j < n; j++) {
        float* m = (float*)(J + list[j] * 0x90 + 0x50);
        for (int r = 0; r < 3; r++) {
            V3 v = RotK({m[r * 4], m[r * 4 + 1], m[r * 4 + 2]}, k, c, s);
            m[r * 4] = v.x; m[r * 4 + 1] = v.y; m[r * 4 + 2] = v.z;
        }
        V3 v = RotK({m[12] - p.x, m[13] - p.y, m[14] - p.z}, k, c, s);
        m[12] = p.x + v.x; m[13] = p.y + v.y; m[14] = p.z + v.z;
    }
}
// Chris (2026-11-03): "the left arm should be fixed, but the rest of the torso should be with the mouse".
// pl00 proxy joint indices: 0 hips, 1 upper-body root (ID 8), 2 chest (ID 9); 3-7 right arm (IDs 12 13 14 15, and 20
// = the hand weapon's attach point); 8-12 left arm (IDs 16 17 18 19, and 21 = the anchor's attach point: the wire
// hand); 13 / 14 neck / head (IDs 10 / 11); 15 backpack (ID 100).
//  1. torso: the chest, neck, head and right arm turn about the chest toward the camera (yaw about world up, limited
//     to +-kTwistYaw from the body's facing; pitch about the horizontal axis, limited to +-kTwistPitch); the left arm
//     keeps LP2's pose on the wire;
//  2. one-handed aim: the right arm (3..7) then turns about the right shoulder by exactly what is left, so the gun's
//     long axis (joint ID 20's z row; the weapon hangs there with an identity local) lies on the camera's aim line.
static const float kTwistYaw = 100.f * 0.0174533f, kTwistPitch = 60.f * 0.0174533f;
static void AimTwist(BYTE* u) {
    double t = Now();
    float dt = g_aimLastT ? (float)(t - g_aimLastT) : 0.f;
    g_aimLastT = t;
    if (dt > 0.1f) dt = 0.1f;
    bool st = WireAimState(u);
    bool on = st && t < g_aimUntil && g_camDirOk;
    g_aimW = Clamp(g_aimW + (on ? 1.f : -1.f) * dt / 0.1f, 0.f, 1.f);
    if (!st) g_aimW = 0.f;
    if (g_aimW <= 0.f) return;
    BYTE* J = *(BYTE**)(u + 0x254);
    if (!J || *(uint32_t*)(u + 0x250) < 15) return;
    auto Row = [&](int i, int r) { float* m = (float*)(J + i * 0x90 + 0x50 + r * 0x10); return V3{m[0], m[1], m[2]}; };
    V3 c = g_camDir;
    float cyaw = atan2f(c.x, c.z), cp = atan2f(c.y, sqrtf(c.x * c.x + c.z * c.z));
    // body facing: the character's yaw (uCoord quaternion, y axis)
    float* q = (float*)(u + 0x40);
    float byaw = 2.f * atan2f(q[1], q[3]);
    float dy = cyaw - byaw;
    while (dy > 3.14159265f) dy -= 6.2831853f;
    while (dy < -3.14159265f) dy += 6.2831853f;
    float ty = Clamp(dy, -kTwistYaw, kTwistYaw) * g_aimW;
    float tp = Clamp(cp, -kTwistPitch, kTwistPitch) * g_aimW;
    static const int torso[] = {2, 3, 4, 5, 6, 7, 13, 14};
    static const int arm[] = {3, 4, 5, 6, 7};
    V3 chest = Row(2, 3);
    RotJoints(J, torso, 8, chest, {0.f, 1.f, 0.f}, ty);
    float ny = byaw + ty;
    RotJoints(J, torso, 8, chest, {-cosf(ny), 0.f, sinf(ny)}, tp);
    // one-handed: shortest turn of the right arm from the gun's axis to the aim line, weighted
    V3 g = Norm(Row(7, 2));
    if (g.x == 0.f && g.y == 0.f && g.z == 0.f) return;
    V3 ax = {g.y * c.z - g.z * c.y, g.z * c.x - g.x * c.z, g.x * c.y - g.y * c.x};
    float sn = sqrtf(ax.x * ax.x + ax.y * ax.y + ax.z * ax.z), cs = g.x * c.x + g.y * c.y + g.z * c.z;
    float a = atan2f(sn, cs) * g_aimW;
    if (sn > 1e-5f) RotJoints(J, arm, 5, Row(3, 3), Norm(ax), a);
    g_aimLastYaw = ty * 57.29578f; g_aimLastPitch = a * 57.29578f;
    if (g_set.diagnostics) {
        static double logT;
        if (Now() - logT > 0.25) {
            logT = Now();
            V3 g2 = Norm(Row(7, 2));
            Log("feel: wire aim (act %02X%02X, w %.2f): camera yaw %.1f pitch %.1f, body yaw %.1f; torso turn %.1f / %.1f, "
                "right arm %.1f; gun now yaw %.1f pitch %.1f", u[0xB78], u[0xB79], g_aimW, cyaw * 57.29578f, cp * 57.29578f,
                byaw * 57.29578f, ty * 57.29578f, tp * 57.29578f, a * 57.29578f, atan2f(g2.x, g2.z) * 57.29578f,
                atan2f(g2.y, sqrtf(g2.x * g2.x + g2.z * g2.z)) * 57.29578f);
        }
    }
}
using Joints_t = void(__fastcall*)(BYTE* u, void* edx);
static Joints_t oJoints;
static void __fastcall hkJoints(BYTE* u, void* edx) {
    oJoints(u, edx);
    if (u && u == g_me && g_set.grappleShoot) __try { AimTwist(u); } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

void GrappleInstall() {
    HookCode((void*)0x00C58540, (void*)hkJoints, (void**)&oJoints, "uHuman::vfunc_15 joints 0x00C58540 (aim on the wire)");
    PatchSites();
    HookCode((void*)0x0093FA70, (void*)hkPlHmThink, (void**)&oPlHmThink, "cThinkPlHm::vfunc_07 0x0093FA70 (grapple chain)");
    Log("feel: GrappleChain=%d GrappleInAir=%d", g_set.grappleChain, g_set.grappleInAir);
}

void GrappleCamera(BYTE* ctrlCam) {  // camera update, main thread: the aim direction for the wire aim
    BYTE* c = ctrlCam ? *(BYTE**)(ctrlCam + 0x50) : nullptr;
    if (!c) { g_camDirOk = false; return; }
    float* p = (float*)(c + 0x40);
    float* t = (float*)(c + 0x60);
    V3 d = {t[0] - p[0], t[1] - p[1], t[2] - p[2]};
    float l = sqrtf(d.x * d.x + d.y * d.y + d.z * d.z);
    if (!(l > 1.f)) { g_camDirOk = false; return; }
    g_camDir = {d.x / l, d.y / l, d.z / l};
    g_camDirOk = true;
}

void GrappleFrame(BYTE* m) {  // camera update, main thread
    g_me = m;
    float cm = GrappleRangeCm();
    if (cm != g_set.grappleRangeCm) {
        Log("feel: grapple range now %.0f cm", cm);
        g_set.grappleRangeCm = cm;
    }
}

}  // namespace feel

void GrappleCameraFrame(void* ctrlCamera) {
    __try { feel::GrappleCamera((BYTE*)ctrlCamera); } __except (EXCEPTION_EXECUTE_HANDLER) {}
}
