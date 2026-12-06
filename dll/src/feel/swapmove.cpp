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
bool HostSetActVeto(BYTE* unit, int mode, int step, void* caller);   // Foes 2026-12-02: lp1_akreact.cpp (host)
#include "../liveunit.h"
#include "../lp2_locks.h"   // Hang 2026-11-25: Lp2LockSnap / Lp2LockFault
#include <cmath>
#include <intrin.h>

namespace feel {

static bool g_on;
// LiveUnit 2026-11-30: a LiveRef (liveunit.h): null once its area instance ended (a new stage's unit at its address is not yours)
static LiveRef g_model;
static float g_lastPos[3];
static float g_vel[2];       // cm per second, x / z
static double g_lastT;
static bool g_carrying;
static bool g_carryReady;    // moving with a movement key held (last frame): a swap starting now goes on the upper body
static float g_swapDist, g_swapTime;  // distance and time while our upper-body swap runs (logged)

static bool SwapStep(uint8_t mode, uint8_t step) {
    return mode == 2 && (step == 0x0B || step == 0x0C || step == 0x28 || step == 0x29);
}

static bool MoveKeyHeld() {
    if (g_set.devKeys & (1 | 4 | 8 | 64)) return true;  // Roll 2026-11-28: dev door dev.keys W / A / D / S (test copies)
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    if (pid != GetCurrentProcessId() || OverlayOpen()) return false;
    for (int vk : {'W', 'A', 'S', 'D'})
        if (GetAsyncKeyState(vk) & 0x8000) return true;
    return false;
}

// Character fields used by the upper-body swap (see below)
constexpr int kPhase = 0x1B;          // mRno byte 3: phase within the current step
constexpr int kMotion = 0x2A0;        // uModel::mMotion[8], 0x100 each: motion no +4, flags +8, ctrl +0xA, frame +0x18
constexpr int kStatus = 0xCC0;        // uCharacter::mStatus
constexpr int kBaseMotSpd = 0xD4C;    // uCharacter::mBaseMotSpd
constexpr int kWp0 = 0x1688;          // uCharacterBase::mpWp[0]
constexpr float kBlend = 10.f;        // DAT_0140CCE8
constexpr float kHalf = 4.f;          // DAT_016F7BEC: put-away ends / draw starts at this frame

using LayerMot_t = void(__thiscall*)(BYTE* self, int layer, int motion, float blend, float start, float speed, int flags);
using Attach_t = void(__thiscall*)(BYTE* unit, BYTE* weapon, int slot, char flag);  // FUN_009D3F80, RET 0xC
using StartSwap_t = unsigned(__fastcall*)(BYTE* think, void* edx, BYTE* unit, unsigned slot, unsigned from);
static StartSwap_t oStartSwap;

// ---- upper-body gun swap (v3, 2026-11-01)
// The swap is driven by the character's brain (cThink), measured with the request-helper log:
//  - FUN_0090CA60 (__thiscall on the cThink; unit, target slot, from slot; RET 0xC) starts it: brain task +0x9C =
//    0x0D (gun) / 0x0E (T-ENG, slot 1), requests mode 2 step 0x0B / 0x28 and zeroes the move vector (unit +0x1450).
//  - cThinkHuman::vfunc_05 case 5 waits until the body's busy bit (mStatus 0x100) clears after the put-away step,
//    attaches the stowed gun (FUN_009D3F80(unit; mpWp[7], slot 0, 0)) and requests step 0x0C (draw).
//  - The brain's movement code (FUN_00927B20) then hands back to (0, 2).
// While that task runs the brain feeds no movement input, and mode 2 doesn't move the body: that's why you stop
// (v1/v2 kept the brain task and only changed the body: still 0.0 m moved).
// v3: for your own character, moving, gun swap from the stowed slot 7 only, we never start the brain task (so the
// brain keeps running your movement) and do the three parts ourselves: the put-away on overlay layer 4 (as a reload
// while running does), the attach at frame 4, the draw from frame 4 to the end. Everyone else, standing swaps and
// T-ENG use the original.
// v4 (2026-11-02): T-ENG too (FUN_0090CA60 with target slot exactly 1: brain task 0x0E, steps 0x28 / 0x29 on the base
// layer through uHuman::vfunc_569/570, motion 0x1F4 or 0x1F5 when mStatus & 0x200; cThinkHuman::vfunc_05 case 6
// attaches mpWp[5] to slot 1 when the put-away ends at frame 10). Ours plays our generated upper-body copy 0x1F8 /
// 0x1F9 (work\motion\upper_body.py, notes\motion.md) on layer 4, attaches mpWp[5] to slot 1 at frame 10 and ends when
// the motion finishes (27 frames, 0.9 s). Needs the motion bank redirect in every area ([Redirect] Always=
// lpc\redirect_motion.txt); without it the T-ENG swap stays the game's own.
// Not replicated from the brain (both cases): the 0x40010009 notification after attaching (FUN_01002d70; maybe HUD or
// network sync of the hand weapon: check in co-op) and case 5's think vfunc +0x19C on the old gun.
static BYTE* g_swapUnit;
static LiveRef g_think;       // (LiveUnit 2026-11-30: LiveRef; LP2 is called through it) your character's cThink, cached from the brain's calls (hanging swap below)
static int g_swapPhase;      // 0 none, 1 putting away, 2 drawing
static bool g_swapTeng;      // the running swap is a T-ENG swap (slot 1)
static bool g_inAir;         // set while hkActGate lets a swap through without the "free to act" bit (mid-jump)
static double g_swapStart;
static float g_swapLastFrame;  // Stride2: our swap motion's last frame (put back after an action change)

static void LayerMotion(BYTE* s, int layer, int motion, float start, int flags) {
    ((LayerMot_t)(*(void***)s)[0x390 / 4])(s, layer, motion, kBlend, start, *(float*)(s + kBaseMotSpd), flags);
}
// Capcom's own upper-body gun swap: motion 0x99C (bank 9 of motion\hm\hmf8, bones 8-21 only, the same pose as the
// full-body 0x146 within 0.16 degrees), played by uHuman::vfunc_567/568 on layer 4 when mUCharFlag2 & 0x10000.
// The full-body 0x146 pinned the legs and root on layer 4 (it has leg and root tracks; Kinesis, notes\motion.md).
// The game ends its swap at frame 20 (0x146's cancel events start there; 0x99C has none), i.e. 0.67 s.
constexpr int kSwapUpper = 0x99C;
constexpr float kSwapEnd = 20.f;
constexpr int kTengUpper = 0x1F8, kTengUpperB = 0x1F9;  // generated: upper(0x1F4), upper(0x1F5)
constexpr float kTengHalf = 10.f;  // DAT_0136EDE8: T-ENG put-away ends / draw starts
static int SwapMotion(BYTE* s) {
    if (!g_swapTeng) return kSwapUpper;
    return (*(uint32_t*)(s + kStatus) & 0x200) ? kTengUpperB : kTengUpper;
}
static BYTE* Layer(BYTE* s, int l) { return s + kMotion + l * 0x100; }
static BYTE* Wp(BYTE* s, unsigned slot) { return *(BYTE**)(s + kWp0 + (slot & 0xFF) * 4); }

static void AttachStowed(BYTE* s) {
    BYTE* w = Wp(s, 7);
    ((Attach_t)0x009D3F80)(s, w, 0, 0);
    if (w) ((void(__thiscall*)(BYTE*))(*(void***)w)[0x5B0 / 4])(w);  // as case 5 does after attaching
}

static void AttachTeng(BYTE* s) {  // as cThinkHuman::vfunc_05 case 6
    ((Attach_t)0x009D3F80)(s, Wp(s, 5), 1, 0);
}

static bool TengMotionReady() {  // our 0x1F8 / 0x1F9 exist only through the bank-1 redirect
    static int ready = -1;
    if (ready < 0) {
        ready = RedirectAlways("rMotionList", "motion\\hm\\hmf8\\hmf8_1000\\hmf8_1000") ? 1 : 0;
        if (!ready) Log("feel: T-ENG swap stays full-body: [Redirect] Always lacks lpc\\redirect_motion.txt");
    }
    return ready == 1;
}

static double g_swapEnd;     // when our last swap finished
static double g_swapLogT;    // last diagnostic line during a swap

// ---- swap pressed during a roll (Roll 2026-11-28, Chris: "the body contorts and the swap happens mid-roll")
// LP2's roll (0, 0x0D; prone 0x51) opens the action step's free-to-act window (0x20000000) only from frame 36 of 41,
// so LP2 itself drops a swap press during most of a roll. Our swap-in-air path (ActGate below) forced the window for
// the press and started our upper-body swap (0x99C / 0x1F8 / 0x1F9 on layer 4) on top of the roll's full-body motion:
// the torso twisted against the roll. Now, with SwapWhileMoving on and [Feel] SwapAfterRoll=1 (default), a gun or
// T-ENG swap pressed during a roll, or while a DoubleRoll press waits for the next roll, is remembered instead (the
// newest press wins) and started as soon as the roll is over: at the brain's next action step the swap check
// (cThinkPlayer::vfunc_54 gun 0x00938730 / vfunc_55 T-ENG 0x009387A0, both __thiscall(unit), RET 4) answers "pressed"
// for that one call, so LP2's own action step starts it with all its usual checks (running -> our upper-body swap,
// standing -> LP2's full-body one). A press not started within 0.5 s after the roll is dropped.
static bool Rolling(BYTE* u) { return u[0xB78] == 0 && (u[0xB79] == 0x0D || u[0xB79] == 0x51); }
static bool HoldSwaps() { return g_set.swapWhileMoving && g_set.swapAfterRoll; }
static int g_bufSlot = -1;         // the held-back swap: 0 gun (from 7), 1 T-ENG (from 5); -1 none
static double g_bufWaitT;          // last time the roll (or a pending double roll) was still going
static volatile int g_forcePress;  // 1 gun / 2 T-ENG: the pressed check says yes during this one action step
static BYTE* volatile g_forceThink;
static volatile DWORD g_forceTid;
using PressedHk_t = char(__fastcall*)(BYTE* think, void* edx, BYTE* unit);
static PressedHk_t oGunPressed, oTengPressed;
static char __fastcall hkGunPressed(BYTE* think, void* edx, BYTE* u) {
    if (g_forcePress == 1 && think == g_forceThink && GetCurrentThreadId() == g_forceTid) return 1;
    return oGunPressed(think, edx, u);
}
static char __fastcall hkTengPressed(BYTE* think, void* edx, BYTE* u) {
    if (g_forcePress == 2 && think == g_forceThink && GetCurrentThreadId() == g_forceTid) return 1;
    return oTengPressed(think, edx, u);
}
static void HoldSwap(BYTE* u, int slot, const char* how) {
    if (g_bufSlot < 0) g_set.swapsBuffered++;
    if (g_set.diagnostics && g_bufSlot != slot)
        Log("feel: %s swap pressed during a roll (act %02X%02X, frame %.1f, %s): held until the roll ends",
            slot == 1 ? "T-ENG" : "gun", u[0xB79], u[0xB78], *(float*)(u + 0x2A0 + 0x18), how);
    g_bufSlot = slot;
    g_bufWaitT = Now();
}

static unsigned __fastcall hkStartSwap(BYTE* think, void* edx, BYTE* u, unsigned slot, unsigned from) {
    if (u == g_model && think) g_think = think;
    // The brain calls this again on the next frame (first test, 2026-11-01: our swap started, then 9 ms later the
    // original ran and put the body into the full-body swap anyway). While ours runs, and briefly after, swallow
    // repeats for the same character instead of letting the original start a second swap.
    if (u == g_swapUnit && g_swapPhase && ((slot & 0xFF) == 0 || slot == 1)) return 1;
    // Roll 2026-11-28: during a roll (incl. LP2's own window from roll frame 36) the swap waits for the roll's end
    if (u == g_model && HoldSwaps() && ((slot & 0xFF) == 0 || slot == 1) && (Rolling(u) || DoubleRollPending())) {
        HoldSwap(u, slot == 1 ? 1 : 0, "swap start");
        return 1;
    }
    if (u == g_model && g_forcePress && g_bufSlot >= 0 && GetCurrentThreadId() == g_forceTid) {  // the held-back swap starts
        g_bufSlot = -1;
        g_set.swapsAfterRoll++;
        if (g_set.diagnostics) Log("feel: held-back %s swap starts after the roll (act %02X%02X)", slot == 1 ? "T-ENG" : "gun", u[0xB79], u[0xB78]);
    }
    if (u == g_model && ((slot & 0xFF) == 0 || slot == 1) && Now() - g_swapEnd < 0.15) {
        DWORD off = 0;
        const char* sym = SymbolNear((DWORD)(uintptr_t)_ReturnAddress(), &off);
        Log("feel: repeat swap start swallowed (from %s+%#lx)", sym ? sym : "?", off);
        return 1;
    }
    bool teng = slot == 1;  // the original compares the whole argument
    // also in any action that isn't plain movement (mode != 0), e.g. hanging from the grapple (Chris 2026-11-02:
    // the brain does start the swap there, but the full-body original can't play on the wire)
    bool busy = u[0xB78] != 0 && g_set.swapInAir;
    // Roll 2026-11-28: a held-back swap starts as the roll ends, when the measured speed has dropped (the roll's root
    // motion slows to a stop): still a swap on the move if the stick (WASD or the pad) is pushed
    bool afterRoll = false;
    if (u == g_model && g_forcePress && GetCurrentThreadId() == g_forceTid && think) {
        uint8_t n = think[0x84];  // mPlNo -> cPlayer, +0x430 = left stick magnitude (>= 12000 = moving)
        BYTE* pl = n < 16 ? ((BYTE**)0x01852080)[n] : nullptr;
        afterRoll = pl && *(uint32_t*)(pl + 0x430) >= 12000;
    }
    // Roll 2026-11-28: only with SwapWhileMoving on (SwapMoveFrame, which plays and ends our swap, is off without it:
    // a T-ENG swap mid-jump then stayed "running" for good and swallowed every later swap)
    bool mine = g_set.swapWhileMoving && u == g_model && (g_carryReady || g_inAir || busy || afterRoll) && g_swapPhase == 0 &&
                (teng ? g_set.swapUpperTeng && (from & 0xFF) == 5 && Wp(u, 5) && !(u[0xD86] & 1) && TengMotionReady()
                      : g_set.swapUpperBody && (slot & 0xFF) == 0 && (from & 0xFF) == 7 && Wp(u, 7));
    if (teng && u == g_model && g_set.diagnostics)
        Log("feel: T-ENG swap start (from slot %u, moving %d, act %02X%02X): %s", from & 0xFF, g_carryReady, u[0xB79],
            u[0xB78], mine ? "upper body" : "original");
    if (!teng && u == g_model && g_set.diagnostics && !mine)
        Log("feel: gun swap start (from slot %u, act %02X%02X): original", from & 0xFF, u[0xB79], u[0xB78]);
    if (mine) {
        BYTE* cur = Wp(u, 0);  // the original's special case (a carried part, flag at +0x2184) stays original
        BYTE* part = cur ? *(BYTE**)(cur + 0x2184) : nullptr;
        if ((u[0x1F] == 1 && part && (part[5] & 2)) || ((u[0xD86] & 1) && *(int16_t*)(u + 0x6A4) == 0x99C)) mine = false;
    }
    if (!mine) return oStartSwap(think, edx, u, slot, from);
    g_swapUnit = u;
    g_swapTeng = teng;
    g_swapPhase = 1;
    g_swapStart = Now();
    g_swapLastFrame = 0.f;
    g_swapLogT = -1.0;
    if (g_set.swapUpperAnim) LayerMotion(u, 4, SwapMotion(u), 0.f, 4);  // attr 4: play once
    DWORD off = 0;
    const char* sym = SymbolNear((DWORD)(uintptr_t)_ReturnAddress(), &off);
    Log("feel: %s swap on the upper body (motion %#x, from slot %u, started by %s+%#lx)", teng ? "T-ENG" : "gun",
        SwapMotion(u), from & 0xFF, sym ? sym : "?", off);
    return 1;
}

static void SwapUpperFrame(BYTE* m) {  // camera update, main thread
    if (g_swapPhase == 0) return;
    if (m != g_swapUnit) { g_swapPhase = 0; g_swapUnit = nullptr; return; }  // character changed (death, VS, area)
    double t = Now() - g_swapStart;
    // Roll 2026-11-28: a roll started during our swap (LP2's roll request clears layers 4-7, so the swap motion is
    // gone). Before the put-away point the weapon would pop into the hand mid-roll without a motion: the swap is
    // started over after the roll instead. After it the new weapon is already in hand; only the draw is cut.
    if (Rolling(m) && HoldSwaps()) {
        if (g_swapPhase == 1) {
            g_bufSlot = g_swapTeng ? 1 : 0;
            g_bufWaitT = Now();
            g_set.swapsBuffered++;
        }
        if (g_set.diagnostics)
            Log("feel: roll during the %s swap at %.2f s: %s", g_swapTeng ? "T-ENG" : "gun", t,
                g_swapPhase == 1 ? "started over after the roll" : "already in hand, draw cut");
        g_swapEnd = Now();
        g_swapPhase = 0;
        g_swapUnit = nullptr;
        return;
    }
    if (g_set.diagnostics && t - g_swapLogT >= 0.1) {  // what stops you: action, speed, layers 0 and 4
        g_swapLogT = t;
        float* spd = (float*)(m + 0xC30);
        Log("feel: swap t %.2f phase %d act %02X%02X spd %.1f %.1f %.1f L0 mot %u f %.1f L4 mot %u f %.1f fl %02X",
            t, g_swapPhase, m[0xB79], m[0xB78], spd[0], spd[1], spd[2], *(uint16_t*)(Layer(m, 0) + 4),
            *(float*)(Layer(m, 0) + 0x18), *(uint16_t*)(Layer(m, 4) + 4), *(float*)(Layer(m, 4) + 0x18), Layer(m, 4)[8]);
    }
    if (!g_set.swapUpperAnim) {  // experiment: instant change, no animation
        if (g_swapTeng) AttachTeng(m); else AttachStowed(m);
        Log("feel: swap without animation (instant), t %.2f", t);
        g_swapEnd = Now();
        g_swapPhase = 0;
        g_swapUnit = nullptr;
        return;
    }
    // Stride2 2026-11-03: an action change (vfunc_61: sprint stop 0x1E, back to running...) clears layers 4-7 and our
    // swap vanished half-way (measured: swap "done" at 0.32 s when the sprint key was let go). While moving in mode 0
    // (stand / walk / run / dash steps) we put the swap motion back where it was, so it plays to the end.
    {
        uint8_t st = m[0xB79];
        bool moveStep = m[0xB78] == 0 && (st <= 2 || (st >= 0x1C && st <= 0x1E));
        if (g_set.sprintSwap && moveStep && *(uint16_t*)(Layer(m, 4) + 4) == 0xFFFF && g_swapLastFrame > 0.f && t < 1.2) {
            ((LayerMot_t)(*(void***)m)[0x390 / 4])(m, 4, SwapMotion(m), 1.f, g_swapLastFrame, *(float*)(m + kBaseMotSpd), 4);
            if (g_set.diagnostics) Log("feel: swap motion put back at frame %.1f after an action change (act %02X%02X)", g_swapLastFrame, st, m[0xB78]);
        }
    }
    float frame = *(float*)(Layer(m, 4) + 0x18);
    bool finished = *(Layer(m, 4) + 8) & 1;
    if (*(uint16_t*)(Layer(m, 4) + 4) == SwapMotion(m)) g_swapLastFrame = frame;
    if (g_swapPhase == 1) {
        if (g_swapTeng ? frame >= kTengHalf || t > 0.5 : frame >= kHalf || t > 0.3) {  // put away: attach, keep playing
            if (g_swapTeng) AttachTeng(m); else AttachStowed(m);
            g_swapPhase = 2;
        }
    } else if (g_swapTeng ? finished || t > 1.2 : frame >= kSwapEnd || finished || t > 1.0) {
        LayerMotion(m, 4, 0xFFFF, 0.f, 0);
        Log("feel: %s swap on the upper body done in %.2f s", g_swapTeng ? "T-ENG" : "gun", t);
        g_swapEnd = Now();
        g_swapPhase = 0;
        g_swapUnit = nullptr;
    }
}

// Diagnostics ([Feel] Diagnostics=1): log who requests actions for your character, with the caller's address, to
// find the cThink code that drives the swap sequence. uCharacter::vfunc_58/59 (0x009A9D70 / 0x009A9DB0) store
// (mode, step) in mActReqNo; __thiscall, 2 byte args (RET 8).
using SetAct_t = void(__fastcall*)(BYTE* self, void* edx, int mode, int step);
static SetAct_t oSetAct58, oSetAct59;
static void LogAct(const char* which, BYTE* s, int mode, int step, void* ret) {
    // Foes3 2026-12-05: the hooks are always in now (Foes' veto); the log stays diagnostics-only as before
    if (!g_set.diagnostics || s != g_model) return;
    uint8_t m = mode & 0xFF, st = step & 0xFF;
    if (m == 2 || (m == 0 && s[0x19] == 2)) {  // into an action, or back to moving from one
        DWORD off = 0;
        const char* sym = SymbolNear((DWORD)(uintptr_t)ret, &off);
        Log("feel: %s(%u, %#x) from %p %s+%#lx (now %02X%02X)", which, m, st, ret, sym ? sym : "?", off, s[0x1A], s[0x19]);
    }
}
// Foes 2026-12-02: the host may veto an action request here (this is the DLL's one hook on vfunc_58 / 59; don't
// MinHook it again): HostSetActVeto (lp1\lp1_akreact.cpp, host side; module_shim.cpp forwards it in the split
// build) true = the request is dropped. Any thread.
static bool ActVetoed(BYTE* s, int mode, int step, void* ret) { return HostSetActVeto(s, mode, step, ret); }
static void __fastcall hkSetAct58(BYTE* s, void* edx, int mode, int step) {
    if (ActVetoed(s, mode, step, _ReturnAddress())) return;
    LogAct("setAct58", s, mode, step, _ReturnAddress());
    oSetAct58(s, edx, mode, step);
}
static void __fastcall hkSetAct59(BYTE* s, void* edx, int mode, int step) {
    if (ActVetoed(s, mode, step, _ReturnAddress())) return;
    LogAct("setAct59", s, mode, step, _ReturnAddress());
    oSetAct59(s, edx, mode, step);
}

// One level up: the brain's request helpers FUN_00901C60 / FUN_00901CC0 (__thiscall on the cThink, args unit,
// mode, step; RET 0xC) call vfunc_58/59. Logging their callers shows which cThink code drives each swap step
// (put-away 2/0x0B comes from FUN_0090CA60; the draw request and the hand-back were still unknown).
using Req_t = void(__fastcall*)(BYTE* think, void* edx, BYTE* unit, int mode, int step);
static Req_t oReq60, oReq0C0;
static void LogReq(const char* which, BYTE* think, BYTE* unit, int mode, int step, void* ret) {
    RcNoteRequest(unit, mode, step);  // Snap 2026-11-02: reload canceling watches what the brain starts
    if (unit != g_model || !g_set.diagnostics) return;
    DWORD off = 0;
    const char* sym = SymbolNear((DWORD)(uintptr_t)ret, &off);
    Log("feel: %s(unit, %d, %#x) think %p task %02X from %p %s+%#lx", which, mode & 0xFF, step & 0xFF, think,
        think ? think[0x9C] : 0, ret, sym ? sym : "?", off);
}
static void __fastcall hkReq60(BYTE* t, void* edx, BYTE* u, int mode, int step) {
    // Stride2 2026-11-03: the dash brain re-requests (0, 0x1D) at every loop end (cThinkHuman::vfunc_05+0x574), and
    // applying an action clears layers 4-7: our upper-body swap vanished at the first loop restart (measured: L4 0x99C
    // cleared exactly when the dash motion wrapped, 0.4 s in). While our sprint swap runs, the dash step simply goes
    // on (0xAC loops by itself, the timer is topped up by sprint.cpp), so that one re-request is skipped.
    if (u && u == g_model && (mode & 0xFF) == 0 && (step & 0xFF) == 0x1D && u[0xB78] == 0 && u[0xB79] == 0x1D &&
        SprintSwapActive()) {
        static double logT;
        if (g_set.diagnostics && Now() - logT > 0.5) { logT = Now(); Log("feel: dash loop re-request skipped during the sprint swap"); }
        return;
    }
    LogReq("req", t, u, mode, step, _ReturnAddress());
    oReq60(t, edx, u, mode, step);
}
static void __fastcall hkReq0C0(BYTE* t, void* edx, BYTE* u, int mode, int step) {
    // Stride2 2026-11-03: the dash loop's re-request comes through this helper (cThinkHuman::vfunc_05+0x4FB): skipped
    // while our sprint swap runs (see hkReq60)
    if (u && u == g_model && (mode & 0xFF) == 0 && (step & 0xFF) == 0x1D && u[0xB78] == 0 && u[0xB79] == 0x1D &&
        SprintSwapActive()) {
        static double logT;
        if (g_set.diagnostics && Now() - logT > 0.5) { logT = Now(); Log("feel: dash loop re-request skipped during the sprint swap"); }
        return;
    }
    LogReq("req2", t, u, mode, step, _ReturnAddress());
    oReq0C0(t, edx, u, mode, step);
}

// ---- swap mid-jump (v5, 2026-11-02, Chris: "could you make swap work mid jump?")
// FUN_00921f20 (__thiscall, 3 args: ?, the cThink, the unit; RET 0xC) is the brain's "what may I start now" step;
// it calls the swap starter FUN_0090CA60 (gun: think vfunc +0xD8(unit) pressed -> (0, 7); T-ENG: +0xDC(unit) ->
// (1, 5)). Before that it returns early unless the base layer's current event bits (unit +0x370 = mMotion[0]+0xD0)
// hold 0x20000000, the motion's "free to act" window. A jump's motion doesn't, so a swap pressed mid-jump is dropped.
// For your own character with a swap button pressed, we set that bit for the duration of the call (restored after),
// and g_inAir lets hkStartSwap take its upper-body path although you're not running. Other actions in the same step
// (grenade, pick-up, VS entry...) only see the bit when a swap button is pressed in that same frame.
using ActGate_t = int(__fastcall*)(void* self, void* edx, void* a1, BYTE* think, BYTE* unit);
static ActGate_t oActGate;
using Pressed_t = char(__thiscall*)(BYTE* think, BYTE* unit);
constexpr uint32_t kFreeToAct = 0x20000000;
static double g_gateLogT;

static double g_gateSeenT;  // last time the brain ran its action step for your character (diagnostics)
static int ActGate(void* self, void* edx, void* a1, BYTE* think, BYTE* u);
// Snap 2026-11-02: during a reload the action step returns at once (mStatus 0x1000); reloadcancel.cpp hides the
// reload for the call and, if an action started (incl. our upper-body swap), ends the reload (feel.h RcGate*)
static int __fastcall hkActGate(void* self, void* edx, void* a1, BYTE* think, BYTE* u) {
    // Roll 2026-11-28: a swap held back during a roll starts in the first action step after it (see HoldSwap)
    bool fire = false;
    if (g_bufSlot >= 0 && u && u == g_model && think) {
        if (!HoldSwaps() || Now() - g_bufWaitT > 0.5) {
            if (g_set.diagnostics) Log("feel: held-back %s swap dropped (%s)", g_bufSlot == 1 ? "T-ENG" : "gun",
                                       HoldSwaps() ? "no chance to start within 0.5 s of the roll's end" : "switched off");
            if (HoldSwaps()) g_set.swapsDropped++;
            g_bufSlot = -1;
        } else if (!Rolling(u) && !DoubleRollPending() && u[0xB78] == 0 && !g_swapPhase) {
            fire = true;
            g_forceThink = think;
            g_forceTid = GetCurrentThreadId();
            g_forcePress = g_bufSlot == 1 ? 2 : 1;
        }
    }
    bool rc = u == g_model && think && RcGateBegin(u);
    int phase = g_swapPhase;
    int r = ActGate(self, edx, a1, think, u);
    if (rc) RcGateEnd(u, r, phase == 0 && g_swapPhase != 0);
    if (fire) g_forcePress = 0;  // not started this step (another action, a reload ...): tried again next step
    return r;
}
static int ActGate(void* self, void* edx, void* a1, BYTE* think, BYTE* u) {
    if (u == g_model) { g_gateSeenT = Now(); g_think = think; }
    if (u == g_model && think && HoldSwaps() && (Rolling(u) || DoubleRollPending())) {
        // Roll 2026-11-28: no forced free-to-act window during a roll; a swap press there is held back for the end
        bool gun = false, teng = false;
        Lp2LockSnap lp2snapRoll;
        __try {
            void** vt = *(void***)think;
            gun = ((Pressed_t)vt[0xD8 / 4])(think, u) != 0;
            teng = !gun && ((Pressed_t)vt[0xDC / 4])(think, u) != 0;
        } __except (Lp2LockFault(GetExceptionCode(), lp2snapRoll, "swapmove.cpp:roll")) {}
        if (gun || teng) HoldSwap(u, teng ? 1 : 0, "action step");
        else g_bufWaitT = Now();  // still rolling: keep a held-back swap
        return oActGate(self, edx, a1, think, u);
    }
    if (!g_set.swapInAir || !g_set.swapWhileMoving || u != g_model || !think || g_swapPhase)
        return oActGate(self, edx, a1, think, u);
    uint32_t* ev = (uint32_t*)(u + 0x370);
    if (*ev & kFreeToAct) return oActGate(self, edx, a1, think, u);
    bool gun = false, teng = false;
    Lp2LockSnap lp2snap306;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try {
        void** vt = *(void***)think;
        gun = ((Pressed_t)vt[0xD8 / 4])(think, u) != 0;
        teng = ((Pressed_t)vt[0xDC / 4])(think, u) != 0;
    } __except (Lp2LockFault(GetExceptionCode(), lp2snap306, "swapmove.cpp:306")) { return oActGate(self, edx, a1, think, u); }
    if (!gun && !teng) return oActGate(self, edx, a1, think, u);
    if (g_set.diagnostics && Now() - g_gateLogT > 0.2) {
        g_gateLogT = Now();
        // status words the original checks before the swap calls (any set bit there returns early): +0xCC0 & 0x400080,
        // +0xCC4 & 0x80, +0xD7C bit 25 (diagnostics for "swap while hanging", 2026-11-02)
        Log("feel: %s swap pressed outside the free-to-act window (act %02X%02X, base motion %u f %.1f, st %08X %08X %08X):"
            " upper body", teng && !gun ? "T-ENG" : "gun", u[0xB79], u[0xB78], *(uint16_t*)(Layer(u, 0) + 4),
            *(float*)(Layer(u, 0) + 0x18), *(uint32_t*)(u + 0xCC0), *(uint32_t*)(u + 0xCC4), *(uint32_t*)(u + 0xD7C));
    }
    *ev |= kFreeToAct;
    g_inAir = true;
    int r = oActGate(self, edx, a1, think, u);
    g_inAir = false;
    *ev &= ~kFreeToAct;  // the motion system rewrites it next frame anyway
    return r;
}

// ---- swap while hanging from the grapple (v6, 2026-11-02, Chris: "hanging and swap didn't work")
// Hanging is action (mode 0, step 0x42). In that state the brain never calls the swap starter (LPC.log: no swap
// start at all while hanging), so we watch the swap buttons ourselves through the brain's own "pressed" checks
// (think vfunc +0xD8 gun / +0xDC T-ENG, the same calls FUN_00921f20 makes) and start our upper-body swap. The left
// arm holds the wire; the swap motions drive the upper body, so the look may need a right-arm-only variant later.
constexpr uint8_t kHangStep = 0x42;
static void HangSwapFrame(BYTE* m) {
    static bool gunWas, tengWas;
    if (!g_set.swapInAir || !g_think || g_swapPhase || m != g_model || m[0xB78] != 0 || m[0xB79] != kHangStep) {
        gunWas = tengWas = false;
        return;
    }
    bool gun = false, teng = false;
    Lp2LockSnap lp2snap341;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try {
        void** vt = *(void***)(BYTE*)g_think;
        gun = ((Pressed_t)vt[0xD8 / 4])(g_think, m) != 0;
        teng = ((Pressed_t)vt[0xDC / 4])(g_think, m) != 0;
    } __except (Lp2LockFault(GetExceptionCode(), lp2snap341, "swapmove.cpp:341")) { g_think = nullptr; return; }
    bool gunEdge = gun && !gunWas, tengEdge = teng && !tengWas;
    gunWas = gun; tengWas = teng;
    if (!gunEdge && !tengEdge) return;
    Log("feel: %s swap pressed while hanging: upper body", tengEdge ? "T-ENG" : "gun");
    g_inAir = true;
    if (tengEdge) hkStartSwap(g_think, nullptr, m, 1, 5);
    else hkStartSwap(g_think, nullptr, m, 0, 7);
    g_inAir = false;
}

// ---- Stride2 2026-11-03, [Feel] SprintSwap=1 (Chris: swap weapons while sprinting without ending the sprint).
// Our sprint is LP2's dash, a brain task (cThinkHuman::vfunc_05 task 0x21). While a task runs, cThinkPlHm::vfunc_07
// returns before the on-foot step, so the action step FUN_00921f20 (and with it the swap starter FUN_0090CA60) never
// runs: a swap press during a sprint was simply dropped (measured: no swap start in the log, the sprint goes on).
// Same fix as the hang: we watch the brain's own swap checks (think vfunc +0xD8 gun / +0xDC T-ENG) during the dash
// steps (0, 0x1C / 0x1D) and start our upper-body swap (layer 4). The dash keeps the base layer and the root motion,
// and sprint.cpp no longer counts our upper-body swap motions as "busy" (feel::SprintSwapActive), so the sprint and
// its speed carry on through the swap.
bool SprintSwapActive() { return g_swapPhase != 0 && g_set.sprintSwap; }
static void SprintSwapFrame(BYTE* m) {
    static bool gunWas, tengWas;
    uint8_t step = m ? m[0xB79] : 0;
    if (!g_set.sprintSwap || !g_think || g_swapPhase || m != g_model || m[0xB78] != 0 || (step != 0x1C && step != 0x1D)) {
        gunWas = tengWas = false;
        return;
    }
    bool gun = false, teng = false;
    Lp2LockSnap lp2snap373;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try {
        void** vt = *(void***)(BYTE*)g_think;
        gun = ((Pressed_t)vt[0xD8 / 4])(g_think, m) != 0;
        teng = ((Pressed_t)vt[0xDC / 4])(g_think, m) != 0;
    } __except (Lp2LockFault(GetExceptionCode(), lp2snap373, "swapmove.cpp:373")) { g_think = nullptr; return; }
    bool gunEdge = gun && !gunWas, tengEdge = teng && !tengWas;
    gunWas = gun; tengWas = teng;
    if (!gunEdge && !tengEdge) return;
    Log("feel: %s swap pressed while sprinting (act %02X%02X): upper body", tengEdge ? "T-ENG" : "gun", step, m[0xB78]);
    g_inAir = true;  // hkStartSwap's "not plain running" path
    if (tengEdge) hkStartSwap(g_think, nullptr, m, 1, 5);
    else hkStartSwap(g_think, nullptr, m, 0, 7);
    g_inAir = false;
}

// uHuman::vfunc_498 (0x00C5F230, __thiscall, RET): the T-ENG supplier's upper-body driver (mpWp[1] model 0x0A). Like
// vfunc_381 / vfunc_501 it clears layers 4-7 when the base motion lacks event bit 0x10000000, which the dash motion
// 0xAC does: it wiped our T-ENG upper-body swap 0x1F8 one frame after it started during a sprint (watch: caller
// uHuman::vfunc_498+0xB6). During our sprint swap / a grapple shot state it sees the bit for the call.
using Upper498_t = void(__fastcall*)(BYTE* u, void* edx);
static Upper498_t oUpper498;
static void __fastcall hkUpper498(BYTE* u, void* edx) {
    uint32_t* ev = (uint32_t*)(u + 0x370);
    bool add = u && u == g_model && (SprintSwapActive() || GrappleShootState(u)) && !(*ev & 0x10000000);
    if (add) *ev |= 0x10000000;
    oUpper498(u, edx);
    if (add) *ev &= ~0x10000000;
}

void SwapMoveInstall() {
    {  // Snap 2026-11-02: reload canceling needs the request helpers too (Stride2: and the sprint swap; 2026-11-05: always,
       // the MOVEMENT modifiers can switch these on live)
        HookCode((void*)0x00901C60, (void*)hkReq60, (void**)&oReq60, "cThink request action 0x00901C60");
        HookCode((void*)0x00901CC0, (void*)hkReq0C0, (void**)&oReq0C0, "cThink request action 2 0x00901CC0");
    }
    {   // Foes 2026-12-02: always in (was diagnostics only): the action-request veto (HostSetActVeto) needs it
        HookCode((void*)0x009A9D70, (void*)hkSetAct58, (void**)&oSetAct58, "uCharacter::vfunc_58 set action 0x009A9D70");
        HookCode((void*)0x009A9DB0, (void*)hkSetAct59, (void**)&oSetAct59, "uCharacter::vfunc_59 set action 0x009A9DB0");
    }
    g_on = true;  // Stride2 2026-11-05: hooks always in; [Rules] SwapWhileMoving is checked live (SwapMoveFrame, hkStartSwap)
    Log("feel: SwapWhileMoving=%d (momentum carry), SwapUpperBody=%d, SwapUpperTeng=%d", g_on, g_set.swapUpperBody,
        g_set.swapUpperTeng);
    // Upper-body swap, off by default (2026-10-31): the steps run on layer 4 fine, but the character still stops.
    // The swap sequence (put away -> attach -> draw) is driven by the character's cThink, which also withholds the
    // movement input from the body while it runs, so running the mode-0 move step inside mode 2 moves nothing.
    // Next: take over that cThink sequence for your own character (notes\swap-while-moving.md).
    ReloadCancelInstall();  // Snap 2026-11-02 (reloadcancel.cpp)
    HookCode((void*)0x0090CA60, (void*)hkStartSwap, (void**)&oStartSwap, "cThink start weapon swap 0x0090CA60");
    HookCode((void*)0x00C5F230, (void*)hkUpper498, (void**)&oUpper498, "uHuman::vfunc_498 T-ENG upper body 0x00C5F230");  // Stride2
    HookCode((void*)0x00921F20, (void*)hkActGate, (void**)&oActGate, "cThink action gate 0x00921F20 (swap mid-jump, reload cancel)");
    // Roll 2026-11-28: a swap held back during a roll is started through LP2's own swap checks
    HookCode((void*)0x00938730, (void*)hkGunPressed, (void**)&oGunPressed, "cThinkPlayer::vfunc_54 gun swap pressed 0x00938730 (swap after roll)");
    HookCode((void*)0x009387A0, (void*)hkTengPressed, (void**)&oTengPressed, "cThinkPlayer::vfunc_55 T-ENG swap pressed 0x009387A0 (swap after roll)");
}

}  // namespace feel

void SwapMoveFrame(void* ctrlCamera) {  // camera update (rebuild.cpp), main thread
    using namespace feel;
    if (!ctrlCamera) return;
    __try {
        BYTE* m = *(BYTE**)((BYTE*)ctrlCamera + kCamModel);
        ReloadCancelFrame(m);  // Snap 2026-11-02
        if (m && Rolling(m)) {  // Roll 2026-11-28: an upper-body swap motion over a roll = the contortion Chris saw
            uint16_t l4 = *(uint16_t*)(Layer(m, 4) + 4);
            if (l4 == kSwapUpper || l4 == kTengUpper || l4 == kTengUpperB || l4 == 0x146) {
                if (!g_set.swapRollFrames && g_set.diagnostics) Log("feel: WARNING swap motion %#x on layer 4 during a roll", l4);
                g_set.swapRollFrames++;
            }
            if (g_bufSlot >= 0) g_bufWaitT = Now();
        } else if (m && g_bufSlot >= 0 && DoubleRollPending()) {
            g_bufWaitT = Now();
        }
        if (!g_on || !g_set.swapWhileMoving) return;  // Stride2 2026-11-05: live rule
        double t = Now();
        if (!m || m != g_model) { g_model = m; g_lastT = 0; g_vel[0] = g_vel[1] = 0; g_carrying = false; }
        if (!m) return;
        float* p = (float*)(m + 0x30);
        uint8_t mode = m[0xB78], step = m[0xB79];
        float dt = g_lastT ? float(t - g_lastT) : 0.f;
        if (dt > 0.1f) dt = 0.f;  // hitch or pause: don't extrapolate
        bool swapping = SwapStep(mode, step);
        SwapUpperFrame(m);
        HangSwapFrame(m);
        SprintSwapFrame(m);  // Stride2 2026-11-03
        if (false && g_set.diagnostics && g_set.swapInAir) {  // which states skip the brain's action step (done: found the hang case)
            static uint16_t lastAct = 0xFFFF;
            uint16_t act = (uint16_t)(mode | step << 8);
            if (t - g_gateSeenT > 0.3 && act != lastAct) {
                lastAct = act;
                Log("feel: action step not running for you (act %02X%02X, base motion %u, st %08X): swaps can't start here",
                    step, mode, *(uint16_t*)(Layer(m, 0) + 4), *(uint32_t*)(m + 0xCC0));
            } else if (t - g_gateSeenT <= 0.3) {
                lastAct = 0xFFFF;
            }
        }
        if (g_swapPhase && dt > 0.f) {  // our upper-body swap: measure how far you actually go meanwhile
            float dx = p[0] - g_lastPos[0], dz = p[2] - g_lastPos[2];
            g_swapDist += sqrtf(dx * dx + dz * dz);
            g_swapTime += dt;
        }
        if (swapping && MoveKeyHeld() && dt > 0.f) {
            if (!g_carrying) Log("feel: swap while moving, act %02X%02X, carrying %.1f m/s", step, mode,
                                 sqrtf(g_vel[0] * g_vel[0] + g_vel[1] * g_vel[1]) / 100.f);
            g_carrying = true;
            p[0] += g_vel[0] * dt;
            p[2] += g_vel[1] * dt;
        } else {
            if (!g_swapPhase && g_swapTime > 0.f) {
                Log("feel: moved %.1f m in %.2f s during the upper-body swap (%.1f m/s)", g_swapDist / 100.f,
                    g_swapTime, g_swapDist / 100.f / g_swapTime);
                g_swapDist = g_swapTime = 0.f;
            }
            g_carrying = false;
            if (!swapping) g_carryReady = mode == 0 && MoveKeyHeld() && g_vel[0] * g_vel[0] + g_vel[1] * g_vel[1] > 150.f * 150.f;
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
