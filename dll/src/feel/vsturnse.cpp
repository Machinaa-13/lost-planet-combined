// A Vital Suit's turning sound with the mouse (Mods1, 2026-12-24). [Feel] VsTurnSound=1 (default) | 0.
//
// LP2 plays it in uCtrlPlayer::copyStickToCamera 0x008FE790 (thiscall, plain RET): while the look stick's length (cPlayer
// +0x434) is 12000 or more, or a quick turn runs, the suit's slot 282 starts a loop, 283 keeps it, 284 plays the stop
// (control +0xB9 = it runs). The mouse only reaches that value as a fake stick, 700 per count and frame
// (sPlanetPad::mouseToStick 0x00860C60): 18 counts in one frame, so the more frames a second, the less you hear, and
// every frame without a count ends it.
// Here, for the mouse, that value says for this one call whether the suit's view really turns: degrees a second as our
// camera code measures them (VsTurnNote, mouse.cpp), on at kOn, off after kHold below kOff. LP2's own code does the rest,
// so a pad stays as it is and nothing starts twice. LP1 stages: lp1\lp1_unitsfx.cpp VsTurnFrame plays LP1's loop.
#include "feel.h"

namespace feel {

constexpr uintptr_t kLocalPlayer = 0x01852078;
constexpr int kStickX = 0x3E8, kStickLen = 0x434, kSounding = 0xB9;
constexpr float kOn = 8.f, kOff = 4.f;   // deg/s. LP2's 12000 of 32767 turns a suit about 5 deg/s
constexpr double kHold = 0.15;           // s below kOff before it ends: small mouse moves don't chop it

static float g_deg;       // turned by the mouse since the last call
static double g_last, g_quiet;
static bool g_turning;

void VsTurnNote(float deg) { g_deg += deg; }

static bool Turning() {
    double t = Now(), dt = t - g_last;
    g_last = t;
    float deg = g_deg;
    g_deg = 0.f;
    if (dt > 0.25 || dt <= 0.0) { g_set.vsTurnSpeed = 0.f; g_quiet = t; return g_turning = false; }   // a load, a pause
    g_set.vsTurnSpeed += (deg / (float)dt - g_set.vsTurnSpeed) * (1.f - expf(-(float)dt / 0.05f));    // 0.05 s smooth: mouse counts come in lumps
    if (g_set.vsTurnSpeed >= kOff) g_quiet = t;
    if (g_set.vsTurnSpeed >= kOn) g_turning = true;
    else if (t - g_quiet > kHold) g_turning = false;
    return g_turning;
}

using Copy_t = void(__fastcall*)(uint8_t*);
static Copy_t oCopy;
static void __fastcall hkCopy(uint8_t* ctrl) {
    uint8_t* pl = *(uint8_t**)kLocalPlayer;
    bool mine = pl && ctrl && *(uint8_t**)(pl + 0x480) == ctrl, on = false;
    int32_t x = 0;
    uint32_t len = 0;
    uint8_t was = mine ? ctrl[kSounding] : 0;
    if (mine) {
        bool turning = Turning();
        uint8_t* u = *(uint8_t**)(ctrl + 0x40);
        x = *(int32_t*)(pl + kStickX);
        len = *(uint32_t*)(pl + kStickLen);
        if (g_set.devRStick != 0) {   // door dev.rstick: the pad's right stick, as LP2 reads it
            *(int32_t*)(pl + kStickX) = g_set.devRStick;
            *(uint32_t*)(pl + kStickLen) = (uint32_t)abs(g_set.devRStick);
            on = true;
        } else if (g_set.devMouseHw != 0) {   // a copy in the background drops the mouse before it gets here: LP2's sum
            *(uint32_t*)(pl + kStickLen) = (uint32_t)min(abs(g_set.devMouseHw) * 700, 32767);
            on = true;
        }
        if (g_set.devRStick == 0 && g_set.vsTurnSound && LastInputWasPc() && u && u[0x1F] == 0x02) {
            *(uint32_t*)(pl + kStickLen) = turning ? 32767 : 0;
            on = true;
        }
    }
    oCopy(ctrl);
    if (on) {
        *(int32_t*)(pl + kStickX) = x;
        *(uint32_t*)(pl + kStickLen) = len;
    }
    if (mine && ctrl[kSounding] != was) ++(ctrl[kSounding] ? g_set.vsTurnStarts : g_set.vsTurnEnds);
}

// door dev.mouseHw: counts a frame in sMouse before LP2 reads the mouse, as DirectInput leaves them for a player
using ToStick_t = uint32_t(__fastcall*)(uint8_t*);
static ToStick_t oToStick;
static uint32_t __fastcall hkToStick(uint8_t* pad) {
    static bool fed;
    uint8_t* m = PlanetMouse();
    if (m && (g_set.devMouseHw != 0 || fed)) {
        float scale = *(float*)(m + 0x9C);
        *(int32_t*)(m + 0x2C) = (int32_t)(g_set.devMouseHw * (scale > 0.f ? scale : 1.f));
        fed = g_set.devMouseHw != 0;
    }
    return oToStick(pad);
}

void VsTurnInstall() {
    HookCode((void*)0x008FE790, (void*)hkCopy, (void**)&oCopy, "uCtrlPlayer::copyStickToCamera 0x008FE790 (VsTurnSound)");
    HookCode((void*)0x00860C60, (void*)hkToStick, (void**)&oToStick, "sPlanetPad::mouseToStick 0x00860C60 (door dev.mouseHw)");
    Log("feel: VsTurnSound=%d (vsturnse.cpp)", g_set.vsTurnSound);
}

}  // namespace feel
