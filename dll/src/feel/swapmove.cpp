// Keep moving through weapon and T-ENG swaps ([Feel] SwapWhileMoving=1, default on).
// LP2 plays a swap as a full-body action. uCharacter::mActNo (+0xB78; byte 0 = mode, byte 1 = step) goes from
// 0x0200 (mode 0 "move", step 2) to mode 2 steps 0x0B/0x0C (gun: put away / draw; the hand slot changes at 0x0C) or
// 0x28/0x29 (T-ENG) for 0.6-0.9 s, and only mode 0 moves the character, so you stop. Measured 2026-10-31 by sampling
// Chris's player while he ran and swapped (notes\swap-while-moving.md).
// Step 1 (this file): while one of those steps runs and a movement key is held, keep applying the horizontal
// velocity you had in the last moving frames. The legs play the standing swap animation meanwhile.
// Step 2 (later): play the swap on the upper-body motion layer like a reload, so the legs keep running too.
// Keyboard only for now: a controller's left stick isn't read here yet.
#include "feel.h"
#include <cmath>
#include <intrin.h>

namespace feel {

static bool g_on;
static BYTE* g_model;
static float g_lastPos[3];
static float g_vel[2];       // cm per second, x / z
static double g_lastT;
static bool g_carrying;
static bool g_carryReady;    // moving with a movement key held (last frame): a swap starting now goes on the upper body
static BYTE* g_upperFor;     // character whose current gun swap runs on the upper body (hooks below)
static float g_swapDist, g_swapTime;

static bool SwapStep(uint8_t mode, uint8_t step) {
    return mode == 2 && (step == 0x0B || step == 0x0C || step == 0x28 || step == 0x29);
}

static bool MoveKeyHeld() {
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    if (pid != GetCurrentProcessId() || OverlayOpen()) return false;
    for (int vk : {'W', 'A', 'S', 'D'})
        if (GetAsyncKeyState(vk) & 0x8000) return true;
    return false;
}

// ---- upper-body gun swap (step 2)
// Mode 2 step N runs uHuman vtable slot 554 + N. Gun swap: step 0x0B = vfunc_565 (0x00C4D0D0) plays motion 0x146
// (0x1E4 with mStatus bit 0x200) on the base layer from frame 0 and ends at frame 4; the game then switches the
// hand slot; step 0x0C = vfunc_566 (0x00C4D1C0) plays it from frame 4 to the end. Both zero mSpd. A reload while
// running (vfunc_533) instead plays on overlay layer 4 via vtable +0x390 and ends on layer 4's "finished" flag.
// For your own character, when the swap starts while you move, we run the same steps on layer 4 and leave the
// base layer (running legs) and mSpd alone. Everyone else, and standing swaps, use the original functions.
constexpr int kPhase = 0x1B;          // mRno byte 3: phase within the current step
constexpr int kMotion = 0x2A0;        // uModel::mMotion[8], 0x100 each: motion no +4, flags +8, ctrl +0xA, frame +0x18
constexpr int kStatus = 0xCC0;        // uCharacter::mStatus
constexpr int kBaseMotSpd = 0xD4C;    // uCharacter::mBaseMotSpd
constexpr int kWp0 = 0x1688;          // uCharacterBase::mpWp[0]
constexpr float kBlend = 10.f;        // DAT_0140CCE8
constexpr float kHalf = 4.f;          // DAT_016F7BEC: put-away ends / draw starts at this frame

using Step_t = void(__fastcall*)(BYTE* self, void* edx);
using LayerMot_t = void(__thiscall*)(BYTE* self, int layer, int motion, float blend, float start, float speed, int flags);
using End_t = void(__thiscall*)(BYTE* self, unsigned flag, int arg);
using SetHand_t = void(__thiscall*)(BYTE* self, int pose);  // 0x009BBA90: self +0x13C8 = pose
static Step_t oPutAway, oDraw;

// While the swap runs in mode 2, nothing moves the character (measured: 0.0 m). So each frame we also run the
// mode-0 handler (vtable slot 92, +0x170; the per-mode jump table is in uCharacterBase slot 57, 0x009B5570) as if
// you were still in the "move" step: it reads input, moves you and keeps the legs' run animation on layer 0.
// Anything it changes about the action state (mode/step/phase bytes +0x19..0x1B, request +0xB7C, current +0xB78)
// is put back afterwards, so the swap carries on; its own phase byte is kept separately in g_runPhase.
static uint8_t g_runStep = 2, g_runPhase = 1;

static void RunMoveStep(BYTE* s) {
    uint8_t mode = s[0x19], step = s[0x1A], phase = s[kPhase];
    uint16_t req = *(uint16_t*)(s + 0xB7C), act = *(uint16_t*)(s + 0xB78), back = *(uint16_t*)(s + 0xB7E);
    s[0x19] = 0; s[0x1A] = g_runStep; s[kPhase] = g_runPhase;
    ((void(__thiscall*)(BYTE*))(*(void***)s)[0x170 / 4])(s);
    if (s[0x19] == 0 && s[0x1A] == g_runStep) g_runPhase = s[kPhase];
    s[0x19] = mode; s[0x1A] = step; s[kPhase] = phase;
    *(uint16_t*)(s + 0xB7C) = req; *(uint16_t*)(s + 0xB78) = act; *(uint16_t*)(s + 0xB7E) = back;
}

static void LayerMotion(BYTE* s, int layer, int motion, float start, int flags) {
    ((LayerMot_t)(*(void***)s)[0x390 / 4])(s, layer, motion, kBlend, start, *(float*)(s + kBaseMotSpd), flags);
}
static void EndStep(BYTE* s) { ((End_t)(*(void***)s)[0x114 / 4])(s, 0x100, 0); }
static int SwapMotion(BYTE* s) { return (*(uint32_t*)(s + kStatus) & 0x200) ? 0x1E4 : 0x146; }
static BYTE* Layer(BYTE* s, int l) { return s + kMotion + l * 0x100; }

static void __fastcall hkPutAway(BYTE* s, void* edx) {
    if (s[kPhase] == 0) g_upperFor = (s == g_model && g_carryReady) ? s : nullptr;  // decided when the swap starts
    if (s != g_upperFor) { oPutAway(s, edx); return; }
    RunMoveStep(s);
    if (s[kPhase] == 0) {
        *(uint32_t*)(s + kStatus) |= 0x100;
        s[kPhase] = 1;
        ((SetHand_t)0x009BBA90)(s, 6);
        LayerMotion(s, 4, SwapMotion(s), 0.f, 0);
        Log("feel: upper-body swap (put away, motion %#x, run step %u phase %u)", SwapMotion(s), g_runStep, g_runPhase);
        return;  // the new motion's frame counter starts next update
    } else if (s[kPhase] != 1) {
        return;
    }
    if (*(float*)(Layer(s, 4) + 0x18) >= kHalf) {
        *(uint16_t*)(Layer(s, 4) + 0xA) |= 0x10;
        EndStep(s);
    }
}

static void __fastcall hkDraw(BYTE* s, void* edx) {
    if (s != g_upperFor) { oDraw(s, edx); return; }
    RunMoveStep(s);
    if (s[kPhase] == 1) { s[kPhase] = 2; return; }  // skip one update: layer 4's "finished" flag is still the put-away's
    if (s[kPhase] == 0) {
        *(uint32_t*)(s + kStatus) |= 0x100;
        s[kPhase] = 1;
        ((SetHand_t)0x009BBA90)(s, 6);
        LayerMotion(s, 4, SwapMotion(s), kHalf, 4);
        BYTE* wp = *(BYTE**)(s + kWp0);  // as the original: networked weapons of type 4 get their own notify
        // 0x009AAF00 is __thiscall on the character (reads +0xD84); called without it, it crashed (2026-10-31)
        if (((char(__thiscall*)(BYTE*))0x009AAF00)(s) && wp && wp[0x1F] == 4)
            ((void(__thiscall*)(BYTE*))(*(void***)wp)[0x5B0 / 4])(wp);
        return;
    } else if (s[kPhase] != 2) {
        return;
    }
    if (*(Layer(s, 4) + 8) & 1) {  // layer 4 finished
        EndStep(s);
        LayerMotion(s, 4, 0xFFFF, 0.f, 0);
        g_upperFor = nullptr;
    }
}

// Diagnostics ([Feel] Diagnostics=1): log who requests actions for your character, with the caller's address, to
// find the cThink code that drives the swap sequence. uCharacter::vfunc_58/59 (0x009A9D70 / 0x009A9DB0) store
// (mode, step) in mActReqNo; __thiscall, 2 byte args (RET 8).
using SetAct_t = void(__fastcall*)(BYTE* self, void* edx, int mode, int step);
static SetAct_t oSetAct58, oSetAct59;
static void LogAct(const char* which, BYTE* s, int mode, int step, void* ret) {
    if (s != g_model) return;
    uint8_t m = mode & 0xFF, st = step & 0xFF;
    if (m == 2 || (m == 0 && s[0x19] == 2)) {  // into an action, or back to moving from one
        DWORD off = 0;
        const char* sym = SymbolNear((DWORD)(uintptr_t)ret, &off);
        Log("feel: %s(%u, %#x) from %p %s+%#lx (now %02X%02X)", which, m, st, ret, sym ? sym : "?", off, s[0x1A], s[0x19]);
    }
}
static void __fastcall hkSetAct58(BYTE* s, void* edx, int mode, int step) {
    LogAct("setAct58", s, mode, step, _ReturnAddress());
    oSetAct58(s, edx, mode, step);
}
static void __fastcall hkSetAct59(BYTE* s, void* edx, int mode, int step) {
    LogAct("setAct59", s, mode, step, _ReturnAddress());
    oSetAct59(s, edx, mode, step);
}

void SwapMoveInstall() {
    if (g_set.diagnostics) {
        HookCode((void*)0x009A9D70, (void*)hkSetAct58, (void**)&oSetAct58, "uCharacter::vfunc_58 set action 0x009A9D70");
        HookCode((void*)0x009A9DB0, (void*)hkSetAct59, (void**)&oSetAct59, "uCharacter::vfunc_59 set action 0x009A9DB0");
    }
    g_on = g_set.swapWhileMoving;
    Log("feel: SwapWhileMoving=%d (momentum carry), SwapUpperBody=%d (experimental)", g_on, g_set.swapUpperBody);
    // Upper-body swap, off by default (2026-10-31): the steps run on layer 4 fine, but the character still stops.
    // The swap sequence (put away -> attach -> draw) is driven by the character's cThink, which also withholds the
    // movement input from the body while it runs, so running the mode-0 move step inside mode 2 moves nothing.
    // Next: take over that cThink sequence for your own character (notes\swap-while-moving.md).
    if (!g_on || !g_set.swapUpperBody) return;
    HookCode((void*)0x00C4D0D0, (void*)hkPutAway, (void**)&oPutAway, "uHuman::vfunc_565 gun put away 0x00C4D0D0");
    HookCode((void*)0x00C4D1C0, (void*)hkDraw, (void**)&oDraw, "uHuman::vfunc_566 gun draw 0x00C4D1C0");
}

}  // namespace feel

void SwapMoveFrame(void* ctrlCamera) {  // camera update (rebuild.cpp), main thread
    using namespace feel;
    if (!g_on || !ctrlCamera) return;
    __try {
        BYTE* m = *(BYTE**)((BYTE*)ctrlCamera + kCamModel);
        double t = Now();
        if (!m || m != g_model) { g_model = m; g_lastT = 0; g_vel[0] = g_vel[1] = 0; g_carrying = false; }
        if (!m) return;
        float* p = (float*)(m + 0x30);
        uint8_t mode = m[0xB78], step = m[0xB79];
        float dt = g_lastT ? float(t - g_lastT) : 0.f;
        if (dt > 0.1f) dt = 0.f;  // hitch or pause: don't extrapolate
        bool swapping = SwapStep(mode, step);
        if (swapping && g_upperFor == m && dt > 0.f) {
            // upper-body swap: the base layer keeps running and mSpd isn't zeroed; measure how far we actually go
            float dx = p[0] - g_lastPos[0], dz = p[2] - g_lastPos[2];
            g_swapDist += sqrtf(dx * dx + dz * dz);
            g_swapTime += dt;
        } else if (swapping && MoveKeyHeld() && dt > 0.f) {
            if (!g_carrying) Log("feel: swap while moving, act %02X%02X, carrying %.1f m/s", step, mode,
                                 sqrtf(g_vel[0] * g_vel[0] + g_vel[1] * g_vel[1]) / 100.f);
            g_carrying = true;
            p[0] += g_vel[0] * dt;
            p[2] += g_vel[1] * dt;
        } else {
            if (!swapping && g_swapTime > 0.f) {
                Log("feel: upper-body swap done, moved %.1f m in %.2f s (%.1f m/s on its own)", g_swapDist / 100.f,
                    g_swapTime, g_swapDist / 100.f / g_swapTime);
                g_swapDist = g_swapTime = 0.f;
            }
            g_carrying = false;
            if (!swapping) g_carryReady = mode == 0 && MoveKeyHeld() && g_vel[0] * g_vel[0] + g_vel[1] * g_vel[1] > 150.f * 150.f;
            if (mode == 0) { g_runStep = step; g_runPhase = m[kPhase]; }  // the move step to keep running during a swap
            if (mode == 0 && dt > 0.f) {  // moving freely: follow the measured horizontal velocity (smoothed)
                float vx = (p[0] - g_lastPos[0]) / dt, vz = (p[2] - g_lastPos[2]) / dt;
                if (vx * vx + vz * vz > 1500.f * 1500.f) vx = vz = 0.f;  // teleport or respawn, not running
                const float k = 0.2f;
                g_vel[0] += (vx - g_vel[0]) * k;
                g_vel[1] += (vz - g_vel[1]) * k;
            }
        }
        g_lastPos[0] = p[0]; g_lastPos[1] = p[1]; g_lastPos[2] = p[2];
        g_lastT = t;
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}
