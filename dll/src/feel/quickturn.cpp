// Quick turn (<ACT_TURN_L> / <ACT_TURN_R>, 90 degrees; also a 180-degree variant on some pad layouts).
//
// Path: uCtrlPlayer 0x008FE790 -> 0x008FD230 asks cThinkPlayer vfunc_177 (right, -pi/2) / vfunc_176 (left, +pi/2)
// / vfunc_175 (pi) whether the turn was pressed (cPlayer::PlPad mTrg bits 0x10000 / 0x20000 from the key config on
// keyboard/mouse; pad layouts use their own buttons or a stick flick). If so it calls 0x008F0F30(time = 5.0,
// angle, snap): that picks the final angle (snapping to an enemy within a cone around the new direction) and puts
// the camera in mode 2 with mRot.Rad = angle / time. Mode 2 (0x008F1990) turns by mRot.Rad x the camera's
// cUnit::mDeltaTime each frame until mRot.Time runs out.
//
// The step already uses the camera unit's delta time (sMain::mDeltaTime x move-line speed, real time from QPC),
// so the turn takes the same real time at any frame rate: 5 game frames (5 / sMain::mFps seconds). What it is is
// fast. This file: unbinds it on mouse/keyboard by default (QuickTurnMouseKeyboard=0), keeps it on a controller
// (QuickTurnController=1), lets the duration be set in real seconds (QuickTurnTime), and logs every turn's real
// duration so the frame-rate question is answered by measurement.
#include "feel.h"
#include <cmath>

namespace feel {

using Check_t = bool(__fastcall*)(void*, void*, int);
using Start_t = void(__fastcall*)(uint8_t*, void*, float, float, char);
using Step_t = void(__fastcall*)(uint8_t*, void*);
static Check_t oCheck;
static Start_t oStart;
static Step_t oStep;

static double g_turnStart;     // real time of the first step of the running turn
static int g_turnFrames;
static float g_turnAngleDeg, g_turnGameTime;
static int g_logged;

static bool __fastcall hkCheck(void* ctrlPlayer, void* edx, int arg) {
    bool pc = LastInputWasPc();
    if (pc ? !g_set.quickTurnMK : !g_set.quickTurnPad) return false;  // unbound for this input: no turn
    return oCheck(ctrlPlayer, edx, arg);
}

static void __fastcall hkStart(uint8_t* cam, void* edx, float time, float angle, char snap) {
    uint32_t modeBefore = *(uint32_t*)(cam + kCamMode);
    if (g_set.quickTurnTime > 0.f && MainFps() > 1.f) time = g_set.quickTurnTime * MainFps();  // seconds -> game frames
    oStart(cam, edx, time, angle, snap);
    if (modeBefore - 1u < 2u && *(uint32_t*)(cam + kCamMode) == 2) {  // a turn started (only from modes 1 / 2)
        g_turnStart = 0.0;
        g_turnFrames = 0;
        g_turnGameTime = *(float*)(cam + kRotTime);
        g_turnAngleDeg = *(float*)(cam + kRotRate) * g_turnGameTime * 57.29578f;
    }
}

static void __fastcall hkStep(uint8_t* cam, void* edx) {
    if (!g_turnStart) g_turnStart = Now();
    g_turnFrames++;
    oStep(cam, edx);
    if (*(uint32_t*)(cam + kCamMode) != 2 && g_turnFrames > 0) {  // finished this frame
        double secs = Now() - g_turnStart;
        if (g_set.diagnostics && g_logged < 40) {
            g_logged++;
            Log("feel: quick turn %.1f deg in %d frames, %.3f s real (game time %.2f frames at mFps %.2f = %.3f s; "
                "%s input)",
                g_turnAngleDeg, g_turnFrames, secs, g_turnGameTime, MainFps(),
                MainFps() > 0 ? g_turnGameTime / MainFps() : 0.f, LastInputWasPc() ? "keyboard/mouse" : "controller");
        }
        g_turnFrames = 0;
        g_turnStart = 0.0;
    }
}

void QuickTurnInstall() {
    HookCode((void*)kQuickTurnCheck, (void*)hkCheck, (void**)&oCheck, "feel: quick-turn input 0x008FD230");
    HookCode((void*)kQuickTurnStart, (void*)hkStart, (void**)&oStart, "feel: quick-turn start 0x008F0F30");
    if (g_set.diagnostics)
        HookCode((void*)kQuickTurnStep, (void*)hkStep, (void**)&oStep, "feel: quick-turn step 0x008F1990");
}

}  // namespace feel
