// Sprint for your own character (Stride, 2026-11-02; Chris: "AI soldiers have a run, the player doesn't").
// Switches: LPC.ini [Rules] Sprint=On (default) / Off (host rule, Modifiers screen), [Controls] SprintKey=LShift,
// [Controls] SprintPad=1 (hold the left stick click). Findings and numbers: notes\sprint.md.
//
// What the AI does: LP2 has a dash for every human, driven by the brain. It is what you see AI soldiers do:
//  - the brain's action gate FUN_009228d0 starts it when think vfunc +0xF0 ("dash pressed") says so, the stick is
//    pushed (>= 12000) and the base motion is in its 0x40000000 window: FUN_00902e40 sets brain task 0x21 and
//    requests mode 0 step 0x1C;
//  - uHuman::vfunc_434 (step 0x1C): dash start, motion 0xAB, sets the dash timer uHuman +0x21F0 = DashMotLoopCnt
//    (+ the Dash Time Up abilities); uHuman::vfunc_435 (step 0x1D): the dash loop, motion 0xAC (17 frames,
//    268.6 cm per cycle = 5.0 m/s), x1.2 motion speed for a player-controlled human (6.0 m/s; normal running 0x156
//    is 4.0 m/s), counts the timer down by the unit's delta time and ends the step at 0; uHuman::vfunc_436
//    (step 0x1E): dash stop, motion 0xAD;
//  - the brain (cThinkHuman::vfunc_05, task 0x21) keeps re-requesting step 0x1D while the dash input is held
//    (cPlayer mOn bits) and the stick is pushed, and requests 0x1E when it isn't.
// The player's "dash pressed" (cThinkPlayer::vfunc_60) only answers LP2's own DASH command, and the timer makes it a
// short burst. So the sprint is LP2's own dash, made unlimited and put on our sprint input:
//  1. cThinkPlayer::vfunc_60 says "pressed" for your character while the sprint input is wanted;
//  2. during the brain's dash task we add the "held" bits for that one call (and take them away to stop it when
//     aiming / firing / reloading / swapping), so the brain keeps or ends the dash by its own logic;
//  3. while the sprint is wanted the dash timer is kept topped up, so step 0x1D never runs out;
//  4. LP2's dash only re-aims at each loop restart (0.6 s); we turn your character toward the stick direction (which
//     includes the camera yaw: mouse / right stick) every brain update, exponentially (0.05 s of game time).
// Round 2: jump / roll mid-sprint, crouch toggle + roll on the crouch key, and no dash camera motion (see below).
// Movement is the game's: root motion of the dash motion, scaled by the unit's delta time (frame-rate independent).
// In a Vital Suit the camera follows the VS (category 02): no sprint. Everyone else (AI, puppets) is untouched.
#include "feel.h"
#include "../liveunit.h"
#include "rules.h"  // Stride2 2026-11-05: movement host rules
#include "../lp2_locks.h"   // Hang 2026-11-25: Lp2LockSnap / Lp2LockFault
#include <cmath>
#include <cstring>
#include <cstdio>
#include <intrin.h>
#include <xinput.h>

namespace feel {

// ---- game addresses (LP2DX11.exe 2010-08-03, unwrapped); checked: ret n of each
constexpr uintptr_t kDashPressed = 0x00938E20;  // cThinkPlayer::vfunc_60 (vtable +0xF0), __thiscall, no args, RET; AL
constexpr uintptr_t kHumanThink = 0x00924460;   // cThinkHuman::vfunc_05, __thiscall (cThink, ?, unit), RET 0xC
constexpr uintptr_t kStickVec = 0x0091F810;     // cPlayer: left stick vector (vec4* out), __thiscall, RET 4
constexpr uintptr_t kTurnToward = 0x009BEDB0;   // (float* yaw, const float* target yaw, int limit), RET 0xC
constexpr uintptr_t kSetEuler = 0x00677B00;     // uCoord: rotation from Euler angles, __thiscall (float*), RET 4
constexpr uintptr_t kPlayers = 0x01852080;      // cPlayer* [16]
constexpr uintptr_t kDashLoopCnt = 0x01874F1C;  // f32 "DashMotLoopCnt" (game parameter, game frames)
// cThink fields
constexpr int kThinkPlNo = 0x84;     // u8 mPlNo
constexpr int kThinkTask = 0x9C;     // u8 brain task (0x21 = dash)
constexpr int kThinkPadDir = 0x1C0;  // f32 mPadDir: stick direction, world yaw (radians)
constexpr int kThinkOn = 0x1C8;      // u32[2]: the brain's own "held" bits (used when the unit has no cPlayer)
constexpr uint8_t kTaskDash = 0x21;
// cPlayer fields
constexpr int kPlOnLo = 0x3B8;       // mPad.mOn (u64): low / high word
constexpr int kPlStickVec = 0x410;   // vec4 left stick in camera space (FUN_0091f810 reads it)
constexpr int kPlStick = 0x430;      // u32 left stick magnitude (0..32767; >= 12000 = moving)
constexpr int kPlCtrl = 0x480;       // mpCtrlPl (uCtrlPlayer; character at +0x40)
// the bits cThinkHuman::vfunc_05 task 0x21 accepts as "dash held": low word bit 0 (pad), high word 0x20 (pad
// layouts 3 / 6 / 7), 0x10000000 (keyboard), 0x20000000 (special control states)
constexpr uint32_t kHeldLo = 0x1, kHeldHi = 0x20 | 0x10000000 | 0x20000000;
// uHuman fields
constexpr int kAct = 0xB78;          // mActNo: mode, step
constexpr int kDelta = 0x14;         // cUnit::mDeltaTime
constexpr int kDashTimer = 0x21F0;   // f32 dash time left (game frames), set by step 0x1C, counted down by 0x1D
constexpr int kLayer0 = 0x2A0;       // uModel::mMotion[8], 0x100 each (+4 motion, +8 state, +0x18 frame)
constexpr float kTimerKeep = 15.f;   // what we keep the timer at while sprinting (0.5 s of margin)

// LP2's dash camera motion (defined further down, installed in SprintInstall)
constexpr uintptr_t kCamMotion = 0x008F7D40;
using CamMotion_t = void(__fastcall*)(BYTE* cam, void* edx, int motion, float blend, int a3, float speed, int attr);
static CamMotion_t oCamMotion;
static void __fastcall hkCamMotion(BYTE* cam, void* edx, int motion, float blend, int a3, float speed, int attr);

static bool g_on;
// LiveUnit 2026-11-30: a LiveRef (liveunit.h): null once its area instance ended (a new stage's unit at its address is not yours)
static LiveRef g_model;             // your human (the camera's model, category 01), main thread
static volatile bool g_want;        // the sprint input is wanted this frame (main thread writes, unit thread reads)
static volatile bool g_active;      // the running dash is ours (we said "pressed", or it ran while g_want)
static const char* g_why = "";      // why not (diagnostics)

static BYTE* Layer(BYTE* m, int l) { return m + kLayer0 + l * 0x100; }
static bool InDash(BYTE* m) { return m[kAct] == 0 && (m[kAct + 1] == 0x1C || m[kAct + 1] == 0x1D); }

static BYTE* ThinkPlayer(BYTE* think) {
    uint8_t n = think[kThinkPlNo];
    return n < 16 ? ((BYTE**)kPlayers)[n] : nullptr;
}
static BYTE* PlUnit(BYTE* pl) {
    BYTE* c = pl ? *(BYTE**)(pl + kPlCtrl) : nullptr;
    return c ? *(BYTE**)(c + 0x40) : nullptr;
}

// ---------------------------------------------------------------- input (main thread)
static bool Focused() {
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    return pid == GetCurrentProcessId() && !OverlayOpen();
}
static bool g_keysDevOnly;  // Stride2: dev.keys drive the input and the window isn't in front
static bool Key(int vk) {
    // Stride2: the dev door's dev.keys count as held here too, so a test copy in the background goes through the
    // same sprint input check as a real keyboard (1 W, 2 LShift, 4 A, 8 D, 16 C, 64 S)
    uint8_t k = g_set.devKeys;
    if (k && (((k & 1) && vk == 'W') || ((k & 2) && vk == VK_LSHIFT) || ((k & 4) && vk == 'A') ||
              ((k & 8) && vk == 'D') || ((k & 16) && vk == 'C') || ((k & 64) && vk == 'S')))
        return true;
    if (g_keysDevOnly) return false;  // a test copy in the background: the real keyboard isn't ours
    return vk && (GetAsyncKeyState(vk) & 0x8000) != 0;
}

using XGet_t = DWORD(WINAPI*)(DWORD, XINPUT_STATE*);
static XGet_t g_xget;
static bool Pad(XINPUT_GAMEPAD* g) {
    if (!g_xget) {
        HMODULE x = GetModuleHandleW(L"xinput1_3.dll");
        g_xget = x ? (XGet_t)GetProcAddress(x, "XInputGetState") : nullptr;
        if (!g_xget) return false;
    }
    XINPUT_STATE s = {};
    if (g_xget(0, &s) != ERROR_SUCCESS) return false;
    *g = s.Gamepad;
    return true;
}

// upper-body motions that mean "busy": reloads (uHuman::vfunc_532/533) and the swaps (Capcom's and ours)
static bool UpperBusy(BYTE* m) {
    uint16_t mot = *(uint16_t*)(Layer(m, 4) + 4);
    // Stride2 2026-11-03: our own upper-body swap (swapmove.cpp: Capcom's 0x99C, our 0x1F6-0x1F9 on layer 4) runs on
    // top of the dash with [Feel] SprintSwap: not "busy", the sprint goes on through it
    if (SprintSwapActive() && (mot == 0x99C || (mot >= 0x1F6 && mot <= 0x1F9))) return false;
    switch (mot) {
        case 0x176: case 0x17B: case 0x17C: case 0x84F: case 0x99C: case 0x146: case 0x1E4:
        case 0x1F4: case 0x1F5: case 0x1F6: case 0x1F7: case 0x1F8: case 0x1F9:
            return !(Layer(m, 4)[8] & 1);
    }
    return false;
}

static bool Wanted(BYTE* m, BYTE* cam) {
    if (!g_set.sprint) { g_why = "rule off"; return false; }
    if (m[0x1F] != 0x01) { g_why = "not on foot"; return false; }
    uint8_t mode = m[kAct];
    if (mode != 0) { g_why = "in an action"; return false; }  // swaps, emotes, VS entry, damage...
    if (UpperBusy(m)) { g_why = "reload/swap"; return false; }
    float zoom = *(float*)(cam + kZoomNow);
    if (zoom > 1.01f) { g_why = "aiming (zoom)"; return false; }
    // dev.sprint: 1 = the sprint input is forced; 2 = the left stick is pushed forward (hkPlayerThink), no sprint
    // input; 3 = both
    // Stride2 2026-11-05 (Chris: "make sprinting take more T-ENG, 20"): [Rules] SprintTeng per second; at 0 T-ENG
    // there is no sprint (the sprint key just runs), the closest thing to LP2 running dry
    if (g_set.sprintTeng > 0.f && *(float*)(m + 0x18E4) <= 0.f) { g_why = "no T-ENG"; return false; }
    if (g_set.sprintForce == 1 || g_set.sprintForce == 3) return true;
    bool real = Focused();
    g_keysDevOnly = !real && (g_set.devKeys & 0x5F) != 0;  // Stride2: dev.keys = a keyboard in front
    bool focus = real || g_keysDevOnly;
    bool kb = false, pad = false;
    if (focus) {
        if (Key(VK_RBUTTON) || Key(VK_LBUTTON)) { g_why = "aim/fire (mouse)"; g_keysDevOnly = false; return false; }
        if (Key('R')) { g_why = "reload key"; g_keysDevOnly = false; return false; }
        // Stride2 2026-11-03 (Chris: "sprint in any direction"): [Feel] SprintOmni=1 accepts any move key. LP2's
        // dash gate (FUN_009228d0) starts the dash for any stick direction >= 12000 and turns the body toward
        // mPadDir (stick direction + camera yaw); our Steer keeps the facing on it, so A / S / D / diagonals
        // sprint that way with the camera left alone. W + S alone cancel out (no stick): no sprint.
        if (g_set.sprintOmni) {
            bool w = Key('W'), s = Key('S'), a = Key('A'), d = Key('D');
            kb = Key(g_set.sprintKey) && ((w != s) || (a != d));
        } else {
            kb = Key(g_set.sprintKey) && Key('W') && !Key('S');
        }
    }
    XINPUT_GAMEPAD g;
    if (g_set.sprintPad && Pad(&g)) {
        if (g.bLeftTrigger > 30 || g.bRightTrigger > 30) { g_why = "aim/fire (pad)"; return false; }
        float lx = (float)g.sThumbLX, ly = (float)g.sThumbLY;
        if (g_set.sprintOmni)  // Stride2: any direction, as far as LP2's own "moving" threshold (12000)
            pad = (g.wButtons & XINPUT_GAMEPAD_LEFT_THUMB) && sqrtf(lx * lx + ly * ly) > 12000.f;
        else
            pad = (g.wButtons & XINPUT_GAMEPAD_LEFT_THUMB) && g.sThumbLY > 12000 && ly > 0.7f * fabsf(lx);
    }
    g_keysDevOnly = false;
    if (!kb && !pad) { g_why = "no sprint input"; return false; }
    return true;
}

// ---------------------------------------------------------------- hooks (unit update thread)
using Pressed_t = char(__fastcall*)(BYTE* think, void* edx);
static Pressed_t oDashPressed;
static long g_pressForced;
static LiveRef g_loggedThink;   // LiveUnit 2026-11-30: LiveRef (compared only)
static bool g_ownPress;
static char __fastcall hkDashPressed(BYTE* think, void* edx) {
    char r = oDashPressed(think, edx);
    if (!g_model) return r;
    __try {
        if (PlUnit(ThinkPlayer(think)) != g_model) return r;
        if (g_set.diagnostics && think != g_loggedThink) {  // where LP2's own DASH command lives (key config)
            g_loggedThink = think;
            BYTE* cmd = *(BYTE**)(think + 0x228);
            Log("feel: sprint: your brain %p, its command object (+0x228) %p vtable %p", think, cmd,
                cmd ? *(void**)cmd : nullptr);
        }
        if (g_set.diagnostics && (r != 0) != g_ownPress) {
            g_ownPress = r != 0;
            if (g_ownPress) Log("feel: sprint: LP2's own DASH command is pressed");
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) { return r; }
    // Stride2 2026-11-05 (Chris: "dash shouldn't really exist, ours is better"): [Rules] LP2Dash=Off (default) drops
    // LP2's own on-foot DASH command (V, its pad input) for your character; our sprint still goes through here.
    // The VS dash is cThinkPlVs's own code and untouched.
    if (g_set.sprintForce == 4) r = 1;  // Stride2 2026-11-05: dev.sprint 4 = LP2's own DASH command held (test)
    if (r && !g_set.lp2Dash) {
        static double logT;
        if (g_set.diagnostics && Now() - logT > 2.0) { logT = Now(); Log("feel: LP2's own dash pressed: off ([Rules] LP2Dash)"); }
        r = 0;
    }
    if (r || !g_want) return r;
    g_active = true;
    InterlockedIncrement(&g_pressForced);
    return 1;  // mPadDir stays the stick direction the brain computed this frame
}

using Think_t = char(__fastcall*)(BYTE* self, void* edx, BYTE* think, void* a2, BYTE* unit);
static Think_t oHumanThink;
using Turn_t = int(__thiscall*)(BYTE* unit, float* yaw, const float* target, int limit);
using SetEuler_t = void(__thiscall*)(BYTE* unit, const float* euler);
using GetEuler_t = float*(__thiscall*)(BYTE* unit, float* out);

static volatile LONG g_steerN;          // trace: steer calls so far
static volatile float g_steerTarget;    // trace: last target yaw
static BYTE* volatile g_steerThink;
static void Steer(BYTE* u, BYTE* think, BYTE* pl) {
    g_steerThink = think;
    if (!pl || *(uint32_t*)(pl + kPlStick) < 12000) return;
    InterlockedIncrement(&g_steerN);
    g_steerTarget = *(float*)(think + kThinkPadDir);
    float dt = *(float*)(u + kDelta);
    if (!(dt > 0.f) || dt > 4.f) return;
    float eul[4];
    float* e = ((GetEuler_t)(*(void***)u)[0xA0 / 4])(u, eul);
    if (e != eul) memcpy(eul, e, sizeof(eul));
    float target = *(float*)(think + kThinkPadDir);
    if (!std::isfinite(target) || !std::isfinite(eul[1])) return;
    // Round 2 (Chris: steer the sprint with the mouse like a modern shooter): mPadDir is the stick / WASD direction
    // turned by the camera yaw (world yaw, radians, same unit as Euler y: LP2's turn helper copies one into the
    // other), so it follows the mouse or right stick every brain update. We close the gap exponentially with a
    // 0.05 s time constant of game time (unit dt is in 1/30 s frames): ~95 % of a turn in 0.15 s at any frame rate,
    // instead of LP2's dash (about 0.5 degree per loop) or the running turn limit (2048 units / frame).
    // Round 3 (Chris: "mouse turning for sprint is trying to work"): per-frame trace while turning the camera at
    // 90 deg/s showed the exponential follow lagging mPadDir by ~5 degrees, then LP2's own re-aim at each dash loop
    // restart snapping the rest in one frame (a 5 degree jerk every 0.47 s). Now the facing is set to mPadDir every
    // brain update (as LP2's normal running does within a frame); only big direction changes (> 60 degrees, e.g.
    // pressing A / D) are eased in with a 0.03 s time constant, so nothing is left for LP2's re-aim to correct.
    const float kPi = 3.14159265f;
    float diff = target - eul[1];
    while (diff > kPi) diff -= 2.f * kPi;
    while (diff < -kPi) diff += 2.f * kPi;
    if (fabsf(diff) <= 60.f * kPi / 180.f) {
        eul[1] = target;
    } else {
        float k = 1.f - expf(-dt / (0.03f * 30.f));
        eul[1] += diff * k;
    }
    ((SetEuler_t)kSetEuler)(u, eul);
}

// Round 4 (Chris: "slightly faster"): [Feel] SprintSpeed (default 1.12) multiplies the dash loop motion's playback
// speed (layer 0 +0x28; LP2 plays 0xAC at mBaseMotSpd +0xD4C x 1.2 (0x015234C4) for a player). The root motion
// moves you by the frames the layer advances (frame += speed x unit dt), so the legs and the distance speed up
// together (no sliding) and it stays frame-rate independent. Set on every brain step and camera update while ours.
static void SprintMotionSpeed(BYTE* u) {
    if (!g_active || u[kAct] != 0 || u[kAct + 1] != 0x1D) return;
    BYTE* l0 = Layer(u, 0);
    if (*(uint16_t*)(l0 + 4) != 0xAC) return;
    float want = *(float*)(u + 0xD4C) * *(float*)0x015234C4 * g_set.sprintSpeed;
    if (std::isfinite(want) && want > 0.f && want < 4.f) *(float*)(l0 + 0x28) = want;
}

static char __fastcall hkHumanThink(BYTE* self, void* edx, BYTE* think, void* a2, BYTE* u) {
    if (!u || u != g_model || !think || think[kThinkTask] != kTaskDash) {
        if (u && u == g_model && think) g_active = false;  // the dash task ended
        uint64_t mash = HoldMashBrain(think, u);   // Mods1 2026-12-23: no button mashing (holdmash.cpp)
        char r = oHumanThink(self, edx, think, a2, u);
        if (mash) HoldMashBrainEnd(mash);
        return r;
    }
    // Round 2: jump / roll mid-sprint. While the brain runs a task, cThinkPlHm::vfunc_07 (0x0093FA70) skips its
    // on-foot step FUN_00929ef0 (crouch, jump / roll / dash gate FUN_009228d0), and the dash motions 0xAB / 0xAC / 0xAD
    // carry no event windows, so the gate would refuse anyway. When you press jump (think +0xEC) or roll (+0x128)
    // during our sprint, we end the brain task (cThink::vfunc_97 0x009021F0 via +0x184, as LP2's own dash end does),
    // show the gate its 0x40000000 window for this frame (unit +0x370 = layer 0 event bits; the motion system writes
    // them again next frame) and return 0, so the on-foot step runs in this same update with the press still live.
    // The gate checks roll, then jump, before the dash; with the sprint input still held the dash starts again
    // after landing / the roll (back in running, whose motion has the window).
    if (g_active) {
        bool jump = false, roll = false;
        __try {
            void** vt = *(void***)think;
            roll = ((char(__thiscall*)(BYTE*))vt[0x128 / 4])(think) != 0;
            if (!roll) jump = ((char(__thiscall*)(BYTE*))vt[0xEC / 4])(think) != 0;
        } __except (EXCEPTION_EXECUTE_HANDLER) {}
        if (jump || roll) {
            Lp2LockSnap lp2snap296;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
            __try {
                ((void(__thiscall*)(BYTE*))(*(void***)think)[0x184 / 4])(think);  // end the dash task
                *(uint32_t*)(u + 0x370) |= 0x40000000;
            } __except (Lp2LockFault(GetExceptionCode(), lp2snap296, "sprint.cpp:296")) { return oHumanThink(self, edx, think, a2, u); }
            g_active = false;
            if (g_set.diagnostics) Log("feel: sprint: %s pressed mid-sprint: dash task ended for the on-foot step", roll ? "roll" : "jump");
            return 0;
        }
    }
    BYTE* pl = nullptr;
    uint32_t addLo = 0, addHi = 0, delLo = 0, delHi = 0, tLo = 0, tHi = 0;
    bool want = g_want, stop = g_active && !want;
    __try {
        pl = ThinkPlayer(think);
        if (PlUnit(pl) != u) pl = nullptr;
        uint32_t* on = pl ? (uint32_t*)(pl + kPlOnLo) : nullptr;
        uint32_t* ton = (uint32_t*)(think + kThinkOn);
        if (want) {
            g_active = true;
            if (on) { addLo = kHeldLo & ~on[0]; addHi = kHeldHi & ~on[1]; on[0] |= addLo; on[1] |= addHi; }
            // Round 4 (Chris: "still jittery, barely turns with the mouse"): the dash task turns the CAMERA behind
            // the character (FUN_008F6390 -> the quick-turn start 0x008F0F30: camera mode 2 for 0.167 s, mouse
            // ignored) whenever mOn low 0x20 is held, which on the keyboard is LP2's crouch key = Left Shift = our
            // sprint key: a quick turn every 0.19 s for as long as you sprint (his LPC.log). Hidden for the call.
            if (on && (on[0] & 0x20) && !(g_set.devKeys & 32)) { delLo |= 0x20; on[0] &= ~0x20u; }  // dev.keys +32 = old behaviour (A/B)
            tLo = kHeldLo & ~ton[0]; tHi = kHeldHi & ~ton[1]; ton[0] |= tLo; ton[1] |= tHi;
        } else if (stop) {  // ours, and now blocked (aim, fire, reload, released): take the held bits away
            if (on) { delLo = kHeldLo & on[0]; delHi = kHeldHi & on[1]; on[0] &= ~delLo; on[1] &= ~delHi; }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) { pl = nullptr; }
    char r = oHumanThink(self, edx, think, a2, u);
    __try {
        uint32_t* on = pl ? (uint32_t*)(pl + kPlOnLo) : nullptr;
        uint32_t* ton = (uint32_t*)(think + kThinkOn);
        if (on) { on[0] &= ~addLo; on[1] &= ~addHi; on[0] |= delLo; on[1] |= delHi; }
        ton[0] &= ~tLo; ton[1] &= ~tHi;
        if (want && InDash(u)) Steer(u, think, pl);  // start (0x1C) and loop (0x1D)
        if (want) SprintMotionSpeed(u);
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    if (stop) g_active = false;
    return r;
}

// dev door dev.sprint 2 / 3: push your left stick forward for tests in a game copy that isn't in front (in the
// background the game reads neither the keyboard nor an unplugged controller). FUN_0091f810 (__thiscall on the
// cPlayer, (vec4* out), RET 4) is how the player brain (cThinkPlayer::vfunc_07) reads the left stick: cPlayer +0x410
// = stick vector in camera space, then turned by the camera yaw; right after, it checks +0x430 = stick magnitude
// (>= 12000 = moving). We write both for your cPlayer just before they're read. (cThinkPlayer::vfunc_07 itself is
// hooked by reloadcancel.cpp.)
using StickVec_t = void(__fastcall*)(BYTE* pl, void* edx, float* out);
static StickVec_t oStickVec;
static float g_fakeStick[3] = {0.f, 0.f, -1.f};  // camera space: -z = forward (+z ran toward the camera)
static void __fastcall hkStickVec(BYTE* pl, void* edx, float* out) {
    uint8_t f = g_set.sprintForce;
    if ((f == 2 || f == 3) && pl && g_model) {
        __try {
            if (PlUnit(pl) == g_model) {
                float* v = (float*)(pl + kPlStickVec);
                v[0] = g_fakeStick[0]; v[1] = g_fakeStick[1]; v[2] = g_fakeStick[2]; v[3] = 0.f;
                *(uint32_t*)(pl + kPlStick) = 32767;
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {}
    }
    oStickVec(pl, edx, out);
}

// ---- crouch toggle and roll on the crouch key (round 2)
// LP2's keyboard map (sPlanetPad +0xF50, VK codes; notes\engine\input.md): crouch = HOLD Left Shift (mOn low 0x20),
// roll = C (pressed, mTrg high 0x8000000, PC only), dash = V (mOn high 0x10000000), jump = Space (low 2).
// LP2's crouch step FUN_009203d0 (__thiscall(ctx; think, unit), RET 8) runs in the on-foot step right before the
// jump / roll gate: inside the base motion's 0x80000000 window, with the held bit (or think +0x113 for AI) it sets
// mStatus 0x200 (crouched; requests (0, 0) when it changes), without it it clears 0x200.
// Ours, for your character while the last input was the keyboard / mouse: for that one call the held bit is our
// crouch state (CrouchToggle=1: on / off by press; 0: the crouch key held), so Left Shift is free for the sprint.
// A crouch-key press while moving is a roll: we raise LP2's PC roll bit (cPlayer +0x3C4 & 0x8000000, read by
// cThinkPlayer::vfunc_74 0x0093AB60 when the keyboard was the last input) for the gate that runs right after.
constexpr uintptr_t kCrouchStep = 0x009203D0;
constexpr int kPlTrgHi = 0x3C4;
constexpr uint32_t kCrouchHeld = 0x20, kRollTrg = 0x8000000;
static volatile bool g_crouchOn;      // toggle state (or the key held, CrouchToggle=0)
static volatile bool g_rollReq;       // a crouch-key press while moving: roll in the next on-foot step
static double g_rollReqT;             // Roll 2026-11-28: when it was pressed; kept up to kRollReqKeep until a roll starts
constexpr double kRollReqKeep = 0.25; // s: LP2's gate rolls only inside the base motion's 0x40000000 window
static volatile bool g_crouchKeyUsed; // our crouch key is configured and the keyboard is the input
using CrouchStep_t = void(__fastcall*)(void* ctx, void* edx, BYTE* think, BYTE* unit);
static CrouchStep_t oCrouchStep;
static void __fastcall hkCrouchStep(void* ctx, void* edx, BYTE* think, BYTE* u) {
    if (!u || u != g_model || !think || !g_crouchKeyUsed) return oCrouchStep(ctx, edx, think, u);
    BYTE* pl = nullptr;
    uint32_t oldLo = 0;
    __try {
        pl = ThinkPlayer(think);
        if (PlUnit(pl) != u) pl = nullptr;
        if (pl) {
            uint32_t* lo = (uint32_t*)(pl + kPlOnLo);
            oldLo = *lo;
            *lo = g_crouchOn ? (oldLo | kCrouchHeld) : (oldLo & ~kCrouchHeld);  // Left Shift no longer crouches
            if (g_rollReq) {
                // Roll 2026-11-28: the press is kept (raised again every on-foot step) until the roll starts or for
                // 0.25 s: a press that landed in a motion without the gate's window (standing up, the first frames
                // after a landing / teleport, crouch-walk start) was lost before (train 20261128-151222, LP2 1-1)
                bool rollNow = u[kAct] == 0 && (u[kAct + 1] == 0x0D || u[kAct + 1] == 0x51);
                double age = Now() - g_rollReqT;
                if (rollNow || age > kRollReqKeep) {
                    if (g_set.diagnostics) Log("feel: crouch-key roll %s after %.3f s", rollNow ? "started" : "not possible (dropped)", age);
                    g_rollReq = false;
                } else {
                    *(uint32_t*)(pl + kPlTrgHi) |= kRollTrg;  // the gate (next) sees LP2's own roll press
                }
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) { pl = nullptr; }
    oCrouchStep(ctx, edx, think, u);
    __try {
        if (pl) {  // the held bit back as the pad record had it (other readers see LP2's own input)
            uint32_t* lo = (uint32_t*)(pl + kPlOnLo);
            *lo = (*lo & ~kCrouchHeld) | (oldLo & kCrouchHeld);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

// dev door dev.keys: keys "held" as LP2's own key map sees them, through the sPlanetPad key test 0x008610D0
// (__thiscall(VK u16), RET 4; reads +0x82C[VK]). That reproduces a keyboard player (W, Left Shift... through LP2's
// bindings, so the bits LP2 derives from them too) in a copy that isn't in front.
using KeyHeld_t = char(__fastcall*)(BYTE* pad, void* edx, uint32_t vk);
static KeyHeld_t oKeyHeld;
static char __fastcall hkKeyHeld(BYTE* pad, void* edx, uint32_t vk) {
    uint8_t k = g_set.devKeys;
    if (k) {
        uint16_t v = (uint16_t)vk;
        if (((k & 1) && v == 'W') || ((k & 2) && v == VK_LSHIFT) || ((k & 4) && v == 'A') || ((k & 8) && v == 'D') ||
            ((k & 16) && v == 'C') || ((k & 64) && v == 'S') ||  // Stride2: 64 = S
            ((k & 128) && v == 'Q'))  // Post 2026-11-05: 128 = Q (data post activation tests)
            return 1;
    }
    if ((g_set.devKeys2 & 1) && (uint16_t)vk == 'Z') return 1;  // Optic 2026-11-08: dev.keys2 1 = Z (zoom in / aim)
    // Pace 2026-11-25: 2 = Space (jump, also in a VS), 4 = V (LP2's dash key), for the VS speed tests
    if ((g_set.devKeys2 & 2) && (uint16_t)vk == VK_SPACE) return 1;
    if ((g_set.devKeys2 & 4) && (uint16_t)vk == 'V') return 1;
    if ((g_set.devKeys2 & 8) && (uint16_t)vk == VK_LBUTTON) return 1;    // Mods1 2026-12-23: a Vital Suit's guns
    if ((g_set.devKeys2 & 16) && (uint16_t)vk == VK_RBUTTON) return 1;
    if ((g_set.devKeys2 & 32) && (uint16_t)vk == 'X') return 1;           // repair a Vital Suit from outside
    if ((g_set.devKeys2 & 64) && (uint16_t)vk == 'U') return 1;           // from inside (uVs04, uVs05 ...)
    return oKeyHeld(pad, edx, vk);
}

// ---- Stride2 2026-11-03, [Feel] CameraFree=1 (Chris: "the camera also needs to not force you into a direction").
// What forced it: LP2's dash task (cThinkHuman::vfunc_05, task 0x21, at 0x00924811) calls FUN_008F6390 ("put the
// camera behind the character": __thiscall(uCtrlCamera; float time, char flip), RET 8 -> the quick-turn start
// 0x008F0F30, camera mode 2, mouse ignored for 0.167 s) on EVERY brain update while cPlayer mOn low 0x20 is held:
// LP2's crouch key on the keyboard (Left Shift) and, on pad layouts 3 / 6 / 7, the dash button itself. Round 4 hid the
// bit for our sprint's own call; this stops the call itself for your camera from that site (our sprint and LP2's own
// V / pad dash alike). The other callers stay: getting into / out of a Vital Suit (0x008DA40E, 0x008FBE23), where the
// camera has to frame the new body once. Normal running, jumping, rolling, the grapple and the sprint never turn the
// camera otherwise (measured: notes\sprint.md round 5).
constexpr uintptr_t kCamBehind = 0x008F6390, kCamBehindDashSite = 0x00924816;
using CamBehind_t = void(__fastcall*)(BYTE* cam, void* edx, float time, char flip);
static CamBehind_t oCamBehind;
static void __fastcall hkCamBehind(BYTE* cam, void* edx, float time, char flip) {
    if (g_set.cameraFree && (uintptr_t)_ReturnAddress() == kCamBehindDashSite) {
        g_set.camTurnsBlocked++;
        if (g_set.diagnostics) {
            static double logT;
            if (Now() - logT > 1.0) {
                logT = Now();
                Log("feel: CameraFree: LP2's dash camera turn not done (%u so far)", g_set.camTurnsBlocked);
            }
        }
        return;
    }
    oCamBehind(cam, edx, time, flip);
}

void SprintInstall() {
    g_on = true;
    HookCode((void*)kCamBehind, (void*)hkCamBehind, (void**)&oCamBehind, "uCtrlCamera camera behind 0x008F6390 (CameraFree)");
    GrappleInstall();  // Stride2 2026-11-03: grapple.cpp
    HookCode((void*)0x008610D0, (void*)hkKeyHeld, (void**)&oKeyHeld, "sPlanetPad key test 0x008610D0 (dev.keys)");
    HookCode((void*)kCrouchStep, (void*)hkCrouchStep, (void**)&oCrouchStep, "crouch step 0x009203D0 (crouch toggle)");
    Log("feel: Sprint=%s SprintKey=%#x SprintPad=%d SprintOmni=%d CameraFree=%d (sprint.cpp: LP2's dash, unlimited, on the sprint input)",
        g_set.sprint ? "On" : "Off", g_set.sprintKey, g_set.sprintPad, g_set.sprintOmni, g_set.cameraFree);
    HookCode((void*)kDashPressed, (void*)hkDashPressed, (void**)&oDashPressed, "cThinkPlayer::vfunc_60 dash pressed 0x00938E20");
    HookCode((void*)kHumanThink, (void*)hkHumanThink, (void**)&oHumanThink, "cThinkHuman::vfunc_05 0x00924460 (dash task)");
    HookCode((void*)kCamMotion, (void*)hkCamMotion, (void**)&oCamMotion, "uCtrlCamera play camera motion 0x008F7D40 (no dash camera)");
    // test input (acts only while the dev door's dev.sprint is 2 or 3)
    HookCode((void*)kStickVec, (void*)hkStickVec, (void**)&oStickVec, "player stick vector 0x0091F810 (dev.sprint)");
}

// ---------------------------------------------------------------- per frame (camera update, main thread)
static FILETIME g_iniTime;
static double g_iniCheckT;
static void RulesLive() {  // [Rules] Sprint / [Controls] keys, re-read when LPC.ini changes (the Modifiers screen)
    double t = Now();
    if (t - g_iniCheckT < 1.0) return;
    g_iniCheckT = t;
    WIN32_FILE_ATTRIBUTE_DATA a;
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    if (!GetFileAttributesExW(ini.c_str(), GetFileExInfoStandard, &a)) return;
    if (!CompareFileTime(&a.ftLastWriteTime, &g_iniTime)) return;
    bool first = !g_iniTime.dwLowDateTime && !g_iniTime.dwHighDateTime;
    g_iniTime = a.ftLastWriteTime;
    if (first) return;  // LoadSettings read it at start
    wchar_t w[64];
    GetPrivateProfileStringW(L"Rules", L"Sprint", L"On", w, 64, ini.c_str());
    bool on = !(_wcsicmp(w, L"Off") == 0 || wcscmp(w, L"0") == 0);
    GetPrivateProfileStringW(L"Controls", L"SprintKey", L"LShift", w, 64, ini.c_str());
    char a8[64];
    WideCharToMultiByte(CP_UTF8, 0, w, -1, a8, sizeof(a8), nullptr, nullptr);
    int vk = ParseKeyName(a8, 0xA0);
    bool pad = GetPrivateProfileIntW(L"Controls", L"SprintPad", 1, ini.c_str()) != 0;
    if (on != g_set.sprint || vk != g_set.sprintKey || pad != g_set.sprintPad)
        Log("feel: sprint settings now Sprint=%s SprintKey=%#x SprintPad=%d", on ? "On" : "Off", vk, pad);
    g_set.sprint = on; g_set.sprintKey = vk; g_set.sprintPad = pad;
    GetPrivateProfileStringW(L"Controls", L"CrouchKey", L"C", w, 64, ini.c_str());  // round 2
    WideCharToMultiByte(CP_UTF8, 0, w, -1, a8, sizeof(a8), nullptr, nullptr);
    g_set.crouchKey = ParseKeyName(a8, 'C');
    g_set.crouchToggle = GetPrivateProfileIntW(L"Controls", L"CrouchToggle", 1, ini.c_str()) != 0;
    {  // Roll 2026-11-28: [Controls] CrouchRollDelay, [Feel] SwapAfterRoll, live
        GetPrivateProfileStringW(L"Controls", L"CrouchRollDelay", L"0.18", w, 64, ini.c_str());
        float d = (float)_wtof(w);
        g_set.crouchRollDelay = (d >= 0.f && d <= 2.f) ? d : 0.18f;
        GetPrivateProfileStringW(L"Feel", L"SwapAfterRoll", L"1", w, 64, ini.c_str());
        g_set.swapAfterRoll = _wtof(w) != 0.0;
    }
    {  // Stride2 2026-11-05: the MOVEMENT modifiers (rules.h), live
        Settings o = g_set;
        ReadMovementRules(g_set, ini.c_str());
        Log("feel: movement rules: SprintOmni=%d SprintSwap=%d SprintTeng=%g LP2Dash=%d GrappleRange=%g GrappleInAir=%d "
            "GrappleChain=%d GrappleAfterFlip=%d DoubleRoll=%d ReloadCancel=%d ReloadThroughJump=%d SwapWhileMoving=%d "
            "GrappleShoot=%d%s", g_set.sprintOmni, g_set.sprintSwap, g_set.sprintTeng, g_set.lp2Dash, g_set.grappleRange,
            g_set.grappleInAir, g_set.grappleChain, g_set.grappleAfterFlip, g_set.doubleRoll, g_set.reloadCancel,
            g_set.reloadThroughJump, g_set.swapWhileMoving, g_set.grappleShoot,
            memcmp(&o, &g_set, sizeof(o)) ? "" : " (unchanged)");
    }
}

// diagnostics: speed per contiguous action, so a run and a sprint can be compared in LPC.log
static uint16_t g_segAct = 0xFFFF;
static double g_segT0, g_segLastT;
static float g_segDist, g_lastPos[3];
static uint16_t g_segMot;
static bool g_wantLogged;
static double g_wantLogT;

static void Segment(BYTE* m, double t) {
    float* p = (float*)(m + 0x30);
    uint16_t act = (uint16_t)(m[kAct] << 8 | m[kAct + 1]);
    if (act != g_segAct) {
        double dur = g_segLastT - g_segT0;
        if (g_segAct != 0xFFFF && dur > 0.25 && g_segDist > 50.f)
            Log("feel: sprint diag: act mode %u step %#x: %.2f s, %.1f m, %.2f m/s, base motion %#x", g_segAct >> 8,
                g_segAct & 0xFF, dur, g_segDist / 100.f, g_segDist / 100.f / dur, g_segMot);
        if (act == 0x001C)
            Log("feel: sprint: dash start (%s), DashMotLoopCnt %.1f, timer %.1f, pressed-by-us %ld",
                g_active ? "ours" : "LP2's", *(float*)kDashLoopCnt, *(float*)(m + kDashTimer), g_pressForced);
        g_segAct = act; g_segT0 = t; g_segDist = 0.f;
    } else if (t > g_segLastT) {
        float dx = p[0] - g_lastPos[0], dz = p[2] - g_lastPos[2];
        float d = sqrtf(dx * dx + dz * dz);
        if (d < 100.f) g_segDist += d;  // skip teleports
    }
    g_segMot = *(uint16_t*)(Layer(m, 0) + 4);
    g_lastPos[0] = p[0]; g_lastPos[1] = p[1]; g_lastPos[2] = p[2];
    g_segLastT = t;
}

// ---- LP2's dash camera, found (round 2): it is a camera MOTION. uCtrlPlayer::vfunc_16 -> FUN_008FBAF0 (the
// player's camera reactions) starts it when your character enters the dash start (0, 0x1C): FUN_008F7D40 (play a
// camera motion on uCtrlCamera's own rig model at +0xDD0: __thiscall(motion, blend, ?, speed, attr), RET 0x14)
// with motion 2 (10 / 11 for some camera parameter sets), then sets +0x18F0/+0x18F4 (FUN_008DEA00) and +0x1954
// = 1 (FUN_008DEA20). While the rig plays a motion, FUN_008F5F90 writes the rig's joints into ViewControl every
// frame (FUN_008E1750, no blend): distance 645 -> 498 cm, FOV +30 %, then a blend back at the dash stop.
// For our sprint we don't start that camera motion (that call site only: return address 0x008FBD6E) and put the
// three flags back as they were, so the camera never leaves the running view.
constexpr uintptr_t kDashCamSite = 0x008FBD6E;
static volatile bool g_camRestore;
static uint8_t g_cam18F0, g_cam1954;
static uint32_t g_cam18F4;
static BYTE* g_camObj;
static long g_camSkips;
static void __fastcall hkCamMotion(BYTE* cam, void* edx, int motion, float blend, int a3, float speed, int attr) {
    if ((uintptr_t)_ReturnAddress() == kDashCamSite && cam && g_model && g_set.sprint && (g_active || g_want)) {
        __try {
            if (*(BYTE**)(cam + kCamModel) == g_model) {
                g_cam18F0 = cam[0x18F0]; g_cam18F4 = *(uint32_t*)(cam + 0x18F4); g_cam1954 = cam[0x1954];
                g_camObj = cam;
                g_camRestore = true;
                InterlockedIncrement(&g_camSkips);
                return;  // no dash camera motion
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {}
    }
    oCamMotion(cam, edx, motion, blend, a3, speed, attr);
}
static void CamRestore(BYTE* cam) {  // camera update, main thread: the flags the call site set after the skipped motion
    if (!g_camRestore || cam != g_camObj) return;
    g_camRestore = false;
    cam[0x18F0] = g_cam18F0; *(uint32_t*)(cam + 0x18F4) = g_cam18F4; cam[0x1954] = g_cam1954;
    if (g_set.diagnostics) Log("feel: sprint: LP2's dash camera motion not started (%ld so far)", g_camSkips);
}

// dev.sprintTrace 2: hardware write watchpoint (DR0) on an address on the main thread for 4 s; logs each distinct
// writer (EIP) once. Used to find who writes the camera's ViewControl mParamNext during LP2's dash.
static volatile uintptr_t g_wpAddr;
static volatile LONG g_wpN;
static uintptr_t g_wpSeen[32];
static DWORD g_mainTid;
static LONG CALLBACK WpHandler(EXCEPTION_POINTERS* e) {
    if (e->ExceptionRecord->ExceptionCode != EXCEPTION_SINGLE_STEP || !g_wpAddr) return EXCEPTION_CONTINUE_SEARCH;
    if (!(e->ContextRecord->Dr6 & 1)) return EXCEPTION_CONTINUE_SEARCH;
    uintptr_t ip = e->ContextRecord->Eip;
    LONG n = g_wpN;
    bool seen = false;
    for (LONG i = 0; i < n && i < 32; i++) if (g_wpSeen[i] == ip) seen = true;
    if (!seen && n < 32) {
        g_wpSeen[n] = ip; g_wpN = n + 1;
        DWORD off = 0;
        const char* sym = SymbolNear((DWORD)ip, &off);
        Log("feel: watchpoint %#x written by %#x %s+%#lx (value now %.2f)", (unsigned)g_wpAddr, (unsigned)ip,
            sym ? sym : "?", off, *(float*)g_wpAddr);
    }
    e->ContextRecord->Dr6 = 0;
    return EXCEPTION_CONTINUE_EXECUTION;
}
static DWORD WINAPI WpThread(void* p) {
    uintptr_t addr = (uintptr_t)p;
    HANDLE h = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_SET_CONTEXT, FALSE, g_mainTid);
    if (!h) return 0;
    for (int on = 1; on >= 0; on--) {
        // Starthang 2026-12-24: the hook / suspend lock (hooks.cpp), never an open wait
        if (!LpcSuspendTryFor(2000)) { Log("feel: watchpoint %s skipped: the hook / suspend lock stayed busy", on ? "on" : "off"); if (on) continue; break; }
        SuspendThread(h);
        CONTEXT c = {};
        c.ContextFlags = CONTEXT_DEBUG_REGISTERS;
        GetThreadContext(h, &c);
        if (on) { c.Dr0 = addr; c.Dr7 = (c.Dr7 & ~0xF0003u) | 1u | (1u << 16) | (3u << 18); }  // DR0 write, 4 bytes
        else { c.Dr0 = 0; c.Dr7 &= ~0xF0003u; }
        SetThreadContext(h, &c);
        ResumeThread(h);
        LpcSuspendDone();
        if (on) Sleep(4000);
    }
    CloseHandle(h);
    Log("feel: watchpoint off (%ld writers)", g_wpN);
    g_wpAddr = 0;
    return 0;
}
static void ArmWatch(uintptr_t addr) {
    static PVOID veh;
    if (!veh) veh = AddVectoredExceptionHandler(1, WpHandler);
    g_mainTid = GetCurrentThreadId();
    g_wpN = 0;
    g_wpAddr = addr;
    Log("feel: watchpoint on %#x (main thread %lu) for 4 s", (unsigned)addr, g_mainTid);
    CloseHandle(CreateThread(nullptr, 0, WpThread, (void*)addr, 0, nullptr));
}

// dev door dev.sprintTrace: one row per camera update (the values the last frame rendered) while it is 1, written to
// game\<copy>\sprint_camera.csv when it goes back to 0. For checking that a sprint never moves the camera.
struct CamRow { double t; uint16_t act; uint16_t mot; float dist, fov, eyeY, now0, next0, zoom, viewTimer; uint32_t mode, rno, param, cache; bool held;
                float camYaw, charYaw, padDir, steerTarget; long steerN; };
static float YawDeg(float x, float z) { return atan2f(x, z) * 57.2957795f; }
static CamRow g_trace[4000];
static int g_traceN;
static bool g_traceWas;
static void Trace(BYTE* cam, BYTE* m, double t) {
    if (g_set.sprintTrace >= 2) {  // 2 / 3: watch ViewControl mParamNext.CheckDist / ZoomControl mZoomNow
        uintptr_t a = (uintptr_t)cam + (g_set.sprintTrace == 2 ? 0xAF8 : 0xDBC);
        g_set.sprintTrace = 0;
        if (!g_wpAddr) ArmWatch(a);
        return;
    }
    if (g_set.sprintTrace) {
        g_traceWas = true;
        if (g_traceN >= 4000) return;
        BYTE* c = *(BYTE**)(cam + 0x50);
        CamRow& r = g_trace[g_traceN++];
        r.t = t; r.act = (uint16_t)(m[kAct] << 8 | m[kAct + 1]); r.mot = *(uint16_t*)(Layer(m, 0) + 4);
        float* pos = (float*)(c + 0x40);
        float* tgt = (float*)(c + 0x60);
        r.dist = sqrtf((pos[0] - tgt[0]) * (pos[0] - tgt[0]) + (pos[1] - tgt[1]) * (pos[1] - tgt[1]) + (pos[2] - tgt[2]) * (pos[2] - tgt[2]));
        r.fov = *(float*)(c + 0x30); r.eyeY = pos[1] - ((float*)(m + 0x30))[1];
        r.now0 = *(float*)(cam + 0xAC0); r.next0 = *(float*)(cam + 0xAF8); r.zoom = *(float*)(cam + 0xDBC);
        r.viewTimer = *(float*)(cam + 0xA70); r.mode = *(uint32_t*)(cam + 0x234); r.rno = *(uint32_t*)(cam + 0xA64);
        r.param = *(uint32_t*)(m + 0x1788); r.cache = *(uint32_t*)(cam + 0x19C0); r.held = g_camSkips > 0;
        r.camYaw = YawDeg(tgt[0] - pos[0], tgt[2] - pos[2]);
        float eul[4] = {};
        float* e = ((GetEuler_t)(*(void***)m)[0xA0 / 4])(m, eul);
        r.charYaw = (e ? e[1] : 0.f) * 57.2957795f;
        BYTE* th = g_steerThink;
        r.padDir = th ? *(float*)(th + kThinkPadDir) * 57.2957795f : 0.f;
        r.steerTarget = g_steerTarget * 57.2957795f;
        r.steerN = g_steerN;
        return;
    }
    if (!g_traceWas) return;
    g_traceWas = false;
    std::wstring path = g_gameDir + L"\\sprint_camera.csv";
    FILE* f = _wfopen(path.c_str(), L"w");
    if (f) {
        fprintf(f, "t,act,motion,dist,fov,eyeAboveFeet,paramNowCheckDist,paramNextCheckDist,zoomNow,viewTimer,camMode,viewRno,modelCamParam,camParamCache,held,camYaw,charYaw,padDir,steerTarget,steerN\n");
        for (int i = 0; i < g_traceN; i++) {
            CamRow& r = g_trace[i];
            fprintf(f, "%.4f,%04X,%#x,%.2f,%.3f,%.2f,%.2f,%.2f,%.4f,%.3f,%u,%u,%08X,%08X,%d,%.2f,%.2f,%.2f,%.2f,%ld\n", r.t - g_trace[0].t, r.act,
                    r.mot, r.dist, r.fov, r.eyeY, r.now0, r.next0, r.zoom, r.viewTimer, r.mode, r.rno, r.param, r.cache, r.held,
                    r.camYaw, r.charYaw, r.padDir, r.steerTarget, r.steerN);
        }
        fclose(f);
    }
    Log("feel: sprint camera trace: %d frames -> sprint_camera.csv", g_traceN);
    g_traceN = 0;
}

// crouch key (main thread): press edge -> toggle, or a roll when moving; CrouchToggle=0 -> held = crouched
// Roll 2026-11-28 (Chris: "crouched, W and C right away rolls you instantly; it should be a time frame where it allows
// you to roll or just get out of crouch"): from crouch the crouch key rolls only when the move keys have already been
// held for [Controls] CrouchRollDelay (0.18 s) of real time (QPC, so the same at any frame rate); a quicker W + C just
// stands you up. Standing, a press while moving still rolls at once. LP2's own controls (CrouchKey=0: hold Left
// Shift, C = roll, jump while crouched = roll) and LP1's (hold L-Ctrl, jump while crouched = roll) never come here.
static bool g_crouchKeyPrev;
static double g_moveSince;  // when the move keys went down (0 = not held)
static void CrouchInput(BYTE* m) {
    bool pcInput = LastInputWasPc();
    g_crouchKeyUsed = g_set.crouchKey != 0 && pcInput && m[0x1F] == 0x01;
    if (!g_crouchKeyUsed) { g_crouchOn = false; g_crouchKeyPrev = false; g_moveSince = 0; return; }
    bool real = Focused();
    g_keysDevOnly = !real && (g_set.devKeys & 0x5F) != 0;  // Roll: dev.keys = a keyboard in front (as in Wanted)
    bool focus = real || g_keysDevOnly;
    bool down = (focus && Key(g_set.crouchKey)) || g_set.crouchForce != 0;
    bool moving = (focus && (Key('W') || Key('A') || Key('S') || Key('D'))) || g_set.sprintForce >= 2;
    g_keysDevOnly = false;
    double now = Now();
    if (!moving) g_moveSince = 0;
    else if (!g_moveSince) g_moveSince = now;
    if (g_set.crouchForce) g_set.crouchForce = 0;  // dev door: one press
    bool edge = down && !g_crouchKeyPrev;
    g_crouchKeyPrev = down && focus;  // a door press releases on its own next frame
    float held = moving ? (float)(now - g_moveSince) : 0.f;
    if (edge) g_set.crouchMoveHeld = held;
    if (!g_set.crouchToggle) {  // hold to crouch; a press while moving rolls instead (only from standing: held = crouched)
        if (edge && moving) { g_rollReq = true; g_rollReqT = Now(); g_set.crouchRolls++; }
        g_crouchOn = down && !(edge && moving);
        return;
    }
    if (edge) {
        bool fromCrouch = g_crouchOn;
        if (moving && m[kAct] == 0 && (!fromCrouch || held >= g_set.crouchRollDelay)) {
            g_rollReq = true;  // the roll; the crouch state stays as it was (LP2 rolls from crouch too)
            g_rollReqT = Now();
            g_set.crouchRolls++;
            if (g_set.diagnostics && fromCrouch) Log("feel: crouch key from crouch after moving %.2f s: roll", held);
        } else {
            g_crouchOn = !g_crouchOn;
            if (fromCrouch && moving) g_set.crouchStands++;
            if (g_set.diagnostics && fromCrouch && moving)
                Log("feel: crouch off (toggle): moved only %.2f s < CrouchRollDelay %.2f s, so no roll", held, g_set.crouchRollDelay);
            else if (g_set.diagnostics)
                Log("feel: crouch %s (toggle)", g_crouchOn ? "on" : "off");
        }
    }
    if (InDash(m) && g_active && g_crouchOn) {  // sprinting stands you up
        g_crouchOn = false;
        if (g_set.diagnostics) Log("feel: crouch off (sprint)");
    }
}

}  // namespace feel

void SprintFrame(void* ctrlCamera) {
    using namespace feel;
    if (!g_on || !ctrlCamera) return;
    __try {
        RulesLive();
        BYTE* cam = (BYTE*)ctrlCamera;
        BYTE* m = *(BYTE**)(cam + kCamModel);
        if (m != g_model) { g_model = m; g_active = false; g_segAct = 0xFFFF; g_crouchOn = false; g_rollReq = false; }
        if (!m) { g_want = false; GrappleFrame(nullptr); return; }
        bool want = Wanted(m, cam);
        g_want = want;
        double t = Now();
        if (g_set.diagnostics) {
            if (want != g_wantLogged && t - g_wantLogT > 0.2) {
                g_wantLogged = want; g_wantLogT = t;
                Log("feel: sprint input %s (act %02X%02X)%s%s", want ? "on" : "off", m[kAct], m[kAct + 1],
                    want ? "" : ": ", want ? "" : g_why);
            }
            Segment(m, t);
        }
        if (want && InDash(m) && *(float*)(m + kDashTimer) < kTimerKeep) *(float*)(m + kDashTimer) = kTimerKeep;
        {  // Stride2 2026-11-05: [Rules] SprintTeng, T-ENG per second of real time while our sprint runs (start + loop)
            static double lastT;
            double dts = lastT ? t - lastT : 0.0;
            lastT = t;
            if (g_active && InDash(m) && g_set.sprintTeng > 0.f && dts > 0.0 && dts < 0.25) {
                float* en = (float*)(m + 0x18E4);
                float cost = g_set.sprintTeng * (float)dts;
                float before = *en, after = before - cost;
                if (after < 0.f) after = 0.f;
                *en = after;
                g_set.sprintTengUsed += before - after;
            }
        }
        if (want) SprintMotionSpeed(m);
        {  // dev.turn: fake mouse yaw (deg/s) for tests in a copy that isn't in front; read by feel\mouse.cpp this frame
            static double lastT;
            static float carry;
            float dts = lastT ? (float)(t - lastT) : 0.f;
            lastT = t;
            (void)carry;
            // VsMove 2026-11-26: in a VS the mouse turns at [Mouse] VSSensitivity (mouse.cpp), so dev.turn uses it too
            float sens = (m && m[0x1F] == 0x02 && g_set.sensVS > 0.f) ? g_set.sensVS : g_set.sensFoot;
            if (g_set.devTurn != 0.f && dts > 0.f && dts < 0.25f && sens > 0.f) {
                g_set.turnLost += g_set.devMouseDx;  // VsMove2 2026-11-26: not used by a camera update since the last frame
                g_set.devMouseDx = g_set.devTurn * dts / sens;  // counts, consumed by MouseCounts (feel.cpp)
                g_set.turnCounts += g_set.devMouseDx;
            }
            if (g_set.devTurnY != 0.f && dts > 0.f && dts < 0.25f && g_set.sensFoot > 0.f)  // Stride2: dev.turnY (pitch)
                g_set.devMouseDy = g_set.devTurnY * dts / g_set.sensFoot;
        }
        Trace(cam, m, t);  // what the game made of the last frame
        CamRestore(cam);
        CrouchInput(m);
        GrappleFrame(m);  // Stride2 2026-11-03
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}
