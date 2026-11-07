// Camera FOV (step 5).
// uCtrlCamera (the gameplay camera) keeps mDefaultFov at +0x22C (seeded from its uPlanetCamera's uCamera::mFov).
// Every frame the camera update calls 0x008DE150, a FOV blender (__thiscall, ecx = blend state):
//     bool blend(uCamera* cam, float defaultFov)  -> writes the blended FOV to cam->mFov (+0x30) and keeps
//     defaultFov / current as the zoom ratio.
// LPC.ini [Camera] FOV > 0 scales the blended result by FOV / defaultFov, so zoom and aim transitions still work.
// The blend reads cam->mFov back as its starting point during aim transitions, so the scaled value must never reach
// it: we hand it the game's own unscaled FOV first (2026-10-31: without this, aiming compounded x65/45 per frame
// to inf, then NaN, and the screen went black).
// The VS (Vital Suit) camera goes through the same uCtrlCamera; a separate VS value needs the ride state (later).
#include "lpc.h"
#include "feel/feel.h"  // Visor 2026-11-05: [Camera] FOV mirrored for the first-person camera
#include <cmath>

using Blend_t = int(__fastcall*)(void* self, void* edx, BYTE* cam, float defaultFov);
static Blend_t oBlend;
static volatile LONG g_loggedOnce;
static BYTE* g_lastCam;
static float g_raw, g_scaled;  // the game's FOV and what we wrote over it, last frame

static int __fastcall hkBlend(void* self, void* edx, BYTE* cam, float def) {
    float* fov = cam ? (float*)(cam + 0x30) : nullptr;
    if (fov && cam == g_lastCam && *fov == g_scaled) *fov = g_raw;  // our write is still there: undo it
    int r = oBlend(self, edx, cam, def);
    feel::g_set.fpCfgFov = g_cfg.fov;  // Visor 2026-11-05 (feel\firstperson.cpp: FOVFirstPerson / FOV)
    if (r && fov) {
        float* aspect = (float*)(cam + 0x2C);
        if (InterlockedExchange(&g_loggedOnce, 1) == 0)
            Log("camera: gameplay FOV blend, game default %.3f, current %.3f, aspect %.4f; LPC FOV %.2f", def, *fov, *aspect, g_cfg.fov);
        float raw = *fov;
        if (g_cfg.fov > 0.f && def > 0.001f && std::isfinite(raw) && raw > 0.f) {
            float s = raw * (g_cfg.fov / def);
            if (std::isfinite(s) && s < 170.f) {
                *fov = s;
                g_lastCam = cam; g_raw = raw; g_scaled = s;
                return r;
            }
        }
        g_lastCam = nullptr;
    }
    return r;
}

void CameraInstall() {
    HookCode((void*)0x008DE150, (void*)hkBlend, (void**)&oBlend, "camera FOV blend 0x008DE150");
}

// Sample the camera of sCamera viewport 0 (g_sCamera 0x018D0CDC; mViewport at +0x30, Viewport::mpCamera at +4;
// uCamera mAspect +0x2C, mFov +0x30) so the log shows how the game handles the screen aspect.
void CameraSample() {
    __try {
        auto cam = *(BYTE**)0x018D0CDC;
        if (!cam) return;
        int any = 0;
        for (int i = 0; i < 8; i++) {
            auto vp = cam + 0x30 + 0x1A0 * i;  // sCamera::Viewport, 0x1A0 bytes each
            auto ucam = *(BYTE**)(vp + 4);
            if (!ucam) continue;
            any++;
            RECT* region = (RECT*)(vp + 0x14);
            Log("camera sample: vp%d visible %d region %ld,%ld,%ld,%ld camera %p vtable %p fov %.3f aspect %.4f near %.2f far %.1f",
                i, *(BYTE*)(vp + 0x10), region->left, region->top, region->right, region->bottom, ucam, *(void**)ucam,
                *(float*)(ucam + 0x30), *(float*)(ucam + 0x2C), *(float*)(ucam + 0x28), *(float*)(ucam + 0x24));
        }
        if (!any) Log("camera sample: no viewport has a camera");
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        Log("camera sample: read failed");
    }
}
