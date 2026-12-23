// The s223 squad leader's LP1 gestures (Leader, 2026-11-26). See lp1_leadermot.h for what LP1 does; notes in
// notes\engine\units-and-characters.md "The squad leader's gestures (Leader)".
#include "../lpc.h"
#include "../lp2_locks.h"
#include "mission.h"
#include "lp1_squad.h"
#include "lp1_leadermot.h"
#include <cmath>
#include <map>
#include <mutex>
#include <string>

namespace {
typedef unsigned char u8;
template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
template <class T> bool Wr(void* p, T v) {
    __try { *(T*)p = v; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

int g_on = 1;
bool g_hooked = false;
constexpr const char* kPath = "lpc\\motion\\lp1_hm04";   // lp1_leadermot.py
constexpr int kBank = 0xE;                                // uModel +0xAD4[16]: humans use 0-9, A / B in a few areas
constexpr int kBankOff = 0xAD4 + kBank * 4;
BYTE* const kDtiMotionList = (BYTE*)0x018E2F00;
BYTE** const kPlanetResource = (BYTE**)0x018D0CCC;
// LP2 unit fields (uHm04 / uHuman)
constexpr int kMode = 0x19, kStep = 0x1A, kSub = 0x1B;    // cUnit rno bytes (LP1 +0x15 / +0x16 / +0x17)
constexpr int kStatus = 0xCC0;                            // LP2's port sets 0x100 here while busy (LP1 +0xBEC)
constexpr int kL0Motion = 0x2A4, kL0State = 0x2A8, kL0Attr = 0x2AA, kL0Frame = 0x2B8;   // uModel layer 0
constexpr int kBaseSpd = 0xD4C;                           // uCharacter::mBaseMotSpd (LP1 +0xC08)
constexpr int kUserWork6 = 0xBA0;                         // Squad8: uCharacter::mUserWork_6 (uHm41's idle pick)
constexpr DWORD kTypeHm04 = 0x01040000, kTypeHm41 = 0x01410000;

std::mutex g_l;
struct G {
    int step = -1;               // the (2, n) we started, -1 none
    double at = 0;               // when (wall)
    double gat = 0;              // when (game time)
    bool busyLogged = false;
    bool seen = false;           // the body has run our (2, step) at least once (the request lands at its next update)
    float lastFrame = 0.f;       // (2, 4): layer 0's frame last update (a backwards loop wraps upwards)
    double subAt = 0;            // game time the current sub-step began
    float from[3] = {}, to[3] = {};
    bool hasTarget = false;
    int handle = -1;
    unsigned plays = 0;
    // Squad7 2026-12-09: the turn act (kTurnStep)
    int turnMot = 0;             // LP1 bank-0 motion 0xC..0xF
    float side = 1.f;            // +1 right (0xD / 0xF), -1 left
    float yaw0 = 0.f, corr = 0.f, aim[3] = {};
    double turnT = 0;            // game time of the last update
    bool turnDone = false;
    // Squad7 2026-12-10: the hatch kneel (2, 2): where 0x308's root motion left him (held there through 0x316, x / z)
    float pin[3] = {};
    bool pinOn = false;
    double turnEndAt = -100.0;   // Squad7 2026-12-22: game time its last turn act ended (Lp1BodyTurnEndedAgo)
};
std::map<u8*, G> g_g;            // per leader body
std::map<u8*, bool> g_bank;      // bodies we hung our list on (true) / failed (false)
unsigned g_hookCalls = 0, g_ours = 0;
unsigned g_turns = 0, g_turnEnds = 0, g_turnLate = 0, g_turnCut = 0;   // Squad7 2026-12-09: turn acts started / ended / ended by the timeout
double Now() { return LpcTestNow(); }   // Turbo 2026-11-29: QPC seconds; game time under the door's test-only `time speed` (lpc.h)
// game time (s): sPlanetMain (0x018D08AC) +0x14804 = the frames' summed delta time (29.97 per s; stops while the game or
// the door's time is paused), as lp1_sqgrapple.cpp; -1 when unreadable. For the log: LP1's act lengths in game seconds.
double GameNow() { u8* m = nullptr; float t = 0.f; return Rd((void*)0x018D08AC, &m) && m && Rd(m + 0x14804, &t) && t > 0.f ? t / 29.97 : -1.0; }

bool NativeFile(const char* rel, const char* ext) {
    std::string s = rel;
    std::wstring w(s.begin(), s.end());
    std::wstring e(ext, ext + strlen(ext));
    DWORD a = GetFileAttributesW((g_gameDir + L"\\nativePC\\" + w + e).c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}
using GetResource_t = BYTE*(__fastcall*)(BYTE* self, void* edx, BYTE* dti, const char* path, uint32_t flags);
BYTE* LoadList() {
    Lp2LockSnap lp2snap;
    __try {
        BYTE* sr = *kPlanetResource;
        return sr ? ((GetResource_t)0x0049FE10)(sr, nullptr, kDtiMotionList, kPath, 1) : nullptr;
    } __except (Lp2LockFault(GetExceptionCode(), lp2snap, "lp1_leadermot.cpp LoadList")) { return nullptr; }
}

// uModel play motion on layer 0 (vtable +0x38C; thiscall (motion, blend, frame, speed, attr), RET 0x14)
using Play_t = void(__fastcall*)(u8* self, void* edx, int motion, float blend, float frame, float speed, int attr);
bool Play(u8* u, int motion, float blend, float frame, float speed, int attr) {
    Lp2LockSnap lp2snap;
    __try { ((Play_t)(*(void***)u)[0x38C / 4])(u, nullptr, motion, blend, frame, speed, attr); return true; }
    __except (Lp2LockFault(GetExceptionCode(), lp2snap, "lp1_leadermot.cpp Play")) { return false; }
}
using ReqAct_t = void(__fastcall*)(u8* self, void* edx, int mode, int step);   // uCharacter vtable +0xE8
bool Req(u8* u, int mode, int step) {
    Lp2LockSnap lp2snap;
    __try { ((ReqAct_t)(*(void***)u)[0xE8 / 4])(u, nullptr, mode, step); return true; }
    __except (Lp2LockFault(GetExceptionCode(), lp2snap, "lp1_leadermot.cpp Req")) { return false; }
}
using ClearStatus_t = void(__fastcall*)(u8* self, void* edx, DWORD lo, DWORD hi);  // vtable +0x114 (LP2's port)
void SetBusy(u8* u) { DWORD s = 0; if (Rd(u + kStatus, &s)) Wr<DWORD>(u + kStatus, s | 0x100); }
void ClearBusy(u8* u) {
    Lp2LockSnap lp2snap;
    __try { ((ClearStatus_t)(*(void***)u)[0x114 / 4])(u, nullptr, 0x100, 0); }
    __except (Lp2LockFault(GetExceptionCode(), lp2snap, "lp1_leadermot.cpp ClearBusy")) {}
}
bool Busy(u8* u) { DWORD s = 0; return Rd(u + kStatus, &s) && (s & 0x100); }
float Frame(u8* u) { float f = 0.f; Rd(u + kL0Frame, &f); return f; }
bool Ended(u8* u) { u8 s = 0; return Rd(u + kL0State, &s) && (s & 5); }   // LP1 tests bit 0; LP2's port 1 | 4
float BaseSpd(u8* u) { float s = 1.f; Rd(u + kBaseSpd, &s); return s > 0.f ? s : 1.f; }
bool Pos(u8* u, float p[3]) { return Rd(u + 0x30, &p[0]) && Rd(u + 0x34, &p[1]) && Rd(u + 0x38, &p[2]); }
void SetPos(u8* u, const float p[3]) { Wr(u + 0x30, p[0]); Wr(u + 0x34, p[1]); Wr(u + 0x38, p[2]); Wr(u + 0x3C, 0.f); }
int Mot(int lp1) { return (kBank << 8) | (lp1 & 0xFF); }   // LP1 0x3NN (bank 3) / 0x004 (bank 0, our slot 4) -> 0xENN

// ---------------------------------------------------------------- Squad7 2026-12-09: the squad's turn act
// LP1's ACT 0x1100 = uHuman act (0, 0x11), 0x00830F20 (work\scratch\codex\humans\act\830f20.c): turn > 0x500 of 4096
// (112.5 deg): motion 0xE / 0xF (180 deg, 25 frames), else 0xC / 0xD (90 deg, 17 frames), left / right by the side of
// the move target; blend 10, at mBaseMotSpd; busy (+0xBEC 0x100) until the motion ends; every frame turnTowards
// 0x00700690(move target +0xC80, 16, ...) (16 of 4096 = 1.4 deg a 1/30 s). LP1's unit yaw = the motion's root turn +
// that pull toward the move target: at the s223 door lock the leader's turn (0xD, +90 deg from 100) ended at 165.6 with
// the move target already on the lock (CMD 1 0x22 the same tick: 190 - 17 x 1.4 = 166). LP2's port of the act
// (uHuman::vfunc_354 0x00C44740) plays LP2's motions 0..3 and does not turn a brain-paused body (Squad7 probe), so
// ours plays LP1's four motions (lp1_leadermot.py slots 0xC..0xF of bank 0xE, root rotation taken out) as act
// (2, kTurnStep) through our mode-2 hook and turns the unit itself: yaw = start + the motion's own root yaw curve
// (below, lp1_leadermot.py info) + LP1's pull toward the aim point, 1.40625 deg per 1/30 s.
constexpr u8 kTurnStep = 0x20;   // not one of uHm04's / uHm41's own steps (0..7 / 1..6, 0x10..0x16)
const float kTurn90[17] = {1, 3, 7, 13, 19, 26, 33, 41, 49, 57, 64, 71, 77, 83, 87, 89, 90};
const float kTurn180[25] = {1, 3, 7, 12, 19, 26, 34, 43, 53, 63, 74, 85, 95, 106, 117, 127, 137, 146, 154, 161, 168, 173, 177, 179, 180};
constexpr float kTurnPull = 16.f * 360.f / 4096.f;   // deg per 1/30 s
using SetEuler_t = void(__fastcall*)(u8* coord, void* edx, const float* euler);   // 0x00677B00, RET 4 (radians)
float YawOf(u8* u) {   // degrees, from the quaternion at +0x40 (forward = +z), as lp1_squad.cpp
    float q[4] = {};
    for (int i = 0; i < 4; i++) Rd(u + 0x40 + i * 4, &q[i]);
    return atan2f(2.f * (q[0] * q[2] + q[3] * q[1]), 1.f - 2.f * (q[0] * q[0] + q[1] * q[1])) * 180.f / 3.14159265f;
}
void SetYaw(u8* u, float deg) {
    __declspec(align(16)) float e[4] = {0.f, deg * 3.14159265f / 180.f, 0.f, 0.f};
    Lp2LockSnap lp2snap;
    __try { ((SetEuler_t)0x00677B00)(u, nullptr, e); }
    __except (Lp2LockFault(GetExceptionCode(), lp2snap, "lp1_leadermot.cpp SetYaw")) {}
}
float Wrap(float d) { while (d > 180.f) d -= 360.f; while (d < -180.f) d += 360.f; return d; }
float TurnCurve(int mot, float f) {   // the motion's root yaw (deg, 0..90 / 180) at frame f
    const float* t = mot >= 0xE ? kTurn180 : kTurn90;
    int n = mot >= 0xE ? 25 : 17;
    if (f <= 0.f) return t[0];
    if (f >= (float)(n - 1)) return t[n - 1];
    int i = (int)f;
    return t[i] + (t[i + 1] - t[i]) * (f - (float)i);
}
int TurnFrames(int mot) { return mot >= 0xE ? 25 : 17; }
bool TurnStep(u8* u, G& g, u8 sub) {
    auto next = [&](u8 s) { Wr<u8>(u + kSub, s); };
    double now = GameNow();
    if (sub == 0) {
        Play(u, Mot(g.turnMot), 10.f, 0.f, BaseSpd(u), 0);
        SetBusy(u);
        next(1);
        g.plays++;
        g.corr = 0.f;
        g.turnT = now;
        return true;
    }
    if (sub != 1) return true;
    float f = Frame(u);
    // the motion's end: layer 0's end bits, or its last frame (some bodies held the last frame without the bits: the
    // act then ran into the 1 s timeout, 6 of 29 in a split-up)
    bool end = Ended(u) || (f >= (float)(TurnFrames(g.turnMot) - 1) - 0.01f && now - g.gat > 0.3);
    float mot = g.side * (TurnCurve(g.turnMot, end ? 99.f : f) - TurnCurve(g.turnMot, 0.f));
    float dt30 = now > 0 && g.turnT > 0 ? (float)((now - g.turnT) * 30.0) : 1.f;
    if (dt30 < 0.f) dt30 = 0.f;
    if (dt30 > 4.f) dt30 = 4.f;
    g.turnT = now;
    float p[3];
    if (Pos(u, p)) {
        float dx = g.aim[0] - p[0], dz = g.aim[2] - p[2];
        if (dx * dx + dz * dz > 100.f) {
            // Squad7 2026-12-10: LP1 0x00830F20 pulls toward the target heading + the act's offset +0xB8A (0xC: 0x400 = +90,
            // 0xD: 0xC00 = -90, 0xE / 0xF: 0x800 = 180), not toward the heading itself: LP1p at 60 Hz, s223 start, -33.5 ->
            // -100.2 for a -90 motion with the wire at -87 (+23.3 all the way; ours ended -133 pulling toward -87)
            float off = g.turnMot == 0xC ? 90.f : g.turnMot == 0xD ? -90.f : 180.f;
            float err = Wrap(atan2f(dx, dz) * 180.f / 3.14159265f + off - (g.yaw0 + mot + g.corr)), st = kTurnPull * dt30;
            g.corr += err > st ? st : err < -st ? -st : err;
        }
    }
    SetYaw(u, g.yaw0 + mot + g.corr);
    if (end) { ClearBusy(u); next(2); g.turnDone = true; }
    return true;
}

// ---------------------------------------------------------------- uHm04::vfunc_94 (act mode 2), LP1's 0x00824950
using Mode2_t = void(__fastcall*)(u8* self, void* edx);
Mode2_t oMode2 = nullptr;
// one LP1 step; false = not ours (LP2's port runs it)
bool Step(u8* u, G& g, u8 step, u8 sub) {
    auto next = [&](u8 s) { Wr<u8>(u + kSub, s); };
    if (step == kTurnStep && g.step == kTurnStep) return TurnStep(u, g, sub);   // Squad7 2026-12-09
    switch (step) {
    case 0:   // 0x00824950 case 0: 0x31D loop, blend 10; not busy
        if (sub == 0) { Play(u, Mot(0x31D), 10.f, 0.f, 1.f, 0); next(1); ClearBusy(u); g.plays++; }
        return true;
    case 1:   // 0x00824570: 0x308 blend 5 clamp, slide onto the target over the first 5 frames, then 0x315
    case 2: { // 0x008246F0: 0x308, then 0x316
        if (sub == 0) {
            Play(u, Mot(0x308), 5.f, 0.f, BaseSpd(u), 4);
            SetBusy(u);
            next(1);
            Pos(u, g.from);
            g.pinOn = false;
            g.plays++;
            return true;
        }
        if (step == 1 && sub == 1) {
            float f = Frame(u);
            if (f > 5.f) {
                if (g.hasTarget) SetPos(u, g.to);
                Wr<unsigned short>(u + kL0Attr, 1);   // LP1 +0x32A = 1: this layer's root motion off from here
                next(2);
            } else if (g.hasTarget) {
                float p[3];
                for (int i = 0; i < 3; i++) p[i] = g.from[i] + (g.to[i] - g.from[i]) * (f / 5.f);
                SetPos(u, p);
            }
        } else if (step == 1 && sub != 2) return true;
        if (step == 2 && sub != 1) return true;
        if (step == 2 && !g.pinOn && Frame(u) >= 35.f && Pos(u, g.pin)) {   // 0x308 frame 35: his spot (LP1's from 0.9 s on)
            g.pinOn = true;
            Wr<unsigned short>(u + kL0Attr, 1);
        }
        if (step == 2 && g.pinOn) {
            // Squad7 2026-12-10: LP1 (LP1p trace at the glass hatch): 0x308's root takes him 47 cm forward, back to 37, and he
            // stays there through 0x316. Ours did the same 0x308 slide (44 -> 34 cm), then fell back 19 cm at once when 0x316
            // began (LP2 places a root-moved body at the act's start + the new motion's root) and drifted to 3 cm of his
            // start (the jump begins in 0x308's last frames). Now from 0x308 frame 35 on, and through 0x316, the layer's root
            // motion is off (as LP1's lock step after its slide) and he is held where 0x308 had taken him (x / z)
            float p[3];
            if (Pos(u, p)) { p[0] = g.pin[0]; p[2] = g.pin[2]; SetPos(u, p); }
        }
        if (Ended(u)) {   // 0x315 / 0x316 blend 5; LP1 starts it again each time it ends (it stays in this sub-step)
            Play(u, Mot(step == 1 ? 0x315 : 0x316), 5.f, 0.f, BaseSpd(u), 4);
            if (step == 2) Wr<unsigned short>(u + kL0Attr, 1);
            ClearBusy(u);
            g.plays++;
        }
        return true;
    }
    case 3:   // 0x00824780: 0x308 from frame 47 backwards (blend 10, clamp): standing up
        if (sub == 0) { Play(u, Mot(0x308), 10.f, 47.f, -1.f, 4); SetBusy(u); next(1); g.plays++; }
        else if (sub == 1 && Ended(u)) ClearBusy(u);
        return true;
    case 4: { // 0x008247F0: bank 0 motion 4 backwards, loop (blend 10): backing off; busy for one cycle (LP1 1.17 s).
        // LP2 wraps 0 -> 34.x at once and flags it (state 4): count the cycle from that first wrap to the next one
        float f = Frame(u);
        if (sub == 0) { Play(u, Mot(0x004), 10.f, 0.f, -1.f, 0); SetBusy(u); next(1); g.plays++; g.lastFrame = 0.f; g.subAt = GameNow(); }
        else if (sub == 1) {
            if (f > g.lastFrame + 1.f && GameNow() - g.subAt > 0.2) { ClearBusy(u); next(2); }
            g.lastFrame = f;
        }
        return true;
    }
    case 6: case 7:   // FUN_0082A9C0(0x317 / 0x31A, 10, 0, 1.0, 0)
        if (sub == 0) { SetBusy(u); Play(u, Mot(step == 6 ? 0x317 : 0x31A), 10.f, 0.f, 1.f, 0); next(1); g.plays++; }
        else if (sub == 1 && Ended(u)) ClearBusy(u);
        return true;
    }
    return false;
}
// Squad8 2026-11-28: the squad members' hand signals (CMD B 0x10..0x16 of their scripts = requestAction(2, n); Sound8
// plays their LP1 sounds). LP1 uHm41's mode-2 handler 0x0082AC30 plays the same hm04 bank 3 as the leader's (uHm41
// class resources 0x0082A390: motion\hm\hm04\hm04 as bank 3), so our list (bank 0xE) serves them too:
//   0x10 a random idle (mUserWork_6 % 3: 1 -> 0x312 / 0x313, 2 -> 0x314, else 0x310 / 0x311), once, not busy
//   0x11 0x319 once (FUN_0082AA40: blend 10, not busy); 0x12 / 0x13 / 0x14 0x31A / 0x31B (attr 4) / 0x31C, busy until
//   it ends (FUN_0082A9C0); 0x15 0x31C held between frames 18 and 28 (+-0.2 speed, 0x0082A790); 0x16 0x31C on from where
//   it is, busy until it ends (0x0082A860). LP2's port (uHm41::vfunc_94 0x00C37BA0) is the same code on LP2's bank 3.
bool StepMember(u8* u, G& g, u8 step, u8 sub) {
    auto next = [&](u8 s) { Wr<u8>(u + kSub, s); };
    if (step == kTurnStep && g.step == kTurnStep) return TurnStep(u, g, sub);   // Squad7 2026-12-09
    switch (step) {
    case 0x10: case 0x11:
        if (sub == 0) {
            int m = 0x319;
            if (step == 0x10) {
                unsigned w = 0;
                Rd(u + kUserWork6, &w);
                m = w % 3 == 1 ? 0x312 + (rand() & 1) : w % 3 == 2 ? 0x314 : 0x310 + (rand() & 1);
            }
            Play(u, Mot(m), 10.f, 0.f, 1.f, 0); next(1); g.plays++;
        }
        return true;
    case 0x12: case 0x13: case 0x14: case 0x16:
        if (sub == 0) {
            int m = step == 0x12 ? 0x31A : step == 0x13 ? 0x31B : 0x31C;
            float from = 0.f;
            unsigned short cur = 0;
            if (step == 0x16 && Rd(u + kL0Motion, &cur) && cur == (unsigned short)Mot(0x31C)) from = Frame(u);
            SetBusy(u);
            Play(u, Mot(m), 10.f, from, 1.f, step == 0x12 || step == 0x14 ? 0 : 4);
            next(1); g.plays++;
        } else if (sub == 1 && Ended(u)) ClearBusy(u);
        return true;
    case 0x15: {
        float f = Frame(u);
        if (sub == 0) { Play(u, Mot(0x31C), 10.f, 0.f, 1.f, 4); next(1); g.plays++; }
        else if (sub == 1 && f >= 28.f) { Play(u, Mot(0x31C), 10.f, 28.f, -0.2f, 4); next(2); }
        else if (sub == 2 && f <= 18.f) { Play(u, Mot(0x31C), 10.f, 18.f, 0.2f, 4); next(1); }
        return true;
    }
    }
    return false;   // LP2's port (its steps 1..6 are uHm41's own)
}
Mode2_t oMode2M = nullptr;   // Squad8 2026-11-28: uHm41::vfunc_94 0x00C37BA0 (the members)
bool IsMember(u8* u) { DWORD t = 0; return Rd(u + 0x1C, &t) && (t & 0xFFFF0000) == kTypeHm41; }
void __fastcall hkMode2(u8* self, void* edx) {
    g_hookCalls++;
    bool member = IsMember(self);   // Squad8 2026-11-28
    bool ours = false;
    if (g_on && self) {
        std::lock_guard<std::mutex> l(g_l);
        auto b = g_bank.find(self);
        void* list = nullptr;
        if (b != g_bank.end() && b->second && Rd(self + kBankOff, &list) && list) {
            u8 step = 0, sub = 0;
            Rd(self + kStep, &step);
            Rd(self + kSub, &sub);
            G& g = g_g[self];
            if ((int)step == g.step && !g.seen) {
                g.seen = true;
                Lp1MissionLog("leader gesture (2, %d): the body runs it (+%.2f s game time)", g.step, GameNow() - g.gat);
            }
            ours = member ? StepMember(self, g, step, sub) : Step(self, g, step, sub);   // Squad8 2026-11-28: members
        }
    }
    if (ours) { g_ours++; return; }
    (member ? oMode2M : oMode2)(self, edx);
}

// ---------------------------------------------------------------- the leader's body: our motion list as bank 0xE
u8* LeaderBody(int handle, Lp1SquadMember* out = nullptr) {
    Lp1SquadMember m;
    if (!Lp1SquadGet(handle, &m) || !m.present || !m.alive || m.vs || !m.unit) return nullptr;
    DWORD t = 0;
    if (!Rd((u8*)m.unit + 0x1C, &t) || ((t & 0xFFFF0000) != kTypeHm04 && (t & 0xFFFF0000) != kTypeHm41)) return nullptr;   // uHm04 (the leader); Squad8: uHm41 (members)
    if (out) *out = m;
    return (u8*)m.unit;
}
bool HangBank(u8* u) {
    std::lock_guard<std::mutex> l(g_l);
    auto it = g_bank.find(u);
    if (it != g_bank.end()) return it->second;
    void* cur = nullptr;
    if (!Rd(u + kBankOff, &cur)) return false;
    if (cur) { g_bank[u] = false; Log("lp1 leader: bank 0x%X of %p already holds %p: LP2's mode-2 port stays", kBank, u, cur); return false; }
    if (!NativeFile(kPath, ".lmt")) {
        g_bank[u] = false;
        Lp1MissionLog("leader gestures: %s.lmt missing (python lp1-port\\lp1_leadermot.py --out <copy>\\nativePC\\lpc): LP2's mode-2 port", kPath);
        return false;
    }
    BYTE* r = LoadList();   // one reference per body: its uModel releases its banks when it goes
    if (!r) { g_bank[u] = false; Lp1MissionLog("leader gestures: getResource(%s) failed", kPath); return false; }
    Wr<void*>(u + kBankOff, r);
    g_bank[u] = true;
    Lp1MissionLog("leader gestures: LP1's hm04 motions on the leader %p as bank 0x%X (%p)", u, kBank, r);
    return true;
}

void OnLoad(const char*) { std::lock_guard<std::mutex> l(g_l); g_g.clear(); g_bank.clear(); }
void OnUnload(const char*) { std::lock_guard<std::mutex> l(g_l); g_g.clear(); g_bank.clear(); }
void OnFrame(const char*, double, float) {
    if (!g_on || !g_hooked) return;
    int n = Lp1SquadCount();
    for (int h = 0; h < n; h++) {
        Lp1SquadMember m;
        u8* u = LeaderBody(h, &m);
        if (u) {   // Squad7 2026-12-09: a turn act that ended (or ran 1 s past its motion): stand, brain back
            bool end = false;
            double since = 0;
            {
                std::lock_guard<std::mutex> l(g_l);
                auto it = g_g.find(u);
                if (it != g_g.end() && it->second.step == kTurnStep) {
                    G& g = it->second;
                    since = GameNow() - g.gat;
                    unsigned short act = 0xFFFF;
                    Rd(u + 0xB78, &act);
                    if ((act & 0xFF) != 2 && Now() - g.at > 0.25) { end = true; g.step = -1; g_turnCut++; }   // a move took the body
                    else if (g.turnDone || since > TurnFrames(g.turnMot) / 30.0 / BaseSpd(u) + 1.0) { end = true; g.step = -1; g_turnEnds++; if (!g.turnDone) g_turnLate++; }
                    if (end) g.turnEndAt = GameNow();
                }
            }
            if (end) {
                Lp1SquadGesture(h, false, "turn act end");
                Lp1MissionLog("squad turn act: #%d done after %.2f s game time, yaw %.0f", h, since, YawOf(u));
            }
        }
        if (!u || !m.leader || !m.awake) continue;
        HangBank(u);
        std::lock_guard<std::mutex> l(g_l);
        auto it = g_g.find(u);
        if (it == g_g.end() || it->second.step < 0) continue;
        G& g = it->second;
        if (!g.busyLogged && g.seen && !Busy(u)) {
            g.busyLogged = true;
            Lp1MissionLog("leader gesture (2, %d): busy off after %.2f s game time (motion 0x%X frame %.1f)", g.step, GameNow() - g.gat,
                          [&] { unsigned short v = 0; Rd(u + kL0Motion, &v); return (unsigned)v; }(), Frame(u));
        }
    }
}
const Lp1StageHook kHook = {"leader gestures (Leader)", nullptr, OnLoad, OnFrame, nullptr, OnUnload};
const char* Who(const char* w) { return w && *w ? w : "?"; }
}  // namespace

bool Lp1LeaderMotOn() { return g_on && g_hooked; }

// Squad7 2026-12-09: LP1's turn act (0, 0x11) on a squad body (see TurnStep)
float Lp1SquadTurnMotion(int handle, float turnYawDeg, const float aim[3], const char* who) {
    if (!Lp1LeaderMotOn()) return -1.f;
    u8* u = LeaderBody(handle);
    if (!u || !HangBank(u)) return -1.f;
    float y0 = YawOf(u), e = Wrap(turnYawDeg - y0);
    int mot = fabsf(e) > 112.5f ? (e > 0.f ? 0xF : 0xE) : (e > 0.f ? 0xD : 0xC);
    {
        std::lock_guard<std::mutex> l(g_l);
        G& g = g_g[u];
        g = G();
        g.step = kTurnStep;
        g.at = Now();
        g.gat = GameNow();
        g.handle = handle;
        g.turnMot = mot;
        g.side = e > 0.f ? 1.f : -1.f;
        g.yaw0 = y0;
        for (int i = 0; i < 3; i++) g.aim[i] = aim[i];
    }
    if (!Lp1SquadGesture(handle, true, who)) {   // brain paused, the squad driver leaves the body alone
        std::lock_guard<std::mutex> l(g_l);
        g_g[u].step = -1;
        return -1.f;
    }
    if (!Req(u, 2, kTurnStep)) return -1.f;
    g_turns++;
    float secs = TurnFrames(mot) / 30.f / BaseSpd(u);
    Lp1MissionLog("squad turn act by %s: #%d %.0f deg from %.0f (LP1 motion 0x%X, %.2f s)", who && *who ? who : "?", handle, e, y0, mot, secs);
    return secs;
}
bool Lp1SquadTurnAim(int handle, const float aim[3]) {   // LP1: the move target changed under the turn (CMD 1 n)
    u8* u = LeaderBody(handle);
    if (!u) return false;
    std::lock_guard<std::mutex> l(g_l);
    auto it = g_g.find(u);
    if (it == g_g.end() || it->second.step != kTurnStep) return false;
    for (int i = 0; i < 3; i++) it->second.aim[i] = aim[i];
    return true;
}
double Lp1BodyTurnEndedAgo(const void* unit) {   // Squad7 2026-12-22
    std::lock_guard<std::mutex> l(g_l);
    auto it = g_g.find((u8*)unit);
    double now = GameNow();
    if (it == g_g.end() || now < 0 || it->second.turnEndAt < 0) return 1e9;
    return now - it->second.turnEndAt;
}
bool Lp1SquadTurning(int handle) {
    u8* u = LeaderBody(handle);
    if (!u) return false;
    std::lock_guard<std::mutex> l(g_l);
    auto it = g_g.find(u);
    return it != g_g.end() && it->second.step == kTurnStep;
}
void Lp1SquadTurnCounters(unsigned* started, unsigned* ended, unsigned* late, unsigned* cut) { *started = g_turns; *ended = g_turnEnds; *late = g_turnLate; *cut = g_turnCut; }

bool Lp1LeaderGesture(int handle, int step, const float target[3], const char* who) {
    if (!Lp1LeaderMotOn()) return false;
    u8* u = LeaderBody(handle);
    if (!u || !HangBank(u)) return false;
    if (Lp1SquadGestureBlocked(handle)) return false;   // VsDetail2 2026-12-09: on its wire / in Follow (lp1_squad.cpp)
    unsigned short act = 0xFFFF;
    Rd(u + 0xB78, &act);   // uCharacter::mActNo (step << 8 | mode)
    {
        std::lock_guard<std::mutex> l(g_l);
        G& g = g_g[u];
        if (g.step == step && act == (unsigned short)((step << 8) | 2)) return true;   // LP1: the same act is not restarted
        g = G();
        g.step = step;
        g.at = Now();
        g.gat = GameNow();
        g.handle = handle;
        g.hasTarget = target != nullptr;
        if (target) for (int i = 0; i < 3; i++) g.to[i] = target[i];
    }
    Lp1SquadGesture(handle, true, who);   // brain paused, the squad driver leaves the body alone
    bool ok = Req(u, 2, step);
    float p[3] = {};
    Pos(u, p);
    if (target)
        Lp1MissionLog("leader gesture (2, %d) by %s at %.0f %.0f %.0f, target %.0f %.0f %.0f (%.0f cm)%s", step, Who(who), p[0], p[1], p[2],
                      target[0], target[1], target[2], sqrtf((target[0] - p[0]) * (target[0] - p[0]) + (target[2] - p[2]) * (target[2] - p[2])), ok ? "" : " FAILED");
    else
        Lp1MissionLog("leader gesture (2, %d) by %s at %.0f %.0f %.0f%s", step, Who(who), p[0], p[1], p[2], ok ? "" : " FAILED");
    return ok;
}

bool Lp1LeaderGestureBusy(int handle) {
    u8* u = LeaderBody(handle);
    if (!u) return false;
    std::lock_guard<std::mutex> l(g_l);
    auto it = g_g.find(u);
    if (it == g_g.end() || it->second.step < 0) return false;
    // until the body runs OUR step (the previous (2, n) may still be there for a frame), the act counts as busy
    if (!it->second.seen) { double g = GameNow(); return g >= 0 ? g - it->second.gat < 0.5 : Now() - it->second.at < 0.5; }
    return Busy(u);
}

int Lp1LeaderGestureStep(int handle) {
    u8* u = LeaderBody(handle);
    if (!u) return -1;
    std::lock_guard<std::mutex> l(g_l);
    auto it = g_g.find(u);
    if (it == g_g.end() || it->second.step < 0) return -1;
    unsigned short act = 0xFFFF;
    Rd(u + 0xB78, &act);
    if ((act & 0xFF) != 2 && Now() - it->second.at > 0.25) {   // something else took the body (a move, a death, LP2)
        Lp1MissionLog("leader gesture (2, %d): the body left act mode 2 (act 0x%04X)", it->second.step, act);
        it->second.step = -1;
        return -1;
    }
    return it->second.step;
}

void Lp1LeaderGestureEnd(int handle, const char* who) {
    u8* u = LeaderBody(handle);
    int was = -1;
    double since = 0;
    if (u) {
        std::lock_guard<std::mutex> l(g_l);
        auto it = g_g.find(u);
        if (it != g_g.end() && it->second.step >= 0) { was = it->second.step; since = GameNow() - it->second.gat; it->second.step = -1; }
    }
    if (was < 0) return;
    Lp1SquadGesture(handle, false, who);   // stand (act 0), brain back, hold here
    Lp1MissionLog("leader gesture (2, %d) ended by %s after %.2f s game time", was, Who(who), since);
}

void Lp1LeaderMotInstall() {
    static bool done;
    if (done) return;
    done = true;
    g_on = GetPrivateProfileIntW(L"LP1Test", L"LeaderGestures", 1, (g_gameDir + L"\\LPC.ini").c_str());
    if (g_on) g_hooked = HookCode((void*)0x00C21610, (void*)hkMode2, (void**)&oMode2, "uHm04::vfunc_94 0x00C21610 (act mode 2: LP1's leader gestures, Leader)");
    if (g_on && g_hooked && GetPrivateProfileIntW(L"LP1Test", L"SquadHandSignals", 1, (g_gameDir + L"\\LPC.ini").c_str()))   // Squad8 2026-11-28
        HookCode((void*)0x00C37BA0, (void*)hkMode2, (void**)&oMode2M, "uHm41::vfunc_94 0x00C37BA0 (act mode 2: LP1's squad hand signals, Squad8)");
    Lp1MissionAddHook(&kHook);
    Log("lp1 leader: gestures %s ([LP1Test] LeaderGestures=%d): LP1's uHm04 act mode 2 with LP1's hm04 motions (%s.lmt, bank 0x%X)",
        g_on && g_hooked ? "on" : "off", g_on, kPath, kBank);
}
