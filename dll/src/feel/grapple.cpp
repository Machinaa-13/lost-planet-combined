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
#include <cmath>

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
static BYTE* g_me;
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
        case 0x28: case 0x2B: case 0x2C: case 0x43: case 0x44: return true;
    }
    return false;
}
static char __fastcall hkPlHmThink(BYTE* think, void* edx, void* ctx, BYTE* u) {
    char r = oPlHmThink(think, edx, ctx, u);
    if (!g_set.grappleChain || !u || u != g_me || !think) return r;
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
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    return r;
}

void GrappleInstall() {
    PatchSites();
    HookCode((void*)0x0093FA70, (void*)hkPlHmThink, (void**)&oPlHmThink, "cThinkPlHm::vfunc_07 0x0093FA70 (grapple chain)");
    Log("feel: GrappleChain=%d GrappleInAir=%d", g_set.grappleChain, g_set.grappleInAir);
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
