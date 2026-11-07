// Data posts: hold = tap speed, stand firm on slopes (Post2 2026-11-06, from Post's 2026-11-05 findings; Chris:
// "holding should capture as fast as tapping", "sometimes on an incline you start to slide when you are doing a data
// post"). Notes: notes\engine\game-state.md "Data posts", notes\engine\input.md "No key repeat".
//
// How LP2 activates a data post (uOm7100, typeId 0x067100xx), your character (uHuman, mode 2):
//   step 0x16 uHuman::vfunc_584 0x00C635A0  start (motion 0x65)
//   step 0x17 uHuman::vfunc_585 0x00C63850  loop  (motion 0x66), speed = mBaseMotSpd x 0.667 + mash x 0.05 (<= 1.667x)
//   step 0x18 uHuman::vfunc_586 0x00C63A60  end   (motion 0x14A)
//   all three: __thiscall(uHuman*), no args, plain RET (checked: 0x00C63A43/59, 0x00C63842, 0x00C63BBD).
// The brain (cThinkHuman::vfunc_05 0x00924460, task 9, sub-state think +0x98 = 1) on each action TRIGGER (cPlayer mTrg
// +0x3C0 & 1) sets the keep-alive timer unit +0x1798 = 20 frames and mash +0x179C += 1 (FUN_0091F480, clamp 20); the
// timer runs down by mTrueDeltaTime (FUN_0091F450); at each loop-motion end it loops again while the timer is > 0,
// else it ends (0x18). LP2 has no key repeat: a held key is ONE trigger, so holding gives one loop (~0.67 s) and stops.
// The post itself counts hits from the loop motion (mRendaCnt, mDestOccupiesLevel += 16 per 4 hits, 80 = captured).
//
// [Feel] DataPostHold=1: while the action input is held (cPlayer mOn +0x3B8 & 1: Q on the keyboard, the pad's action
// button) in the loop step, we give the brain's own press effect (timer = 20, mash + 1, clamp 20) DataPostHoldRate
// times a second; the first one right as the loop starts. A real press resets the count (it is a press itself), so
// tapping is unchanged and hold + tap is never faster than a DataPostHoldRate tapper. Personal setting: it only turns
// your own input into presses; each client runs its own character's brain and the post syncs the hits.
// [Feel] DataPostStandFirm=1: your x / z at the start step are put back at every step call until the activation ends
// (LP1 / dev-room slopes creep you downhill ~6 cm/s, and 8 s of standing slid you out of range at s104 post 0).
// Only your local character (*(0x01852078) cPlayer -> +0x480 uCtrlPlayer -> +0x40), only a data post target.
#include "feel.h"
#include <cmath>

namespace feel {

constexpr uintptr_t kStepStart = 0x00C635A0;  // uHuman::vfunc_584, data post start (2, 0x16), __thiscall, RET
constexpr uintptr_t kStepLoop = 0x00C63850;   // uHuman::vfunc_585, data post loop (2, 0x17), __thiscall, RET
constexpr uintptr_t kStepEnd = 0x00C63A60;    // uHuman::vfunc_586, data post end (2, 0x18), __thiscall, RET
constexpr uintptr_t kLocalPlayer = 0x01852078;  // cPlayer* of the local player (second local player at +4)
// cPlayer
constexpr int kPlOn = 0x3B8;    // mPad.mOn low word: bit 0 = action (Q / pad action button) held
constexpr int kPlCtrl = 0x480;  // uCtrlPlayer*, its +0x40 = the character
// uHuman / uCharacterBase
constexpr int kPos = 0x30;          // uCoord::mPos (cm)
constexpr int kStepSub = 0x1B;      // u8: the step's own sub-state (0 = first call of the step)
constexpr int kAct = 0xB78;         // mActNo: mode, step
constexpr int kTarget = 0x17A4;     // mpActionObjectTarget
constexpr int kKeepAlive = 0x1798;  // f32: activation keep-alive timer (game frames), 20 per press
constexpr int kMash = 0x179C;       // f32: presses so far (clamp 20): loop motion speed
constexpr float kPressTimer = 20.f, kMashMax = 20.f;
constexpr float kPinMaxCm = 60.f;   // farther than this from the pin = a teleport / push: let go

using Step_t = void(__fastcall*)(uint8_t* unit, void* edx);
static Step_t oStart, oLoop, oEnd;

static uint8_t* g_pinUnit;
static float g_pin[2];
static bool g_pinned;
static double g_lastCall, g_startT;
static bool g_prevHeld;
static bool g_heldSinceStart;  // the press that started this activation is still held
static bool g_loopSeen;        // the loop step ran in this activation
static float g_acc;  // simulated presses owed (1 = one now)

static uint8_t* LocalPlayer() { return *(uint8_t**)kLocalPlayer; }
static uint8_t* LocalUnit(uint8_t* pl) {
    uint8_t* c = pl ? *(uint8_t**)(pl + kPlCtrl) : nullptr;
    return c ? *(uint8_t**)(c + 0x40) : nullptr;
}
static bool IsDataPost(uint8_t* unit) {
    uint8_t* t = *(uint8_t**)(unit + kTarget);
    if (!t) return false;
    uint32_t id = *(uint32_t*)(t + 0x1C);
    return (id & 0xFFFFFF00u) == 0x06710000u;  // uOm7100 (the game's own data post test in vfunc_584)
}

static void Pin(uint8_t* unit) {
    if (!g_set.dataPostStandFirm || !g_pinned || g_pinUnit != unit) return;
    float* p = (float*)(unit + kPos);
    float d = hypotf(p[0] - g_pin[0], p[2] - g_pin[1]);
    if (d > kPinMaxCm) { g_pinned = false; return; }
    if (d > 0.f) { p[0] = g_pin[0]; p[2] = g_pin[1]; g_set.dpPinCm += d; }
}

// stage: 1 start, 2 loop, 3 end. Returns the local cPlayer when this call is your character at a data post.
static uint8_t* Before(uint8_t* unit, int stage) {
    __try {
        uint8_t* pl = LocalPlayer();
        if (!pl || LocalUnit(pl) != unit || !IsDataPost(unit)) return nullptr;
        double now = Now();
        bool first = unit[kStepSub] == 0;
        bool held = (*(uint32_t*)(pl + kPlOn) & 1) != 0;
        if (stage == 1 && first) {  // a new activation
            float* p = (float*)(unit + kPos);
            g_pinUnit = unit;
            g_pin[0] = p[0];
            g_pin[1] = p[2];
            g_pinned = true;
            g_set.dpPinCm = 0.f;
            g_set.dpPresses = 0;
            g_startT = now;
            g_prevHeld = held;
            g_heldSinceStart = held;
            g_loopSeen = false;
            g_acc = 0.f;
        } else if (now - g_lastCall > 0.5) {
            g_pinned = false;  // stale (no start step seen for this one): no pin
        }
        g_lastCall = now;
        g_set.dpState = (uint8_t)stage;
        Pin(unit);
        if (!held) g_heldSinceStart = false;
        if (stage == 2) {
            // still holding the press that started it: the first held press comes right as the loop starts (a tapper
            // whose key happens to be down then gets nothing extra)
            if (!g_loopSeen) { g_loopSeen = true; g_acc = g_heldSinceStart ? 1.f : 0.f; }
            if (held && !g_prevHeld) g_acc = 0.f;  // a real press: the brain counts this one itself
            if (g_set.dataPostHold && held) {
                float fps = MainFps() > 1.f ? MainFps() : 30.f;
                g_acc += g_set.dataPostHoldRate * MainTrueDelta() / fps;
                while (g_acc >= 1.f) {  // the brain's press effect (cThinkHuman::vfunc_05 task 9)
                    g_acc -= 1.f;
                    *(float*)(unit + kKeepAlive) = kPressTimer;
                    float& m = *(float*)(unit + kMash);
                    m = m + 1.f > kMashMax ? kMashMax : m + 1.f;
                    g_set.dpPresses++;
                }
            }
        }
        g_prevHeld = held;
        if (stage == 3 && first && g_set.diagnostics)
            Log("feel: data post activation ends after %.2f s: %u presses from the hold, StandFirm undid %.1f cm",
                now - g_startT, g_set.dpPresses, g_set.dpPinCm);
        return pl;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

static void After(uint8_t* unit) {
    __try { Pin(unit); } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

static void __fastcall hkStart(uint8_t* unit, void* edx) {
    bool mine = Before(unit, 1) != nullptr;
    oStart(unit, edx);
    if (mine) After(unit);
}
static void __fastcall hkLoop(uint8_t* unit, void* edx) {
    bool mine = Before(unit, 2) != nullptr;
    oLoop(unit, edx);
    if (mine) After(unit);
}
static void __fastcall hkEnd(uint8_t* unit, void* edx) {
    bool mine = Before(unit, 3) != nullptr;
    oEnd(unit, edx);
    if (mine) After(unit);
}

void DataPostInstall() {
    HookCode((void*)kStepStart, (void*)hkStart, (void**)&oStart, "uHuman::vfunc_584 data post start 0x00C635A0 (StandFirm)");
    HookCode((void*)kStepLoop, (void*)hkLoop, (void**)&oLoop, "uHuman::vfunc_585 data post loop 0x00C63850 (DataPostHold)");
    HookCode((void*)kStepEnd, (void*)hkEnd, (void**)&oEnd, "uHuman::vfunc_586 data post end 0x00C63A60 (StandFirm)");
    Log("feel: DataPostHold=%d (%.0f presses/s) DataPostStandFirm=%d (datapost.cpp)", g_set.dataPostHold,
        g_set.dataPostHoldRate, g_set.dataPostStandFirm);
}

}  // namespace feel
