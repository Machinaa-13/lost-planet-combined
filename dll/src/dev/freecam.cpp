// Free camera (Lens, 2026-11-02): the reusable core of a photo mode. See freecam.h for the API.
//
// Where the pose is applied: in the uCtrlCamera update hook (0x008EA630, __thiscall, RET 4; rebuild.cpp hkUpdate),
// right AFTER the game's own camera code has run. We overwrite the driven uPlanetCamera (uCtrlCamera +0x50):
// mCameraPos +0x40, mCameraUp +0x50 (set to 0,1,0), mTargetPos +0x60, and mFov +0x30 if a FOV is given. The renderer
// builds the view from those later in the same frame (sCamera viewport setup), so the game's result never shows.
// What the game still owns / overrides:
//   - every frame the game recomputes pos / target / FOV from the followed character; we simply write over it, so
//     turning the free camera off snaps straight back to the normal follow camera
//   - the FOV blend (0x008DE150, camera.cpp) reads mFov back as its start value during aim transitions: FreeCamBefore
//     puts the game's own value back before the game's code runs (same pattern as camera.cpp)
//   - cutscenes use uEventMotionCamera, not uCtrlCamera: the free camera has no effect there (by design)
//   - the character is still controlled by the pad / keys (dev fly holds it still); camera-relative input
//     (movement, aiming) follows the free camera's direction while it is on
//   - culling / LOD / fog follow the camera we write; the far plane is the game's unless FreeCamSetFar is used
//   - the HUD (Flash) keeps drawing: hide it separately (door shot.hideHud, dev\shotcam.cpp)
#include "../lpc.h"
#include "../liveunit.h"
#include "freecam.h"

static SRWLOCK g_lock = SRWLOCK_INIT;
static FreeCamPose g_pose = {{0, 0, 0}, {0, 0, 1}, 0.f};
static volatile LONG g_on;
static float g_far;
static FreeCamPose g_game;        // the game's camera, captured each frame after its update
static volatile LONG g_haveGame;

// FOV restore state (game thread only)
// LiveUnit 2026-11-30: LiveRefs (liveunit.h): only compared with this frame's view; null once their area went
static LiveRef g_fovCam;
static float g_fovGame, g_fovOurs;
// far plane restore state (game thread only)
static LiveRef g_farCam;
static float g_farOld;

void FreeCamSet(bool on) { InterlockedExchange(&g_on, on ? 1 : 0); }
bool FreeCamOn() { return g_on != 0; }

void FreeCamSetPose(const float pos[3], const float target[3], float fov) {
    AcquireSRWLockExclusive(&g_lock);
    for (int i = 0; i < 3; i++) { g_pose.pos[i] = pos[i]; g_pose.target[i] = target[i]; }
    g_pose.fov = fov;
    ReleaseSRWLockExclusive(&g_lock);
}

FreeCamPose FreeCamGetPose() {
    AcquireSRWLockShared(&g_lock);
    FreeCamPose p = g_pose;
    ReleaseSRWLockShared(&g_lock);
    return p;
}

bool FreeCamGamePose(FreeCamPose* out) {
    if (!g_haveGame || !out) return false;
    AcquireSRWLockShared(&g_lock);
    *out = g_game;
    ReleaseSRWLockShared(&g_lock);
    return true;
}

bool FreeCamSeedFromGame() {
    if (!g_haveGame) return false;
    AcquireSRWLockExclusive(&g_lock);
    g_pose = g_game;
    ReleaseSRWLockExclusive(&g_lock);
    return true;
}

void FreeCamSetFar(float farPlane) { g_far = farPlane > 0.f ? farPlane : 0.f; }

// Crumble6 2026-11-29: LP2's camera shake 0x008F3BD0 (end of uCtrlCamera::vfunc_06, after the update) offsets pos and
// target by the quake times |pos - pivot (+0xE0)| / ViewControl PosDist (+0xAC4) and writes them with SetCameraLook
// 0x008DEB50 (pos, target, up). For the follow camera that ratio is ~1; for a free camera far from the character it is
// 40+ (s111 hive entry, 160 m away: the boss's stomps moved the eye +-4 m, under the floor -> a black slab in the
// tour / review shots). While the free camera is on, its pose goes back over the shaken one.
static volatile LONG g_quakeHeld;
unsigned FreeCamQuakesHeld() { return (unsigned)g_quakeHeld; }
void FreeCamQuakeAfter(void* ctrlCamera) {
    if (g_on == 0) return;
    __try {
        uint8_t* view = ctrlCamera ? *(uint8_t**)((uint8_t*)ctrlCamera + 0x50) : nullptr;
        if (!view) return;
        float* p = (float*)(view + 0x40);
        float* u = (float*)(view + 0x50);
        float* t = (float*)(view + 0x60);
        FreeCamPose pose = FreeCamGetPose();
        bool moved = false;
        for (int i = 0; i < 3; i++) {
            if (p[i] != pose.pos[i] || t[i] != pose.target[i]) moved = true;
            p[i] = pose.pos[i]; t[i] = pose.target[i];
        }
        u[0] = 0.f; u[1] = 1.f; u[2] = 0.f;
        if (moved) InterlockedIncrement(&g_quakeHeld);
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

void FreeCamBefore(void* ctrlCamera) {
    __try {
        uint8_t* view = ctrlCamera ? *(uint8_t**)((uint8_t*)ctrlCamera + 0x50) : nullptr;
        if (g_fovCam && g_fovCam == view && *(float*)(view + 0x30) == g_fovOurs) *(float*)(view + 0x30) = g_fovGame;
        g_fovCam = nullptr;
    } __except (EXCEPTION_EXECUTE_HANDLER) { g_fovCam = nullptr; }
}

void FreeCamAfter(void* ctrlCamera) {
    __try {
        uint8_t* view = ctrlCamera ? *(uint8_t**)((uint8_t*)ctrlCamera + 0x50) : nullptr;
        if (!view) { g_haveGame = 0; g_farCam = nullptr; return; }
        float* p = (float*)(view + 0x40);
        float* u = (float*)(view + 0x50);
        float* t = (float*)(view + 0x60);
        float* fov = (float*)(view + 0x30);
        AcquireSRWLockExclusive(&g_lock);
        for (int i = 0; i < 3; i++) { g_game.pos[i] = p[i]; g_game.target[i] = t[i]; }
        g_game.fov = *fov;
        ReleaseSRWLockExclusive(&g_lock);
        g_haveGame = 1;
        bool on = g_on != 0;
        bool wantFar = on && g_far > 0.f;
        if (g_farCam && (!wantFar || g_farCam != view)) {
            if (g_farCam == view) *(float*)(view + 0x24) = g_farOld;
            g_farCam = nullptr;
        }
        if (!on) return;
        FreeCamPose pose = FreeCamGetPose();
        for (int i = 0; i < 3; i++) { p[i] = pose.pos[i]; t[i] = pose.target[i]; }
        u[0] = 0.f; u[1] = 1.f; u[2] = 0.f;
        if (pose.fov > 1.f && pose.fov < 170.f) {
            g_fovCam = view; g_fovGame = *fov; g_fovOurs = pose.fov;
            *fov = pose.fov;
        }
        if (wantFar) {
            if (!g_farCam) { g_farCam = view; g_farOld = *(float*)(view + 0x24); }
            *(float*)(view + 0x24) = g_far;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        InterlockedExchange(&g_on, 0);
        g_farCam = nullptr;
        g_fovCam = nullptr;
    }
}
