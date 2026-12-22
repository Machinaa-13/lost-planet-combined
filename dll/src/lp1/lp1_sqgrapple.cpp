// Board 2026-11-25: the squad's grapple as LP1 plays it (Chris, 11-24: "their grapple animation isn't complete all the
// way"). Real LP1 (s223 leader, Squad2's lp1_leader.out; act = step << 8 | mode): 0x1100 aim 0.4 s, wire out, 0x2500
// fire + pull 1.0 s, 0x2600 hang at the rim 0.6 s, 0x2800 climb over the rail (up ~3 m over the hang point and down onto
// the walkway in ~1.2 s, then 0.6 s settling), 0x7800 walk on. Ours (Squad1 / Squad2) ran the run motion through a
// bare LP2 reel and then put the member on the ledge. Here: LP2's own acts (0, 0x25) / (0, 0x26) / (0, 0x28) play the
// motions; the climb's path follows LP1's arc onto the landing point (LP2's own climb-over step left Squad1's member stuck
// in LP1 geometry). [LP1Test] SquadGrappleAnim: 0 = old (reel + placement), 1 = acts, LP2 moves the body (test),
// 2 = acts + LP1's climb arc (default).
#include "lp1_sqgrapple.h"
#include "mission.h"
#include "lp1_leadermot.h"   // Squad7 2026-12-22: Lp1BodyTurnEndedAgo
#include "../lp2_locks.h"   // Hang 2026-11-25: Lp2LockSnap / Lp2LockFault
#include <cmath>
#include <map>
#include <mutex>

namespace {
int g_mode = 2;
std::mutex g_l;
struct G {
    int recordId = -1;
    int phase = 0;              // 0 none, 1 hang, 2 climb, 3 settle
    int pre = 0;                // 1 aiming (the shot waits), 2 pulled up the wire
    float aim[3] = {};
    double at = 0, phaseAt = 0;
    float hang[3] = {}, land[3] = {};
    float yaw = 0.f;
    unsigned lastAct = 0xFFFFFFFF;
    double traceT0 = 0;
    double holdUntil = 0;       // Pace: LP1's fire motion before the pull (the body stays at the foot of the wire)
    float from[3] = {};
    bool fireShown = false;
};
std::map<u8*, G> g_g;

template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
template <class T> bool Wr(void* p, T v) {
    __try { *(T*)p = v; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
using ReqAct_t = void(__fastcall*)(u8* self, void* edx, int mode, int step);   // uCharacter vtable +0xE8 (vfunc_58)
bool Req(u8* u, int mode, int step) {
    Lp2LockSnap lp2snap42;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try { ((ReqAct_t)(*(void***)u)[0xE8 / 4])(u, nullptr, mode, step); return true; } __except (Lp2LockFault(GetExceptionCode(), lp2snap42, "lp1_sqgrapple.cpp:42")) { return false; }
}
using SetEuler_t = void(__fastcall*)(u8* coord, void* edx, const float* euler);   // 0x00677B00, RET 4 (radians)
bool Face(u8* u, float yawRad) {
    __declspec(align(16)) float e[4] = {0.f, yawRad, 0.f, 0.f};
    Lp2LockSnap lp2snap47;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try { ((SetEuler_t)0x00677B00)(u, nullptr, e); return true; } __except (Lp2LockFault(GetExceptionCode(), lp2snap47, "lp1_sqgrapple.cpp:47")) { return false; }
}
// LP2's scripted anchor shot, as lp1_squad.cpp's SafeAnchorShoot: uHuman::vfunc_502 (vtable +0x7D8) at mShootTargetPos
// (+0x1600), then clear the scripted-swing bit 0x400000 (vtable +0x114) so LP2 pulls the body up the wire
using Anchor_t = void(__fastcall*)(u8* self, void* edx);
using ClearStatus_t = void(__fastcall*)(u8* self, void* edx, DWORD lo, DWORD hi);
bool Shoot(u8* u, const float tgt[3]) {
    Lp2LockSnap lp2snap54;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try {
        float* st = (float*)(u + 0x1600);
        st[0] = tgt[0]; st[1] = tgt[1]; st[2] = tgt[2]; st[3] = 0.f;
        ((Anchor_t)(*(void***)u)[0x7D8 / 4])(u, nullptr);
        ((ClearStatus_t)(*(void***)u)[0x114 / 4])(u, nullptr, 0x400000, 0);
        return true;
    } __except (Lp2LockFault(GetExceptionCode(), lp2snap54, "lp1_sqgrapple.cpp:54")) { return false; }
}
bool AnchorReturn(u8* u) {   // uHuman 0x00C5F790 "Event Anchor Return"
    Lp2LockSnap lp2snap63;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try { ((Anchor_t)0x00C5F790)(u, nullptr); return true; } __except (Lp2LockFault(GetExceptionCode(), lp2snap63, "lp1_sqgrapple.cpp:63")) { return false; }
}
bool Hit(u8* u, float hit[3]) {   // the anchor uWp00 in hand slot 6: mHitPos +0x2210
    u8* w = nullptr;
    return Rd(u + 0x1688 + 6 * 4, &w) && w && Rd(w + 0x2210, &hit[0]) && Rd(w + 0x2214, &hit[1]) && Rd(w + 0x2218, &hit[2]);
}
bool Pos(u8* u, float p[3]) { return u && Rd(u + 0x30, &p[0]) && Rd(u + 0x34, &p[1]) && Rd(u + 0x38, &p[2]); }
bool SetPos(u8* u, const float p[3]) { return Wr(u + 0x30, p[0]) && Wr(u + 0x34, p[1]) && Wr(u + 0x38, p[2]); }
unsigned ActOf(u8* u) { unsigned short a = 0xFFFF; Rd(u + 0xB78, &a); return a; }   // uCharacter::mActNo (step << 8 | mode)
void ZeroSpd(u8* u) {   // uCharacter::mSpd: what LP2's act would add on top of our path this frame
    float z = 0.f;
    for (int i = 0; i < 3; i++) Wr(u + 0xC30 + i * 4, z);
}
// game time (s): sPlanetMain (g_sMain 0x018D08AC) +0x14804 = sum of the frames' delta time (29.97 units per s; stops in a
// pause, follows the door's time scale), so LP1's phase lengths stay LP1's however the game runs; wall clock if unreadable
double GameNow(double wall) {
    u8* m = nullptr;
    float t = 0.f;
    if (Rd((void*)0x018D08AC, &m) && m && Rd(m + 0x14804, &t) && t > 0.f) return t / 29.97;
    return wall;
}
constexpr double kAim = 0.6;
constexpr double kAimAfterTurn = 0.15;                         // Squad7 2026-12-22: LP1 0x1100 0.72 s (motion 0.57 s) -> 0x2500                                  // LP1: 0x1100 0.6 s (0.4 s, the shot, 0.2 s wire flight)
constexpr double kHang = 0.6, kClimb = 1.25, kSettle = 0.6;   // LP1 (s223 leader): 0x2600 0.6 s, 0x2800 1.2 s + 0.6 s
constexpr float kPeak = 280.f;                                 // LP1: 1189 over a 882 hang / 941 landing
// Pace 2026-11-25: LP1's 0x2500 is 1.04 s: the leader stands 0.41 s (fire motion 0x9B, the body sways <= 25 cm), then
// flies the 1050 cm to the rim in 0.61 s (~1750 cm/s; real LP1 game\LP1t, 11 ms samples, work\scratch\pace\lp1_leader.json).
// LP1 and LP2 pull at the same 60 cm per 1/30 s (LP1 uHuman 0x0083EEF0 = LP2 uHuman::vfunc_373 0x00C5C4C0, both
// mSpd = dir x 60, timer dist / 60 + 3); ours flew at once because LP2's scripted shot (vfunc_502) leaves the anchor
// already stuck, so (0, 0x25) skips its fire motion (step 1 waits for the motion's end OR the wire bit 29). Here the
// body is held at the foot for LP1's 0.41 s with LP2's fire motion 0x4A, then the act starts again and pulls.
constexpr double kFireHold = 0.41;
using PlayMotion_t = void(__fastcall*)(u8* self, void* edx, int motion, float blend, int frame, float speed, int flags);   // vtable +0x38c, RET 0x14
bool PlayMotion(u8* u, int motion) {
    float spd = 1.f;
    Rd(u + 0xD4C, &spd);   // uCharacter::mBaseMotSpd
    Lp2LockSnap lp2snap98;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try { ((PlayMotion_t)(*(void***)u)[0x38C / 4])(u, nullptr, motion, 10.f, 0, spd, 4); return true; } __except (Lp2LockFault(GetExceptionCode(), lp2snap98, "lp1_sqgrapple.cpp:98")) { return false; }
}
}

int Lp1SqGrapAnim() { return g_mode; }
void Lp1SqGrapLoad(const wchar_t* ini) {
    g_mode = GetPrivateProfileIntW(L"LP1Test", L"SquadGrappleAnim", g_mode, ini);
}

void Lp1SqGrapAim(u8* unit, int recordId, const float aim[3], double now) {
    now = GameNow(now);
    std::lock_guard<std::mutex> l(g_l);
    G& g = g_g[unit];
    g = G();
    g.recordId = recordId;
    g.pre = 1;
    g.at = now;
    for (int i = 0; i < 3; i++) g.aim[i] = aim[i];
    float p[3] = {};
    Pos(unit, p);
    Req(unit, 0, 0);   // LP1 stops and aims (0x1100) before it fires
    Face(unit, atan2f(aim[0] - p[0], aim[2] - p[2]));
}

int Lp1SqGrapPreStep(u8* unit, double now) {
    now = GameNow(now);
    double turnAgo = Lp1BodyTurnEndedAgo(unit);   // Squad7 2026-12-22 (before g_l: lp1_leadermot's own lock)
    std::lock_guard<std::mutex> l(g_l);
    auto it = g_g.find(unit);
    if (it == g_g.end()) return 0;
    G& g = it->second;
    if (g.pre == 1) {
        float p[3] = {};
        Pos(unit, p);
        Face(unit, atan2f(g.aim[0] - p[0], g.aim[2] - p[2]));
        // Squad7 2026-12-22: LP1's 0.6 s "aim" before 0x2500 was its turn act 0x1100 (0.72 s: motion 0xC / 0xD 0.57 s, then
        // 0x2500 at once: LP1p s223 start, 60 Hz, lp1_startturn.json). Ours plays that turn now (lp1_leadermot.cpp: 0.55 s),
        // so after one the rest is 0.15 s; without one (no ACT 0x1100 before the wire) the old 0.6 s
        double aimT = turnAgo < (now - g.at) + 0.3 ? kAimAfterTurn : kAim;
        if (now - g.at < aimT) return 1;
        g.pre = 2;
        if (!Shoot(unit, g.aim)) return 3;
        Req(unit, 0, 0x25);   // LP2's fire + pull act (motions 0x4A / 0x4C), LP1's 0x2500
        g.holdUntil = now + kFireHold;   // Pace: LP1 fires first, then pulls
        g.fireShown = false;
        Pos(unit, g.from);
        return 2;
    }
    if (g.pre == 2 && g.holdUntil > 0) {   // Pace: LP1's fire motion at the foot of the wire before the pull
        if (now < g.holdUntil) {
            SetPos(unit, g.from);
            ZeroSpd(unit);
            if (!g.fireShown) g.fireShown = PlayMotion(unit, 0x4A);
            return 0;
        }
        g.holdUntil = 0;
        SetPos(unit, g.from);
        Req(unit, 0, 0x25);   // again: its pull timer (dist / 60 + 3 frames) and direction start now
        Lp1MissionLog("squad grapple: member #%d pulls up the wire after LP1's %.2f s fire motion", g.recordId, kFireHold);
        return 0;
    }
    if (g.pre == 2 && !g.phase) {   // LP2's pull goes on past the anchor (its launch over the top): LP1 stops at the wire's hit
        float p[3] = {}, h[3] = {};
        DWORD st = 0;
        Rd(unit + 0xCC0, &st);
        if (Pos(unit, p) && Hit(unit, h) && (st & 0x800000) && p[1] >= h[1] - 10.f) {
            SetPos(unit, h);
            ZeroSpd(unit);
            return 4;   // at the rim: the caller hangs it there
        }
    }
    return 0;
}

void Lp1SqGrapFired(u8* unit, int recordId) {
    if (!g_mode || !unit) return;
    std::lock_guard<std::mutex> l(g_l);
    G& g = g_g[unit];
    g = G();
    g.recordId = recordId;
    g.pre = 2;
    Req(unit, 0, 0x25);
}

void Lp1SqGrapTrace(u8* unit, int recordId, double now) {
    if (!g_mode || !unit) return;
    std::lock_guard<std::mutex> l(g_l);
    G& g = g_g[unit];
    if (g.traceT0 == 0) g.traceT0 = now;
    unsigned a = ActOf(unit);
    if (a == g.lastAct) return;
    g.lastAct = a;
    float p[3] = {};
    Pos(unit, p);
    DWORD st = 0;
    Rd(unit + 0xCC0, &st);
    Lp1MissionLog("squad grapple: member #%d act %04X status %08X at %.0f %.0f %.0f (+%.2f s)", recordId, a, st, p[0], p[1],
                  p[2], now - g.traceT0);
}

void Lp1SqGrapFinishBegin(u8* unit, int recordId, const float land[3], double now) {
    now = GameNow(now);
    std::lock_guard<std::mutex> l(g_l);
    G& g = g_g[unit];
    g.recordId = recordId;
    g.phase = 1;
    g.at = g.phaseAt = now;
    Pos(unit, g.hang);
    for (int i = 0; i < 3; i++) g.land[i] = land[i];
    Req(unit, 0, 0x26);
    Lp1MissionLog("squad grapple: member #%d hangs at %.0f %.0f %.0f, climbs over onto %.0f %.0f %.0f", recordId, g.hang[0],
                  g.hang[1], g.hang[2], land[0], land[1], land[2]);
}

bool Lp1SqGrapFinishing(u8* unit) {
    std::lock_guard<std::mutex> l(g_l);
    auto it = g_g.find(unit);
    return it != g_g.end() && it->second.phase != 0;
}

void Lp1SqGrapForget(u8* unit) {
    std::lock_guard<std::mutex> l(g_l);
    g_g.erase(unit);
}

int Lp1SqGrapFinishStep(u8* unit, double now) {
    now = GameNow(now);
    std::lock_guard<std::mutex> l(g_l);
    auto it = g_g.find(unit);
    if (it == g_g.end() || !it->second.phase) return 1;
    G& g = it->second;
    double t = now - g.phaseAt;
    if (g.phase == 1) {   // hang at the rim (LP1 0x2600): LP2's hang act holds the body on the wire (no writes: it would flicker)
        if (t < kHang) return 0;
        g.phase = 2;
        g.phaseAt = now;
        Pos(unit, g.hang);   // where LP2 hangs it (41 cm off the hit, as its hang motion wants): the climb starts there
        AnchorReturn(unit);   // the wire comes back as it climbs
        Req(unit, 0, 0x28);
        return 0;
    }
    if (g.phase == 2) {   // climb over (LP1 0x2800): up ~2.8 m over the rim and down onto the landing point
        if (g_mode >= 2) {
            float s = (float)(t / kClimb);
            if (s > 1.f) s = 1.f;
            float p[3];
            for (int i = 0; i < 3; i++) p[i] = g.hang[i] + (g.land[i] - g.hang[i]) * s;
            p[1] += 4.f * kPeak * s * (1.f - s);
            SetPos(unit, p);
            ZeroSpd(unit);
        }
        if (t < kClimb) return 0;
        g.phase = 3;
        g.phaseAt = now;
        if (g_mode >= 2) SetPos(unit, g.land);
        return 0;
    }
    if (g.phase == 3) {   // LP1 stays in 0x2800 another 0.6 s on the walkway (the landing motion), then walks on
        if (t < kSettle) return 0;
        float p[3] = {};
        Pos(unit, p);
        float dx = p[0] - g.land[0], dy = p[1] - g.land[1], dz = p[2] - g.land[2];
        float off = sqrtf(dx * dx + dy * dy + dz * dz);
        if (off > 80.f) SetPos(unit, g.land);   // mode 1: LP2's jump landed somewhere else
        Lp1MissionLog("squad grapple: member #%d on the ledge after %.2f s (hang + climb + landing; %.0f cm off the landing point%s)",
                      g.recordId, now - g.at, off, off > 80.f ? ", put there" : "");
        g.phase = 0;
        return 1;
    }
    return 1;
}
