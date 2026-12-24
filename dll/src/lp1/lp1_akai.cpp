// LP1's Akrid AI scripts on LP2's script interpreter, every ported class (Foes2, 2026-12-03; grew out of Foes'
// Sepia port in lp1_ak0b.cpp). Notes: notes\engine\lp1.md "Akrid AI scripts: LP1's tables, LP2's renumbering (Foes2)",
// lp1-rules\units.md, shared Foes2.md.
//
// LP2 still runs every Akrid think through cThinkScript bytecode with LP1's format, but its tables are LP2's rewrites:
// uAk09 (Dongo) replaces LP1's idle with LP2-only acts 0x96 / 0x97 / 0x98, uAk00 measures XZ where LP1 measures 3D
// and waits seconds where LP1 waits frames, uAk0B runs another script. work\lp1-port\lp1_akrid_ai.py copies LP1's
// tables from the player's own LP1 exe into lpc\akrid\akrid_think.bin, renumbering the conditions / commands LP2
// moved (LP1 condition 0x47 -> 0x48, 0x52..0x60 -> +2, commands 0x27 -> 0x28, 0x28..0x2E -> +2). Here, LP1 stages only:
//  1. The script runner FUN_00936090 (thiscall ctx, a, unit, table; RET 0xC; every think and the two-table runner
//     FUN_009361A0 go through it) gets LP1's function where LP2 passes a paired table (18 pairs: uAk09 4, uAk00 11,
//     uAk0B 3).
//  2. LP2's AI system: cThinkEnemy::vfunc_133 0x00989B30 sends an Akrid think to slot 142 (mode 0x88) when think
//     +0x21F0 is set (cThinkEmAk89's ctor and cThinkEmAk0B::vfunc_134 set it); LP1 has only the script path. The
//     ported classes' thinks keep it (flag cleared, 0x88 -> 0x85).
//  3. Condition 0x60000060 = LP1's 0x6000005E (stage number == arg, LP1 0x006CAC10 case 0x5E): LP2 has no case for
//     it (0). Answered from the loaded LP1 stage. (Foes' 0x60000060 "home leash" answer is gone: LP1's leash 0x60
//     is LP2's 0x62 FUN_00903DE0 now that the converter renumbers it.)
//  4. Squad7 2026-12-23 (job "routemarks"): LP1's marked route nodes for every think (soldiers, pirates; LP1 stages
//     only, lp1_routenodes.cpp): condition 0x60000001 (LP1 cThink::condRouteNodeExists 0x006C4080) and commands
//     0x60000019 / 0x6000001A (path goal := the nearest node with the mark, LP1 0x006C59A0 / 0x006C5A00), 0x60000010
//     (LP1 cThink::requestPathToPlayer 0x006CA1B0: here the path goal := the player, LP1's route search not ported).
//     LP2's cThink::vfunc_30 / vfunc_31 have no case for them; cThinkEmHm40 -> cThinkEnemy -> cThink passes them down.
//     [LP1Test] Lp1RouteMarks=1. AttackWin (Diff3) hooks cThinkEnemy's 0x0098A3F0 / 0x00F74E40, not these.
// [LP1Test] Lp1AkridAi=1 (0 = LP2's scripts everywhere); per class Lp1Ak09Ai / Lp1Ak00Ai / Lp1Ak0BAi (default 1).
// Data: python lp1-port\lp1_akrid_ai.py, python lp1-port\lp1_routenodes.py.
#include "../lpc.h"
#include "mission.h"
#include "lp1_routenodes.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

bool Lp1BossStageUp();   // lp1_boss.cpp
int Lp1ScriptStep();     // fpssafe.cpp

namespace {

using u8 = uint8_t;
constexpr uintptr_t kRunScript = 0x00936090, kCondition = 0x00913C10, kThinkTick = 0x00989B30;
constexpr uintptr_t kCommand = 0x00916290;   // cThink::vfunc_31 (thiscall this, ctx, unit, cmd, arg; RET 0x10)

struct Vt { uintptr_t vt; int cls; };
constexpr Vt kThinkVts[] = {{0x013DFC70, 0x09}, {0x013DFF00, 0x09}, {0x013DC5F8, 0x00}, {0x013E09C0, 0x0B}};

using Run_t = uint32_t(__fastcall*)(u8* ctx, void* edx, void* a, u8* unit, uintptr_t table);
using Cond_t = uint32_t(__fastcall*)(u8* think, void* edx, u8* unit, uint32_t cond, uint32_t arg);
using Tick_t = void(__fastcall*)(u8* think, void* edx, void* a, u8* unit);
Run_t oRun;
Cond_t oCond;
Tick_t oTick;
using Cmd_t = uint32_t(__fastcall*)(u8* think, void* edx, void* ctx, u8* unit, uint32_t cmd, uint32_t arg);
Cmd_t oCmd;
int g_route = 1;

int g_on = 1;
bool g_cls[256];
struct Pair { uintptr_t lp2; uintptr_t lp1; int cls; };
std::vector<Pair> g_pairs;
u8* g_buf;
bool g_loadTried;
volatile LONG g_swaps[256], g_turns[256], g_stageAnswers;
volatile LONG g_stageNo = -1;   // LP1 stage number of the loaded stage (0x104 for s104), -1 = none

template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

bool LoadScripts() {
    std::wstring path = g_gameDir + L"\\nativePC\\lpc\\akrid\\akrid_think.bin";
    FILE* f = _wfopen(path.c_str(), L"rb");
    if (!f) { Log("lp1 akai: %ls missing (python lp1-port\\lp1_akrid_ai.py): LP2's Akrid scripts stay", path.c_str()); return false; }
    std::vector<u8> b;
    u8 tmp[4096];
    size_t n;
    while ((n = fread(tmp, 1, sizeof tmp, f)) > 0) b.insert(b.end(), tmp, tmp + n);
    fclose(f);
    auto u32 = [&](size_t o, uint32_t* v) { if (o + 4 > b.size()) return false; memcpy(v, &b[o], 4); return true; };
    uint32_t ver = 0, np = 0, nrel = 0, size = 0;
    if (b.size() < 12 || memcmp(b.data(), "AKAI", 4) || !u32(4, &ver) || ver != 1 || !u32(8, &np) || np > 256) {
        Log("lp1 akai: %ls: bad header", path.c_str());
        return false;
    }
    std::vector<uint32_t> pw(3 * np);
    size_t o = 12;
    for (uint32_t i = 0; i < 3 * np; i++) if (!u32(o + 4 * i, &pw[i])) return false;
    o += 12 * np;
    if (!u32(o, &nrel) || nrel > 100000) return false;
    o += 4;
    std::vector<uint32_t> rel(nrel);
    for (uint32_t i = 0; i < nrel; i++) if (!u32(o + 4 * i, &rel[i])) return false;
    o += 4 * nrel;
    if (!u32(o, &size) || o + 4 + size != b.size()) { Log("lp1 akai: %ls: bad size", path.c_str()); return false; }
    o += 4;
    // never freed: LP2's interpreter keeps pointers into it in each think's script context
    u8* buf = (u8*)VirtualAlloc(nullptr, size, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!buf) return false;
    memcpy(buf, &b[o], size);
    for (uint32_t r : rel) {
        uint32_t v;
        if (r + 4 > size) { VirtualFree(buf, 0, MEM_RELEASE); return false; }
        memcpy(&v, buf + r, 4);
        if (v >= size) { VirtualFree(buf, 0, MEM_RELEASE); return false; }
        uint32_t abs = (uint32_t)(uintptr_t)(buf + v);
        memcpy(buf + r, &abs, 4);
    }
    for (uint32_t i = 0; i < np; i++) {
        if (pw[3 * i + 1] >= size) { VirtualFree(buf, 0, MEM_RELEASE); return false; }
        g_pairs.push_back({pw[3 * i], (uintptr_t)(buf + pw[3 * i + 1]), (int)(pw[3 * i + 2] & 0xFF)});
    }
    g_buf = buf;
    Log("lp1 akai: LP1's Akrid scripts loaded: %u tables, %u bytes, %u calls relocated, at %p", np, size, nrel, buf);
    return true;
}

int ThinkClass(u8* think) {
    uintptr_t vt = 0;
    if (!think || !Rd(think, &vt)) return -1;
    for (const Vt& v : kThinkVts) if (v.vt == vt) return v.cls;
    return -1;
}

// cThinkEnemy::vfunc_133 (thiscall think, a, unit; RET 8): picks the think mode. A ported class's think keeps
// LP1's script path on LP1 stages (LP2's AI system, mode 0x88 / slot 142, has no LP1 counterpart).
void __fastcall hkTick(u8* think, void* edx, void* a, u8* unit) {
    if (g_on > 0 && g_buf && g_stageNo >= 0 && Lp1BossStageUp()) {
        int c = ThinkClass(think);
        if (c >= 0 && g_cls[c]) {
            u8 flag = 0, mode = 0;
            if (Rd(think + 0x21F0, &flag) && flag) { __try { think[0x21F0] = 0; } __except (EXCEPTION_EXECUTE_HANDLER) {} }
            if (Rd(think + 0x220, &mode) && mode == 0x88) {
                __try { think[0x220] = 0x85; } __except (EXCEPTION_EXECUTE_HANDLER) {}
                InterlockedIncrement(&g_turns[c]);
            }
        }
    }
    oTick(think, edx, a, unit);
}

// The scripts' WAITF n (ops 8, 0x13, 0x26) puts n - 1 in the context's +0xDEC and every call takes 1 off: n frames, whatever
// their length. LP1 runs at 120 fps (measured in real LP1, s111 and s223: 120 per second), so on LP1 stages a call takes
// off as many LP1 frames as this frame is worth; 0 or 1 at 240 fps, 2 at 60. [LP1Test] Lp1ScriptRate (Turbo3 2026-12-24)
uint32_t RunAtLp1Rate(u8* ctx, void* edx, void* a, u8* unit, uintptr_t table) {
    const int step = Lp1ScriptStep();
    if (step == 1 || !ctx || !unit || !table || !*(void**)(ctx + 8) || ctx[0xF43]) return oRun(ctx, edx, a, unit, table);
    int* wait = (int*)(ctx + 0xDEC);
    const int before = *(uintptr_t*)(ctx + 0xDCC) == table ? *wait : 0;   // another table: the runner starts it, no wait left
    uint32_t op = oRun(ctx, edx, a, unit, table);
    if (before > 0) *wait = before > step ? before - step : 0;
    else if (op == 8 || op == 0x13 || op == 0x26) { int n = *wait + 1 - step; *wait = n > 0 ? n : 0; }   // the WAITF just ran
    return op;
}

uint32_t __fastcall hkRun(u8* ctx, void* edx, void* a, u8* unit, uintptr_t table) {
    if (g_on > 0 && g_buf && g_stageNo >= 0 && Lp1BossStageUp()) {
        for (const Pair& p : g_pairs) {
            if (p.lp2 == table) {
                if (g_cls[p.cls]) { table = p.lp1; InterlockedIncrement(&g_swaps[p.cls]); }
                break;
            }
        }
    }
    return RunAtLp1Rate(ctx, edx, a, unit, table);
}

uint32_t __fastcall hkCond(u8* think, void* edx, u8* unit, uint32_t cond, uint32_t arg) {
    if (cond == 0x60000001 && unit && Lp1RouteOn()) {   // Squad7 2026-12-23: LP1 condRouteNodeExists (LP2: no case)
        bool yes = Lp1RouteNodeExists(arg);
        Lp1RouteCount(0);
        if (yes) Lp1RouteCount(1);
        return yes ? 1u : 0u;
    }
    if (cond == 0x60000060 && g_on > 0 && g_stageNo >= 0 && Lp1BossStageUp()) {   // LP1 0x5E: stage number == arg (LP2: no case)
        InterlockedIncrement(&g_stageAnswers);
        return (uint32_t)g_stageNo == (arg & 0xFFF) ? 1u : 0u;
    }
    return oCond(think, edx, unit, cond, arg);
}

struct Run { u8* unit; double at; };   // units given a route goal (Lp1RouteVeto below)
constexpr int kRun = 32;
Run g_run[kRun];
volatile LONG g_runVetoes;
// Squad7 2026-12-24: two thinks run their scripts on two threads at once (s121: both pirates of group 51 get CMD
// 0x60000019 in the same frame); without the lock both took the same free slot and one pirate was not in g_run, so the
// brain's next (0, 0) ended its run step after one frame and it stood (about half the runs).
SRWLOCK g_runLock = SRWLOCK_INIT;
void RunTrack(u8* unit) {
    AcquireSRWLockExclusive(&g_runLock);
    struct Unlock { ~Unlock() { ReleaseSRWLockExclusive(&g_runLock); } } unlock;
    int free = -1, old = 0;
    for (int i = 0; i < kRun; i++) {
        if (g_run[i].unit == unit) { g_run[i].at = LpcTestNow(); return; }
        if (!g_run[i].unit && free < 0) free = i;
        if (g_run[i].at < g_run[old].at) old = i;
    }
    g_run[free >= 0 ? free : old] = Run{unit, LpcTestNow()};
}
bool UnitPos(const u8* u, float p[3]) { return u && Rd(u + 0x30, &p[0]) && Rd(u + 0x34, &p[1]) && Rd(u + 0x38, &p[2]); }
void SetPathGoal(u8* unit, const float p[3]) {   // LP2 uCharacterBase::setPathGoal 0x00900930: +0x1810..+0x181C
    __try { float* g = (float*)(unit + 0x1810); g[0] = p[0]; g[1] = p[1]; g[2] = p[2]; g[3] = 0.f; }
    __except (EXCEPTION_EXECUTE_HANDLER) {}
}
uint32_t __fastcall hkCmd(u8* think, void* edx, void* ctx, u8* unit, uint32_t cmd, uint32_t arg) {
    if (unit && (cmd == 0x60000019 || cmd == 0x6000001A || cmd == 0x60000010) && Lp1RouteOn()) {   // Squad7 2026-12-23
        float p[3], g[3];
        if (UnitPos(unit, p)) {
            if (cmd == 0x60000010) {   // LP1 requestPathToPlayer: a path to you (LP1's own route search: not ported)
                const u8* me = (const u8*)Lp1MissionPlayer();
                if (UnitPos(me, g)) { SetPathGoal(unit, g); Lp1RouteCount(4); }
            } else if (Lp1RouteNodeNearest(cmd == 0x6000001A ? 0x1000000u : arg, p, g)) {
                SetPathGoal(unit, g);
                Lp1RouteCount(2);
                RunTrack(unit);
                static volatile LONG logged = 0;
                if (InterlockedIncrement(&logged) <= 64)
                    Lp1MissionLog("route marks: unit %p at (%.0f %.0f %.0f) -> node 0x%X (%.0f %.0f %.0f), %.0f cm", unit, p[0], p[1], p[2],
                                  cmd == 0x6000001A ? 0x1000000u : arg, g[0], g[1], g[2],
                                  sqrtf((g[0] - p[0]) * (g[0] - p[0]) + (g[1] - p[1]) * (g[1] - p[1]) + (g[2] - p[2]) * (g[2] - p[2])));
            }
            else Lp1RouteCount(3);   // LP1 leaves the goal as it was
        }
        return 0;
    }
    return oCmd(think, edx, ctx, unit, cmd, arg);
}

void OnLoad(const char* stage) {
    Lp1RouteStage(stage);
    if (!g_loadTried) { g_loadTried = true; LoadScripts(); }
    long no = -1;
    if (stage && (stage[0] == 's' || stage[0] == 'S')) no = strtol(stage + 1, nullptr, 16);
    InterlockedExchange(&g_stageNo, no);
    Lp1MissionLog("akai: %s: LP1 Akrid scripts %s; table swaps uAk09 %ld / uAk00 %ld / uAk0B %ld, AI-system turns sent back "
                  "uAk09 %ld / uAk00 %ld / uAk0B %ld, stage answers %ld",
                  stage, g_buf ? "on" : "off", (long)g_swaps[9], (long)g_swaps[0], (long)g_swaps[0xB], (long)g_turns[9],
                  (long)g_turns[0], (long)g_turns[0xB], (long)g_stageAnswers);
}
void OnUnload(const char*) {
    InterlockedExchange(&g_stageNo, -1);
    Lp1RouteStage(nullptr);
    AcquireSRWLockExclusive(&g_runLock);
    for (Run& x : g_run) x.unit = nullptr;
    ReleaseSRWLockExclusive(&g_runLock);
}
const Lp1StageHook kHook = {"akai: LP1's Akrid AI scripts (Foes2)", nullptr, OnLoad, nullptr, nullptr, OnUnload};

}  // namespace

// For the door / scenarios: how often LP1's tables ran for a class (uAk number).
long Lp1AkridAiSwaps(int cls) { return cls >= 0 && cls < 256 ? (long)g_swaps[cls] : 0; }

void Lp1AkridAiInstall() {
    static bool done;
    if (done) return;
    done = true;
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    g_on = GetPrivateProfileIntW(L"LP1Test", L"Lp1AkridAi", 1, ini.c_str());
    g_cls[0x09] = GetPrivateProfileIntW(L"LP1Test", L"Lp1Ak09Ai", 1, ini.c_str()) > 0;
    g_cls[0x00] = GetPrivateProfileIntW(L"LP1Test", L"Lp1Ak00Ai", 1, ini.c_str()) > 0;
    g_cls[0x0B] = GetPrivateProfileIntW(L"LP1Test", L"Lp1Ak0BAi", 1, ini.c_str()) > 0;
    g_route = GetPrivateProfileIntW(L"LP1Test", L"Lp1RouteMarks", 1, ini.c_str());
    HookCode((void*)kRunScript, (void*)hkRun, (void**)&oRun, "think script runner 0x00936090 (LP1's Akrid scripts, Foes2; LP1's WAITF rate, Turbo3)");
    if (g_on > 0) {
        HookCode((void*)kThinkTick, (void*)hkTick, (void**)&oTick, "cThinkEnemy::vfunc_133 0x00989B30 (ported Akrid keep LP1's script path, Foes2)");
    }
    if (g_on > 0 || g_route > 0)
        HookCode((void*)kCondition, (void*)hkCond, (void**)&oCond, "cThink::vfunc_30_condition 0x00913C10 (LP1 conditions 0x5E (Foes2), 0x60000001 (route marks))");
    if (g_route > 0)
        HookCode((void*)kCommand, (void*)hkCmd, (void**)&oCmd, "cThink::vfunc_31 0x00916290 (LP1 commands 0x60000010 / 19 / 1A: marked route nodes, Squad7)");
    Lp1MissionAddHook(&kHook);
    Log("lp1 akai: [LP1Test] Lp1AkridAi=%d (uAk09 %d, uAk00 %d, uAk0B %d)", g_on, g_cls[9], g_cls[0], g_cls[0xB]);
}

// Squad7 2026-12-23: LP1's soldier scripts follow CMD 0x60000019 with ACT 0x7800 / 0x7200 (path run / walk to the goal,
// LP2 mode-0 steps 0x70..0x7B, uFighter::vfunc_364 0x009D8300) and wait for bit 21 (path end). In LP2 the brain's foot
// step (cThink::onFootStep 0x00928DE0 -> movementControl 0x00927B20) asks (0, 0) the next frame unless status 0x100 is
// set, which vfunc_364 leaves off for 0x72..0x75 / 0x78..0x7B: the run ended after one frame and the soldier stood
// (LP2 never starts these steps from a script). While a unit we gave a route goal is in such a step, a (0, 0) request is
// dropped (feel\swapmove.cpp's vfunc_58 / 59 hook asks lp1_akreact.cpp's HostSetActVeto); the step ends itself at the
// goal (bit 21), on a failed path search, or by any other request (hit, death, script).
long Lp1RouteVetoes() { return (long)g_runVetoes; }
bool Lp1RouteVeto(BYTE* unit, int mode, int step) {
    if (!unit || (mode & 0xFF) != 0 || (step & 0xFF) != 0 || g_route <= 0) return false;
    for (int i = 0; i < kRun; i++) {
        if (g_run[i].unit != unit) continue;
        u8 m = 0xFF, st = 0, sub = 3;
        Rd(unit + 0x19, &m); Rd(unit + 0x1A, &st); Rd(unit + 0x1B, &sub);
        if (m != 0 || st < 0x70 || st > 0x7B || LpcTestNow() - g_run[i].at > 60.0) {
            AcquireSRWLockExclusive(&g_runLock);
            if (g_run[i].unit == unit) g_run[i].unit = nullptr;
            ReleaseSRWLockExclusive(&g_runLock);
            return false;
        }
        // substep 3 = arrived (bit 21) or LP2's path search (0x00FB8EA0) failed: let it end. s121: group 51's #82 at
        // (-21163 -11402 76522) fails every time (on the nav mesh, same component as the node; asking again every frame
        // or every 0.5 s, or a straight move (substep 2) did not move it: Squad7 2026-12-23, R8..R11). Cause: two crates
        // marked the polygons around the node (lp1_objblock.cpp drops those marks on LP1 stages).
        if (sub >= 3) return false;
        InterlockedIncrement(&g_runVetoes);
        return true;
    }
    return false;
}
