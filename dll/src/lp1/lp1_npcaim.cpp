// Wayne's squad: the upper body follows the way they move (Gait 2026-11-08; Chris, Mission 0: "the NPCs looking
// straight while moving"). Header: lp1_npcaim.h. Notes: notes\lp1-missions.md "s223 doors and NPC facing (Gait,
// 2026-11-08)", notes\engine\ai-and-think.md "Squad aim while driven (Gait)".
//
// What was wrong. Our squad driver (lp1_squad.cpp) moves a member with its LP2 brain paused (controller +0x38 =
// null), turns the body (mQuat) toward the goal and requests run / walk. The body and the legs went the right way
// (heading = body yaw, measured), but LP2's humans hold their gun with an aim layer: uHuman::vfunc_536 (0x00C4AC30)
// blends the upper-body aim motions from the angle to uCharacterBase::mShootTargetPos (+0x1600) and
// mElevationAngle (+0x141C). Only the brain (cThinkEmHm40) writes mShootTargetPos, so with the brain paused it kept
// the last point the member looked at: running the other way, the torso and the gun stayed turned toward it ("looking
// straight"), e.g. member #2 running +z with its gun still aimed 10 m to -z (game\LP2v shots 20261108-1715xx).
// LP1's squad (real LP1, game\LP1s) never does that: body, head and gun face the way they run (act 0x1400 / 0x7800).
//
// Fix: every mission frame, for each squad human whose brain is paused by our driver and that runs / walks (act (0, 2) /
// (0, 1); not on the anchor wire, mStatus 0xC00000: the anchor shot takes its target from +0x1600), the aim point goes 10 m ahead of its body at
// chest height and the elevation to 0. With the brain running (fights, idle) LP2's own aim is left alone.
// Switch: [LP1Test] NpcAim=1 (0 = as before).
#include "../lpc.h"
#include "mission.h"
#include "lp1_squad.h"
#include "lp1_npcaim.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <mutex>

namespace {

typedef unsigned char u8;
constexpr DWORD kPlanetUnit = 0x018D0CD0;
constexpr int kLineControl = 22;
constexpr float kPi = 3.14159265f;

bool g_on = true;
bool g_idle = true;        // Squad8 2026-11-28: [LP1Test] NpcIdleAim
unsigned g_idleAimed;
// Squad8 2026-11-28: the brain writes its aim point in its own update (cThinkEmHm40::vfunc_07 0x009706E0, thiscall
// (arg, unit), RET 8), after our mission frame. So the idle aim is also written right after that update returns, for
// the units OnFrame picked this frame (lock-free list). (uHuman::vfunc_536, Gait's "aim layer", never runs for them.)
template <class T> bool Rd(const void* p, T* out);
template <class T> bool Wr(void* p, T v);
u8* volatile g_idleUnits[16];
volatile LONG g_idleN;
volatile LONG g_thinkHits;
using Think07_t = int(__fastcall*)(void* self, void* edx, void* a2, u8* unit);
Think07_t oThink07;
// CoopSync 2026-12-23: a co-op guest crashed at s223's start (LPC crash 20261223-171743): the squad think asks
// cThink::vfunc_99 0x00901B30 for the position of the player it serves (cThink +0x84 = player number); that player's
// record (g_playerList 0x01852080) was there but its unit (+0x484) not yet: a read of 0xB0. LP2 has no check there.
// Skip the think for that frame (solo never gets here: a player record always has its unit).
bool ServedPlayerMissing(void* self) {
    u8 pl = 0xFF;
    if (!Rd((u8*)self + 0x84, &pl) || pl >= 16) return false;
    u8* rec = nullptr;
    if (!Rd((u8*)0x01852080 + pl * 4, &rec) || !rec) return false;
    u8* body = nullptr;
    if (!Rd(rec + 0x484, &body)) return true;
    unsigned st = 0;
    if (!body || !Rd(body + 4, &st)) return true;
    return (st & 7) != 1 && (st & 7) != 2;
}
volatile LONG g_thinkSkips;
int __fastcall hkThink07(void* self, void* edx, void* a2, u8* unit) {
    if (ServedPlayerMissing(self)) {
        if (InterlockedIncrement(&g_thinkSkips) == 1) Log("lp1 npcaim: squad think skipped: the player it serves has no unit yet (co-op guest at a stage start)");
        return 0;
    }
    int r = oThink07(self, edx, a2, unit);
    LONG n = g_idleN;
    for (LONG i = 0; unit && i < n && i < 16; i++) {
        if (g_idleUnits[i] != unit) continue;
        float p[3], q[4] = {};
        if (Rd(unit + 0x30, &p[0]) && Rd(unit + 0x34, &p[1]) && Rd(unit + 0x38, &p[2])) {
            for (int k = 0; k < 4; k++) Rd(unit + 0x40 + k * 4, &q[k]);
            float y = atan2f(2.f * (q[0] * q[2] + q[3] * q[1]), 1.f - 2.f * (q[0] * q[0] + q[1] * q[1]));
            float aim[4] = {p[0] + 1000.f * sinf(y), p[1] + 150.f, p[2] + 1000.f * cosf(y), 0.f};
            for (int k = 0; k < 4; k++) Wr(unit + 0x1600 + k * 4, aim[k]);
            Wr(unit + 0x141C, 0.f);
            InterlockedIncrement(&g_thinkHits);
        }
        break;
    }
    return r;
}
std::mutex g_lock;
std::map<void*, u8*> g_ctrl;   // unit -> its controller (line 22: controller +0x40 = unit)
struct Mine { float aim[3] = {}; double backOffUntil = 0; bool wrote = false; };
std::map<void*, Mine> g_mine; // what we last wrote per unit: somebody else's write (the squad's anchor shot) wins
unsigned g_backoffs;
double g_lastScan;
unsigned g_frames, g_aimed, g_brain, g_wire;
int g_lastAimed;

template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
template <class T> bool Wr(void* p, T v) {
    __try { *(T*)p = v; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

void ScanControllers() {
    g_ctrl.clear();
    u8* su = nullptr;
    if (!Rd((void*)kPlanetUnit, &su) || !su) return;
    u8* c = nullptr;
    Rd(su + 0x20 + kLineControl * 0x18 + 0xC, &c);
    for (int n = 0; c && n < 4096; n++) {
        u8* chr = nullptr;
        if (Rd(c + 0x40, &chr) && chr) g_ctrl[chr] = c;
        u8* next = nullptr;
        if (!Rd(c + 0xC, &next)) break;
        c = next;
    }
}

float YawRad(u8* u) {   // forward = +z, from mQuat (+0x40)
    float q[4] = {};
    for (int i = 0; i < 4; i++) Rd(u + 0x40 + i * 4, &q[i]);
    return atan2f(2.f * (q[0] * q[2] + q[3] * q[1]), 1.f - 2.f * (q[0] * q[0] + q[1] * q[1]));
}

void OnLoad(const char*) {
    std::lock_guard<std::mutex> l(g_lock);
    g_ctrl.clear();
    g_mine.clear();
    g_lastScan = 0;
    InterlockedExchange(&g_idleN, 0);   // Squad8 2026-11-28
}

void OnFrame(const char*, double now, float) {
    if (!g_on) return;
    int n = Lp1SquadCount();
    if (n <= 0) return;
    std::lock_guard<std::mutex> l(g_lock);
    if (now - g_lastScan > 0.5) { ScanControllers(); g_lastScan = now; }
    g_frames++;
    int aimed = 0;
    u8* idle[16];
    LONG nIdle = 0;
    for (int h = 0; h < n; h++) {
        Lp1SquadMember m;
        if (!Lp1SquadGet(h, &m) || !m.present || !m.awake || !m.alive || m.vs || !m.unit) continue;
        u8* u = (u8*)m.unit;
        auto it = g_ctrl.find(u);
        if (it == g_ctrl.end()) continue;
        void* think = nullptr;
        if (!Rd(it->second + 0x38, &think)) continue;
        if (think) {   // its brain runs: LP2 aims
            g_brain++;
            g_mine[u].wrote = false;
            // Squad8 2026-11-28 (Chris, Mission 0: "looking in random directions"): with no target LP2's soldier brain
            // (cThinkEmHm40) sweeps its aim point left and right every few seconds (LP2w, members #1..#3 holding on the
            // lock platform: +0x1600 swung 20-30 deg each way, body yaw fixed). LP1's idle squad stands looking and
            // aiming the way it faces. So a member standing with its brain and no target (+0x1194) aims ahead of its body.
            u8* tgt = nullptr;
            Rd(u + 0x1194, &tgt);
            unsigned short act = 0xFFFF;
            Rd(u + 0xB78, &act);
            if (!g_idle || tgt || Lp1SquadFighting(h) || act != 0) continue;
            float p[3];
            if (!Rd(u + 0x30, &p[0]) || !Rd(u + 0x34, &p[1]) || !Rd(u + 0x38, &p[2])) continue;
            float y = YawRad(u);
            float aim[4] = {p[0] + 1000.f * sinf(y), p[1] + 150.f, p[2] + 1000.f * cosf(y), 0.f};
            for (int i = 0; i < 4; i++) Wr(u + 0x1600 + i * 4, aim[i]);
            Wr(u + 0x141C, 0.f);
            g_idleAimed++;
            if (nIdle < 16) idle[nIdle++] = u;
            continue;
        }
        if (Lp1SquadFighting(h)) { g_mine[u].wrote = false; continue; }  // Squad3 2026-11-24: an LP1 fight aims at its target
        DWORD st = 0;
        Rd(u + 0xCC0, &st);
        if (st & 0xC00000) { g_wire++; continue; }    // on the anchor wire: leave its target alone
        unsigned short act = 0;   // only our driver's run / walk (act (0, 2) / (0, 1)): an anchor shot or a climb keeps its target
        if (!Rd(u + 0xB78, &act) || (act & 0xFF) != 0 || ((act >> 8) != 1 && (act >> 8) != 2)) continue;
        Mine& w = g_mine[u];
        if (now < w.backOffUntil) continue;
        float cur[3] = {};
        for (int i = 0; i < 3; i++) Rd(u + 0x1600 + i * 4, &cur[i]);
        if (w.wrote && (fabsf(cur[0] - w.aim[0]) + fabsf(cur[1] - w.aim[1]) + fabsf(cur[2] - w.aim[2])) > 5.f) {
            w.wrote = false;              // the squad set it (lp1_squad.cpp StartAnchor: the anchor's target): leave it 6 s
            w.backOffUntil = now + 6.0;
            g_backoffs++;
            continue;
        }
        float p[3];
        if (!Rd(u + 0x30, &p[0]) || !Rd(u + 0x34, &p[1]) || !Rd(u + 0x38, &p[2])) continue;
        float y = YawRad(u);
        float aim[4] = {p[0] + 1000.f * sinf(y), p[1] + 150.f, p[2] + 1000.f * cosf(y), 0.f};
        for (int i = 0; i < 4; i++) Wr(u + 0x1600 + i * 4, aim[i]);   // uCharacterBase::mShootTargetPos
        Wr(u + 0x141C, 0.f);                                          // mElevationAngle
        memcpy(w.aim, aim, 12);
        w.wrote = true;
        aimed++;
    }
    for (LONG i = 0; i < nIdle; i++) g_idleUnits[i] = idle[i];
    InterlockedExchange(&g_idleN, nIdle);
    g_aimed += aimed;
    g_lastAimed = aimed;
}

const Lp1StageHook kHook = {"squad aim (Gait)", nullptr, OnLoad, OnFrame, nullptr, nullptr};

// LiveUnit 2026-11-30: at the area exit (before LP2 frees the old area's units) the idle list is emptied: hkThink07
// writes the aim into a unit that matches it, and a new stage's squad member could get the same address before OnLoad
// ran. The unit -> controller / last-write maps go too (only compared, refilled by the next scan).
void AreaExit() {
    InterlockedExchange(&g_idleN, 0);
    for (auto& u : g_idleUnits) u = nullptr;
    std::lock_guard<std::mutex> l(g_lock);
    g_ctrl.clear();
    g_mine.clear();
    g_lastScan = 0;
}

}  // namespace

std::string Lp1NpcAimStatus() {
    std::lock_guard<std::mutex> l(g_lock);
    char b[300];
    _snprintf_s(b, _TRUNCATE, "npcaim %s: %u frames, %u member-frames aimed ahead (now %d), %u with their brain (%u idle aimed ahead, %ld after the brain), %u on the wire, %u anchor shots left alone",
                g_on ? "on" : "off", g_frames, g_aimed, g_lastAimed, g_brain, g_idleAimed, (long)g_thinkHits, g_wire, g_backoffs);
    return b;
}

void Lp1NpcAimInstall() {
    g_on = GetPrivateProfileIntW(L"LP1Test", L"NpcAim", 1, (g_gameDir + L"\\LPC.ini").c_str()) != 0;
    g_idle = GetPrivateProfileIntW(L"LP1Test", L"NpcIdleAim", 1, (g_gameDir + L"\\LPC.ini").c_str()) != 0;   // Squad8 2026-11-28
    if (!g_on) { Log("lp1 npcaim: off ([LP1Test] NpcAim=0)"); return; }
    Lp1MissionAddHook(&kHook);
    AreaExitAddHook(&AreaExit, "lp1_npcaim");   // LiveUnit 2026-11-30
    if (g_idle) HookCode((void*)0x009706E0, (void*)hkThink07, (void**)&oThink07, "cThinkEmHm40::vfunc_07 0x009706E0 (squad idle aim, Squad8)");
    Log("lp1 npcaim: on (squad members driven by our code aim where they go; idle ones ahead: %d)", g_idle ? 1 : 0);
}
