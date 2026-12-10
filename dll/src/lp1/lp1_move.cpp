// LP1 movement feel on LP1 stages (Ledge, 2026-11-24). Header: lp1_move.h. Notes: notes\engine\units-and-characters.md
// "LP1 movement on slopes and on the wire (Ledge)". Measured side by side in game\LP1h / game\LP2e.
//
// 1. Uphill pace. On s223's 30 degree ramp (leg 32) LP1 runs 3.77 m/s horizontally, as on flat ground; ours ran 2.8.
//    Per frame (120 fps) LP2's cScrAdj::adjust (0x00FADBF0, from uCharacterBase::vfunc_49_adjustPosition 0x009D3970)
//    resolves the run step into the slope by pushing you out ALONG THE FACE NORMAL (mScrAdj.mAdjVec (0.8, 1.8, 0) for
//    n (0.495, 0.869, 0)): the step loses 0.8 of its 3.1 cm, x cos^2 of the slope. LP1 pushes you out VERTICALLY on
//    ground faces (its sCollision mSlopeDegree is 45, mWallDegree 80; LP2's 30 / 55, but changing LP2's alone doesn't
//    change the push), so the step keeps its length. Fix: for your character on the ground, after LP2's adjust, when
//    the push was a pure push along a ground face's normal (face up to 45 degrees, LP1's slope limit), the horizontal
//    part of the push is taken back and the push becomes vertical (|A| / n.y): you end on the face, a full step on.
//    Downhill was the same in both games already.
// 1b. Standing still on a slope (Map104 2026-12-02, parity s104-CO07). Real LP1 (LP1t, s104 slopes of 18-24 deg,
//    10 s idle) stays put to the 0.1 cm; ours crept downhill 2.3 cm/s (a straight line, y going down with it: not the
//    push-out, whose idle push is vertical already, so rule 1 doesn't see it). While you stand (act 0) on the ground
//    the horizontal position is held at the spot where you stopped; a step of more than 1 cm in one frame (a push,
//    a knock, a teleport) or any other act takes a new spot. Height stays LP2's (it follows the ground under you).
//    Sloped ground only (the push-out plane's n.y 0.707..0.995): flat floors never crept, and a lift's floor is flat.
// 2. On the anchor wire (LP1 uHuman::vfunc_53 0x0083DF00 / act 0x44 0x008344B0):
//    - LP1 resets the wire length every frame to the rope's real length, so reeling up (0x43) only reaches its 50 cm
//      minimum (and the climb over, 0x49) when your hand can really get there. Under the rim of s223's h22 shaft it
//      stays at 54 cm and you can't climb out; ours clamped to 50 with the hand 55 cm away and climbed. Here: during
//      0x43 the length never goes below the real hand (joint 0x13) to anchor distance.
//    - LP1's wire is at most 1200 cm (uWp00 +0x1A28 = 1200.0, ctor 0x008494F0); LP2 caps reel-out at the anchor's mRange
//      (1100, or our [Feel] GrappleRange), which let ours reel out to the shaft floor and let go there; LP1 stops 45 cm
//      above it. Here: the length is capped at 1200 while reeling out (0x44).
// All of this: LP1 stages only (the mission runtime's hook), your character only, and only when the host rule
// [Rules] Movement is not "LP2" (Hybrid, the default, and LP1 keep LP1's feel on LP1 stages). [LP1Test] Lp1Move=1.
#include "../lpc.h"
#include "mission.h"
#include "lp1_move.h"
#include "lp1_ledge.h"
#include "lp1_teng.h"      // Hybrid1 2026-12-09: HostRule
#include "../lp2_locks.h"   // Hang 2026-11-25: Lp2LockSnap / Lp2LockFault
#include <cmath>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>

namespace {

typedef unsigned char u8;
constexpr int kOldPos = 0xC20;           // uCharacter mOldPos
constexpr int kAdjVec = 0xE20;           // mScrAdj (+0xE00) .mAdjVec: this frame's push-out
constexpr int kHitPlane = 0xE40;         // mScrAdj.mHitPlane (normal, d)
constexpr int kFallState = 0x17C0;       // 1 ground, 3 falling, 4 on the wire
constexpr int kAnchorLength = 0x1800;    // uCharacterBase mAnchorLength
constexpr int kClimbCount = 0x2170;      // uHuman: time below 50 cm while reeling up (act 0x43); >= 6 = climb over (0x49)
constexpr float kCos45 = 0.70710678f;    // LP1 sCollision mSlopeDegree 45 (ctor 0x00436DC0)
constexpr float kLp1WireMax = 1200.f;    // LP1 uWp00 +0x1A28
constexpr DWORD kPlanetCollision = 0x018DE7E4;
constexpr DWORD kLineTest = 0x0083F980;  // sPlanetCollision::lineTest, RET 0x2C (lp1_ledge.cpp)

using LineTest_t = int(__fastcall*)(void* col, void* edx, const float* line, float* hit, float* plane, int p4, int list,
                                    unsigned mask, int p7, int p8, unsigned* p9, int p10, int p11);

template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
template <class T> bool Wr(void* p, T v) {
    __try { *(T*)p = v; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

std::mutex g_lock;
bool g_on = true;
bool g_rule = true;               // [Rules] Movement != LP2
double g_ruleAt = -10;
float g_lastPos[3] = {1e9f, 0, 0};
unsigned g_slopeFrames, g_slopeSkipWall, g_wireHold, g_wireCap, g_wireBent;
unsigned g_idleHeld;              // Map104: frames an idle creep was taken back (1b)
float g_idleSpot[3] = {0, 0, 0};  // where you stopped (x, z used)
float g_idlePrev[3] = {0, 0, 0};
bool g_idleHave = false;
float g_idleLast = 0;             // cm taken back in the last held frame
float g_lastReal = 0;
float g_lastGain = 0;

bool Line(const float a[3], const float b[3]) {
    void* col = nullptr;
    if (!Rd((const void*)kPlanetCollision, &col) || !col) return false;
    float line[8] = {a[0], a[1], a[2], 0, b[0], b[1], b[2], 0}, h[4] = {0}, pl[8] = {0};
    Lp2LockSnap lp2snap70;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try { return ((LineTest_t)kLineTest)(col, nullptr, line, h, pl, 0, 1, 0x185000, -1, -1, nullptr, 1, 0) != 0; }
    __except (Lp2LockFault(GetExceptionCode(), lp2snap70, "lp1_move.cpp:70")) { return false; }
}

u8* Anchor(u8* h) {   // LP2 FUN_009B6060
    for (int i = 0; i < 8; i++) {
        u8* w = nullptr; DWORD fl = 0; u8* data = nullptr; u8 kind = 0;
        if (!Rd(h + 0x1688 + i * 4, &w) || !w || !Rd(w + 4, &fl) || ((fl & 7) != 1 && (fl & 7) != 2)) continue;
        if (Rd(w + 0x2184, &data) && data && Rd(data, &kind) && kind == 0x10) return w;
    }
    return nullptr;
}

bool JointPos(u8* u, int id, float out[3]) {
    u8* remap = nullptr; u8* J = nullptr; u8 idx = 0xFF;
    if (!Rd(u + 0x258, &remap) || !Rd(u + 0x254, &J) || !remap || !J || !Rd(remap + (id & 0xFF), &idx) || idx == 0xFF) return false;
    return Rd(J + idx * 0x90 + 0x80, &out[0]) && Rd(J + idx * 0x90 + 0x84, &out[1]) && Rd(J + idx * 0x90 + 0x88, &out[2]);
}

void ReadRule(double now) {
    if (now - g_ruleAt < 1.0) return;
    g_ruleAt = now;
    // Hybrid1 2026-12-09: through HostRule (a co-op guest follows the host's preset, as lp1_knock / lp1_vsmove do);
    // a missing key = Hybrid, the default
    std::string v = HostRule("Movement");
    g_rule = _stricmp(v.c_str(), "LP2") != 0;
}

// 1. slopes: LP1's vertical push-out on ground faces
void Slope(u8* me, int act) {
    if (act != 0x01 && act != 0x02 && act != 0x1D && act != 0x1E) return;   // walk, run, dash
    int fall = 0;
    if (!Rd(me + kFallState, &fall) || fall != 1) return;
    float p[3], A[3], n[4];
    for (int i = 0; i < 3; i++) { Rd(me + 0x30 + i * 4, &p[i]); Rd(me + kAdjVec + i * 4, &A[i]); }
    for (int i = 0; i < 4; i++) Rd(me + kHitPlane + i * 4, &n[i]);
    if (p[0] == g_lastPos[0] && p[1] == g_lastPos[1] && p[2] == g_lastPos[2]) return;   // same adjust as last time
    float a = sqrtf(A[0] * A[0] + A[1] * A[1] + A[2] * A[2]);
    if (a < 0.05f || a > 20.f || n[1] < kCos45 || n[1] > 0.985f) return;
    float along = (A[0] * n[0] + A[1] * n[1] + A[2] * n[2]) / a;
    if (along < 0.98f) return;                       // not a pure push off this face (a wall or a corner too)
    float C[3] = {-A[0], a / n[1] - A[1], -A[2]};    // horizontal part back, push vertical
    float from[3] = {p[0], p[1] + 40.f, p[2]}, to[3] = {p[0] + C[0] * 3.f, p[1] + 40.f + C[1], p[2] + C[2] * 3.f};
    if (Line(from, to)) { g_slopeSkipWall++; return; }
    for (int i = 0; i < 3; i++) Wr(me + 0x30 + i * 4, p[i] + C[i]);
    for (int i = 0; i < 3; i++) g_lastPos[i] = p[i] + C[i];
    g_slopeFrames++;
    g_lastGain = sqrtf(C[0] * C[0] + C[2] * C[2]);
}

// 1b. standing still: LP1 doesn't creep downhill
void Idle(u8* me, int act) {
    int fall = 0;
    float p[3];
    if (act != 0x00 || !Rd(me + kFallState, &fall) || fall != 1) { g_idleHave = false; return; }
    for (int i = 0; i < 3; i++) if (!Rd(me + 0x30 + i * 4, &p[i])) { g_idleHave = false; return; }
    float sx = p[0] - g_idlePrev[0], sz = p[2] - g_idlePrev[2];
    if (!g_idleHave || sx * sx + sz * sz > 1.f) {   // just stopped, or pushed / knocked / teleported: a new spot
        for (int i = 0; i < 3; i++) g_idleSpot[i] = g_idlePrev[i] = p[i];
        g_idleHave = true;
        return;
    }
    float dx = g_idleSpot[0] - p[0], dz = g_idleSpot[2] - p[2], ny = 1.f;
    Rd(me + kHitPlane + 4, &ny);   // sloped ground only (flat floors don't creep; a slow lift's floor is flat)
    if (dx * dx + dz * dz > 1e-6f && ny >= kCos45 && ny < 0.995f) {
        Wr(me + 0x30, g_idleSpot[0]);
        Wr(me + 0x38, g_idleSpot[2]);
        g_idleHeld++;
        g_idleLast = sqrtf(dx * dx + dz * dz);
    }
    g_idlePrev[0] = g_idleSpot[0]; g_idlePrev[1] = p[1]; g_idlePrev[2] = g_idleSpot[2];
}

// 2. the wire: LP1's real-length rule while reeling up, LP1's 1200 cm while reeling out
void Wire(u8* me, int act) {
    if (act != 0x42 && act != 0x43 && act != 0x44) return;
    u8* w = Anchor(me);
    DWORD st = 0;
    if (!w || !Rd(w + 0xCC0, &st) || !(st & 0x800000)) return;
    float len = 0, hand[3], an[3];
    if (!Rd(me + kAnchorLength, &len) || !JointPos(me, 0x13, hand)) return;
    for (int i = 0; i < 3; i++) Rd(w + 0x30 + i * 4, &an[i]);
    float d[3] = {an[0] - hand[0], an[1] - hand[1], an[2] - hand[2]};
    float real = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    float corner[3];
    bool bent = false;
    if (Lp1LedgeRimCorner(an, corner)) {   // LP1's rope bends over the rim: hand -> rim corner -> anchor (21 cm on)
        float a1[3] = {corner[0] - hand[0], corner[1] - hand[1], corner[2] - hand[2]};
        float a2[3] = {an[0] - corner[0], an[1] - corner[1], an[2] - corner[2]};
        if (hand[1] < corner[1] && ++g_wireBent && (bent = true))
            real = sqrtf(a1[0] * a1[0] + a1[1] * a1[1] + a1[2] * a1[2]) + sqrtf(a2[0] * a2[0] + a2[1] * a2[1] + a2[2] * a2[2]);
    }
    if (len > kLp1WireMax) { Wr(me + kAnchorLength, kLp1WireMax); g_wireCap++; }
    if (real > kLp1WireMax + 2.f) {   // LP1's wire doesn't stretch: LP2's springy hang overshoots to the floor and lets go
        float k = (real - kLp1WireMax) / real, p = 0;
        for (int i = 0; i < 3; i++) if (Rd(me + 0x30 + i * 4, &p)) Wr(me + 0x30 + i * 4, p + d[i] * k);
        g_wireCap++;
        return;
    }
    g_lastReal = real;
    if (act == 0x43 && real > len + 0.5f) { Wr(me + kAnchorLength, real); g_wireHold++; }
    // LP2 itself sets the length to the STRAIGHT hand-anchor distance each frame and its 0x43 then counts frames below
    // 50 cm (+0x2170; 6 = climb over, 0x49) before this runs; LP1's rope bends over the rim, so while the bent length
    // keeps it above 50 + one step, LP1 never counts: the count goes back to 0 (you can't climb out of h22's shaft)
    if (act == 0x43 && bent && real >= 52.5f) Wr(me + kClimbCount, 0.f);
}

void Frame(double now) {
    std::lock_guard<std::mutex> l(g_lock);
    if (!g_on) return;
    ReadRule(now);
    if (!g_rule) return;
    u8* me = (u8*)Lp1MissionPlayer();
    DWORD rno = 0;
    if (!me || !Rd(me + 0x18, &rno) || ((rno >> 8) & 0xFF) != 0) return;
    int act = (rno >> 16) & 0xFF;
    Slope(me, act);
    Idle(me, act);   // Map104 2026-12-02
    Wire(me, act);
}

}  // namespace

// every LP1 stage frame, before the zone checks (a zone that fires stops the stage hooks for that frame; the wire
// runs through s223's h22 zone): called from Lp1MissionFrame (mission.cpp), not while dead / area-jumping / panel up
void Lp1MoveFrame(double now) { Frame(now); }

std::string Lp1MoveStatus() {
    std::lock_guard<std::mutex> l(g_lock);
    char b[480];
    _snprintf_s(b, _TRUNCATE, "lp1 move %s, rule %s: %u slope frames made LP1-like (last +%.2f cm), %u skipped at a wall; "
                "standing: %u frames held at the spot (last %.3f cm); "
                "wire: %u frames held at the real length (0x43; %u bent over a rim, last %.1f cm), %u capped at 1200 cm (0x44)",
                g_on ? "on" : "off", g_rule ? "LP1 feel (Movement Hybrid / LP1)" : "off (Movement LP2)", g_slopeFrames,
                g_lastGain, g_slopeSkipWall, g_idleHeld, g_idleLast, g_wireHold, g_wireBent, g_lastReal, g_wireCap);
    return b;
}

void Lp1MoveInstall() {
    g_on = GetPrivateProfileIntW(L"LP1Test", L"Lp1Move", 1, (g_gameDir + L"\\LPC.ini").c_str()) != 0;
    Log("lp1 move: LP1 slopes / wire rules %s ([LP1Test] Lp1Move; host rule [Rules] Movement != LP2)", g_on ? "on" : "off");
}
