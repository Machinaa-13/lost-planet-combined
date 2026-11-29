// s223's tutorial Akrid runs LP1's entrance act (Squad6, 2026-11-26; parity s223-SQ14 / SQ04).
//
// Real LP1 (game\LP1x, Retour's tour with god only, work\scratch\squad6\lp1_tour1.json): group 20's uAk09 (ObjSet
// variant 3, unit +0xB88 = 3) drops off the ledge at (16881, 1400, -56853) and runs straight north to (16881, 72,
// -50520) in ~6 s, then holds there; its act stays 0x1001 (mode 1, act 0x10) the whole time although its target is you
// in the pit, until the squad kills it there (9.8 s after the wake; Squad3's LP1i run 11.6 s at (16853, 72, -50762)).
// LP1's cThinkEmAk09::vfunc_42 (0x006E5770) gives each variant its first act: 1 / 7 -> (0, 0x95), 2 -> (1, 0x11),
// 3 -> (1, 0x10), 6 -> (1, 0x12), else (0, 0x90).
// Ours: the unit reads variant 2 at +0x1C (LP1's record: 3); LP2's set-up gives it (1, 7), then LP2's think asks
// (1, 0x11) (LP1 variant 2's act): it stopped at z ~-51900 after ~4.5 s, turned (1, 6) / (1, 7) and came back south
// through the pit for you (LP2z: died at (16844, -66, -55512) 11.2 s after the wake, or out-ran the squad and died
// 21.7 s in at (17019, -4, -56401)). The squad advanced after it, ended the fight in / south of the pit, 20-30 m nearer
// their split-up points (hm41_move[0x39..0x3C]) than LP1's, and set 14/10..16 early (Retour's s223-SQ14).
// Here: on s223, whenever LP2 asks the group-20 uAk09 for (1, 0x11) we ask (1, 0x10) instead (LP1's act for its
// variant; LP2's own uAk09 has it: a straight run, then it holds). LP2z with it: runs north and holds at (16882, 72,
// -50534) 6.5 s after the wake, the squad kills it there 8.1 s in (LP1 9.8 / 11.6 s at (16912, 72, -50708) /
// (16853, 72, -50762)). Not ported: LP1's later switch to fighting a squad member (LP1i 9.7 s in, act 0x601) when it
// lives longer. Its act changes are logged (lp1_log "ak09run: ..."). [LP1Test] Ak09EntranceAct=1 (0 = LP2's way).
#include "../lpc.h"
#include "../lp2_locks.h"
#include "mission.h"
#include "lp1_squad.h"   // Squad7 2026-11-28: the squad members (target pick)
#include <cmath>
#include <cstdio>
#include <map>

namespace {

typedef unsigned char u8;
constexpr DWORD kPlanetUnit = 0x018D0CD0;   // LP2 sPlanetUnit (move lines at +0x20, 0x18 each, first unit +0xC)
constexpr int kAkridLine = 23;              // the Akrid move line, as lp1_akfix.cpp

template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
template <class T> bool Wr(void* p, T v) { __try { *(T*)p = v; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; } }
using ReqAct_t = void(__fastcall*)(u8* self, void* edx, int mode, int act);   // uCharacter vtable +0xE8
bool SafeReq(u8* u, int mode, int act) {
    Lp2LockSnap snap;
    __try { ((ReqAct_t)(*(void***)u)[0xE8 / 4])(u, nullptr, mode, act); return true; }
    __except (Lp2LockFault(GetExceptionCode(), snap, "lp1_ak09run.cpp:SafeReq")) { return false; }
}

int g_on = 1;
struct Seen { DWORD lastAct = 0xFFFFFFFF; int asks = 0; bool held = false; u8* forced = nullptr; double heldAt = 0; };
std::map<u8*, Seen> g_units;
long g_asked;

// Squad7 2026-11-28 (parity s223-SQ04 / SQ14): who the tutorial Akrid goes for once its entrance hold ends.
// Real LP1 (Squad3's LP1i run, work\scratch\squad3\lp1_akrid1.json, 5 Hz): its mpTarget (+0xDAC) is you from the wake
// through the whole hold at the north spot; 10.0 s after the wake, the moment its act leaves (1, 0x10) for (1, 6), it
// is a squad uHm41 (29 m away; you 24 m) and it chases that member. Retour's LP1 runs a / b: it then dies on the 72
// floor at (16514, 68, -53038) / (16545, 64, -52969), among the squad. The pick is cThinkEnemy::vfunc_37 0x006FDAE0
// (think state 0x83, cThinkEnemy::vfunc_35): FUN_006C3A50 takes the nearest unit of the think's per-kind target slots
// (think +0x4C + kind * 4, distances +0x68 + kind * 4, kinds 0 1 2 3 5 allowed by mask +0x86), the preferred kind
// (+0x87) counting at 0.7 x its distance. Our reading (not every field traced): squad members count 0.7 x their 3D
// distance, you 1.0 x yours; the smallest is the target. LP1i: member 29 m x 0.7 = 20.3 < you 24.3.
// Ours: LP2's think after (1, 0x10) kept you and the Akrid ran for you (Squad6: dying at (16705, 7, -52978) /
// (16674, -47, -53594) when our squad was slow). Here, when its act first leaves (1, 0x10), we pick as above and give
// the member to LP2's think as its forced target: cThink::getTarget 0x00905560 answers think +0xB0 first when it is
// live, for every slot, so applyTargetToUnit 0x0090F930 makes it mpTarget (+0x1194) and the chase acts follow it.
// Kept while that member lives. [LP1Test] Ak09SquadTarget=1 (0 = LP2's choice).
int g_squadTgt = 1;
long g_retargets;
float D3(const float* a, const float* b) { float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2]; return sqrtf(x * x + y * y + z * z); }
bool Pos3(u8* u, float* p) { return u && Rd(u + 0x30, &p[0]) && Rd(u + 0x34, &p[1]) && Rd(u + 0x38, &p[2]); }
bool LiveUnit(u8* u) { DWORD f = 0; return u && Rd(u + 4, &f) && ((f & 7) == 1 || (f & 7) == 2); }
u8* ThinkOfUnit(u8* unit) {   // controller on the control line (22) whose +0x40 is the unit -> its think (+0x38)
    u8* su = nullptr;
    if (!Rd((void*)kPlanetUnit, &su) || !su) return nullptr;
    u8* c = nullptr;
    Rd(su + 0x20 + 22 * 0x18 + 0xC, &c);
    for (int n = 0; c && n < 8192; n++) {
        u8* chr = nullptr;
        if (Rd(c + 0x40, &chr) && chr == unit) { u8* t = nullptr; Rd(c + 0x38, &t); return t; }
        u8* next = nullptr;
        if (!Rd(c + 0xC, &next)) break;
        c = next;
    }
    return nullptr;
}
u8* PickLp1Target(u8* ak, float* youD, float* tgtD) {   // nullptr = you stay the target
    float a[3], p[3];
    if (!Pos3(ak, a)) return nullptr;
    u8* me = (u8*)Lp1MissionPlayer();
    float best = 3.0e38f;
    *youD = *tgtD = 0.f;
    if (me && Pos3(me, p)) { best = D3(a, p); *youD = best; }
    u8* pick = nullptr;
    for (int h = 0, n = Lp1SquadCount(); h < n; h++) {
        Lp1SquadMember m;
        if (!Lp1SquadGet(h, &m) || m.vs || !m.awake || !m.alive || !m.unit) continue;
        float d = D3(a, m.pos);
        if (d * 0.7f < best) { best = d * 0.7f; pick = (u8*)m.unit; *tgtD = d; }
    }
    return pick;
}

void OnLoad(const char*) {
    g_units.clear();
    g_on = GetPrivateProfileIntW(L"LP1Test", L"Ak09EntranceAct", 1, (g_gameDir + L"\\LPC.ini").c_str());
    g_squadTgt = GetPrivateProfileIntW(L"LP1Test", L"Ak09SquadTarget", 1, (g_gameDir + L"\\LPC.ini").c_str());   // Squad7
}
void OnUnload(const char*) { g_units.clear(); }

void OnFrame(const char*, double now, float) {
    u8* su = nullptr;
    if (!Rd((void*)kPlanetUnit, &su) || !su) return;
    u8* u = nullptr;
    Rd(su + 0x20 + kAkridLine * 0x18 + 0xC, &u);
    for (int n = 0; u && n < 4000; n++) {
        DWORD type = 0, f = 0, d80 = 0, act = 0;
        u8 group = 0;
        if (Rd(u + 0x1C, &type) && (type & 0xFFFF0000) == 0x03090000 && Rd(u + 4, &f) &&
            ((f & 7) == 1 || (f & 7) == 2) && Rd(u + 0xCD1, &group) && Rd(u + 0xD80, &d80) &&
            !((d80 >> 21) & 1) && Rd(u + 0x18, &act)) {
            if (!g_units.count(u)) Lp1MissionLog("ak09run: uAk09 %p awake: type 0x%08X group %u", u, type, group);
            Seen& s = g_units[u];
            DWORD ma = act & 0xFFFFFF00;   // mode +0x19, act +0x1A, step +0x1B
            if (ma != s.lastAct) {
                float p[3] = {};
                Rd(u + 0x30, &p[0]); Rd(u + 0x34, &p[1]); Rd(u + 0x38, &p[2]);
                Lp1MissionLog("ak09run: tutorial uAk09 %p (type 0x%08X) act (%u, 0x%02X) step %u at %.0f %.0f %.0f", u, type, (act >> 8) & 0xFF,
                              (act >> 16) & 0xFF, act >> 24, p[0], p[1], p[2]);
                s.lastAct = ma;
            }
            unsigned mode = (act >> 8) & 0xFF, a = (act >> 16) & 0xFF;
            if (group == 20 && mode == 1 && a == 0x10 && !s.held) { s.held = true; s.heldAt = now; }   // Squad7: LP1's hold
            if (g_squadTgt && group == 20 && s.held && !s.forced && !(mode == 1 && (a == 0x10 || a == 0x11))) {
                float youD = 0.f, tgtD = 0.f;
                u8* t = PickLp1Target(u, &youD, &tgtD);
                s.forced = t ? t : (u8*)1;   // 1 = picked: you (LP2's own target stays)
                if (t) g_retargets++;
                Lp1MissionLog("ak09run: tutorial uAk09 %p left its hold (act (%u, 0x%02X), %.1f s after it): LP1's re-pick "
                              "(cThinkEnemy::vfunc_37): %s (member %.0f m x 0.7 vs you %.0f m)", u, mode, a, now - s.heldAt,
                              t ? "a squad member" : "you", tgtD / 100.f, youD / 100.f);
            }
            if (s.forced && s.forced != (u8*)1) {   // keep it on that member while it lives
                u8* th = ThinkOfUnit(u);
                u8* cur = nullptr;
                if (!LiveUnit(s.forced)) { if (th && Rd(th + 0xB0, &cur) && cur == s.forced) Wr(th + 0xB0, (u8*)nullptr); s.forced = (u8*)1; }
                else if (th && Rd(th + 0xB0, &cur) && cur != s.forced) Wr(th + 0xB0, s.forced);
            }
            if (g_on && s.asks < 40 && group == 20 && mode == 1 && a == 0x11) {   // LP2's think may ask again: hold LP1's act
                s.asks++;
                bool ok = SafeReq(u, 1, 0x10);
                g_asked++;
                Lp1MissionLog("ak09run: tutorial uAk09 %p: LP2 asked (1, 0x11) (variant 2's act); LP1 variant 3 runs (1, 0x10) "
                              "(cThinkEmAk09::vfunc_42 0x006E5770): %s", u, ok ? "asked" : "FAILED");
            }
        }
        u8* next = nullptr;
        if (!Rd(u + 0xC, &next)) break;
        u = next;
    }
}

const Lp1StageHook kHook = {"ak09run (s223 tutorial Akrid entrance act)", "s223", OnLoad, OnFrame, nullptr, OnUnload};

}  // namespace

long Lp1Ak09RunAsked() { return g_asked; }
long Lp1Ak09Retargets() { return g_retargets; }   // Squad7 2026-11-28

void Lp1Ak09RunInstall() {
    static bool done;
    if (done) return;
    done = true;
    g_on = GetPrivateProfileIntW(L"LP1Test", L"Ak09EntranceAct", 1, (g_gameDir + L"\\LPC.ini").c_str());
    Lp1MissionAddHook(&kHook);
    Log("lp1 ak09run: s223 tutorial Akrid entrance act (1, 0x10) as LP1 ([LP1Test] Ak09EntranceAct=%d)", g_on);
}
