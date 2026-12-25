// Raw mouse to the camera, and the locked-centre reticle.
//
// How the game turns the camera with a mouse (all per frame):
//   sMouse::vfunc_06 (0x00693320) reads DirectInput (GetDeviceState, DIMOUSESTATE2): lX/lY land in sMouse +0x2C/+0x30.
//   sPlanetPad 0x00860C60 turns them into a fake right stick: x = 700 * lX, y = -500 * lY (stick range +-32767).
//   uCtrlPlayer 0x008FE790 copies the player's right stick into SightControl mPadX / mPadY.
//   SightControl update 0x008ED960 then: subtracts a dead zone (PC: (31 - mouse sensitivity option) x 400 stick
//   units, i.e. several counts per frame), applies an acceleration ramp (mouse speed option), and rotates the
//   sight by rate x stick x sMain::mDeltaTime. A per-frame mouse delta multiplied by the frame time makes the
//   turn per mouse count depend on the frame rate (half as much at 120 fps as at 60) and on frame-time jitter.
//
// With RawMouse=1 this hook removes the mouse-as-stick input (mPadX/Y = 0 while the last input is keyboard/mouse)
// and rotates the sight itself by (counts x degrees-per-count) about the same axes the game uses, then lets the
// game's code run with zero stick so its pitch limits, distance and the rest still apply. Same DirectInput counts
// the game reads: DirectInput's mouse is built on Windows Raw Input, its relative deltas are the raw device counts
// with no pointer acceleration. (Registering our own Raw Input for the mouse in this process would take the
// registration away from DirectInput and kill the game's own mouse, so we don't.)
//
// Locked reticle: SightControl mMargin (+0x5C, copied from ViewControl mParamNow.SightMargin by 0x008E8A60 every
// frame) lets the sight drift inside a margin before the camera follows. Reticle=Locked sets it to 0 just before
// the camera code uses it (the game does the same for its camera types >= 16).
#include "feel.h"
#include <cmath>

namespace feel {

using Sight_t = void(__fastcall*)(SightControl*, void*, float*, float*, float*, float*, float, float, uint8_t*);
static Sight_t oSight;

static constexpr float kDegToRad = 0.017453292f;

struct V3 { float x, y, z; };
static V3 Load(const float* p) { return {p[0], p[1], p[2]}; }
static V3 Norm(V3 v) {
    float l = sqrtf(v.x * v.x + v.y * v.y + v.z * v.z);
    return l > 1e-6f ? V3{v.x / l, v.y / l, v.z / l} : v;
}
// Rodrigues: rotate v about unit axis k by angle a (right-handed; the game's quaternion convention)
static V3 Rotate(V3 v, V3 k, float a) {
    float c = cosf(a), s = sinf(a), d = k.x * v.x + k.y * v.y + k.z * v.z;
    V3 x{k.y * v.z - k.z * v.y, k.z * v.x - k.x * v.z, k.x * v.y - k.y * v.x};
    return {v.x * c + x.x * s + k.x * d * (1 - c), v.y * c + x.y * s + k.y * d * (1 - c), v.z * c + x.z * s + k.z * d * (1 - c)};
}

static bool IsVS(uint8_t* cam) {
    uint8_t* m = *(uint8_t**)(cam + kCamModel);
    return m && m[0x1F] == 0x02;
}
static float ZoomNow(uint8_t* cam) {
    float z = *(float*)(cam + kZoomNow);
    return z > 0.01f ? z : 1.f;
}
// VsMove2 2026-11-26: the follow mode's unzoomed zoomNow: 1 on foot (as before); in a VS (1.40625) followed while the zoom
// level is 0 (not sniper; so the on-foot -> VS camera blend and a zoom-out blend count as unzoomed), kept while zoomed in.
static float g_zoomBase = 1.f;
static float ZoomRelative(uint8_t* cam) {
    float z = ZoomNow(cam);
    if (!IsVS(cam)) g_zoomBase = 1.f;  // on foot as before: the unzoomed view is 1 (shoulder aim may raise zoomNow at level 0)
    else if (cam[kZoomLevel] == 0 && cam[kZoomSniper] == 0) g_zoomBase = z;
    g_set.zoomBase = g_zoomBase;
    return g_zoomBase > 0.01f ? z / g_zoomBase : z;
}
static bool Aiming(uint8_t* cam) {
    return cam[kZoomLevel] != 0 || cam[kZoomSniper] != 0 || ZoomNow(cam) > 1.01f;
}

// ---- diagnostics: what the game does, logged so the first play session answers the open questions
static double g_lastLog, g_measureStart;
static float g_gameDeg, g_gameCounts;  // RawMouse=0: game rotation vs mouse counts
static int g_lastState = -1;           // 0 foot, 1 aim, 2 VS

static float YawOf(V3 v) { return atan2f(v.x, v.z); }  // heading in the (Y-up) world, radians

static void Diagnose(SightControl* sc, uint8_t* cam, float dx) {
    double now = Now();
    if (!g_lastLog) {
        g_lastLog = now;
        g_measureStart = now;
        Log("feel: first gameplay frame. time base: sMain mFps %.3f, mMaxFps %.2f, mDeltaTime %.4f (= %.0f fps), "
            "mTrueDeltaTime %.4f",
            MainFps(), MainMaxFps(), MainDelta(), MainDelta() > 0 ? MainFps() / MainDelta() : 0.f, MainTrueDelta());
        Log("feel: sight: PC dead zone %.0f stick units (= %.1f mouse counts per frame), margin %.3f x %.3f, "
            "accel flag %u, reverse %u, camera mode %u",
            sc->pcMargin, sc->pcMargin / 700.f, sc->margin, sc->marginScale, sc->accelFlag, sc->reversePad,
            *(uint32_t*)(cam + kCamMode));
    }
    int state = IsVS(cam) ? 2 : Aiming(cam) ? 1 : 0;
    if (state != g_lastState) {
        static const char* names[] = {"on foot", "aiming", "Vital Suit"};
        Log("feel: camera %s (mode %u, zoom level %u, zoomNow %.3f, sniper %u)", names[state], *(uint32_t*)(cam + kCamMode),
            cam[kZoomLevel], ZoomNow(cam), cam[kZoomSniper]);
        g_lastState = state;
    }
    if (now - g_lastLog > 10.0) {
        if (!g_set.rawMouse && g_gameCounts > 0.f)
            Log("feel: game mouse feel over the last %.0f s: %.4f deg per count (%.0f counts), %.0f fps",
                now - g_measureStart, g_gameDeg / g_gameCounts, g_gameCounts, MainDelta() > 0 ? MainFps() / MainDelta() : 0.f);
        g_gameDeg = g_gameCounts = 0.f;
        g_lastLog = g_measureStart = now;
    }
    (void)dx;
}

// VsMove 2026-11-26 (parity m01-PF11): rotate the sight about the pivot as the game's stick code does (yaw about the
// basis up axis or mCameraUp by -angle, pitch about the basis right axis by +angle); the raw mouse uses it too
static void RotateSight(SightControl* sc, uint8_t* cam, float* basis, float* sight, float* center, float yawDeg, float pitchDeg) {
    V3 up = Norm(sc->forceAxisY ? Load((float*)(cam + kCamUp)) : Load(basis + 4));
    V3 right = Norm(Load(basis + 0));
    V3 v{sight[0] - center[0], sight[1] - center[1], sight[2] - center[2]};
    v = Rotate(v, up, -yawDeg * kDegToRad);
    v = Rotate(v, right, pitchDeg * kDegToRad);
    sight[0] = center[0] + v.x;
    sight[1] = center[1] + v.y;
    sight[2] = center[2] + v.z;
}

// VsMove 2026-11-26 (parity m01-PF11): LP1's VS stick turn on LP1 stages. Real LP1 (game\LP1t, s111 uVs04 / injected
// XInput pad, right stick x held 1.5 s): 16000 -> 5 deg/s, 20000 -> 13, 24000 -> 27, 28000 -> 48 (steady), full tilt
// 85 deg/s rising to ~172 within 0.5 s. LP2's VS camera (same test, dev.rstick): 12 / 22 / 35 / 51, full tilt a flat 75.
// LP1's curve is ~85 x s^3.7 (s = stick / 32767; fits all four within 1.5 deg/s) plus a full-tilt ramp of ~175 deg/s per
// second up to 172. In a VS on an LP1 stage (LP1 VS walk on: lp1_vsmove's 1-08 walk immediate reads 0xFFFF) with a pad
// as the input, the stick's yaw is turned by that model here and the game's own stick yaw is zeroed (pitch stays the
// game's). The mouse is untouched (raw). [Feel] VsStickLp1=1.
static bool Lp1VsStage() {
    __try { return *(uint32_t*)0x00B19743 == 0xFFFF; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
static float g_vsRamp;  // seconds held at full tilt
static float Lp1VsStickYaw(SightControl* sc, uint8_t* cam) {
    if (!g_set.vsStickLp1 || !IsVS(cam) || LastInputWasPc() || *(uint32_t*)(cam + kCamMode) == 0x0B || !Lp1VsStage()) {
        g_vsRamp = 0.f;
        return 0.f;
    }
    int32_t x = sc->padX;
    sc->padX = 0;
    float s = fabsf((float)x) / 32767.f;
    if (s > 1.f) s = 1.f;
    float dt = MainDelta() / 29.97f;
    if (!(dt > 0.f) || dt > 0.25f) dt = 0.f;
    float rate = 85.f * powf(s, 3.7f);
    if (s >= 0.95f) {
        g_vsRamp += dt;
        rate = 85.f + 175.f * g_vsRamp;
        if (rate > 172.f) rate = 172.f;
    } else {
        g_vsRamp = 0.f;
    }
    float yaw = (x < 0 ? -rate : rate) * dt;
    if (sc->reversePad & 2) yaw = -yaw;
    return yaw;
}

static void Sight(SightControl* sc, void* edx, float* basis, float* sight, float* p4, float* center,
                               float tgtDist, float zoom, uint8_t* cam) {
    if (!sc || !cam || !sight || !center || !basis) {
        oSight(sc, edx, basis, sight, p4, center, tgtDist, zoom, cam);
        return;
    }
    uint8_t* pad = nullptr;
    uint8_t padWasPc = 0;
    if (g_set.devRStick != 0) {  // VsMove 2026-11-26: dev.rstick = a pad's right stick through the game's pad path (tests)
        pad = PlanetPad();
        if (pad) { padWasPc = pad[0xB2C]; pad[0xB2C] = 0; }   // sPlanetPad::trackInputSource keeps 0 while no key / mouse moves
        int32_t v = g_set.devRStick;
        sc->padX = v < -32767 ? -32767 : v > 32767 ? 32767 : v;
        sc->padY = 0;
    }
    struct PadBack {   // the forced pad input source goes back whichever way we leave
        uint8_t* p; uint8_t v;
        ~PadBack() { if (p) p[0xB2C] = v; }
    } padBack{pad, padWasPc};
    {
        float sy = Lp1VsStickYaw(sc, cam);   // LP1's VS stick yaw on LP1 stages (pad only)
        if (sy != 0.f) { RotateSight(sc, cam, basis, sight, center, sy, 0.f); sc->padMoveFlag = 1; }
    }
    float dx = 0.f, dy = 0.f;
    bool haveMouse = MouseCounts(&dx, &dy);
    g_set.sightCalls++;  // VsMove2 2026-11-26: door feel.sightCalls
    uint32_t mode = *(uint32_t*)(cam + kCamMode);
    if (g_set.diagnostics) Diagnose(sc, cam, dx);
    if (g_set.lockedReticle) sc->margin = 0.f;

    if (!g_set.rawMouse || !haveMouse) {  // original input path (optionally measured)
        V3 before = Load(sight);
        oSight(sc, edx, basis, sight, p4, center, tgtDist, zoom, cam);
        if (g_set.diagnostics && dx != 0.f && LastInputWasPc()) {
            V3 a{before.x - center[0], before.y - center[1], before.z - center[2]};
            V3 b{sight[0] - center[0], sight[1] - center[1], sight[2] - center[2]};
            float d = YawOf(b) - YawOf(a);
            while (d > 3.14159265f) d -= 6.2831853f;
            while (d < -3.14159265f) d += 6.2831853f;
            g_gameDeg += fabsf(d) / kDegToRad;
            g_gameCounts += fabsf(dx);
        }
        return;
    }

    if (LastInputWasPc()) sc->padX = sc->padY = 0;  // drop the game's mouse-as-stick (dead zone, accel, x dt)

    // degrees per count for this situation
    float sens = IsVS(cam) ? g_set.sensVS : g_set.sensFoot;
    if (!IsVS(cam) && Aiming(cam)) sens = g_set.sensAim;
    // VsMove2 2026-11-26: divide by the zoom relative to the mode's own unzoomed view. A VS camera sits at zoomNow
    // 1.40625 with no zoom at all (zoom level 0: LP2's VS view is 32 deg against 45), so dividing by zoomNow itself
    // turned VSSensitivity 0.05 into 0.0356 deg per count (door dev.turn / dev.mouseRaw in uVs04: 0.71 of the asked rate).
    float zoomRel = ZoomRelative(cam);
    if (g_set.aimScaleWithZoom && zoomRel > 1.01f) sens /= zoomRel;
    float yawDeg = dx * sens;                    // right = positive (same sign as the game's stick x)
    float pitchDeg = -dy * sens * g_set.yScale;  // mouse forward (lY < 0) = look up, as the game's stick y
    if (sc->reversePad & 1) pitchDeg = -pitchDeg;  // the game's own invert options
    if (sc->reversePad & 2) yawDeg = -yawDeg;
    if (g_set.invertY) pitchDeg = -pitchDeg;

    if (mode == 0x0B) {
        // gunner seat: the game accumulates absolute yaw/pitch in degrees and clamps them to the seat limits
        sc->gunYawDeg += yawDeg;
        sc->gunPitchDeg += pitchDeg;
    } else if (yawDeg != 0.f || pitchDeg != 0.f) {
        RotateSight(sc, cam, basis, sight, center, yawDeg, pitchDeg);
    }
    g_set.sightCounts += dx;  // VsMove2 2026-11-26: door feel.sightCounts / feel.sightYaw (what the raw path turned)
    g_set.sightYaw += yawDeg;
    oSight(sc, edx, basis, sight, p4, center, tgtDist, zoom, cam);  // zero stick: limits, distance, flags
    if (dx != 0.f || dy != 0.f) sc->padMoveFlag = 1;  // the player is turning (stops auto-centering)
}

// Mods1 2026-12-24: how far the mouse turned the view, for the Vital Suits' turning sound (vsturnse.cpp)
static void __fastcall hkSight(SightControl* sc, void* edx, float* basis, float* sight, float* p4, float* center,
                               float tgtDist, float zoom, uint8_t* cam) {
    int32_t* m = (int32_t*)PlanetMouse();
    bool moved = g_set.devMouseRaw || g_set.devMouseDx || g_set.devMouseDy || (m && (m[0x2C / 4] || m[0x30 / 4]));
    V3 a{};
    if (moved && sight && center) a = Norm(V3{sight[0] - center[0], sight[1] - center[1], sight[2] - center[2]});
    Sight(sc, edx, basis, sight, p4, center, tgtDist, zoom, cam);
    if (!moved || !sight || !center) return;
    V3 b = Norm(V3{sight[0] - center[0], sight[1] - center[1], sight[2] - center[2]});
    float dx = b.x - a.x, dy = b.y - a.y;
    float dz = b.z - a.z, chord = sqrtf(dx * dx + dy * dy + dz * dz);
    if (chord < 1.9f) VsTurnNote(2.f * asinf(chord * 0.5f) / kDegToRad);
}

void MouseInstall() {
    // always hooked: the locked reticle and the diagnostics need it even with RawMouse=0
    if (!g_set.rawMouse && !g_set.lockedReticle && !g_set.diagnostics) return;
    HookCode((void*)kSightUpdate, (void*)hkSight, (void**)&oSight, "feel: SightControl update 0x008ED960");
}

}  // namespace feel
