// Camera FOV (step 5).
// uCtrlCamera (the gameplay camera) keeps mDefaultFov at +0x22C (seeded from its uPlanetCamera's uCamera::mFov).
// Every frame the camera update calls 0x008DE150, a FOV blender (__thiscall, ecx = blend state):
//     bool blend(uCamera* cam, float defaultFov)  -> writes the blended FOV to cam->mFov (+0x30) and keeps
//     defaultFov / current as the zoom ratio.
// LPC.ini [Camera] FOV > 0 scales the blended result by FOV / defaultFov, so zoom and aim transitions still work.
// The blend reads cam->mFov back as its starting point during aim transitions, so the scaled value must never reach
// it: we hand it the game's own unscaled FOV first (2026-10-31: without this, aiming compounded x65/45 per frame
// to inf, then NaN, and the screen went black).
// The VS (Vital Suit) camera goes through the same uCtrlCamera: [Camera] FOVVitalSuit (Visor2 2026-11-06, ModeFov below).
#include "lpc.h"
#include "feel/feel.h"  // Visor 2026-11-05: [Camera] FOV mirrored for the first-person camera
#include "liveunit.h"
#include <cmath>

using Blend_t = int(__fastcall*)(void* self, void* edx, BYTE* cam, float defaultFov);
static Blend_t oBlend;
static volatile LONG g_loggedOnce;
static LiveUnit g_lastCam;  // LiveUnit 2026-11-30: the camera we scaled; a new area's camera at its address is not it
static float g_raw, g_scaled;  // the game's FOV and what we wrote over it, last frame

// Visor2 2026-11-06: FOV per mode. The blend's ecx is uCtrlCamera + 0xDA4 (its ZoomControl; only caller: the update
// 0x008EA630), so the camera's followed model (+0x200, category 02 = Vital Suit) and mode (+0x234, 0x0B gunner seat)
// are known here. [Camera] FOV = third person on foot, FOVVitalSuit = in a Vital Suit / gunner seat (0 = LP2's VS
// view scaled like on foot: FOV / 45); FOVFirstPerson is applied on top by feel\firstperson.cpp (fpCfgFov = the
// mode's FOV in use). A mode change eases to the new FOV over [Camera] FOVSwitchTime (real seconds).
// LP2's VS view is narrower than on foot: the followed model's camera parameter block (uCharacterBase +0x1788, 7
// floats normal + 7 aim; Fov = [6] / [13]) says 45 / 28 for your character, 32 / 20 for uVs05; mDefaultFov stays 45.
// On boarding the game's own FOV steps 45 -> 38.5 and then drifts to 32 over ~4.5 s (measured, vsboard.py). So the
// scale is want / base, where base = the game's FOV with no aim zoom in it: the block's normal Fov (45 on foot = the
// old FOV / mDefaultFov, 32 in uVs05), except right after a mode change: until the game's FOV has arrived at the new
// normal Fov (or 6 s), base = the game's FOV itself, clamped between the old and the new normal Fov, so the drift never
// shows and you see want at once. Aim zoom keeps working (raw / base; in that window only below the clamp).
// (Tried and dropped: "not aiming" from the ZoomControl target +0x0C or ViewControl mParamNext.Fov +0xB10: both
// follow the boarding drift frame by frame.)
constexpr float kLp1Fov = 50.f;  // Optic 2026-11-08: LP1's gameplay FOV (uCtrlCamera mDefaultFov +0x3BC, vertical)
static float g_modeFov;   // the mode's FOV in use (degrees), eased
static float g_base;      // the game's FOV without aim zoom (see above)
static double g_modeT;
static bool g_modeWasVS;
static float g_prevNormal = 45.f, g_curNormal = 45.f;
static double g_transUntil;   // QPC seconds: the mode-change window ends
static float ModeFov(void* self, float def, float raw, float* baseOut) {
    bool vs = false;
    float normal = def, zt = 0.f;
    __try {
        BYTE* ctrl = (BYTE*)self - 0xDA4;
        BYTE* m = *(BYTE**)(ctrl + 0x200);
        uint32_t mode = *(uint32_t*)(ctrl + 0x234);
        vs = (m && m[0x1F] == 0x02) || mode == 0x0B;
        const float* blk = m ? *(const float**)(m + 0x1788) : nullptr;
        if (blk && blk[6] > 5.f && blk[6] < 170.f) normal = blk[6];
        zt = *(float*)(ctrl + 0xA60 + 0x98 + 0x18);  // ViewControl mParamNext.Fov: where the param blend is going
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    if (!vs) normal = def;  // on foot: exactly the old behaviour (FOV / mDefaultFov)
    LARGE_INTEGER q, f;
    QueryPerformanceCounter(&q); QueryPerformanceFrequency(&f);
    double now = (double)q.QuadPart / (double)f.QuadPart;
    if (normal != g_curNormal) { g_prevNormal = g_curNormal; g_curNormal = normal; g_transUntil = now + 6.0; }
    if (now < g_transUntil && raw > 1.f) {
        float lo = normal < g_prevNormal ? normal : g_prevNormal, hi = normal < g_prevNormal ? g_prevNormal : normal;
        g_base = raw < lo ? lo : raw > hi ? hi : raw;
        if (fabsf(raw - normal) < 0.05f) g_transUntil = 0.0;  // arrived (0.3 left a 0.8 deg bump at the switch)
    } else {
        g_base = normal;
    }
    *baseOut = g_base;
    auto& fs = feel::g_set;
    float foot = g_cfg.fov > 0.f ? g_cfg.fov : def;
    float target = !vs ? foot : fs.fovVS > 0.f ? fs.fovVS : normal * foot / def;
    // Optic 2026-11-08: LP1 camera style on LP1 stages (feel\lp1camera.cpp): the FOV is LP1's own 50 (on foot and in a
    // Vital Suit; LP1 doesn't narrow the VS view) unless you set one: [Camera] FOV (FOVVitalSuit in a VS) wins.
    // lp1camera.cpp writes it over the final camera FOV (LP2 widens the FOV with pitch; LP1 doesn't) with LP1's zoom.
    fs.lp1Stage = Lp1TablesLoaded() ? 1 : 0;
    bool lp1 = fs.lp1CamStyle && fs.lp1Stage && fs.lp1CamOn;
    if (lp1) {
        float lp1Foot = g_cfg.fov > 0.f ? g_cfg.fov : kLp1Fov;
        target = !vs ? lp1Foot : fs.fovVS > 0.f ? fs.fovVS : lp1Foot;
    }
    float dt = g_modeT > 0.0 ? (float)(now - g_modeT) : 0.f;
    g_modeT = now;
    if (dt < 0.f || dt > 0.1f) dt = dt > 0.1f ? 0.1f : 0.f;
    if (!(g_modeFov > 1.f && g_modeFov < 170.f) || fs.fovSwitch <= 0.01f) g_modeFov = target;
    else g_modeFov += (target - g_modeFov) * (1.f - expf(-dt * 3.f / fs.fovSwitch));  // ~95 % in FOVSwitchTime
    if (fabsf(g_modeFov - target) < 0.01f) g_modeFov = target;
    if (vs != g_modeWasVS) {
        g_modeWasVS = vs;
        Log("camera: FOV mode %s, %.1f -> %.1f deg over %.2f s (game: normal %.1f, param target %.1f, now %.1f, base %.1f)",
            vs ? "Vital Suit" : "on foot", g_modeFov, target, fs.fovSwitch, normal, zt, raw, g_base);
    }
    fs.fovMode = vs ? 2 : (fs.fpState == 1 && fs.fpWeight > 0.5f) ? 1 : 0;
    fs.fovNow = g_modeFov;
    fs.lp1CamFovWant = lp1 ? g_modeFov : 0.f;  // Optic 2026-11-08
    fs.lp1CamFovBase = normal;
    return g_modeFov;
}

static int __fastcall hkBlend(void* self, void* edx, BYTE* cam, float def) {
    float* fov = cam ? (float*)(cam + 0x30) : nullptr;
    if (fov && g_lastCam.is(cam) && *fov == g_scaled) *fov = g_raw;  // our write is still there: undo it
    // Visor2 2026-11-06: ViewControl::setParam (0x008E1750) starts each zoom blend from cam->mFov (ZoomControl +0x10
    // start, blend +0x14 current), and it runs outside this hook (aim, VS boarding), when mFov still holds our scaled
    // value: the game then blended from e.g. 70 instead of 45 (aiming flashed wider; boarding a VS at FOV 85 showed
    // 130 deg drifting down for 4.5 s). Put the game's own value back there too.
    if (fov && g_lastCam.is(cam)) {
        __try {
            float* z = (float*)((BYTE*)self + 0x10);
            if (z[0] == g_scaled) z[0] = g_raw;
            if (z[1] == g_scaled) z[1] = g_raw;
        } __except (EXCEPTION_EXECUTE_HANDLER) {}
    }
    int r = oBlend(self, edx, cam, def);
    float base = def;
    float want = def > 0.001f && fov && std::isfinite(*fov) ? ModeFov(self, def, *fov, &base) : 0.f;  // Visor2 2026-11-06
    feel::g_set.fpCfgFov = want > 0.f ? want : g_cfg.fov;  // Visor 2026-11-05 (feel\firstperson.cpp: FOVFirstPerson / FOV); Visor2: the mode's FOV
    if (r && fov) {
        float* aspect = (float*)(cam + 0x2C);
        if (InterlockedExchange(&g_loggedOnce, 1) == 0)
            Log("camera: gameplay FOV blend, game default %.3f, current %.3f, aspect %.4f; LPC FOV %.2f, VS %.2f", def, *fov, *aspect, g_cfg.fov, feel::g_set.fovVS);
        float raw = *fov;
        if (want > 0.f && base > 1.f && fabsf(want / base - 1.f) > 1e-4f && std::isfinite(raw) && raw > 0.f) {  // Visor2: was g_cfg.fov > 0
            float s = raw * (want / base);
            if (std::isfinite(s) && s < 170.f) {
                *fov = s;
                g_lastCam.set(cam); g_raw = raw; g_scaled = s;
                return r;
            }
        }
        g_lastCam.clear();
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
