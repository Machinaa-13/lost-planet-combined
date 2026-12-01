// LP1 camera style (Optic, 2026-11-08; Chris: "give LP1 stages LP1's camera - as an option").
// Settings > CAMERA > LP1 CAMERA STYLE: Combined / LP1 = LPC.ini [Camera] Lp1CameraStyle=0/1 (default 0, personal).
// With 1, on LP1 stages only (an LP1 stage table is loaded: camera.cpp sets g_set.lp1Stage), the gameplay camera
// (uCtrlCamera) gets LP1's own third-person camera instead of LP2's. Cutscenes (our LP1 demos and LP2's) use their
// own event cameras and never go through here. Notes: notes\engine\camera.md "LP1 camera style".
//
// Measured in real LP1 (game\LP1q through lp1door, s104, 2026-11-08; work\scratch\optic\lp1cam.py):
//  - LP1's uCtrlCamera has the same ViewControl as LP2 (+0x7B0 in LP1) with 5 parameters per view (CheckDist,
//    PosDist, TgtDist, SightMargin, CenterOfsY: no sideways offset, no FOV). The followed model's +0xEB0 points at
//    its views (5 floats each); LP1's PC camera option (cInfoGame +0x38, 0 by default) picks view 1 (view 0 = the
//    other option). uHm00 (Wayne, 0x00BA1138): view 1 = 360 360 300 80 185.
//  - Geometry: the pivot is the unit position + 185 cm up, the camera sits straight behind it along the sight (no
//    shoulder offset) and the target 300 cm ahead, all on one line: level sight = camera 185 cm above the feet,
//    level. Distance behind the pivot: CheckDist + 25 when PosDist >= CheckDist (360 / 360 -> 385), else PosDist
//    (poking 500 / 360 -> 360, 360 / 500 -> 385, 960 / 960 -> 985, 1200 / 1200 -> 1225, 200 / 200 -> 225).
//  - Pitch: a rigid orbit of radius 385 about the pivot (-30 deg: 377.5 cm up, 333.4 back), limits +-45 deg
//    (SightControl mLimitUpY / DownY 0.707); the FOV stays 50 at every pitch.
//  - Following: rigid. Running, strafing (Wayne turns, the camera doesn't), slopes: 385 / 185 every sample, no lag, no
//    auto-turn in 3 s of running sideways.
//  - FOV 50 (uCtrlCamera mDefaultFov +0x3BC). Zoom (cThinkPlayer vfunc_63-65 -> 0x00843530, table 0x00BA1300 per
//    weapon kind): the camera stays where it is and the FOV narrows (machine gun 1x / 2x / 3x, sniper 2x / 4x);
//    the last level is a first-person view (views 4 / 5: PosDist 0, CenterOfsY 165).
//  - Vital Suits: per class tables (stride 0x50: 4 views); uVs05 view 1 = 960 960 300 100 440 (985 behind, 440 up).
// LP2 (ours, Combined): 365 345 300 55 165 75 (+ Fov 45): 345 behind, 165 up, 75 cm to the side (over the shoulder),
// pitch limits 60 up / 50 down, the FOV widens with pitch (52 at -50, 60 at +60), aim = 340 325 ... Fov 28.
//
// How: LP2's position solver puts the camera exactly PosDist behind the pivot (unit + up x CenterOfsY + right x
// CenterOfsX), so we hand ViewControl mParamNow (+0xAC0) LP1's numbers converted to that rule (PosDist = LP1's
// distance, CenterOfsX 0) right before uCtrlCamera::applyViewParams (0x008E8A60, hooked in firstperson.cpp, which
// calls Lp1CamParams first), and SightControl's pitch limits (+0xD54 up / +0xD58 down, degrees) 45 / 45. The game's
// own values go back at the start of the camera's next frame (vfunc_06 0x008F82E0) and around ViewControl::setParam,
// and the game's parameter blends end at once while the style runs (LP1 never moves its camera on a zoom; LP2's blend
// step turned the view 12 deg per zoom), so switching the option off is immediate. The FOV: camera.cpp works out the mode's FOV
// (LP1 style: [Camera] FOV if set, else LP1's 50) and Lp1CamAfter writes it over the final camera FOV (no pitch
// widening), divided by the zoom: LP2's zoom ratio (ZoomControl +0x14 against the normal FOV), with LP2's first aim
// step (45 -> 28) made LP1's 2x. Put back before the next update (same pattern as first person / the free camera).
#include "feel.h"
#include "../liveunit.h"
#include "../lp2_locks.h"   // Hang 2026-11-25: Lp2LockSnap / Lp2LockFault
#include <cmath>
#include <cstring>

namespace feel {

constexpr int kVcNow = 0xAC0;          // ViewControl mParamNow (7 floats)
constexpr int kVcNext = 0xAF8;         // ViewControl mParamNext (7 floats; +0x98)
constexpr int kVcRno = 0xA64;          // ViewControl mRno (+4): 1 = a parameter blend runs
constexpr int kLimUp = 0xCF0 + 0x64;   // SightControl: pitch limit up (degrees; limitPitch 0x008E3E60 reads +0x64)
constexpr int kLimDown = 0xCF0 + 0x68; // SightControl: pitch limit down (degrees)
constexpr int kZoomFovNow = 0xDA4 + 0x14;  // ZoomControl: the blended FOV (no pitch widening in it)
constexpr int kZoomStart = 0xDA4 + 0x10;   // ZoomControl: FOV at blend start
constexpr int kFov = 0x30;             // uCamera::mFov
constexpr int kView = 0x50;            // uCtrlCamera: the driven uPlanetCamera

// LP1 view 1 (the default camera option) per followed class: CheckDist, PosDist, TgtDist, SightMargin, CenterOfsY.
// Read from LP1's exe data (uHm00 0x00BA1138, VS tables 0x00B9FD00.. from the uVsXX constructors, model +0xEB0).
struct Lp1View { const char* cls; float p[5]; };
static const Lp1View kViews[] = {
    {"uHm00", {360, 360, 300, 80, 185}},
    {"uVs00", {1010, 1010, 300, 100, 470}}, {"uVs01", {980, 980, 1000, 150, 450}}, {"uVs03", {800, 800, 1000, 200, 320}},
    {"uVs04", {960, 960, 300, 100, 440}},   {"uVs05", {960, 960, 300, 100, 440}}, {"uVs06", {360, 360, 300, 100, 175}},
    {"uVs07", {1500, 1500, 2500, 180, 390}}, {"uVs20", {960, 960, 300, 100, 570}}, {"uVs30", {980, 980, 1000, 150, 450}},
    {"uVs31", {960, 960, 300, 100, 440}},   {"uVs32", {960, 960, 300, 100, 440}}, {"uVs33", {880, 880, 1000, 180, 390}},
    {"uVs34", {980, 980, 1000, 150, 450}},  {"uVs40", {960, 960, 300, 100, 440}}, {"uVs41", {1010, 1010, 300, 100, 470}},
    {"uVs42", {880, 880, 1000, 180, 390}},  {"uVsE0", {540, 540, 1000, 150, 210}}, {"uVsE1", {350, 350, 1000, 150, 470}},
    {"uVsE2", {350, 350, 1000, 150, 470}},
};
constexpr float kLp1Limit = 45.f;  // LP1 SightControl mLimitUpY / mLimitDownY 0.707 = sin 45

static const char* ClassName(BYTE* obj) {  // getDTI = vtable slot 4; MtDTI name at +4
    Lp2LockSnap lp2snap69;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try {
        using GetDTI_t = BYTE*(__fastcall*)(void*, void*);
        BYTE* dti = ((GetDTI_t)(*(void***)obj)[4])(obj, nullptr);
        return dti ? *(const char**)(dti + 4) : nullptr;
    } __except (Lp2LockFault(GetExceptionCode(), lp2snap69, "lp1camera.cpp:69")) { return nullptr; }
}

// LiveUnit 2026-11-30: LiveRefs (liveunit.h): null once their area instance ended. A new stage's camera that got the old
// one's address was taken for the old one (no reset; RestoreFov wrote into the old view).
static LiveRef g_lcCam;          // the camera hkUpdate runs (ours)
static bool g_parOn;             // our parameters are in mParamNow
static float g_parGame[7], g_parOurs[7];
static bool g_limOn;
static float g_limGame[2];
static LiveRef g_fovView;        // the uPlanetCamera we wrote mFov into
static float g_fovGame, g_fovOurs;
static LiveRef g_viewModel;      // last followed model looked up
static const Lp1View* g_viewRow;
static void* g_viewVt;

// LP1's view -> LP2's ViewControl parameters (same geometry, LP2's solver)
static void ToLp2(const float* v, const float* game, float* out) {
    float back = v[1] >= v[0] ? v[0] + 25.f : v[1];   // LP1's distance behind the pivot (measured rule)
    out[0] = back + 20.f;      // CheckDist: LP2 keeps it 20 cm past PosDist (365 / 345)
    out[1] = back;             // PosDist
    out[2] = v[2];             // TgtDist
    out[3] = v[3];             // SightMargin (only the free reticle uses it; locked = 0 in mouse.cpp)
    out[4] = v[4];             // CenterOfsY
    out[5] = 0.f;              // CenterOfsX: LP1 has no shoulder offset
    out[6] = game[6];          // Fov: the zoom blend's own (camera.cpp / Lp1CamAfter handle the FOV)
}

static const Lp1View* ViewFor(BYTE* m) {
    if (m == g_viewModel && *(void**)m == g_viewVt) return g_viewRow;
    g_viewModel = m;
    g_viewVt = *(void**)m;
    g_viewRow = nullptr;
    if (m[0x1F] == 0x01) { g_viewRow = &kViews[0]; return g_viewRow; }   // any human you play: Wayne's camera
    const char* n = ClassName(m);
    if (n)
        for (const auto& r : kViews)
            if (!strcmp(r.cls, n)) { g_viewRow = &r; break; }
    if (!g_viewRow) g_viewRow = &kViews[5];   // a VS LP1 has no table for (LP2-only class): LP1's uVs05 (GTF-11-like)
    return g_viewRow;
}

// 1 = on foot, 2 = Vital Suit, 0 = not applied (option off, not an LP1 stage, gunner seat, other modes)
static int Applies(BYTE* cam, BYTE** model) {
    if (!g_set.lp1CamStyle || !g_set.lp1Stage) return 0;
    BYTE* m = *(BYTE**)(cam + kCamModel);
    if (!m) return 0;
    uint32_t mode = *(uint32_t*)(cam + kCamMode);
    *model = m;
    if (m[0x1F] == 0x01) return (mode == 1 || mode == 2) ? 1 : 0;   // normal / quick turn
    if (m[0x1F] == 0x02) return mode != 0x0B ? 2 : 0;               // VS (modes 1 / 14 / 16 seen), not the gunner seat
    return 0;
}

// Moving the pivot sideways (CenterOfsX 75 -> 0) would swing the look direction, since the sight point stays where it
// is: when the LP1 style starts or stops (option switched, LP1 stage entered / left, first frames of a camera) the
// sight point moves by the same amount (as first person does), so the view never turns. Only at those edges: while
// it runs, the game's own CenterOfsX changes (its aim blend) aren't shown, so following them turned the view 16 deg
// per zoom (measured). Not for CenterOfsY: mode 1 already carries the sight with the centre's height (moving it too
// tilted the view 3.8 degrees up, measured).
static bool g_wasOn;
static void MoveSight(BYTE* cam, float ddx) {
    if (ddx == 0.f) return;
    float* sp = (float*)(cam + 0xB0);    // sight point
    float* pv = (float*)(cam + 0x100);   // sight pivot
    float dx = sp[0] - pv[0], dz = sp[2] - pv[2];
    float hl = sqrtf(dx * dx + dz * dz);
    float rx = hl > 0.01f ? -dz / hl : 0.f, rz = hl > 0.01f ? dx / hl : 0.f;  // right (firstperson.cpp's convention)
    sp[0] += rx * ddx;
    sp[2] += rz * ddx;
}

void Lp1CamParams(BYTE* cam) {  // firstperson.cpp hkViewParams, before the game's 0x008E8A60
    if (!cam || cam != g_lcCam) return;
    BYTE* m = nullptr;
    int kind = Applies(cam, &m);
    g_set.lp1CamOn = (uint8_t)kind;
    if (!kind) {
        if (g_wasOn) MoveSight(cam, ((float*)(cam + kVcNow))[5]);   // back to the game's pivot
        g_wasOn = false;
        return;
    }
    float* P = (float*)(cam + kVcNow);
    if (!g_parOn) memcpy(g_parGame, P, sizeof g_parGame);
    else if (memcmp(P, g_parOurs, sizeof g_parOurs)) memcpy(g_parGame, P, sizeof g_parGame);  // the game set new ones
    // A ViewControl blend (aim / zoom, dash, boarding: mRno +0xA64 = 1) is stepped inside applyViewParams
    // (FUN_008DD500: mParamNow = mParamOld -> mParamNext) and the camera then turns the sight by the pivot's move: from
    // our CenterOfsX 0 / CenterOfsY 185 to the game's 75 / 165 that was ~12 deg left and 0.5 deg up per zoom
    // (measured, door lp1cam.dbg bisect). LP1 doesn't move its camera on a zoom, so while the LP1 style runs the
    // game's blend ends at once: its values are its target (mParamNext +0xAF8), which only matter when you switch
    // back to Combined.
    if (!(g_set.lp1CamDbg & 16) && *(uint32_t*)(cam + kVcRno) == 1) {
        memcpy(g_parGame, cam + kVcNext, sizeof g_parGame);
        *(uint32_t*)(cam + kVcRno) = 0;
        *(float*)(cam + kVcRno + 8) = 0.f;    // timer max / now
        *(float*)(cam + kVcRno + 12) = 0.f;
    }
    const Lp1View* v = ViewFor(m);
    ToLp2(v->p, g_parGame, g_parOurs);
    if (g_set.lp1CamDbg & 2) memcpy(g_parOurs, g_parGame, sizeof g_parOurs);
    memcpy(P, g_parOurs, sizeof g_parOurs);
    memcpy(g_set.lp1CamParam, g_parOurs, sizeof g_parOurs);
    if (!g_wasOn && !(g_set.lp1CamDbg & 8)) MoveSight(cam, g_parOurs[5] - g_parGame[5]);
    g_wasOn = true;
    g_parOn = true;
    float* L = (float*)(cam + kLimUp);
    if (!g_limOn || L[0] != kLp1Limit || L[1] != kLp1Limit) { g_limGame[0] = L[0]; g_limGame[1] = L[1]; }
    if (!(g_set.lp1CamDbg & 4)) { L[0] = L[1] = kLp1Limit; g_limOn = true; }
}

static void RestoreFov(BYTE* cam) {
    if (!g_fovView) return;
    __try {
        float* f = (float*)(g_fovView + kFov);
        if (*f == g_fovOurs) *f = g_fovGame;
        // a zoom blend started since our write (ViewControl::setParam copies mFov into ZoomControl +0x10 / +0x14)
        // must start from the game's value, not ours
        if (cam) {
            float* z = (float*)(cam + kZoomStart);
            if (z[0] == g_fovOurs) z[0] = g_fovGame;
            if (z[1] == g_fovOurs) z[1] = g_fovGame;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    g_fovView = nullptr;
}

void Lp1CamBefore(BYTE* cam) {  // rebuild.cpp hkUpdate, before the game's update
    if (cam != g_lcCam) { g_wasOn = false; g_parOn = g_limOn = false; g_fovView = nullptr; g_viewModel = nullptr; }  // a new camera
    g_lcCam = cam;
    RestoreFov(cam);
}

// LP2's aim zoom ratio r (normal FOV / zoomed FOV: 45 / 28 = 1.607 for the first aim step) -> LP1's zoom: the first
// step is LP1's 2x (machine gun), deeper zooms keep LP2's steps on top of that.
static float Lp1Zoom(float r) {
    if (!(r > 1.001f)) return 1.f;
    float k = (r - 1.f) / 0.6071f;
    if (k > 1.f) k = 1.f;
    return r * (1.f + (2.f / 1.6071f - 1.f) * k);
}

// The game's ViewControl parameters and pitch limits go back at the start of the camera's next frame (uCtrlCamera::
// vfunc_06 0x008F82E0), not at the end of the update 0x008EA630: vfunc_06 runs more of the camera after the update
// (FUN_008EAC60 / 008EADC0 / 008F3BD0 / the centre shift 0x008E1910 ...), and with LP2's CenterOfsX back in there
// every zoom turned the view ~12 deg (measured).
static void RestoreParams(BYTE* cam) {
    if (g_parOn) {
        float* P = (float*)(cam + kVcNow);
        if (!memcmp(P, g_parOurs, sizeof g_parOurs)) memcpy(P, g_parGame, sizeof g_parGame);  // else the game set new ones
        g_parOn = false;
    }
    if (g_limOn) {
        float* L = (float*)(cam + kLimUp);
        if (L[0] == kLp1Limit && L[1] == kLp1Limit) { L[0] = g_limGame[0]; L[1] = g_limGame[1]; }
        g_limOn = false;
    }
}

void Lp1CamAfter(BYTE* cam) {  // rebuild.cpp hkUpdate, after the game's update and first person
    if (!cam) return;
    g_set.lp1CamFov = 0.f;
    if (!g_set.lp1CamOn || !g_set.lp1Stage || !g_set.lp1CamStyle) return;
    if (g_set.fpState == 1 && g_set.fpWeight > 0.f) return;    // first person has its own FOV
    if (g_set.lp1CamDbg & 1) return;
    float want = g_set.lp1CamFovWant;
    BYTE* view = *(BYTE**)(cam + kView);
    if (!view || !(want > 1.f && want < 170.f)) return;
    float base = g_set.lp1CamFovBase;                          // the game's FOV with no zoom (45 on foot, 32 uVs05)
    float zn = *(float*)(cam + kZoomFovNow);
    float r = base > 1.f && zn > 1.f && zn < 170.f ? base / zn : 1.f;
    float f = want / Lp1Zoom(r);
    if (!(f > 1.f && f < 170.f)) return;
    float* vf = (float*)(view + kFov);
    g_fovView = view; g_fovGame = *vf; g_fovOurs = f;
    *vf = f;
    g_set.lp1CamFov = f;
}

// uCtrlCamera::ViewControl::setParam 0x008E1750 (__thiscall on ViewControl = camera + 0xA60; (uCtrlCamera*, float
// params[7], float blend, char adjustSight); RET 0x10). It copies mParamNow into mParamOld to blend from, and with
// adjustSight set the camera turns the sight by the Old -> Next pivot difference. Called inside the camera update
// (aim / zoom, dash, boarding), i.e. while our LP1 numbers are in mParamNow: around the call mParamNow holds the
// game's own values (its blend starts from them), and ours go back in afterwards. adjustSight is dropped while the
// LP1 style runs: our pivot doesn't move on a zoom, but the game's sight adjust still turned the view by its own
// pivot change (CenterOfsX 75 vs ours 0): ~12 deg per zoom, measured.
using SetParam_t = unsigned(__fastcall*)(BYTE* vc, void* edx, BYTE* cam, float* params, float blend, char adjust);
static SetParam_t oSetParam;
static unsigned __fastcall hkSetParam(BYTE* vc, void* edx, BYTE* cam, float* params, float blend, char adjust) {
    bool ours = false;
    float* P = nullptr;
    __try {
        if (cam && cam == g_lcCam && vc == cam + 0xA60 && g_set.lp1CamOn && g_set.lp1CamStyle && g_set.lp1Stage) {
            adjust = 0;
            P = (float*)(cam + kVcNow);
            if (g_parOn && !memcmp(P, g_parOurs, sizeof g_parOurs)) { memcpy(P, g_parGame, sizeof g_parGame); ours = true; }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) { ours = false; }
    unsigned r = oSetParam(vc, edx, cam, params, blend, adjust);
    if (ours) {
        __try {
            memcpy(g_parGame, P, sizeof g_parGame);   // blend 0: the new values at once; else the game's unchanged
            memcpy(P, g_parOurs, sizeof g_parOurs);
        } __except (EXCEPTION_EXECUTE_HANDLER) {}
    }
    return r;
}

using Frame_t = void(__fastcall*)(BYTE* cam, void* edx);
static Frame_t oFrame;
static void __fastcall hkFrame(BYTE* cam, void* edx) {  // uCtrlCamera::vfunc_06 0x008F82E0, thiscall, plain RET
    if (cam && cam == g_lcCam) __try { RestoreParams(cam); } __except (EXCEPTION_EXECUTE_HANDLER) {}
    oFrame(cam, edx);
}

void Lp1CameraInstall() {
    HookCode((void*)0x008F82E0, (void*)hkFrame, (void**)&oFrame,
             "uCtrlCamera::vfunc_06 frame 0x008F82E0 (LP1 camera style: the game's parameters back first)");
    HookCode((void*)0x008E1750, (void*)hkSetParam, (void**)&oSetParam,
             "uCtrlCamera::ViewControl::setParam 0x008E1750 (LP1 camera style: the game's own values around it)");
    Log("feel: Lp1CameraStyle=%d (LP1's camera on LP1 stages)", g_set.lp1CamStyle);
}

}  // namespace feel

// rebuild.cpp hkUpdate (plain functions, like FirstPersonBefore / After)
void Lp1CameraBefore(void* ctrlCamera) {
    __try { feel::Lp1CamBefore((BYTE*)ctrlCamera); } __except (EXCEPTION_EXECUTE_HANDLER) {}
}
void Lp1CameraAfter(void* ctrlCamera) {
    __try { feel::Lp1CamAfter((BYTE*)ctrlCamera); } __except (EXCEPTION_EXECUTE_HANDLER) {}
}
