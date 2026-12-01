// Reload canceling, reload through a jump, grapple mid-air and the Gears-style active reload (Snap, 2026-11-02).
// Switches: [Feel] ReloadCancel=1, ReloadCancelPoint=0.6, ReloadThroughJump=1, GrappleInAir=1, [Rules] ActiveReload=1.
// Findings, measurements and the rules per action: notes\swap-while-moving.md "Reload canceling".
//
// How LP2 reloads (your character, a uHuman):
//  - The brain (cThinkPlayer::vfunc_38 0x00937AD0, the shoot / reload decision for one weapon slot) sets bit 0 of
//    uCharacterBase::mReloadReq (+0x1655) and clears the reload phase byte +0x1642.
//  - uHuman::vfunc_111 (0x00C46C10) passes the request to the hand weapon (weapon +0x1655 |= 1) and FILLS THE MAGAZINE
//    AT ONCE: FUN_00B194D0 (__fastcall on the weapon) sets uWeapon::mBulletNum (+0x20FC, the magazine) to
//    min(magazine size, mBulletMax +0x20FE = all rounds you carry incl. the magazine). There is no "magazine in"
//    event frame: the reload motions (0x14E, 0x150, 0x155, 0x625, ... upper body only) carry no events at all.
//  - uHuman::vfunc_381 (0x00C73F60, per frame) turns the request into mStatus (+0xCC0) bit 0x1000 "reloading" and
//    plays the reload motion on layer 4 (attr 4), layer 5 cleared (FUN_00C47EC0 on foot, 0x00C48510 / 0x00C48720 /
//    0x00C482F0 other stances; motion by weapon class and crouch). The end, when layer 4 finishes:
//    +0x1642 = 0, vtable +0x114 (0x1000, 0) (= clear the status bit), layers 4..7 cleared (0xFFFF, blend 10).
//    vfunc_381 also ends it at once when the base layer's event bits (+0x370) lose 0x10000000.
//  - The weapon runs its own reload: phase (+0x1B) 0x0B with mReloadTimer (+0x210C, ReloadTime frames) counting down
//    and its own reload motion (uWeapon::vfunc_344 start, vfunc_345 step, FUN_00C7AF90 done -> phase 0x0C -> 1).
//    The gun can't fire while phase is 0x0B or the timer runs (FUN_00C7AC90).
// What blocks other actions during a reload (mStatus 0x1000 and the mReloadReq bit):
//  - the brain's action step FUN_00921F20 (gun / T-ENG swap, melee, grenade, VS entry, pick-ups): returns at once.
//  - jump / roll starter FUN_009228D0 (__thiscall(?; think, unit), RET 8): returns 0 on either.
//  - shooting / the grapple (cThinkPlayer::vfunc_38 for slot 6, reached through FUN_00923AF0, 4 stack args, RET 0x10).
// What we do for your own character: run those three with the reload bits hidden for the call; if the step started
// an action from the cancel set, end the reload the way LP2's own reload end does (above) and settle the magazine:
// before ReloadCancelPoint of the reload motion the old magazine count comes back, after it the new one stays.
#include "feel.h"
#include "../liveunit.h"
#include "../lp2_locks.h"   // Hang 2026-11-25: Lp2LockSnap / Lp2LockFault
#include <cmath>
#include <intrin.h>

namespace feel {

constexpr int kStatus = 0xCC0;     // uCharacterBase::mStatus (u64), low dword
constexpr uint32_t kReloading = 0x1000;
constexpr int kReloadReq = 0x1655; // uCharacterBase::mReloadReq (bit n = weapon slot n)
constexpr int kReloadPhase = 0x1642;
constexpr int kShotReq = 0x1643;   // uCharacterBase::mShotReq (bit n = slot n; the grapple is slot 6)
constexpr int kEvents = 0x370;     // base layer's current event bits (mMotion[0] + 0xD0)
constexpr int kMotion = 0x2A0;     // uModel::mMotion[8], 0x100 each
constexpr int kBaseMotSpd = 0xD4C;
constexpr int kWp0 = 0x1688;       // mpWp[8]
constexpr int kMag = 0x20FC, kCarried = 0x20FE, kReloadTimer = 0x210C, kReloadReady = 0x2144, kOwner = 0x2194;
constexpr int kWpParam = 0x2184;   // current weapon parameter row (+0x32 magazine size, +0x34 carried max, +0x36 ReloadTime)
constexpr float kBlend = 10.f;

static BYTE* Layer(BYTE* s, int l) { return s + kMotion + l * 0x100; }
static BYTE* Wp(BYTE* s, int slot) { return *(BYTE**)(s + kWp0 + slot * 4); }
static uint32_t& Status(BYTE* u) { return *(uint32_t*)(u + kStatus); }
static void LayerMotion(BYTE* s, int layer, int motion, float start, int flags) {
    using F = void(__thiscall*)(BYTE*, int, int, float, float, float, int);
    ((F)(*(void***)s)[0x390 / 4])(s, layer, motion, kBlend, start, *(float*)(s + kBaseMotSpd), flags);
}
static void EndStatus(BYTE* u, uint32_t lo, uint32_t hi) {  // vtable +0x114: LP2's "this action bit is over"
    ((void(__thiscall*)(BYTE*, uint32_t, uint32_t))(*(void***)u)[0x114 / 4])(u, lo, hi);
}

// ---- the reload we follow (your character only)
struct Reload {
    BYTE* unit = nullptr;
    BYTE* wp = nullptr;
    short magBefore = 0, magAfter = 0;
    uint16_t motion = 0;      // the reload motion on layer 4 (learned on the first reloading frame)
    double t0 = 0;
    bool active = false;
};
static Reload g_r;
static void ActiveStart(BYTE* u, BYTE* w);  // active reload (section 5)
static bool g_activeDoorPress;  // rc.press 8: the reload input for the active reload (test input)
// LiveUnit 2026-11-30: a LiveRef (liveunit.h): null once its area instance ended (a new stage's unit at its address is not yours)
static LiveRef g_me;          // your character (camera's unit, from ReloadCancelFrame)
static LiveRef g_think;       // (LiveUnit 2026-11-30: LiveRef) its brain (cached from the hooks)

static float Progress(BYTE* u) {
    BYTE* L4 = Layer(u, 4);
    if (!g_r.motion || *(uint16_t*)(L4 + 4) != g_r.motion) return -1.f;
    float f = *(float*)(L4 + 0x18), n = *(float*)(L4 + 0x20);
    return n > 0.f ? f / n : -1.f;
}
static bool Reloading(BYTE* u) { return (Status(u) & kReloading) || (u[kReloadReq] & 1); }

// FUN_00B194D0: the magazine fill at the start of a reload (__fastcall on the weapon, RET)
using Fill_t = void(__fastcall*)(BYTE* wp);
static Fill_t oFill;
static void __fastcall hkFill(BYTE* w) {
    BYTE* owner = w ? *(BYTE**)(w + kOwner) : nullptr;
    bool mine = owner && owner == g_me && Wp(owner, 0) == w;
    short before = mine ? *(short*)(w + kMag) : 0;
    oFill(w);
    if (!mine) return;
    if (!g_r.active || g_r.wp != w) {
        g_r = Reload();
        g_r.unit = owner; g_r.wp = w; g_r.magBefore = before; g_r.t0 = Now(); g_r.active = true;
        ActiveStart(owner, w);
    }
    g_r.magAfter = *(short*)(w + kMag);
    if (g_set.diagnostics)
    {
        BYTE* prm = *(BYTE**)(w + kWpParam);
        Log("feel: reload start: magazine %d -> %d (carried %d, size %d, ReloadTime %d), act %02X%02X", before,
            g_r.magAfter, *(short*)(w + kCarried), prm ? *(short*)(prm + 0x32) : -1, prm ? *(short*)(prm + 0x36) : -1,
            owner[0xB79], owner[0xB78]);
    }
}

// End the reload now, the way LP2's own reload end does, and settle the magazine. why: 1 swap, 2 melee / other
// action, 3 roll, 4 grapple. progress: reload motion share before the cancelling action changed the layers.
static void CancelReload(BYTE* u, int why, float progress) {
    static const char* kWhy[] = {"?", "swap", "melee", "roll", "grapple", "action", "jump", "?"};
    BYTE* w = Wp(u, 0);
    bool keep = progress < 0.f || progress >= g_set.reloadCancelPoint;  // unknown progress: LP2's (already full)
    short magNow = w ? *(short*)(w + kMag) : 0;
    if (!keep && g_r.active && g_r.wp && (w == g_r.wp || Wp(u, 7) == g_r.wp)) {
        BYTE* rw = g_r.wp;  // the reloading gun (a swap may already have moved it to the stowed slot)
        if (*(short*)(rw + kMag) == g_r.magAfter) *(short*)(rw + kMag) = g_r.magBefore;
    }
    u[kReloadPhase] = 0;
    u[kReloadReq] &= ~1;
    if (Status(u) & kReloading) EndStatus(u, kReloading, 0);
    if (g_r.motion && *(uint16_t*)(Layer(u, 4) + 4) == g_r.motion) LayerMotion(u, 4, 0xFFFF, 0.f, 0);
    BYTE* rw = g_r.wp ? g_r.wp : w;
    if (rw) {  // the weapon's own reload: done now (the 0x0C step sends it back to idle, phase 1)
        rw[kReloadReq] = 0;
        rw[kReloadReady] = 0;
        *(float*)(rw + kReloadTimer) = 0.f;
        if (rw[0x1B] == 0x0B) rw[0x1B] = 0x0C;
    }
    g_set.rcCancels++;
    g_set.rcLast = (uint8_t)(why | (keep ? 0x10 : 0));
    Log("feel: reload cancelled by %s at %.0f%% (%.2f s): magazine %s (%d -> %d)", kWhy[why & 7],
        progress * 100.f, Now() - g_r.t0, keep ? "kept" : "not refilled", magNow,
        g_r.wp ? *(short*)(g_r.wp + kMag) : -1);
    g_r.active = false;
}

// ---- hiding the reload bits for one call
struct Mask {
    bool on = false;
    uint32_t status = 0;
    uint8_t req = 0;
    uint8_t pad[3] = {};   // LiveUnit 2026-11-30: explicit, so a copy never carries stack residue (looked like a unit pointer to the sweep)
    float progress = -1.f;
};
static Mask Hide(BYTE* u) {
    Mask m;
    if (!g_set.reloadCancel || u != g_me || !Reloading(u)) return m;
    m.on = true;
    m.status = Status(u) & kReloading;
    m.req = u[kReloadReq] & 1;
    m.progress = Progress(u);
    Status(u) &= ~kReloading;
    u[kReloadReq] &= ~1;
    return m;
}
static void Unhide(BYTE* u, const Mask& m) {
    if (!m.on) return;
    Status(u) |= m.status;
    u[kReloadReq] |= m.req;
}

// requests the brain makes while a masked call runs (swapmove.cpp's request helper hooks call RcNoteRequest)
static bool g_probe;
static int g_reqMode = -1, g_reqStep = -1;
void RcNoteRequest(BYTE* u, int mode, int step) {
    if (!g_probe || u != g_me) return;
    g_reqMode = mode & 0xFF;
    g_reqStep = step & 0xFF;
}

// ---- 1. the brain's action step (FUN_00921F20, hooked in swapmove.cpp as hkActGate)
static Mask g_gate;
bool RcGateBegin(BYTE* u) {
    g_gate = Hide(u);
    if (g_gate.on) { g_probe = true; g_reqMode = g_reqStep = -1; }
    return g_gate.on;
}
void RcGateEnd(BYTE* u, int ret, bool swapStarted) {
    if (!g_gate.on) return;
    g_probe = false;
    if (ret || swapStarted || g_reqMode >= 0) {
        // LP2's own grenade / pick-up code ends mStatus 0x1000 itself (FUN_0090C880, FUN_00902420): fine, then
        // CancelReload only settles the magazine and the layers
        int why = swapStarted || (g_reqMode == 2 && (g_reqStep == 0x0B || g_reqStep == 0x28)) ? 1 : 5;
        if (g_set.diagnostics) Log("feel: action step during a reload started (%d, %#x)%s", g_reqMode, g_reqStep,
                                   swapStarted ? " + upper-body swap" : "");
        CancelReload(u, why, g_gate.progress);
    } else {
        Unhide(u, g_gate);
    }
    g_gate = Mask();
}

// ---- 2. jump / roll starter FUN_009228D0 (__thiscall(?; think, unit), RET 8)
// Requests: (0, 3) jump standing / (0, 4) jump moving (motions 4 -> 5), (0, 0x0D) roll (motion 0x0D, 41 frames,
// 5.2 m), (0, 0x51) the prone variant, (0, 0x38..0x3B) climbing / vaulting moves.
using JumpRoll_t = char(__fastcall*)(void* self, void* edx, BYTE* think, BYTE* u);
static JumpRoll_t oJumpRoll;
static bool g_jumpReload;   // a reload keeps running through the jump that just started
// First try (2026-11-02): uHuman::vfunc_501 ended the reload on every frame of the jump's take-off (base motion 6 / 4
// has no 0x10000000 event bit). Fixed in section 4 (both upper-body functions see the bit during a jump with a reload
// running); the resume below put the reload back each frame and is kept only as an unused fallback.
struct Resume { bool on = false; uint16_t mot = 0; float frame = 0.f, frames = 0.f; double t = 0; };
static Resume g_resume;
static bool JumpStep(BYTE* u) { return u[0xB78] == 0 && (u[0xB79] == 3 || u[0xB79] == 4 || u[0xB79] == 0x0A); }
static void ResumeStep(BYTE* u) {  // body update (hkUpper), before LP2's upper-body code
    if (!g_resume.on) return;
    BYTE* L4 = Layer(u, 4);
    if (Status(u) & kReloading) {
        if (*(uint16_t*)(L4 + 4) == g_resume.mot) g_resume.frame = *(float*)(L4 + 0x18);
        if (!JumpStep(u)) g_resume.on = false;  // landed with the reload still running: LP2 carries on
        return;
    }
    if (g_resume.frame >= g_resume.frames - 1.f || Now() - g_resume.t > 3.0) { g_resume.on = false; return; }
    if (!JumpStep(u)) { g_resume.on = false; return; }
    Status(u) |= kReloading;
    u[kReloadPhase] = 1;
    LayerMotion(u, 4, g_resume.mot, g_resume.frame, 4);
    LayerMotion(u, 5, 0xFFFF, 0.f, 4);
    if (g_set.diagnostics)
        Log("feel: reload resumed in the jump at frame %.1f of %.0f (act %02X%02X)", g_resume.frame, g_resume.frames,
            u[0xB79], u[0xB78]);
}
static char __fastcall hkJumpRoll(void* self, void* edx, BYTE* think, BYTE* u) {
    if (u == g_me && think) g_think = think;
    Mask m = Hide(u);
    if (!m.on) return oJumpRoll(self, edx, think, u);
    g_probe = true; g_reqMode = g_reqStep = -1;
    char r = oJumpRoll(self, edx, think, u);
    g_probe = false;
    bool jump = g_reqMode == 0 && (g_reqStep == 3 || g_reqStep == 4);
    if (r && jump && g_set.reloadThroughJump) {
        Unhide(u, m);
        g_jumpReload = true;

        if (g_set.diagnostics) Log("feel: jump (0, %d) during a reload at %.0f%%: the reload keeps going", g_reqStep,
                                   m.progress * 100.f);
    } else if (g_reqMode >= 0) {  // r alone isn't enough: a roll press without stick input returns 1 and does nothing
        CancelReload(u, jump ? 6 : g_reqMode == 1 ? 2 : 3, m.progress);
    } else {
        Unhide(u, m);
    }
    return r;
}

// ---- 3. the grapple (FUN_00923AF0(think, unit, slot, ?), RET 0x10; > 0 = fired). Slot 6 = the anchor.
using Shoot_t = short(__fastcall*)(void* ecx, void* edx, BYTE* think, BYTE* u, unsigned slot, int a4);
static Shoot_t oShoot;
static LiveRef g_shootEcx;  // (LiveUnit 2026-11-30: LiveRef, handed to LP2's shot) the brain step context FUN_00928DE0 passes in ecx (reused by the mid-air grapple)
static short __fastcall hkShoot(void* ecx, void* edx, BYTE* think, BYTE* u, unsigned slot, int a4) {
    if ((slot & 0xFF) == 0 && GrappleShootState(u)) {  // Stride2 2026-11-03: [Feel] GrappleShoot (grapple.cpp)
        uint32_t* ev = (uint32_t*)(u + kEvents);
        bool add = !(*ev & 0x10000000);
        if (add) *ev |= 0x10000000;  // "may use the upper body": vfunc_38 refuses slot 0 without it
        short r = oShoot(ecx, edx, think, u, slot, a4);
        if (add) *ev &= ~0x10000000;
        if (r > 0) g_set.grappleShots++;
        return r;
    }
    if ((slot & 0xFF) != 6) return oShoot(ecx, edx, think, u, slot, a4);
    if (u == g_me) g_shootEcx = ecx;
    Mask m = Hide(u);
    short r = oShoot(ecx, edx, think, u, slot, a4);
    if (u == g_me && g_set.diagnostics && r) Log("feel: grapple shot -> %d (act %02X%02X)", r, u[0xB79], u[0xB78]);
    if (!m.on) return r;
    if (r > 0) CancelReload(u, 4, m.progress);
    else Unhide(u, m);
    return r;
}

// ---- 3b. grapple mid-air. FUN_00928DE0 (the on-foot brain step, __thiscall(ctx; ?, think, unit), RET 0xC) only
// tries the grapple (FUN_00923AF0 slot 6) on the ground. In a jump / fall (mode 0, steps 3 / 4 / 0x0A) we make the
// same call ourselves when the grapple input is pressed and the aim has a grapple point in range: the same test the
// reticle uses for its state 3 (0x00ED69A0): aim info = player record +0x484; no target unit (+0x204), the aim ray
// hit an anchor surface (+0x23C & 0xC, or +0x279), hit point (+0x140) closer than the human range (0x0138A01C).
using FootStep_t = void(__fastcall*)(void* self, void* edx, void* a1, BYTE* think, BYTE* u);
static FootStep_t oFootStep;
static BYTE* PlayerRecord(BYTE* think) {
    uint8_t pl = think ? think[0x84] : 0xFF;
    return pl < 16 ? *(BYTE**)(0x01852080 + 4 * pl) : nullptr;
}
static bool GrapplePoint(BYTE* think, BYTE* u, float* dist) {
    BYTE* rec = PlayerRecord(think);
    BYTE* a = rec ? *(BYTE**)(rec + 0x484) : nullptr;
    *dist = -1.f;
    if (!a || *(void**)(a + 0x204)) return false;
    if (!((*(uint32_t*)(a + 0x23C) & 0xC) || a[0x279])) return false;
    float* hit = (float*)(a + 0x140);
    float* p = (float*)(u + 0x30);
    float dx = hit[0] - p[0], dy = hit[1] - p[1], dz = hit[2] - p[2];
    *dist = sqrtf(dx * dx + dy * dy + dz * dz);
    return *dist + *(float*)0x017EB528 < g_set.grappleRangeCm;  // Stride2 2026-11-03: [Feel] GrappleRange (grapple.cpp; LP2: 0x0138A01C = 1100)
}
static double g_airLogT, g_airFiredT;
static void __fastcall hkFootStep(void* self, void* edx, void* a1, BYTE* think, BYTE* u) {
    oFootStep(self, edx, a1, think, u);
    if (u != g_me || !g_set.grappleInAir || !think || !JumpStep(u) || (Status(u) & 0x800000) || !Wp(u, 6)) return;
    BYTE* rec = PlayerRecord(think);
    if (!rec || !(*(uint32_t*)(rec + 0x3C0) & 4)) return;  // grapple input pressed this frame (vfunc_38's slot 6 bit)
    float d;
    bool ok = GrapplePoint(think, u, &d);
    if (g_set.diagnostics && Now() - g_airLogT > 0.2) {
        g_airLogT = Now();
        Log("feel: grapple pressed mid-air (act %02X%02X), grapple point %s (%.0f cm, range %.0f)", u[0xB79], u[0xB78],
            ok ? "in range" : "none", d, g_set.grappleRangeCm);  // Stride2: our range
    }
    if (!ok || !g_shootEcx || Now() - g_airFiredT < 0.5) return;  // one shot per press (held input / repeats)
    short r = hkShoot(g_shootEcx, nullptr, think, u, 6, 0);
    if (r > 0) g_airFiredT = Now();
    Log("feel: grapple fired mid-air: %d (act %02X%02X, %.0f cm)", r, u[0xB79], u[0xB78], d);
}

// ---- 4. reload through a jump: uHuman::vfunc_381 (0x00C73F60) and vfunc_501 (0x00C5F5D0) (both __thiscall, RET)
// end the reload (and shooting) when the base layer loses event bit 0x10000000; the jump's take-off motions 4 / 6
// (4 frames) have none, the air motions 5 / 7 have it all along. Measured: vfunc_501 ended it on every take-off
// frame. During a jump / fall with a reload running we show them the bit for the call.
using Upper_t = void(__fastcall*)(BYTE* u, void* edx);
static Upper_t oUpper, oUpper501;
static bool AddAirBit(BYTE* u) {
    bool air = u == g_me && g_set.reloadThroughJump && (Status(u) & kReloading) && JumpStep(u);
    if (!air && GrappleShootState(u)) air = true;  // Stride2 2026-11-03: shots / reloads keep running on the wire
    // Stride2 2026-11-03: the dash motion 0xAC has no 0x10000000 either, and these two clear layers 4-7 without it,
    // which wiped our upper-body swap during a sprint in the same frame ([Feel] SprintSwap)
    if (!air && u == g_me && SprintSwapActive()) air = true;
    uint32_t* ev = (uint32_t*)(u + kEvents);
    if (!air || (*ev & 0x10000000)) return false;
    *ev |= 0x10000000;
    return true;
}
static void __fastcall hkUpper(BYTE* u, void* edx) {
    bool add = AddAirBit(u);
    oUpper(u, edx);
    if (add) *(uint32_t*)(u + kEvents) &= ~0x10000000;
}
static void __fastcall hkUpper501(BYTE* u, void* edx) {
    bool add = AddAirBit(u);
    oUpper501(u, edx);
    if (add) *(uint32_t*)(u + kEvents) &= ~0x10000000;
}

// ---- 5. active reload (Gears style; [Rules] ActiveReload=1, host rule). Chris 2026-11-02: press reload again during
// the reload. Sweet spot = perfect (the rest of the motion at double speed, the gun ready at once, the rest of that
// magazine (at most 6 s) does 15 % more damage, + T-ENG), the wider zone = fast (1.5x), a miss = nothing (the
// normal reload finishes at normal speed; the bar's marker just dims). Not for charging energy weapons (plasma
// uWp14 / uWp34, LP1's energy gun uWp03) or VS weapons (model >= 0x40), and only on foot (a human: category 01).
// The bar runs over the reload motion (layer 4 frame / frame count); zones are shares of it. Chris 2026-11-02: the
// sweet spot sits halfway through the reload. After his play test (v3): narrower zones (perfect 47.5-52.5 %, fast
// 43-57 %), the perfect reload at the old fast speed (2x for the rest: MG ~1.08 s in all) because 6x looked too
// fast, the fast reload between that and normal (1.5x: ~1.2 s). The magazine is LP2's (full from the start), so the
// zones don't touch the cancel rule.
constexpr float kGoodA = 0.43f, kGoodB = 0.57f, kPerfA = 0.475f, kPerfB = 0.525f;
constexpr float kPerfectSpeed = 2.f, kGoodSpeed = 1.5f, kBonus = 1.15f, kBonusTime = 6.f;
struct Active {
    bool on = false;      // a bar is running for this reload
    int result = 0;       // 0 pending, 1 perfect, 2 good, 3 miss
    float speed = 1.f;    // layer 4 speed factor after the press
    double resT = 0;
    bool pressWas = false;
};
static Active g_ar;
static LiveRef g_bonusWp;     // the gun with the perfect-reload bonus (LiveUnit 2026-11-30: LiveRef, read each frame)
static double g_bonusEnd;
static short g_bonusMag;      // its magazine count (the bonus ends when it is empty or refilled)
static double g_lastShotT;    // your bonus gun's magazine went down (you are firing it)
static bool ActiveEligible(BYTE* u, BYTE* w) {
    if (!g_set.activeReload || !u || !w || u[0x1F] != 1) return false;
    uint8_t model = w[0x1E];
    if (model == 0x14 || model == 0x34 || model == 0x03 || model >= 0x40) return false;
    return true;
}
static void ActiveStart(BYTE* u, BYTE* w) {
    {  // the host rule may change in the Modifiers screen: read it at every reload start
        wchar_t v[16];
        GetPrivateProfileStringW(L"Rules", L"ActiveReload", L"1", v, 16, (g_gameDir + L"\\LPC.ini").c_str());
        g_set.activeReload = !(_wcsicmp(v, L"Off") == 0 || wcscmp(v, L"0") == 0);
        // Chris 2026-11-02: a perfect reload also gives a little thermal energy; 50 by default (his call after
        // playing; 100 at first). 0 = off.
        GetPrivateProfileStringW(L"Rules", L"ActiveReloadEnergy", L"50", v, 16, (g_gameDir + L"\\LPC.ini").c_str());
        float e = (float)_wtof(v);
        g_set.arEnergy = e < 0.f ? 0.f : e > 10000.f ? 10000.f : e;
    }
    g_ar = Active();
    g_ar.on = ActiveEligible(u, w);
    g_activeDoorPress = false;  // a test press left over from an earlier reload
    g_set.arGoodA = kGoodA; g_set.arGoodB = kGoodB; g_set.arPerfA = kPerfA; g_set.arPerfB = kPerfB;
    g_set.arResult = 0;
    g_set.arFlash = 0.f;
}
static void ActivePress(BYTE* u) {  // the reload input went down during the reload
    if (!g_ar.on || g_ar.result) return;
    float p = Progress(u);
    if (p < 0.f) return;
    g_ar.result = p >= kPerfA && p <= kPerfB ? 1 : p >= kGoodA && p <= kGoodB ? 2 : 3;
    g_ar.resT = Now();
    g_ar.speed = g_ar.result == 1 ? kPerfectSpeed : g_ar.result == 2 ? kGoodSpeed : 1.f;
    g_set.arResult = (uint8_t)g_ar.result;
    BYTE* w = g_r.wp;
    if (g_ar.result != 3 && w) *(float*)(w + kReloadTimer) = 0.f;  // the gun is ready when the arms are
    if (g_ar.result == 1 && w) {
        g_bonusWp = w; g_bonusEnd = Now() + kBonusTime; g_bonusMag = *(short*)(w + kMag);
    }
    g_set.arEnergyGain = 0.f;
    if (g_ar.result == 1 && g_set.arEnergy > 0.f) {  // T-ENG: uCharacterBase mEnergy +0x18E4, mEnergyMax +0x18E0
        float* en = (float*)(u + 0x18E4);
        float max = *(float*)(u + 0x18E0);
        float before = *en, after = before + g_set.arEnergy;
        if (max > 0.f && after > max) after = max;
        if (after > before) {
            *en = after;
            g_set.arEnergyGain = after - before;
        }
        Log("feel: perfect reload: T-ENG %.0f -> %.0f (max %.0f, +%.0f)", before, after, max, g_set.arEnergyGain);
    }
    static const char* kRes[] = {"", "PERFECT", "good", "miss"};
    Log("feel: active reload %s at %.1f%% (zones good %.1f-%.1f%%, perfect %.1f-%.1f%%)", kRes[g_ar.result], p * 100.f,
        kGoodA * 100.f, kGoodB * 100.f, kPerfA * 100.f, kPerfB * 100.f);
}
static void ActiveFrame(BYTE* u) {  // camera update
    bool rel = (Status(u) & kReloading) != 0;
    if (g_ar.on && rel && g_ar.speed != 1.f && g_r.motion) {  // keep the faster layer speed (LP2 may replay the motion)
        BYTE* L4 = Layer(u, 4);
        if (*(uint16_t*)(L4 + 4) == g_r.motion) *(float*)(L4 + 0x28) = *(float*)(u + kBaseMotSpd) * g_ar.speed;
    }
    float p = rel ? Progress(u) : -1.f;
    double hold = g_ar.result == 1 && g_set.arEnergyGain > 0.f ? 1.0 : 0.5;  // the "+N T-ENG" label stays longer
    bool show = g_ar.on && (rel || (g_ar.result && Now() - g_ar.resT < hold));
    g_set.arShow = show ? 1 : 0;
    if (p >= 0.f) g_set.arPos = p;
    g_set.arFlash = g_ar.result ? (float)(Now() - g_ar.resT) : 0.f;
    if (!rel && !show) g_ar.on = false;
    // the damage bonus: until 6 s pass, its magazine is emptied or refilled, or another gun is in hand
    if (g_bonusWp) {
        short mag = *(short*)(g_bonusWp + kMag);
        if (mag < g_bonusMag) g_lastShotT = Now();
        if (Now() > g_bonusEnd || Wp(u, 0) != g_bonusWp || mag <= 0 || mag > g_bonusMag) g_bonusWp = nullptr;
        else g_bonusMag = mag;
    }
    g_set.arBonusLeft = g_bonusWp ? (float)(g_bonusEnd - Now()) : 0.f;
}

// uCharacterBase::vfunc_151 (0x009D4210, __thiscall(this; a, hit, attacker, c), RET 0x10): the damage core; it returns
// the damage it applied. With the perfect-reload bonus on, damage from your bonus gun (the attacker is the gun, you, or
// a shell (category 5) whose mpHitParent +0xCFC is the gun or you, while you are firing it) is raised by 15 % after the
// game applied it. (Fix2 2026-11-30: the attacker is the 3rd argument, as lp1_odds.cpp reads it; this hook read
// hit +0x180, a category-0 unit, so the bonus never applied since 2026-11-02. LP2 1-3, MG on a pirate: one call per
// shell returns 20.00 with life -20, the others 0.00.)
// It returns a float in ST0 (uAkC0::vfunc_151 0x00ABAE19: FLDZ; RET 0x10 before jumping here): the detour returns the
// original's value (callers such as uCharacterBase::vfunc_71 0x009D70A0 pass it on as the damage done). Fix2
// 2026-11-30: it was void, so LP2 read whatever our code left in ST0 (the original's value only by luck of codegen).
using Damage_t = float(__fastcall*)(BYTE* self, void* edx, void* a, BYTE* hit, void* b, void* c);
static Damage_t oDamage;
using GetLife_t = float(__thiscall*)(BYTE*);
using SetLife_t = void(__thiscall*)(BYTE*, float);
static float __fastcall hkDamage(BYTE* self, void* edx, void* a, BYTE* hit, void* b, void* c) {
    BYTE* att = nullptr;
    float before = -1.f;
    bool bonus = g_bonusWp && g_me && self != g_me && hit;
    if (bonus) {
        Lp2LockSnap lp2snap449;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
        __try {
            att = (BYTE*)b;
            before = ((GetLife_t)0x009B6F80)(self);
        } __except (Lp2LockFault(GetExceptionCode(), lp2snap449, "reloadcancel.cpp:449")) { bonus = false; }
    }
    float r = oDamage(self, edx, a, hit, b, c);
    if (!bonus || !att || before <= 0.f) return r;
    Lp2LockSnap lp2snap456;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try {
        uint8_t cat = att[0x1F];
        BYTE* from = cat == 5 ? *(BYTE**)(att + 0xCFC) : nullptr;   // a shell's mpHitParent
        bool firing = Now() - g_lastShotT < 0.5;
        bool mine = att == g_bonusWp || att == g_me ||
                    (cat == 5 && (from == g_bonusWp || ((from == g_me || !from) && firing)));
        if (!mine) return r;
        float after = ((GetLife_t)0x009B6F80)(self);
        if (after <= 0.f || after >= before) return r;
        float extra = (before - after) * (kBonus - 1.f);
        ((SetLife_t)0x009B6FA0)(self, after - extra > 0.f ? after - extra : 0.f);
        if (g_set.diagnostics) {
            static double logT;
            if (Now() - logT > 0.5) {
                logT = Now();
                Log("feel: perfect-reload bonus: %.1f + %.1f damage (attacker cat %02X)", before - after, extra, cat);
            }
        }
    } __except (Lp2LockFault(GetExceptionCode(), lp2snap456, "reloadcancel.cpp:456")) {}
    return r;
}

// diagnostics: who ends the reload (uCharacter::vfunc_69 0x008CD260 = vtable +0x114, __thiscall(lo, hi), RET 8)
using End_t = void(__fastcall*)(BYTE* u, void* edx, uint32_t lo, uint32_t hi);
static End_t oEnd;
static void __fastcall hkEnd(BYTE* u, void* edx, uint32_t lo, uint32_t hi) {
    if (u == g_me && (lo & kReloading) && (Status(u) & kReloading) && g_set.diagnostics) {
        DWORD off = 0;
        const char* sym = SymbolNear((DWORD)(uintptr_t)_ReturnAddress(), &off);
        Log("feel: reload status ended by %s+%#lx at %.0f%% (act %02X%02X, base motion %#x ev %08X)", sym ? sym : "?",
            off, Progress(u) * 100.f, u[0xB79], u[0xB78], *(uint16_t*)(Layer(u, 0) + 4), *(uint32_t*)(u + kEvents));
    }
    oEnd(u, edx, lo, hi);
}

// ---- test input for agents (door rc.press; never used by players)
// cThinkPlayer::vfunc_07 (0x0093B830, __thiscall(think; ?, unit), RET 8) is the player brain's update: before it
// runs we add the pressed bits to the player's pad record (DAT_01852080[mPlNo]: +0x3B8 held, +0x3C0 pressed this
// frame, +0x3C4 PC-only pressed), and the command object (think +0x228, vtable +0x1C(id)) answers true for the
// forced command ids (0 jump, 0x16 melee, 0x18 action / pick up, 0x19 gun swap); vfunc_74 "roll pressed" is forced
// directly.
// LiveUnit 2026-11-30: it returns a bool in AL (0x0093C3D3 XOR AL,AL; its callers cThinkPlHm / cThinkPlVs::vfunc_07 use
// it). The hook was void: the result reached the caller only while nothing after the original call touched EAX; a
// function call there (LiveRef's area check) gave LP2 a false "update" and the player brain took no actions (no VS
// boarding). The hook now returns what the original returned.
using ThinkUpd_t = char(__fastcall*)(BYTE* think, void* edx, void* a1, BYTE* u);
static ThinkUpd_t oThinkUpd;
using Cmd_t = char(__fastcall*)(void* obj, void* edx, int id);
static Cmd_t oCmd;
static void* g_cmdFn;
static void* g_myCmdObj;
static int g_forceCmd = -1;
static uint32_t g_addHeld, g_addTrig, g_addPc;
static int g_pressFrames;
static bool g_pendingReload;  // rc.press 7: set the reload request right after the brain ran (it clears it first)
static bool g_forceRoll;
using Pressed0_t = char(__fastcall*)(BYTE* think, void* edx);
static Pressed0_t oRollPressed;
static char __fastcall hkRollPressed(BYTE* think, void* edx) {  // cThinkPlayer::vfunc_74 (+0x128) "roll pressed"
    if (g_forceRoll && think == g_think) return 1;
    return oRollPressed(think, edx);
}
static uint32_t g_forceSpec;   // rc.press 9: cThinkPlayer::vfunc_158 answers true for these spec bits (your brain only)
using Spec_t = char(__fastcall*)(BYTE* think, void* edx, uint32_t spec, uint32_t spec2);
static Spec_t oSpec;
static char __fastcall hkSpec(BYTE* think, void* edx, uint32_t spec, uint32_t spec2) {
    if (g_forceSpec && think == g_think && (spec & g_forceSpec)) return 1;
    return oSpec(think, edx, spec, spec2);
}
static char __fastcall hkCmd(void* obj, void* edx, int id) {
    if (g_forceCmd >= 0 && obj == g_myCmdObj && id == g_forceCmd) return 1;
    return oCmd(obj, edx, id);
}
static char __fastcall hkThinkUpd(BYTE* think, void* edx, void* a1, BYTE* u) {
    if (u && u == g_me) {
        g_think = think;
        if (g_pressFrames > 0) {
            g_pressFrames--;
            uint8_t pl = think[0x84];
            BYTE* pad = pl < 16 ? *(BYTE**)(0x01852080 + 4 * pl) : nullptr;
            if (pad) {
                *(uint32_t*)(pad + 0x3B8) |= g_addHeld;
                if (g_pressFrames == 0 || true) *(uint32_t*)(pad + 0x3C0) |= g_addTrig;
                *(uint32_t*)(pad + 0x3C4) |= g_addPc;
            }
            g_myCmdObj = *(void**)(think + 0x228);
            if (g_myCmdObj && !g_cmdFn) {
                g_cmdFn = (*(void***)g_myCmdObj)[0x1C / 4];
                HookCode(g_cmdFn, (void*)hkCmd, (void**)&oCmd, "cThinkPlayer command object vfunc +0x1C (door rc.press)");
            }
        } else {
            g_forceCmd = -1;
            g_forceRoll = false;
            g_forceSpec = 0;
            g_addHeld = g_addTrig = g_addPc = 0;
        }
    }
    char ret = oThinkUpd(think, edx, a1, u);
    if (u && u == g_me && g_ar.on && !g_ar.result && (Status(u) & kReloading)) {  // active reload: second press
        bool pressed = g_activeDoorPress;
        g_activeDoorPress = false;
        Lp2LockSnap lp2snap541;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
        __try {  // cThinkPlayer::vfunc_62 (+0xF8, __thiscall(slot), RET 4): reload input for that weapon slot
            pressed = pressed || ((char(__thiscall*)(BYTE*, unsigned))(*(void***)think)[0xF8 / 4])(think, 0) != 0;
        } __except (Lp2LockFault(GetExceptionCode(), lp2snap541, "reloadcancel.cpp:541")) {}
        if (pressed && !g_ar.pressWas) ActivePress(u);
        g_ar.pressWas = pressed;
    }
    if (g_pendingReload && u && u == g_me) {  // as vfunc_38's reload branch does
        g_pendingReload = false;
        u[kReloadPhase] = 0;
        u[kReloadReq] |= 1;
    }
    return ret;
}
static void StartPress(int what) {
    static const char* kName[] = {"", "gun swap", "T-ENG swap", "melee", "roll", "jump", "grapple", "reload", "reload again", "action / pick up"};
    g_forceCmd = -1; g_addHeld = g_addTrig = g_addPc = 0;
    g_pressFrames = 2;
    switch (what) {
    case 1: g_forceCmd = 0x19; break;                                   // cThinkPlayer::vfunc_54
    case 2: g_addPc = 0x40000; g_addHeld = 8; g_addTrig = 0x200; break; // vfunc_55 (PC bit, or pad hold 8 + 0x200)
    case 3: g_forceCmd = 0x16; break;                                   // vfunc_56 (+0xE0) melee (STRIKE)
    case 4: g_forceRoll = true; break;                                  // vfunc_74 (+0x128) roll
    case 5: g_forceCmd = 0; break;                                      // vfunc_59 (+0xEC)
    case 6: g_addTrig = 4; g_addHeld = 4; g_pressFrames = 3; break;     // vfunc_38 slot 6 (anchor)
    case 7: g_pendingReload = true; g_pressFrames = 0; break;          // set after the brain's update (hkThinkUpd)
    case 8: g_activeDoorPress = true; g_pressFrames = 0; break;   // active reload (hkThinkUpd)
    case 9:   // pick up (Pickup 2026-11-26): cThinkPlayer::vfunc_158 0x0093AC50 (thiscall (spec, spec2), RET 8), the
              // button test FUN_00942760 asks with 0x10 before LP2's pick-up of the hand weapon (cThink::pickUpWeapon)
        g_forceCmd = 0x18; g_forceSpec = 0x10; g_pressFrames = 30;
        if (!oSpec) HookCode((void*)0x0093AC50, (void*)hkSpec, (void**)&oSpec, "cThinkPlayer::vfunc_158 button test (door rc.press 9)");
        break;
    default: g_pressFrames = 0; return;
    }
    Log("feel: door rc.press %d (%s)", what, what < 10 ? kName[what] : "?");
}

void ReloadCancelFrame(BYTE* m) {
    if (m != g_me) { g_me = m; g_r = Reload(); g_jumpReload = false; g_resume = Resume(); }
    if (!m) return;
    if (g_set.rcPress) { StartPress(g_set.rcPress); g_set.rcPress = 0; }
    bool rel = (Status(m) & kReloading) != 0;
    g_set.rcState = rel ? 1 : 0;
    if (rel && g_r.active) {  // follow the reload motion: LP2 swaps it (same frame) when the stance changes
        uint16_t mot = *(uint16_t*)(Layer(m, 4) + 4);
        if (mot != 0xFFFF && mot != g_r.motion) {
            g_r.motion = mot;
            if (g_set.diagnostics)
                Log("feel: reload motion %#x on layer 4 (%.0f frames), act %02X%02X", mot,
                    *(float*)(Layer(m, 4) + 0x20), m[0xB79], m[0xB78]);
        }
    }
    float p = rel ? Progress(m) : 0.f;
    g_set.rcProgress = p < 0.f ? 0.f : p;
    ActiveFrame(m);
    if (g_r.active && !rel && !(m[kReloadReq] & 1) && !g_resume.on && Now() - g_r.t0 > 0.1) {
        if (g_set.diagnostics) Log("feel: reload ended normally after %.2f s%s", Now() - g_r.t0,
                                   g_jumpReload ? " (a jump ran during it)" : "");
        g_r.active = false;
        g_jumpReload = false;
    }
}

void ReloadCancelInstall() {
    Log("feel: ReloadCancel=%d (point %.2f) ReloadThroughJump=%d GrappleInAir=%d ActiveReload=%d", g_set.reloadCancel,
        g_set.reloadCancelPoint, g_set.reloadThroughJump, g_set.grappleInAir, g_set.activeReload);
    HookCode((void*)0x00B194D0, (void*)hkFill, (void**)&oFill, "weapon magazine fill 0x00B194D0 (reload start)");
    HookCode((void*)0x009228D0, (void*)hkJumpRoll, (void**)&oJumpRoll, "cThink jump / roll starter 0x009228D0");
    HookCode((void*)0x00923AF0, (void*)hkShoot, (void**)&oShoot, "cThink shoot weapon slot 0x00923AF0 (grapple)");
    HookCode((void*)0x00928DE0, (void*)hkFootStep, (void**)&oFootStep, "cThink on-foot step 0x00928DE0 (grapple mid-air)");
    if (g_set.activeReload)
        HookCode((void*)0x009D4210, (void*)hkDamage, (void**)&oDamage, "uCharacterBase::vfunc_151 damage 0x009D4210 (active reload bonus)");
    HookCode((void*)0x00C5F5D0, (void*)hkUpper501, (void**)&oUpper501, "uHuman::vfunc_501 upper body 0x00C5F5D0");
    HookCode((void*)0x00C73F60, (void*)hkUpper, (void**)&oUpper, "uHuman::vfunc_381 upper body 0x00C73F60");
    if (g_set.diagnostics) HookCode((void*)0x008CD260, (void*)hkEnd, (void**)&oEnd, "uCharacter::vfunc_69 end status 0x008CD260");
    HookCode((void*)0x0093AB60, (void*)hkRollPressed, (void**)&oRollPressed, "cThinkPlayer::vfunc_74 roll pressed 0x0093AB60");
    HookCode((void*)0x0093B830, (void*)hkThinkUpd, (void**)&oThinkUpd, "cThinkPlayer::vfunc_07 update 0x0093B830");
}

}  // namespace feel
