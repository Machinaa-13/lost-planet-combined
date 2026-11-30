// First-person camera, prototype (Visor, 2026-11-05; Chris: "can we work on the first-person mode?").
// Notes: notes\engine\camera.md "First person (Visor)". Switches: LPC.ini [Feel] FirstPerson=0/1 (personal setting),
// [Controls] FirstPersonKey=B (toggle in gameplay, 0/None = unbound), [Camera] FOVFirstPerson (0 = same as FOV),
// [Feel] FirstPersonUp / FirstPersonForward / FirstPersonBlend / FirstPersonSmooth / FirstPersonNear /
// FirstPersonBody / FirstPersonHideBack. Settings > CAMERA has the rows; door: feel.firstPerson, fp.*.
//
// How it works (all local to this PC; nothing goes over the network):
//  - Camera. The gameplay camera (uCtrlCamera, update 0x008EA630, rebuild.cpp hkUpdate) runs as always: the mouse
//    turns its sight (feel\mouse.cpp: raw counts, locked reticle), so the look direction is the game's own. Right
//    after its update we move the driven uPlanetCamera (+0x50) to your eyes: the head joint (bone ID 11) of your
//    character, + FirstPersonUp cm up, + FirstPersonForward cm along the horizontal look direction, looking along
//    the sight direction (sight +0xB0 minus pivot +0x100: steady near walls, where the third-person camera's own
//    pos -> target swings up to 8 degrees, camera.md). Everything that reads the camera later in the frame (the
//    renderer, the shot / aim ray, the HUD's projection, camera-relative movement) sees the first-person pose.
//    Before the next update the game's own pos / up / target / FOV / near plane are put back, so its follow
//    camera, collision push and FOV blend never see our values (same pattern as camera.cpp / dev\freecam.cpp).
//  - FOV. The game's FOV after camera.cpp's scaling (zoom / aim transitions included) times FOVFirstPerson / FOV.
//  - Your own head. cCustomParts::uCustomModel::vfunc_09 (0x00F5D250, the part draw, __thiscall(draw ctx), RET 4)
//    skips your character's head part (and the backpack with FirstPersonHideBack) in viewport 0 while the view is
//    in first person. A party human is 5 part units (hd, bd, bk, lg, status symbol; uCoord::mpParent +0x24 = the
//    human); the slot comes from the part model's file name (`..._hd`, `hd2600`). Other players' screens draw their
//    own copy of you: they still see your whole model.
//  - Your own body. The camera fades the model it follows when it gets close (FUN_008E51F0 writes the human's
//    per-viewport transparency +0x1188; the part draw copies it). FirstPersonBody=1 keeps it at 1 (solid arms,
//    body and legs when you look down), 0 = LP2's fade.
//  - Automatic third person (blend FirstPersonBlend s, real time): rolls, grapple (fire / pull / hang / climb),
//    climbing, Vital Suits (the camera follows a category-02 unit) and boarding, emotes, every action mode other
//    than 0 (moving), 1 (melee) and 2 (actions), i.e. knockdowns / damage / death, life 0, cutscenes (viewport 0
//    shows another camera), and camera modes other than 1 / 2 (gunner seats).
//  - Frame rate: the blend uses QPC seconds; the head smoothing (Visor2: and the steady eye) game seconds; the look
//    direction is the game's sight.
//  - Visor2 2026-11-06 (Chris: "a lot of bobbing, adjust the viewmodel, FPS and TPS FOV"): the eye is a steady point
//    (low-passed head offset in the body frame + FirstPersonBob of the step motion), [Feel] FirstPersonViewX / Y / Z
//    move arms + gun in view (by moving the eye the other way: LP2 has one world model), FirstPersonNear 0 = auto
//    (5 cm when looking up, against the stock clipping), FOV per mode in camera.cpp (FOV / FOVFirstPerson /
//    FOVVitalSuit). Door: fp.eyeRel / fp.headRel / fp.near / fov.mode / fov.now.
#include "feel.h"
#include "../liveunit.h"
#include <cmath>
#include <cstdio>
#include <cstring>

namespace feel {

// ---- game addresses (LP2DX11.exe 2010-08-03, unwrapped); ret n checked
constexpr uintptr_t kPartDraw = 0x00F5D250;   // cCustomParts::uCustomModel::vfunc_09, __thiscall(draw ctx), RET 4 (both exits)
constexpr uintptr_t kCharDraw = 0x009B1F00;   // uCharacter::vfunc_09 (weapons' draw), __thiscall(draw ctx), RET 4
constexpr uintptr_t kViewParams = 0x008E8A60; // uCtrlCamera: mParamNow -> TgtDist / CheckDist / pivot offset (+0x110), ecx = camera, plain RET
constexpr uintptr_t kLifeGet = 0x009B6F80;    // uCharacterBase mLife getter, __thiscall, returns float (st0)
// uCtrlCamera
constexpr int kCamView = 0x50;       // driven uPlanetCamera*
constexpr int kCamSightPt = 0xB0;    // sight point (the third-person target)
constexpr int kCamPivot = 0x100;     // sight pivot
constexpr int kCamDefFov = 0x22C;    // mDefaultFov
constexpr int kCamParam = 0xAC0;     // ViewControl mParamNow: CheckDist, PosDist, TgtDist, SightMargin, CenterOfsY, CenterOfsX, Fov
// uCamera
constexpr int kVNear = 0x28, kVFov = 0x30, kVPos = 0x40, kVUp = 0x50, kVTarget = 0x60;
// units
constexpr int kUPos = 0x30;          // uCoord::mPos
constexpr int kUParent = 0x24;       // uCoord::mpParent
constexpr int kUWmat = 0xA0;         // uCoord::mWmat (4x4, rows = axes; Visor2 2026-11-06: body frame of the steady eye)
constexpr int kJointN = 0x250, kJoints = 0x254;  // uModel joint count / array (0x90 each; +4 byte 3 bone ID, +0x80 world pos)
constexpr int kAct = 0xB78;          // mActNo (mode, step)
constexpr int kStatus = 0xCC0;       // mStatus (low dword)
constexpr int kFade = 0x1188;        // per-viewport transparency (f32[3]) written by the camera
constexpr int kPartModel = 0xE0;     // uBaseModel::mpModel (resource; path at +4)

using PartDraw_t = void(__fastcall*)(BYTE* self, void* edx, BYTE* ctx);
static PartDraw_t oPartDraw;

// ---- state (main thread unless noted)
// LiveUnit 2026-11-30: the unit caches below are LiveRefs (liveunit.h): null once their area instance ended, so a new
// stage's unit at an old address is not "yours" (head hidden, fade written, view restored) before the next update
static LiveRef g_hideFor;            // the human whose head we skip (read by the draw, any thread)
static volatile bool g_hideBack;
static volatile bool g_solid;        // FirstPersonBody: your parts and weapons drawn without the near-camera fade
static float g_w;                    // blend weight 0 third .. 1 first
static double g_lastT;
static LiveRef g_model;              // the human of the last frame
static float g_rel[3];               // smoothed head offset from the unit position
static bool g_relOk;
// Visor2 2026-11-06: the steady eye. The head joint bobs and sways with every step of the run cycle; the eye now
// follows a low-passed copy of the head's offset from your character's position, taken in the body's frame (so
// turning doesn't smear it), and only [Feel] FirstPersonBob of the rest (the step motion). Real height changes
// (crouch, landing, a lean) get through: big offsets (> 10 cm up, > 15 cm sideways) are followed 4x faster.
static float g_b1[3], g_b2[3];       // two-stage low-pass of the head offset, body frame (right, up, forward)
static float g_bf[2];                // smoothed body forward (x, z)
static bool g_baseOk;
static float g_eyeRel[3];            // steady eye offset from the unit position, world axes (no Up / Forward / View offsets)
static int g_headIdx = -1;
static BYTE* g_headArr;
static bool g_keyPrev;
static const char* g_lastReason = "";
// what we wrote over (restored before the next update)
static LiveRef g_wroteView;
static float g_gPos[4], g_gUp[4], g_gTarget[4], g_gFov, g_gNear, g_oFov, g_oNear;
static bool g_wroteFov, g_wroteNear;
// the game's own camera steered to your eyes (ViewControl parameters; see the comment at hkViewParams)
static LiveRef g_cam;                // the gameplay uCtrlCamera of the last update
static bool g_parFirst, g_parOn;
static float g_parGame[7], g_parOurs[7];
static float g_dX, g_dY;             // our change to CenterOfsX / CenterOfsY in effect (for the sight compensation)

static float Clamp01(float x) { return x < 0.f ? 0.f : x > 1.f ? 1.f : x; }

static int HeadJoint(BYTE* m) {
    BYTE* arr = *(BYTE**)(m + kJoints);
    int n = *(uint16_t*)(m + kJointN);
    if (!arr || n <= 0 || n > 256) return -1;
    if (arr == g_headArr && g_headIdx >= 0 && g_headIdx < n) return g_headIdx;
    g_headArr = arr; g_headIdx = -1;
    for (int i = 0; i < n; i++)
        if (arr[i * 0x90 + 7] == 11) { g_headIdx = i; break; }  // +4 u32, byte 3 = bone ID; 11 = head
    return g_headIdx;
}

static float Life(BYTE* m) {
    using Get_t = float(__fastcall*)(BYTE*, void*);
    return ((Get_t)kLifeGet)(m, nullptr);
}

// why the view goes to third person now (nullptr = first person is fine)
static const char* ThirdReason(BYTE* cam, BYTE* view, BYTE* m, uint32_t* actOut) {
    if (!m) return "no model";
    uint8_t cat = m[0x1F];
    if (cat == 0x02) return "vital suit";
    if (cat != 0x01) return "not a human";
    BYTE* sc = *(BYTE**)0x018D0CDC;  // g_sCamera: viewport 0 camera at +0x30 + 4
    if (!sc || *(BYTE**)(sc + 0x34) != view) return "cutscene";
    uint32_t mode = *(uint32_t*)(cam + kCamMode);
    if (mode != 1 && mode != 2) return "camera mode";
    uint8_t am = m[kAct], as = m[kAct + 1];
    *actOut = am | (as << 8);
    uint32_t st = *(uint32_t*)(m + kStatus);
    if (am == 0) {
        switch (as) {
            case 0x0D: case 0x51: return "roll";
            case 0x25: case 0x26: case 0x27: case 0x28: case 0x2B: case 0x2C: return "grapple";
            case 0x38: case 0x39: case 0x3A: case 0x3B: return "climb";
            case 0x41: case 0x42: case 0x43: case 0x44: case 0x49: return "hang";
        }
        if (st & 0xC00000) return "grapple";  // 0x400000 wire out / pulling, 0x800000 anchored (hang)
    } else if (am == 2) {
        if (as == 0x00 || as == 0x01) return "boarding";
        if ((as >= 0x0F && as <= 0x12) || (as >= 0x22 && as <= 0x25)) return "emote";
    } else if (am != 1) {
        return "knockdown / damage";
    }
    float life = 1.f;
    __try { life = Life(m); } __except (EXCEPTION_EXECUTE_HANDLER) {}
    if (!(life > 0.f)) return "dead";
    return nullptr;
}

static bool Focused() {
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    return pid == GetCurrentProcessId() && !OverlayOpen();
}

static void SaveFlag(bool on) {
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    WritePrivateProfileStringW(L"Feel", L"FirstPerson", on ? L"1" : L"0", ini.c_str());
}

static void Restore(BYTE* view) {
    if (!g_wroteView) return;
    if (view == g_wroteView) {
        memcpy(view + kVPos, g_gPos, 16);
        memcpy(view + kVUp, g_gUp, 16);
        memcpy(view + kVTarget, g_gTarget, 16);
        if (g_wroteFov && *(float*)(view + kVFov) == g_oFov) *(float*)(view + kVFov) = g_gFov;
        if (g_wroteNear && *(float*)(view + kVNear) == g_oNear) *(float*)(view + kVNear) = g_gNear;
    }
    g_wroteView = nullptr;
    g_wroteFov = g_wroteNear = false;
}

void FirstPersonBefore(BYTE* cam) {
    BYTE* view = cam ? *(BYTE**)(cam + kCamView) : nullptr;
    // Visor2 2026-11-06: a zoom blend started since our write (ViewControl::setParam copies mFov into ZoomControl
    // +0x10 / +0x14) starts from our first-person FOV: give it the game's (camera.cpp then does the same for its own)
    if (view && g_wroteView == view && g_wroteFov) {
        float* z = (float*)(cam + 0xDA4 + 0x10);
        if (z[0] == g_oFov) z[0] = g_gFov;
        if (z[1] == g_oFov) z[1] = g_gFov;
    }
    Restore(view);
    g_cam = cam;
    g_parFirst = true;
}

// 0x008E8A60 (uCtrlCamera, ecx = camera, plain RET) turns ViewControl mParamNow into the values the rest of the
// camera update uses: TgtDist -> +0x214, CheckDist -> +0xBD8, CenterOfsX / Y -> the pivot offset +0x110 (right x OfsX
// + up x OfsY); the position solver later reads PosDist from mParamNow itself. The aim ray (the hit point the
// shots go to, uCtrlCamera +0x140 = player record +0x484) is cast from the game's own camera, so for shots to go
// where the first-person reticle is, the game's camera itself has to sit at your eyes: while first person blends in
// we lerp PosDist, CheckDist, SightMargin and CenterOfsX to 0 and CenterOfsY to your eye height (head joint + Up)
// for this update, and put the game's values back after it (the ViewControl blend keeps working on its own values).
// Moving the pivot sideways would swing the look direction (the sight point stays where it is), so the sight
// point is moved by the same amount: the direction you look in never changes when first person switches.
using ViewParams_t = void(__fastcall*)(BYTE* cam, void* edx);
static ViewParams_t oViewParams;
static void SteerParams(BYTE* cam) {
    Settings& s = g_set;
    float* P = (float*)(cam + kCamParam);
    float k = g_w * g_w * (3.f - 2.f * g_w);
    BYTE* m = *(BYTE**)(cam + kCamModel);
    bool want = k > 0.f && g_relOk && g_baseOk && m && m == g_model && m[0x1F] == 0x01;  // Visor2: steady eye ready
    float nx = 0.f, ny = 0.f;
    float* sp = (float*)(cam + kCamSightPt);
    float* pv = (float*)(cam + kCamPivot);
    float dx = sp[0] - pv[0], dz = sp[2] - pv[2];
    float hl = sqrtf(dx * dx + dz * dz);
    float rx = hl > 0.01f ? -dz / hl : 0.f, rz = hl > 0.01f ? dx / hl : 0.f;  // right: facing -z, +x is on your right
    if (want) {
        if (g_parFirst || memcmp(P, g_parOurs, sizeof g_parOurs)) memcpy(g_parGame, P, sizeof g_parGame);
        g_parFirst = false;
        const float* G = g_parGame;
        float Q[7];
        memcpy(Q, G, sizeof Q);
        Q[0] = G[0] * (1.f - k);                       // CheckDist (collision push)
        Q[1] = G[1] * (1.f - k);                       // PosDist: camera at the pivot
        Q[3] = G[3] * (1.f - k);                       // SightMargin
        // Visor2 2026-11-06: the steady eye (g_eyeRel) and the viewmodel offsets, the same point the view is drawn from
        Q[4] = G[4] + (g_eyeRel[1] + s.fpUp - s.fpViewY - G[4]) * k;  // CenterOfsY: your eye height
        float side = g_eyeRel[0] * rx + g_eyeRel[2] * rz - s.fpViewX;  // your eye's sideways offset from the unit position
        Q[5] = G[5] + (side - G[5]) * k;               // CenterOfsX: no shoulder offset, the pivot under your eyes
        nx = Q[5] - G[5]; ny = Q[4] - G[4];
        memcpy(P, Q, sizeof Q);
        memcpy(g_parOurs, Q, sizeof Q);
        g_parOn = true;
    }
    float ddx = nx - g_dX, ddy = ny - g_dY;
    if (ddx != 0.f || ddy != 0.f) {  // move the sight with the pivot: the look direction stays
        sp[0] += rx * ddx;
        sp[2] += rz * ddx;
        sp[1] += ddy;
    }
    g_dX = nx; g_dY = ny;
}
void Lp1CamParams(BYTE* cam);  // Optic 2026-11-08: lp1camera.cpp (LP1 camera style), before first person's steering
static void __fastcall hkViewParams(BYTE* cam, void* edx) {
    __try { Lp1CamParams(cam); } __except (EXCEPTION_EXECUTE_HANDLER) {}
    if (cam && cam == g_cam) __try { SteerParams(cam); } __except (EXCEPTION_EXECUTE_HANDLER) {}
    oViewParams(cam, edx);
}
static void UnsteerParams(BYTE* cam) {
    if (!g_parOn) return;
    float* P = (float*)(cam + kCamParam);
    if (!memcmp(P, g_parOurs, sizeof g_parOurs)) memcpy(P, g_parGame, sizeof g_parGame);  // else the game set new ones
    g_parOn = false;
}

void FirstPersonAfter(BYTE* cam) {
    Settings& s = g_set;
    double now = Now();
    float dt = g_lastT > 0.0 ? (float)(now - g_lastT) : 0.f;
    g_lastT = now;
    if (dt < 0.f || dt > 0.25f) dt = 0.f;
    UnsteerParams(cam);
    BYTE* view = *(BYTE**)(cam + kCamView);
    BYTE* m = *(BYTE**)(cam + kCamModel);
    if (!view) { g_hideFor = nullptr; return; }

    // the toggle key (gameplay only: this runs in the camera update)
    bool down = s.fpKey > 0 && s.fpKey < 256 && Focused() && (GetAsyncKeyState(s.fpKey) & 0x8000) != 0;
    if (down && !g_keyPrev) {
        s.firstPerson = !s.firstPerson;
        SaveFlag(s.firstPerson);
        Log("feel: first person %s (key)", s.firstPerson ? "on" : "off");
    }
    g_keyPrev = down;

    uint32_t act = 0;
    const char* why = s.firstPerson ? ThirdReason(cam, view, m, &act) : "off";
    if (why != g_lastReason) {
        if (s.diagnostics) Log("feel: first person -> %s (act %02X%02X, model cat %02X)", why ? why : "first person",
                               act & 0xFF, act >> 8, m ? m[0x1F] : 0xFF);
        g_lastReason = why;
        if (why) strncpy_s(s.fpReason, why, _TRUNCATE); else strncpy_s(s.fpReason, "first person", _TRUNCATE);
    }
    s.fpAct = act;
    float bt = s.fpBlend > 0.01f ? s.fpBlend : 0.01f;
    if (!why) g_w = Clamp01(g_w + dt / bt);
    else if (!strcmp(why, "cutscene") || !strcmp(why, "no model")) g_w = 0.f;  // nothing to blend from
    else g_w = Clamp01(g_w - dt / bt);
    s.fpWeight = g_w;
    s.fpState = !s.firstPerson ? 0 : why ? 2 : 1;
    if (m != g_model) { g_model = m; g_relOk = false; g_baseOk = false; g_headIdx = -1; g_headArr = nullptr; }

    if (g_w <= 0.f || !m) { g_hideFor = nullptr; g_relOk = false; g_baseOk = false; return; }
    int hj = HeadJoint(m);
    if (hj < 0) { g_hideFor = nullptr; g_w = 0.f; return; }

    // Visor2 2026-11-06: the filters run on game time (sMain mDeltaTime / mFps), so `time pause` / `time step` and
    // slow motion see the same eye as real play; the switch blend above stays on real time
    float gdt = 0.f;
    {
        float fps = MainFps(), md = MainDelta();
        if (fps > 1.f && md >= 0.f && md < 10.f) gdt = md / fps; else gdt = dt;
        if (gdt > 0.25f) gdt = 0.25f;
    }
    float* up = (float*)(m + kUPos);
    float* head = (float*)(*(BYTE**)(m + kJoints) + hj * 0x90 + 0x80);
    float rel[3] = {head[0] - up[0], head[1] - up[1], head[2] - up[2]};
    if (!(fabsf(rel[0]) < 300.f && fabsf(rel[1]) < 300.f && fabsf(rel[2]) < 300.f)) { g_hideFor = nullptr; return; }
    float a = s.fpSmooth > 0.001f ? 1.f - expf(-gdt / s.fpSmooth) : 1.f;
    if (!g_relOk) { memcpy(g_rel, rel, sizeof rel); g_relOk = true; }
    else for (int i = 0; i < 3; i++) g_rel[i] += (rel[i] - g_rel[i]) * a;

    // Visor2 2026-11-06: steady eye. Body frame from the unit's world matrix (uCoord::mWmat +0xA0, rows = axes):
    // forward = row 2, flattened, and SMOOTHED (time constant 0.25 s): LP2's run / sprint cycle swings the body's yaw
    // every stride, and the head sits ~40-50 cm ahead of the unit position while sprinting, so a raw body frame
    // swung the eye ~15 cm sideways per stride (Chris 2026-11-06: "looks like the camera is trying to switch
    // positions"; trace.py: act 001D, state 1 / weight 1 throughout, no third-person switch). Real turns still follow.
    {
        const float* W = (const float*)(m + kUWmat);
        float fx0 = W[8], fz0 = W[10];
        float fl = sqrtf(fx0 * fx0 + fz0 * fz0);
        if (fl > 1e-3f) { fx0 /= fl; fz0 /= fl; } else { fx0 = 0.f; fz0 = 1.f; }
        if (!g_baseOk) { g_bf[0] = fx0; g_bf[1] = fz0; }
        else if (gdt > 0.f) {
            float ay = 1.f - expf(-gdt / 0.25f);
            g_bf[0] += (fx0 - g_bf[0]) * ay; g_bf[1] += (fz0 - g_bf[1]) * ay;
            float bl = sqrtf(g_bf[0] * g_bf[0] + g_bf[1] * g_bf[1]);
            if (bl > 1e-3f) { g_bf[0] /= bl; g_bf[1] /= bl; } else { g_bf[0] = fx0; g_bf[1] = fz0; }
        }
        float F[3] = {g_bf[0], 0.f, g_bf[1]}, R[3] = {g_bf[1], 0.f, -g_bf[0]};  // right = row 0 of a yaw-only matrix
        float loc[3] = {g_rel[0] * R[0] + g_rel[2] * R[2], g_rel[1], g_rel[0] * F[0] + g_rel[2] * F[2]};
        if (!g_baseOk) { memcpy(g_b1, loc, sizeof loc); memcpy(g_b2, loc, sizeof loc); g_baseOk = true; }
        float T = s.fpSteady;
        float e[3];
        for (int i = 0; i < 3; i++) {
            if (T > 0.001f && gdt > 0.f) {
                float thr = i == 1 ? 10.f : 15.f;
                float tt = fabsf(loc[i] - g_b2[i]) > thr ? T * 0.25f : T;
                float ai = 1.f - expf(-gdt / tt);
                g_b1[i] += (loc[i] - g_b1[i]) * ai;
                g_b2[i] += (g_b1[i] - g_b2[i]) * ai;
            } else if (T <= 0.001f) {
                g_b1[i] = g_b2[i] = loc[i];
            }
            float bob = Clamp01(s.fpBob);
            e[i] = g_b2[i] + (loc[i] - g_b2[i]) * bob;
            s.fpHeadRel[i] = loc[i];
            s.fpEyeRel[i] = e[i];
        }
        g_eyeRel[0] = R[0] * e[0] + F[0] * e[2];
        g_eyeRel[1] = e[1];
        g_eyeRel[2] = R[2] * e[0] + F[2] * e[2];
    }

    // the look direction: the sight (what the mouse turns)
    float* sp = (float*)(cam + kCamSightPt);
    float* pv = (float*)(cam + kCamPivot);
    float* gp = (float*)(view + kVPos);
    float* gt = (float*)(view + kVTarget);
    float d[3] = {sp[0] - pv[0], sp[1] - pv[1], sp[2] - pv[2]};
    float l = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    if (!(l > 1.f)) { for (int i = 0; i < 3; i++) d[i] = gt[i] - gp[i]; l = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]); }
    if (!(l > 1.f)) { g_hideFor = nullptr; return; }
    for (int i = 0; i < 3; i++) d[i] /= l;
    float hl = sqrtf(d[0] * d[0] + d[2] * d[2]);
    float fx = hl > 0.01f ? d[0] / hl : 0.f, fz = hl > 0.01f ? d[2] / hl : 0.f;
    // Visor2 2026-11-06: steady eye + viewmodel offsets (right = (-fz, fx), as in SteerParams). LP2 draws one world
    // model (arms, gun, body), so "move the gun in view" = move the eye the other way.
    float fwd = s.fpForward - s.fpViewZ, rgt = -s.fpViewX, upo = s.fpUp - s.fpViewY;
    float eye[3] = {up[0] + g_eyeRel[0] + fx * fwd - fz * rgt, up[1] + g_eyeRel[1] + upo,
                    up[2] + g_eyeRel[2] + fz * fwd + fx * rgt};
    float dist = 0.f;
    for (int i = 0; i < 3; i++) dist += (gt[i] - gp[i]) * (gt[i] - gp[i]);
    dist = sqrtf(dist);
    if (dist < 100.f) dist = 100.f;

    // save the game's camera, then write ours
    memcpy(g_gPos, view + kVPos, 16);
    memcpy(g_gUp, view + kVUp, 16);
    memcpy(g_gTarget, view + kVTarget, 16);
    g_gFov = *(float*)(view + kVFov);
    g_gNear = *(float*)(view + kVNear);
    g_wroteView = view;
    float k = g_w * g_w * (3.f - 2.f * g_w);  // smoothstep
    float* vp = (float*)(view + kVPos);
    float* vt = (float*)(view + kVTarget);
    float* vu = (float*)(view + kVUp);
    // position and direction blend separately (blending two targets at different distances swings the view)
    float gd[3] = {g_gTarget[0] - g_gPos[0], g_gTarget[1] - g_gPos[1], g_gTarget[2] - g_gPos[2]};
    float gl = sqrtf(gd[0] * gd[0] + gd[1] * gd[1] + gd[2] * gd[2]);
    if (gl > 1.f) for (int i = 0; i < 3; i++) gd[i] /= gl; else memcpy(gd, d, sizeof gd);
    float bd[3], bl = 0.f;
    for (int i = 0; i < 3; i++) { bd[i] = gd[i] + (d[i] - gd[i]) * k; bl += bd[i] * bd[i]; }
    bl = sqrtf(bl);
    if (!(bl > 0.01f)) { memcpy(bd, d, sizeof bd); bl = 1.f; }
    for (int i = 0; i < 3; i++) {
        vp[i] = g_gPos[i] + (eye[i] - g_gPos[i]) * k;
        vt[i] = vp[i] + bd[i] / bl * dist;
    }
    vu[0] = 0.f; vu[1] = 1.f; vu[2] = 0.f;
    float base = s.fpCfgFov > 0.f ? s.fpCfgFov : *(float*)(cam + kCamDefFov);
    if (s.fpFov > 1.f && base > 1.f && g_gFov > 1.f) {
        float f = g_gFov * s.fpFov / base;
        f = g_gFov + (f - g_gFov) * k;
        if (f > 5.f && f < 170.f) { *(float*)(view + kVFov) = f; g_oFov = f; g_wroteFov = true; }
        s.fovNow = base + (s.fpFov - base) * k;  // Visor2 2026-11-06 (door fov.now)
    }
    // Visor2 2026-11-06: near plane. FirstPersonNear > 0 = fixed cm; 0 = auto: the game's while you look level, easing
    // down to 5 cm between 10 and 35 degrees up (the raised gun's stock comes close to the eye there); < 0 = the game's.
    float nearNow = g_gNear;
    if (s.fpNear > 0.5f) nearNow = s.fpNear;
    else if (s.fpNear > -0.5f && g_gNear > 5.f) {
        float t = Clamp01((d[1] - 0.1736f) / (0.5736f - 0.1736f));  // sin 10 deg .. sin 35 deg
        t = t * t * (3.f - 2.f * t);
        nearNow = g_gNear + (5.f - g_gNear) * t;
    }
    s.fpNearNow = k > 0.5f ? nearNow : g_gNear;
    if (k > 0.5f && nearNow != g_gNear) { *(float*)(view + kVNear) = nearNow; g_oNear = nearNow; g_wroteNear = true; }

    // your own model: solid body, no head (viewport 0 only, while the camera is near the head)
    if (k > 0.5f) {
        if (s.fpBody) { float* fade = (float*)(m + kFade); fade[0] = 1.f; }
        g_solid = s.fpBody != 0;
        g_hideBack = s.fpHideBack != 0;
        g_hideFor = m;
    } else {
        g_hideFor = nullptr;
    }
}

// ---- part draw (render / worker threads)
struct PartKind { LiveRef part; BYTE* res; int kind; };  // kind: 0 other, 1 head, 2 backpack
static PartKind g_kinds[16];
static volatile LONG g_kindNext;

static int Classify(BYTE* res) {
    const char* p = (const char*)(res + 4);
    char b[72];
    size_t n = 0;
    for (; n < sizeof(b) - 1 && p[n]; n++) b[n] = p[n];
    b[n] = 0;
    const char* f = b;
    for (const char* q = b; *q; q++) if (*q == '\\' || *q == '/') f = q + 1;
    size_t fl = strlen(f);
    auto is = [&](const char* tag) {
        return !_strnicmp(f, tag, 2) || (fl >= 3 && f[fl - 3] == '_' && !_strnicmp(f + fl - 2, tag, 2));
    };
    return is("hd") ? 1 : is("bk") ? 2 : 0;
}

static int PartKindOf(BYTE* part) {
    BYTE* res = *(BYTE**)(part + kPartModel);
    if (!res) return 0;
    for (auto& k : g_kinds) if (k.part == part && k.res == res) return k.kind;
    int kind = 0;
    __try { kind = Classify(res); } __except (EXCEPTION_EXECUTE_HANDLER) { kind = 0; }
    LONG i = InterlockedIncrement(&g_kindNext) & 15;
    g_kinds[i].part = nullptr;  // (racy cache; a miss only re-classifies)
    g_kinds[i].res = res; g_kinds[i].kind = kind; g_kinds[i].part = part;
    return kind;
}

static void __fastcall hkPartDraw(BYTE* self, void* edx, BYTE* ctx) {
    BYTE* who = g_hideFor;
    if (who && self && ctx) {
        __try {
            if (*(BYTE**)(self + kUParent) == who && (*(uint32_t*)(ctx + 0x134) & 0xFF) == 0) {
                int k = PartKindOf(self);
                if (k == 1 || (k == 2 && g_hideBack)) return;
                if (g_solid) ((float*)(who + kFade))[0] = 1.f;  // the part copies its human's fade right now
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {}
    }
    oPartDraw(self, edx, ctx);
}

// uCharacter::vfunc_09 (0x009B1F00, __thiscall(draw ctx), RET 4): the draw of every uCharacter that doesn't override
// it, incl. all weapons (uWeapon <- uCharacterBase). A weapon's transparency is its own +0x1188[viewport]
// (FUN_009AAF50); the game fades the weapons you carry with you when the camera is close.
using CharDraw_t = void(__fastcall*)(BYTE* self, void* edx, BYTE* ctx);
static CharDraw_t oCharDraw;
static void __fastcall hkCharDraw(BYTE* self, void* edx, BYTE* ctx) {
    BYTE* who = g_hideFor;
    if (who && g_solid && self && ctx) {
        __try {
            if (*(BYTE**)(self + kUParent) == who && self[0x1F] == 0x04 && (*(uint32_t*)(ctx + 0x134) & 0xFF) == 0)
                ((float*)(self + kFade))[0] = 1.f;
        } __except (EXCEPTION_EXECUTE_HANDLER) {}
    }
    oCharDraw(self, edx, ctx);
}

void FirstPersonInstall() {
    HookCode((void*)kPartDraw, (void*)hkPartDraw, (void**)&oPartDraw,
             "cCustomParts::uCustomModel::vfunc_09 0x00F5D250 (first person: own head hidden)");
    HookCode((void*)kCharDraw, (void*)hkCharDraw, (void**)&oCharDraw,
             "uCharacter::vfunc_09 0x009B1F00 (first person: your weapons solid)");
    HookCode((void*)kViewParams, (void*)hkViewParams, (void**)&oViewParams,
             "uCtrlCamera view parameters 0x008E8A60 (first person: the game's camera at your eyes)");
    Log("feel: FirstPerson=%d key 0x%02X FOVFirstPerson=%.0f up %.1f fwd %.1f blend %.2fs smooth %.3fs near %.1f body %d hideBack %d",
        g_set.firstPerson, g_set.fpKey, g_set.fpFov, g_set.fpUp, g_set.fpForward, g_set.fpBlend, g_set.fpSmooth,
        g_set.fpNear, g_set.fpBody, g_set.fpHideBack);
    Log("feel: first person bob %.2f steady %.3fs view %.1f / %.1f / %.1f cm; FOVVitalSuit=%.0f switch %.2fs",  // Visor2 2026-11-06
        g_set.fpBob, g_set.fpSteady, g_set.fpViewX, g_set.fpViewY, g_set.fpViewZ, g_set.fovVS, g_set.fovSwitch);
}

bool FirstPersonNeedsCameraHook() { return g_set.firstPerson || g_set.fpKey != 0; }

}  // namespace feel

// rebuild.cpp hkUpdate (camera update, main thread)
void FirstPersonBefore(void* ctrlCamera) {
    if (!ctrlCamera) return;
    __try { feel::FirstPersonBefore((BYTE*)ctrlCamera); } __except (EXCEPTION_EXECUTE_HANDLER) {}
}
void FirstPersonAfter(void* ctrlCamera) {
    if (!ctrlCamera) return;
    __try { feel::FirstPersonAfter((BYTE*)ctrlCamera); } __except (EXCEPTION_EXECUTE_HANDLER) { feel::g_hideFor = nullptr; }
}
bool FirstPersonNeedsCameraHook() { return feel::FirstPersonNeedsCameraHook(); }
