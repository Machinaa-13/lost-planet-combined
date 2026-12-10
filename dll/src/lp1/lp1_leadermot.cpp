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
};
std::map<u8*, G> g_g;            // per leader body
std::map<u8*, bool> g_bank;      // bodies we hung our list on (true) / failed (false)
unsigned g_hookCalls = 0, g_ours = 0;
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

// ---------------------------------------------------------------- uHm04::vfunc_94 (act mode 2), LP1's 0x00824950
using Mode2_t = void(__fastcall*)(u8* self, void* edx);
Mode2_t oMode2 = nullptr;
// one LP1 step; false = not ours (LP2's port runs it)
bool Step(u8* u, G& g, u8 step, u8 sub) {
    auto next = [&](u8 s) { Wr<u8>(u + kSub, s); };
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
        if (Ended(u)) {   // 0x315 / 0x316 blend 5; LP1 starts it again each time it ends (it stays in this sub-step)
            Play(u, Mot(step == 1 ? 0x315 : 0x316), 5.f, 0.f, BaseSpd(u), 4);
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
