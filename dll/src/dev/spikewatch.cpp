// DebugKit spike watch (2026-11-29; Toolsmith's "spike blame" design, Toolsmith.md #1). See debugkit.h.
//
// Why: Chris's LPC.log shows 150-554 ms frames in aArea_1_08 while our own parts (log, safe point, overlay, present)
// stay under 3 ms: the time is inside LP2. frametimes.cpp only times our code.
//
// How (all of it only with [Dev] SpikeWatch=1; default 1 in copies ([Dev] NoActivate=1), 0 in Chris's game):
//  * Frame = Present to Present (DkFrameBoundary, called from frametimes.cpp's FrameTimesPresentBegin).
//  * A sampler thread looks at the running frame every ~4 ms. Once it is older than [Dev] SpikeSampleMs (40), it samples
//    the game thread (marked in warp's hkAreaMove), the Present thread (if another) and up to 2 threads that read files
//    or loaded resources recently, every [Dev] SpikeSampleEveryMs (1) until the frame ends: SuspendThread,
//    GetThreadContext, one ReadProcessMemory of 2 KB of its stack, ResumeThread (nothing else while it is suspended: no
//    lock, no allocation, no log). Return addresses come from the EBP chain plus a stack scan (call instruction right
//    before; memwatch.cpp's test), named after the resume (LPC.sym for LP2, export tables for system DLLs).
//  * In the same frame it counts: file opens, ReadFile calls / bytes / time (the exe's imports), sResource::getResource
//    calls (lp1_redirect.cpp's hook; outermost calls, with the class + path of the slow ones), D3D11 Create* calls
//    (buffers, textures, views, input layouts, shaders) with their time, and the time in each of our per-frame entry
//    points (DK_SCOPE: warp's hkAreaMove calls, each LP1 stage hook's onFrame, door safe point, overlay, log) and in
//    LP2's main phases we can time cheaply (area update, unit move pass 0x004A1380, Havok step (clock.cpp), frame
//    limiter, Present).
//  * A frame over [Dev] SpikeMs (100) gets one LPC.log line ("spike: 532 ms ..."), a door event frame_spike, and its
//    blame in `read spikes` and in `read frametimes`' spike list.
// Idle cost: one bool per DK_SCOPE / counter when off; when on, two QPC reads per scope and ~30 interlocked swaps per
// Present, and a thread that wakes every 4 ms.
#include "lpc.h"
#include "dev/debugkit.h"
#include "lp2_locks.h"
#include "MinHook.h"
#include <d3d11.h>
#include <tlhelp32.h>
#include <algorithm>
#include <deque>
#include <map>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

std::string DkNameOf(DWORD a, bool withOffset, DWORD* func);  // debugkit.cpp
bool DkInOurCode(DWORD v);
bool DkAfterCall(DWORD r);
namespace door { void ProbeEvent(const char* kind, const Json& data); }

#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif

namespace {

bool g_on;
double g_sampleMs = 40, g_logMs = 100;
int g_everyMs = 1;
volatile DWORD g_gameTid, g_presentTid;

// ---------------------------------------------------------------- scopes
constexpr int kScopes = 96;
std::string g_scopeName[kScopes];
const void* g_scopeKey[kScopes];
volatile LONG64 g_scopeUs[kScopes];
volatile LONG g_nScopes;
std::mutex g_scopeM;

int Register(const void* key, const std::string& name) {
    std::lock_guard<std::mutex> l(g_scopeM);
    LONG n = g_nScopes;
    for (LONG i = 0; i < n; i++) if (key ? g_scopeKey[i] == key : (!g_scopeKey[i] && g_scopeName[i] == name)) return i;
    if (n >= kScopes) return -1;
    g_scopeName[n] = name;
    g_scopeKey[n] = key;
    MemoryBarrier();
    InterlockedExchange(&g_nScopes, n + 1);
    return n;
}

// ---------------------------------------------------------------- counters (current frame, any thread)
enum Cnt { C_OPENS, C_READS, C_READBYTES, C_READUS, C_RES, C_RESFILE, C_RESUS, C_D3D0, C_COUNT = C_D3D0 + 14 };
// D3D kinds: 0 buffer 1 texture 2 view 3 layout 4 vertex shader 5 geometry shader 6 pixel shader (count, us)
const char* kD3dName[7] = {"buffers", "textures", "views", "input layouts", "vertex shaders", "geometry shaders", "pixel shaders"};
volatile LONG64 g_cnt[C_COUNT];
struct SlowRes { char cls[40]; char path[120]; double ms; DWORD tid; };
CRITICAL_SECTION g_slowCs;
SlowRes g_slow[8];
int g_nSlow;
volatile DWORD g_ioTid[2];
volatile double g_ioSeen[2];

void NoteIoThread() {
    DWORD t = GetCurrentThreadId();
    if (t == g_gameTid || t == g_presentTid) return;
    double now = FtNowMs();
    for (int i = 0; i < 2; i++) if (g_ioTid[i] == t) { g_ioSeen[i] = now; return; }
    int o = g_ioSeen[0] <= g_ioSeen[1] ? 0 : 1;  // replace the one seen least recently
    g_ioTid[o] = t;
    g_ioSeen[o] = now;
}

// ---------------------------------------------------------------- frames
struct FrameRec {
    unsigned long long seq = ~0ull;
    double start = 0, ms = 0;
    LONG64 cnt[C_COUNT] = {};
    double scopeMs[kScopes] = {};
    int nScopes = 0;
    SlowRes slow[8];
    int nSlow = 0;
    long scenes0 = 0, scenes1 = 0;
    unsigned exits0 = 0, exits1 = 0;
};
FrameRec g_rec[8];
volatile LONG64 g_seq;
volatile double g_frameStart;
long g_scenesAtStart;
unsigned g_exitsAtStart;
volatile LONG g_forceMs;  // door: spikes test <ms> (game thread Sleep at the next safe point)

// ---------------------------------------------------------------- samples
struct Sample { BYTE thr; DWORD eip; DWORD chain[6]; BYTE n; };
constexpr int kMaxSamples = 12000;
Sample g_samp[kMaxSamples];
int g_nSamp;
std::string g_lockSeen[4];
int g_lockCount[4], g_lockRounds;

// A thread sampled in one late frame (DebugKit2 2026-11-30, after LP2m's sampler crash). Opened fresh for that frame
// and closed after it: never a cached handle (a thread id is reused by a new thread once the old one exits). Sampled
// only while it is alive (exit code STILL_ACTIVE) and only inside its own stack: [low, base) from its TEB (NT_TIB
// StackBase +4, DeallocationStack +0xE0C), so the stack copy never leaves the thread's stack.
struct Target { DWORD tid; HANDLE h; const char* role; DWORD stackBase, stackLow; };
typedef LONG(NTAPI* NtQIT_t)(HANDLE, int, PVOID, ULONG, PULONG);
struct TBI { LONG ExitStatus; PVOID TebBaseAddress; DWORD pid, tid; ULONG_PTR Affinity; LONG Priority, BasePriority; };
NtQIT_t NtQit() {
    static NtQIT_t q = (NtQIT_t)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQueryInformationThread");
    return q;
}
bool Rpm(DWORD a, void* out, SIZE_T n) {   // never raises: a bad address just fails
    SIZE_T got = 0;
    return a && ReadProcessMemory(GetCurrentProcess(), (void*)(uintptr_t)a, out, n, &got) && got == n;
}
bool StackRange(HANDLE h, DWORD* base, DWORD* low) {
    TBI tbi{};
    NtQIT_t q = NtQit();
    if (!q || q(h, 0, &tbi, sizeof(tbi), nullptr) < 0 || !tbi.TebBaseAddress) return false;
    DWORD teb = (DWORD)(uintptr_t)tbi.TebBaseAddress, tib[3] = {}, dealloc = 0;
    if (!Rpm(teb, tib, sizeof(tib))) return false;
    Rpm(teb + 0xE0C, &dealloc, 4);
    DWORD b = tib[1], lim = tib[2], lo = dealloc && dealloc < lim ? dealloc : lim;
    if (!b || !lo || b <= lo || b - lo > 0x10000000) return false;   // not a plausible stack: don't sample it
    *base = b;
    *low = lo;
    return true;
}
bool OpenTarget(DWORD tid, const char* role, Target* t) {
    *t = {tid, nullptr, role, 0, 0};
    if (!tid || tid == GetCurrentThreadId()) return false;
    HANDLE h = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, tid);
    if (!h) return false;
    DWORD code = 0;
    if (!GetExitCodeThread(h, &code) || code != STILL_ACTIVE || !StackRange(h, &t->stackBase, &t->stackLow)) {
        CloseHandle(h);
        return false;
    }
    t->h = h;
    return true;
}
void CloseTargets(Target* t, int n) {
    for (int i = 0; i < n; i++) if (t[i].h) { CloseHandle(t[i].h); t[i].h = nullptr; }
}
volatile LONG g_analyseFaults, g_samplerFaults;

bool IsExecImage(DWORD a) {
    MEMORY_BASIC_INFORMATION mi;
    if (a < 0x10000 || !VirtualQuery((void*)(uintptr_t)a, &mi, sizeof(mi)) || mi.State != MEM_COMMIT || mi.Type != MEM_IMAGE) return false;
    return (mi.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY)) != 0;
}

// LP2's job workers (sMain runs per-frame jobs on them: sMain::parallelFor / FUN_00404150 waits for them, so a frame
// whose game thread sits in WaitForMultipleObjects spent its time there). A worker's thread starts in
// sMain::vfunc_17 (0x0045C910, 84 bytes; notes\engine\mt-core.md): a return address into it near the bottom of its
// stack. Found without suspending anything: the TEB's StackBase, then the top 4 KB of the stack. 20 s after the
// first area update, then every 2 min (and at a spike when none are known yet).
constexpr int kWorkers = 8;
DWORD g_workers[kWorkers];
int g_nWorkers;
double g_workersAt;
void DiscoverWorkers(DWORD gt, DWORD pt) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (snap == INVALID_HANDLE_VALUE) return;
    DWORD pid = GetCurrentProcessId(), me = GetCurrentThreadId();
    int n = 0;
    THREADENTRY32 te{sizeof(te)};
    for (BOOL ok = Thread32First(snap, &te); ok && n < kWorkers; ok = Thread32Next(snap, &te)) {
        if (te.th32OwnerProcessID != pid || te.th32ThreadID == me || te.th32ThreadID == gt || te.th32ThreadID == pt) continue;
        Target t;
        if (!OpenTarget(te.th32ThreadID, "worker", &t)) continue;   // alive, with a plausible stack
        static DWORD top[1024];
        static bool ign = (TracerSweepIgnore(top, sizeof(top), "spikewatch worker stack copy"), true);   // LiveUnit 2026-11-30: copies, never kept pointers
        (void)ign;
        if (t.stackBase - t.stackLow >= sizeof(top) && Rpm(t.stackBase - sizeof(top), top, sizeof(top)))
            for (int i = 0; i < 1024; i++)
                if (top[i] > 0x0045C910 && top[i] < 0x0045C964) { g_workers[n++] = te.th32ThreadID; break; }
        CloseTargets(&t, 1);
    }
    CloseHandle(snap);
    g_nWorkers = n;
}

// The return addresses of one sample, from a copy of the stack (pure: no shared state, no reads outside `st`).
// LP2m 2026-11-30 14:48:05 crashed here: a thread had EBP = 0xFFFFFFFF, the old test "bp + 8 <= esp + words * 4"
// wrapped around and stack[(bp - esp) / 4] read 0x2D9776C4. All bounds are offsets from esp now.
void Analyse(DWORD eip, DWORD esp, DWORD ebp, const DWORD* st, DWORD words, BYTE idx, Sample& s) {
    s.thr = idx;
    s.eip = eip;
    s.n = 0;
    DWORD bp = ebp;
    for (int i = 0; i < 6 && s.n < 6; i++) {   // EBP chain inside the copy
        if (words < 2 || bp < esp) break;
        DWORD off = bp - esp;                   // bp >= esp: no wrap
        if ((off & 3) || off / 4 > words - 2) break;   // both words [k], [k + 1] inside the copy
        DWORD k = off / 4;
        DWORD next = st[k], ret = st[k + 1];
        if (!IsExecImage(ret)) break;
        s.chain[s.n++] = ret;
        if (next <= bp) break;
        bp = next;
    }
    for (DWORD k = 0; k < words && s.n < 6; k++) {  // FPO code: scan for return addresses into LP2 / our DLL
        DWORD v = st[k];
        if (!DkInOurCode(v)) continue;
        bool dup = false;
        for (int j = 0; j < s.n; j++) dup |= s.chain[j] == v;
        if (!dup && DkAfterCall(v)) s.chain[s.n++] = v;
    }
}

// One sample of one thread into `s` (false: none taken). While the thread is suspended only GetThreadContext and one
// ReadProcessMemory of its own stack run (they fail instead of raising; no lock, no allocation, no log), and the
// __finally resumes it whatever happens. The analysis runs after the resume, guarded: a fault there drops the sample.
bool SampleInto(const Target& t, BYTE idx, Sample& s, DWORD* buf /* 512 */) {
    if (!t.h) return false;
    CONTEXT c{};
    c.ContextFlags = CONTEXT_CONTROL | CONTEXT_INTEGER;
    SIZE_T got = 0;
    BOOL okc = FALSE;
    if (SuspendThread(t.h) == (DWORD)-1) return false;   // exited (or exiting): leave it alone
    __try {
        okc = GetThreadContext(t.h, &c);
        if (okc && c.Esp >= t.stackLow && c.Esp < t.stackBase) {
            SIZE_T len = t.stackBase - c.Esp;
            if (len > 2048) len = 2048;
            len &= ~(SIZE_T)3;
            if (!ReadProcessMemory(GetCurrentProcess(), (void*)(uintptr_t)c.Esp, buf, len, &got)) got = 0;
        }
    } __finally {
        ResumeThread(t.h);
    }
    if (!okc) return false;
    __try {
        Analyse(c.Eip, c.Esp, c.Ebp, buf, (DWORD)(got / 4), idx, s);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        InterlockedIncrement(&g_analyseFaults);
        return false;
    }
    return true;
}

void WaitMs(HANDLE timer, int ms) {
    if (timer) {
        LARGE_INTEGER due;
        due.QuadPart = -10000LL * ms;
        if (SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE)) { WaitForSingleObject(timer, 50); return; }
    }
    Sleep(ms);
}

// ---------------------------------------------------------------- spikes kept
struct Named { std::string name; double v; };
struct SpikeRec {
    unsigned long long seq;
    double ms;
    SYSTEMTIME wall;
    std::string scene;
    bool areaChange;
    int samples, gameSamples;
    double waitPct;
    std::vector<Named> self, stack, others, ours, lp2, wself, wstack;
    int workers, workerSamples;
    double workerBusyPct;
    double sysCpuPct, sampledMs;   // the whole PC's CPU use while the frame was sampled; how long it was sampled
    int expected;                  // samples a free CPU would have given
    LONG64 cnt[C_COUNT];
    std::vector<SlowRes> slow;
    std::vector<Named> locks;
    std::string line;
};
std::deque<SpikeRec> g_spikes;
std::mutex g_spM;
unsigned long long g_spikeCount, g_sampledFrames;

bool IsWaitName(const std::string& n) {
    return n.find("Wait") != std::string::npos || n.find("Delay") != std::string::npos ||
           n.find("Sleep") != std::string::npos || n.find("CriticalSection") != std::string::npos ||
           n.find("RemoveIoCompletion") != std::string::npos || n.find("NtYield") != std::string::npos;
}

std::vector<Named> Top(const std::map<std::string, int>& m, int total, int n) {
    std::vector<Named> v;
    for (auto& p : m) v.push_back({p.first, total ? 100.0 * p.second / total : 0});
    std::sort(v.begin(), v.end(), [](const Named& a, const Named& b) { return a.v > b.v; });
    if ((int)v.size() > n) v.resize(n);
    return v;
}

std::string Mb(LONG64 b) { char s[32]; _snprintf_s(s, _TRUNCATE, "%.1f MB", b / 1048576.0); return s; }

ULONGLONG Ft(const FILETIME& f) { return ((ULONGLONG)f.dwHighDateTime << 32) | f.dwLowDateTime; }
double g_sysCpu, g_sampledMs;   // set by the sampler for the frame it hands to Report

void Report(const FrameRec& r, const Target* tg, int nt) {
    SpikeRec s{};
    s.sysCpuPct = g_sysCpu;
    s.sampledMs = g_sampledMs;
    s.seq = r.seq;
    s.ms = r.ms;
    GetLocalTime(&s.wall);
    const char* sc = CurrentScene();
    s.scene = sc ? sc : "?";
    s.areaChange = r.scenes0 != r.scenes1 || r.exits0 != r.exits1;
    s.samples = g_nSamp;
    memcpy(s.cnt, r.cnt, sizeof(s.cnt));
    s.slow.assign(r.slow, r.slow + r.nSlow);
    // names, with a per-report cache (address -> function key + name)
    std::unordered_map<DWORD, std::pair<DWORD, std::string>> nm;
    auto name = [&](DWORD a) -> const std::pair<DWORD, std::string>& {
        auto it = nm.find(a);
        if (it != nm.end()) return it->second;
        DWORD f = 0;
        std::string n = DkNameOf(a, false, &f);
        return nm.emplace(a, std::make_pair(f, n)).first->second;
    };
    std::map<std::string, int> self, stack, wself, wstack;
    std::vector<std::map<std::string, int>> oself(nt);
    std::vector<int> otot(nt, 0);
    int wtot = 0, wbusy = 0;
    int game = 0, waits = 0;
    for (int i = 0; i < g_nSamp; i++) {
        const Sample& x = g_samp[i];
        const std::string& sn = name(x.eip).second;
        if (x.thr == 0) {
            game++;
            self[sn]++;
            if (IsWaitName(sn)) waits++;
            std::string seen[7];
            int ns = 0;
            seen[ns++] = sn;
            stack[sn]++;
            for (int k = 0; k < x.n; k++) {
                const std::string& cn = name(x.chain[k]).second;
                bool dup = false;
                for (int j = 0; j < ns; j++) dup |= seen[j] == cn;
                if (dup) continue;
                seen[ns++] = cn;
                stack[cn]++;
            }
        } else if (x.thr < nt && !strcmp(tg[x.thr].role, "worker")) {  // the job workers, pooled
            wtot++;
            wself[sn]++;
            if (!IsWaitName(sn)) wbusy++;
            std::string seen[7];
            int ns = 0;
            seen[ns++] = sn;
            wstack[sn]++;
            for (int k = 0; k < x.n; k++) {
                const std::string& cn = name(x.chain[k]).second;
                bool dup = false;
                for (int j = 0; j < ns; j++) dup |= seen[j] == cn;
                if (dup) continue;
                seen[ns++] = cn;
                wstack[cn]++;
            }
        } else if (x.thr < nt) {
            otot[x.thr]++;
            std::string n = sn;
            if (x.n) n += " <- " + name(x.chain[0]).second;
            oself[x.thr][n]++;
        }
    }
    s.gameSamples = game;
    s.waitPct = game ? 100.0 * waits / game : 0;
    s.self = Top(self, game, 4);
    s.stack = Top(stack, game, 6);
    int nw = 0;
    for (int t = 0; t < nt; t++) nw += !strcmp(tg[t].role, "worker");
    s.workers = nw;
    s.workerSamples = wtot;
    s.workerBusyPct = wtot ? 100.0 * wbusy / wtot : 0;
    {   // the busy workers: what they ran (waits left out, they are idle workers)
        std::map<std::string, int> busySelf, busyStack;
        for (auto& p : wself) if (!IsWaitName(p.first)) busySelf[p.first] = p.second;
        for (auto& p : wstack) if (!IsWaitName(p.first) && p.first.find("vfunc_17") == std::string::npos) busyStack[p.first] = p.second;
        s.wself = Top(busySelf, wtot, 4);
        s.wstack = Top(busyStack, wtot, 5);
        auto drop = [](std::vector<Named>& v) { v.erase(std::remove_if(v.begin(), v.end(), [](const Named& n) { return n.v < 1.0; }), v.end()); };
        drop(s.wself);
        drop(s.wstack);
    }
    for (int t = 1; t < nt; t++) {
        if (!otot[t]) continue;
        auto v = Top(oself[t], otot[t], 1);
        if (v.empty()) continue;
        char b[64];
        _snprintf_s(b, _TRUNCATE, "%s thread %lu: ", tg[t].role, tg[t].tid);
        s.others.push_back({b + v[0].name, v[0].v});
    }
    for (int i = 0; i < 4; i++) if (g_lockCount[i]) s.locks.push_back({g_lockSeen[i], g_lockRounds ? 100.0 * g_lockCount[i] / g_lockRounds : 0});
    for (int i = 0; i < r.nScopes; i++) {
        if (r.scopeMs[i] < 0.05) continue;
        const std::string& n = g_scopeName[i];
        if (n.rfind("lp2: ", 0) == 0) s.lp2.push_back({n.substr(5), r.scopeMs[i]});
        else s.ours.push_back({n.rfind("ours: ", 0) == 0 ? n.substr(6) : n, r.scopeMs[i]});
    }
    auto byV = [](const Named& a, const Named& b) { return a.v > b.v; };
    std::sort(s.ours.begin(), s.ours.end(), byV);
    std::sort(s.lp2.begin(), s.lp2.end(), byV);
    double oursTotal = 0;
    for (auto& o : s.ours)   // top-level entry points only: these are nested inside others (or overlap everything)
        if (o.name.rfind("lp1 hook ", 0) != 0 && o.name != "log writes" && o.name != "door safe point") oursTotal += o.v;

    // the log line
    std::string L;
    char b[512];
    _snprintf_s(b, _TRUNCATE, "spike: %.0f ms frame %llu %s%s: ", s.ms, s.seq, s.scene.c_str(), s.areaChange ? " [scene / area change]" : "");
    L += b;
    // a starved sampler (far fewer rounds than the time allowed) and a busy PC = the process didn't get the CPU: the
    // spike is the machine (other copies, builds), not LP2's code
    s.expected = (int)(s.sampledMs / (g_everyMs + 1.0));
    bool starved = s.expected >= 20 && s.gameSamples < s.expected / 4;
    _snprintf_s(b, _TRUNCATE, "PC CPU %.0f%% busy%s; ", s.sysCpuPct,
                starved ? " [STARVED: the sampler got a fraction of its rounds; the PC was busy, not LP2]" : "");
    L += b;
    if (game) {
        _snprintf_s(b, _TRUNCATE, "game thread %d samples (%.0f%% waiting): self ", game, s.waitPct);
        L += b;
        for (size_t i = 0; i < s.self.size(); i++) { _snprintf_s(b, _TRUNCATE, "%s%.0f%% %s", i ? ", " : "", s.self[i].v, s.self[i].name.c_str()); L += b; }
        L += "; on stack ";
        for (size_t i = 0; i < s.stack.size(); i++) { _snprintf_s(b, _TRUNCATE, "%s%.0f%% %s", i ? ", " : "", s.stack[i].v, s.stack[i].name.c_str()); L += b; }
    } else {
        L += "no game-thread samples";
    }
    if (s.workerSamples && s.wself.empty()) {
        _snprintf_s(b, _TRUNCATE, "; job workers (%d threads): idle", s.workers);
        L += b;
    } else if (s.workerSamples) {
        _snprintf_s(b, _TRUNCATE, "; job workers (%d threads, %d samples, %.0f%% busy): ", s.workers, s.workerSamples, s.workerBusyPct);
        L += b;
        for (size_t i = 0; i < s.wself.size(); i++) { _snprintf_s(b, _TRUNCATE, "%s%.0f%% %s", i ? ", " : "", s.wself[i].v, s.wself[i].name.c_str()); L += b; }
        if (!s.wstack.empty()) L += "; under";
        for (size_t i = 0; i < s.wstack.size(); i++) { _snprintf_s(b, _TRUNCATE, "%s%.0f%% %s", i ? ", " : " ", s.wstack[i].v, s.wstack[i].name.c_str()); L += b; }
    }
    for (auto& o : s.others) { _snprintf_s(b, _TRUNCATE, "; %s %.0f%%", o.name.c_str(), o.v); L += b; }
    _snprintf_s(b, _TRUNCATE, "; io %lld opens, %lld reads %s %.0f ms; getResource %lld calls (%lld load from file) %.0f ms",
                s.cnt[C_OPENS], s.cnt[C_READS], Mb(s.cnt[C_READBYTES]).c_str(), s.cnt[C_READUS] / 1000.0, s.cnt[C_RES],
                s.cnt[C_RESFILE], s.cnt[C_RESUS] / 1000.0);
    L += b;
    for (size_t i = 0; i < s.slow.size() && i < 4; i++) {
        _snprintf_s(b, _TRUNCATE, "%s%s %s %.0f ms", i ? ", " : " (", s.slow[i].cls, s.slow[i].path, s.slow[i].ms);
        L += b;
        if (i + 1 == s.slow.size() || i == 3) L += ")";
    }
    std::string d3d;
    for (int k = 0; k < 7; k++) {
        LONG64 n = s.cnt[C_D3D0 + 2 * k];
        if (!n) continue;
        _snprintf_s(b, _TRUNCATE, "%s%lld %s %.1f ms", d3d.empty() ? "" : ", ", n, kD3dName[k], s.cnt[C_D3D0 + 2 * k + 1] / 1000.0);
        d3d += b;
    }
    L += "; d3d " + (d3d.empty() ? std::string("none") : d3d);
    if (!s.locks.empty()) {
        L += "; LP2 locks held by another thread: ";
        for (size_t i = 0; i < s.locks.size(); i++) { _snprintf_s(b, _TRUNCATE, "%s%s (%.0f%% of samples)", i ? ", " : "", s.locks[i].name.c_str(), s.locks[i].v); L += b; }
    }
    _snprintf_s(b, _TRUNCATE, "; ours %.1f ms", oursTotal);
    L += b;
    for (size_t i = 0; i < s.ours.size() && i < 5; i++) { _snprintf_s(b, _TRUNCATE, "%s%s %.1f", i ? ", " : " (", s.ours[i].name.c_str(), s.ours[i].v); L += b; }
    if (!s.ours.empty()) L += ")";
    if (!s.lp2.empty()) {
        L += "; lp2 phases";
        for (size_t i = 0; i < s.lp2.size(); i++) { _snprintf_s(b, _TRUNCATE, "%s%s %.1f", i ? ", " : " ", s.lp2[i].name.c_str(), s.lp2[i].v); L += b; }
    }
    s.line = L;
    Log("%s", L.c_str());

    door::Json e = door::Json::Object();
    e["ms"] = std::floor(s.ms * 10 + 0.5) / 10;
    e["frame"] = s.seq;
    e["scene"] = s.scene;
    e["area_change"] = s.areaChange;
    e["top_self"] = s.self.empty() ? std::string() : s.self[0].name;
    e["top_self_pct"] = s.self.empty() ? 0.0 : std::floor(s.self[0].v + 0.5);
    e["wait_pct"] = std::floor(s.waitPct + 0.5);
    e["ours_ms"] = std::floor(oursTotal * 10 + 0.5) / 10;
    e["pc_cpu_pct"] = std::floor(s.sysCpuPct + 0.5);
    e["starved"] = starved;
    door::ProbeEvent("frame_spike", e);
    std::lock_guard<std::mutex> l(g_spM);
    g_spikeCount++;
    g_spikes.push_back(std::move(s));
    while (g_spikes.size() > 30) g_spikes.pop_front();
}

door::Json NamedJ(const std::vector<Named>& v, bool pct) {
    door::Json a = door::Json::Array();
    for (auto& n : v) {
        door::Json j = door::Json::Object();
        j["name"] = n.name;
        j[pct ? "pct" : "ms"] = std::floor(n.v * 10 + 0.5) / 10;
        a.push(j);
    }
    return a;
}

door::Json SpikeJ(const SpikeRec& s) {
    door::Json j = door::Json::Object();
    char w[16];
    _snprintf_s(w, _TRUNCATE, "%02d:%02d:%02d.%03d", s.wall.wHour, s.wall.wMinute, s.wall.wSecond, s.wall.wMilliseconds);
    j["wall"] = w;
    j["frame"] = s.seq;
    j["ms"] = std::floor(s.ms * 10 + 0.5) / 10;
    j["scene"] = s.scene;
    j["area_change"] = s.areaChange;
    j["samples"] = s.samples;
    j["game_samples"] = s.gameSamples;
    j["wait_pct"] = std::floor(s.waitPct + 0.5);
    j["pc_cpu_pct"] = std::floor(s.sysCpuPct + 0.5);
    j["sampled_ms"] = std::floor(s.sampledMs + 0.5);
    j["expected_samples"] = s.expected;
    j["self"] = NamedJ(s.self, true);
    j["stack"] = NamedJ(s.stack, true);
    j["other_threads"] = NamedJ(s.others, true);
    door::Json wj = door::Json::Object();
    wj["threads"] = s.workers;
    wj["samples"] = s.workerSamples;
    wj["busy_pct"] = std::floor(s.workerBusyPct + 0.5);
    wj["self"] = NamedJ(s.wself, true);
    wj["stack"] = NamedJ(s.wstack, true);
    j["job_workers"] = wj;
    door::Json io = door::Json::Object();
    io["opens"] = (long long)s.cnt[C_OPENS];
    io["reads"] = (long long)s.cnt[C_READS];
    io["read_mb"] = std::floor(s.cnt[C_READBYTES] / 104857.6 + 0.5) / 10;
    io["read_ms"] = std::floor(s.cnt[C_READUS] / 100.0 + 0.5) / 10;
    io["getresource_calls"] = (long long)s.cnt[C_RES];
    io["getresource_from_file"] = (long long)s.cnt[C_RESFILE];
    io["getresource_ms"] = std::floor(s.cnt[C_RESUS] / 100.0 + 0.5) / 10;
    door::Json sl = door::Json::Array();
    for (auto& r : s.slow) {
        door::Json x = door::Json::Object();
        x["class"] = r.cls;
        x["path"] = r.path;
        x["ms"] = std::floor(r.ms * 10 + 0.5) / 10;
        x["thread"] = (unsigned long)r.tid;
        sl.push(x);
    }
    io["slow_loads"] = sl;
    j["io"] = io;
    door::Json d = door::Json::Object();
    for (int k = 0; k < 7; k++) {
        if (!s.cnt[C_D3D0 + 2 * k]) continue;
        door::Json x = door::Json::Object();
        x["n"] = (long long)s.cnt[C_D3D0 + 2 * k];
        x["ms"] = std::floor(s.cnt[C_D3D0 + 2 * k + 1] / 100.0 + 0.5) / 10;
        d[kD3dName[k]] = x;
    }
    j["d3d"] = d;
    j["lp2_locks_held"] = NamedJ(s.locks, true);
    j["ours"] = NamedJ(s.ours, false);
    j["lp2_phases"] = NamedJ(s.lp2, false);
    j["line"] = s.line;
    return j;
}

// ---------------------------------------------------------------- the sampler thread
void SampleLateFrame(unsigned long long seq, HANDLE timer) {
    // a late frame: sample it until it ends
    // the sampled threads, opened fresh for this frame (alive, stack range from the TEB), closed at the end
    Target tg[10];
    int nt = 0;
    DWORD gt = g_gameTid, pt = g_presentTid;
    if (gt) nt += OpenTarget(gt, "game", &tg[nt]);
    else if (pt) nt += OpenTarget(pt, "present", &tg[nt]);  // slot 0 = "game" in the blame (no game thread seen yet)
    if (!nt) return;                                       // the game thread is gone: nothing to blame
    if (pt && pt != gt && nt < 4) nt += OpenTarget(pt, "present", &tg[nt]);
    double now = FtNowMs();
    for (int i = 0; i < 2 && nt < 4; i++) {
        DWORD t = g_ioTid[i];
        if (t && now - g_ioSeen[i] < 10000 && t != gt && t != pt) nt += OpenTarget(t, "io", &tg[nt]);
    }
    if (!g_nWorkers && now - g_workersAt > 10000) { g_workersAt = now; DiscoverWorkers(gt, pt); }  // none known yet
    for (int i = 0; i < g_nWorkers && nt < 10; i++) {
        DWORD t = g_workers[i];
        bool dup = false;
        for (int k = 0; k < nt; k++) dup |= tg[k].tid == t;
        if (!dup) nt += OpenTarget(t, "worker", &tg[nt]);
    }
    g_nSamp = 0;
    FILETIME i0, k0, u0, i1, k1, u1;
    BOOL haveCpu = GetSystemTimes(&i0, &k0, &u0);
    double sampleT0 = FtNowMs();
    g_lockRounds = 0;
    for (int i = 0; i < 4; i++) { g_lockSeen[i].clear(); g_lockCount[i] = 0; }
    int rounds = 0;
    while ((unsigned long long)g_seq == seq && g_on) {
        if (g_nSamp + nt <= kMaxSamples) {
            static DWORD buf[512];
            static bool ign = (TracerSweepIgnore(buf, sizeof(buf), "spikewatch sampled stack copy"), true);   // LiveUnit 2026-11-30: copies, never kept pointers
            (void)ign;
            for (int i = 0; i < nt; i++)
                if (g_nSamp < kMaxSamples && SampleInto(tg[i], (BYTE)i, g_samp[g_nSamp], buf)) g_nSamp++;
            char lk[300] = "";
            Lp2LockOwners(lk, sizeof(lk));   // after the resume: plain reads of LP2's three locks
            g_lockRounds++;
            if (lk[0] && strncmp(lk, "none", 4) != 0) {
                // "sSound queue +0x3CEF0 owner 43872 depth 1, ...": keep the locks another thread owns (the
                // game thread may be waiting for them), without the depth
                for (char* seg = lk; seg && *seg;) {
                    char* next = strstr(seg, ", ");
                    if (next) { *next = 0; next += 2; }
                    char* ow = strstr(seg, " owner ");
                    DWORD owner = ow ? strtoul(ow + 7, nullptr, 10) : 0;
                    char* dp = strstr(seg, " depth ");
                    if (dp) *dp = 0;
                    if (owner && owner != gt) {
                        int k = 0;
                        for (; k < 4 && !g_lockSeen[k].empty() && g_lockSeen[k] != seg; k++) {}
                        if (k < 4) { if (g_lockSeen[k].empty()) g_lockSeen[k] = seg; g_lockCount[k]++; }
                    }
                    seg = next;
                }
            }
        }
        rounds++;
        WaitMs(timer, rounds > 1500 ? 5 : g_everyMs);   // a very long frame (a load): fewer samples after 1.5 s
    }
    g_sampledFrames++;
    g_sampledMs = FtNowMs() - sampleT0;
    g_sysCpu = 0;
    if (haveCpu && GetSystemTimes(&i1, &k1, &u1)) {   // kernel time includes idle
        double idle = (double)(Ft(i1) - Ft(i0)), total = (double)(Ft(k1) - Ft(k0) + Ft(u1) - Ft(u0));
        g_sysCpu = total > 0 ? 100.0 * (total - idle) / total : 0;
    }
    // the frame ended: its record (DkFrameBoundary wrote it before bumping g_seq)
    const FrameRec& r = g_rec[seq & 7];
    if (r.seq == seq && r.ms >= g_logMs) {
        FrameRec copy = r;
        Report(copy, tg, nt);
    }
    CloseTargets(tg, nt);
}

DWORD g_lastSamplerCode;
int SamplerFilter(DWORD code) { g_lastSamplerCode = code; return EXCEPTION_EXECUTE_HANDLER; }
bool SafeSampleLateFrame(unsigned long long seq, HANDLE timer) {   // no C++ objects here (__try)
    __try { SampleLateFrame(seq, timer); return true; }
    __except (SamplerFilter(GetExceptionCode())) { return false; }
}

DWORD WINAPI Sampler(void*) {
    // above the game's threads: with many copies on the CPU a normal-priority sampler got 14 samples in a 714 ms frame
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
    HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    if (!timer) timer = CreateWaitableTimerW(nullptr, FALSE, nullptr);
    for (;;) {
        // idle: one wake per frame deadline (the running frame's start + SpikeSampleMs), so about 25 wakes a second
        unsigned long long seq = (unsigned long long)g_seq;
        double st = g_frameStart;
        double left = st ? st + g_sampleMs - FtNowMs() : 50;
        WaitMs(timer, left < 2 ? 2 : (int)(left + 1));
        if (!g_on) { Sleep(500); continue; }
        // the job workers once 20 s after the first area update, then every 2 min (they are made at start-up)
        if (g_gameTid && FtNowMs() - g_workersAt > (g_workersAt ? 120000 : 0)) {
            if (!g_workersAt) g_workersAt = FtNowMs() - 100000;   // first look 20 s from now
            else { g_workersAt = FtNowMs(); DiscoverWorkers(g_gameTid, g_presentTid); }
        }
        if ((unsigned long long)g_seq != seq || !st || FtNowMs() - st < g_sampleMs) continue;
        if (!SafeSampleLateFrame(seq, timer)) {
            LONG n = InterlockedIncrement(&g_samplerFaults);
            Log("spike watch: fault 0x%08lX in the sampler (frame %llu skipped, %ld so far)%s", g_lastSamplerCode, seq, n,
                n >= 3 ? "; sampling stops (read spikes: sampler_faults)" : "");
            if (n >= 3) for (;;) Sleep(INFINITE);   // the frame counters / scopes stay; no more stack sampling
        }
    }
}

// ---------------------------------------------------------------- hooks: files, units, D3D
using ReadFile_t = BOOL(WINAPI*)(HANDLE, LPVOID, DWORD, LPDWORD, LPOVERLAPPED);
using CreateFileA_t = HANDLE(WINAPI*)(LPCSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE);
using CreateFileW_t = HANDLE(WINAPI*)(LPCWSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE);
ReadFile_t oReadFile;
CreateFileA_t oCreateFileA;
CreateFileW_t oCreateFileW;
BOOL WINAPI hkReadFile(HANDLE h, LPVOID b, DWORD n, LPDWORD got, LPOVERLAPPED ov) {
    double t0 = FtNowMs();
    BOOL r = oReadFile(h, b, n, got, ov);
    DWORD e = GetLastError();
    InterlockedIncrement64(&g_cnt[C_READS]);
    InterlockedExchangeAdd64(&g_cnt[C_READBYTES], (r && got) ? *got : (ov ? n : 0));
    InterlockedExchangeAdd64(&g_cnt[C_READUS], (LONG64)((FtNowMs() - t0) * 1000));
    NoteIoThread();
    SetLastError(e);
    return r;
}
HANDLE WINAPI hkCreateFileA(LPCSTR a, DWORD b, DWORD c, LPSECURITY_ATTRIBUTES d, DWORD e, DWORD f, HANDLE g) {
    HANDLE h = oCreateFileA(a, b, c, d, e, f, g);
    InterlockedIncrement64(&g_cnt[C_OPENS]);
    return h;
}
HANDLE WINAPI hkCreateFileW(LPCWSTR a, DWORD b, DWORD c, LPSECURITY_ATTRIBUTES d, DWORD e, DWORD f, HANDLE g) {
    HANDLE h = oCreateFileW(a, b, c, d, e, f, g);
    InterlockedIncrement64(&g_cnt[C_OPENS]);
    return h;
}

using MoveAll_t = void(__fastcall*)(void*, void*);
MoveAll_t oMoveAll;
void __fastcall hkMoveAll(void* self, void* edx) {   // sUnit::vfunc_06_moveAllLines 0x004A1380 (thiscall, plain RET)
    DK_SCOPE("lp2: unit moves");
    oMoveAll(self, edx);
}

void D3dAdd(int k, double ms) {
    InterlockedIncrement64(&g_cnt[C_D3D0 + 2 * k]);
    InterlockedExchangeAdd64(&g_cnt[C_D3D0 + 2 * k + 1], (LONG64)(ms * 1000));
}
using CBuf_t = HRESULT(STDMETHODCALLTYPE*)(ID3D11Device*, const D3D11_BUFFER_DESC*, const D3D11_SUBRESOURCE_DATA*, ID3D11Buffer**);
using CTex_t = HRESULT(STDMETHODCALLTYPE*)(ID3D11Device*, const D3D11_TEXTURE2D_DESC*, const D3D11_SUBRESOURCE_DATA*, ID3D11Texture2D**);
using CSrv_t = HRESULT(STDMETHODCALLTYPE*)(ID3D11Device*, ID3D11Resource*, const D3D11_SHADER_RESOURCE_VIEW_DESC*, ID3D11ShaderResourceView**);
using CIl_t = HRESULT(STDMETHODCALLTYPE*)(ID3D11Device*, const D3D11_INPUT_ELEMENT_DESC*, UINT, const void*, SIZE_T, ID3D11InputLayout**);
using CSh_t = HRESULT(STDMETHODCALLTYPE*)(ID3D11Device*, const void*, SIZE_T, ID3D11ClassLinkage*, void**);
CBuf_t oCBuf; CTex_t oCTex; CSrv_t oCSrv; CIl_t oCIl; CSh_t oCVs, oCGs, oCPs;
HRESULT STDMETHODCALLTYPE hkCBuf(ID3D11Device* d, const D3D11_BUFFER_DESC* a, const D3D11_SUBRESOURCE_DATA* b, ID3D11Buffer** c) {
    double t = FtNowMs(); HRESULT r = oCBuf(d, a, b, c); D3dAdd(0, FtNowMs() - t); return r;
}
HRESULT STDMETHODCALLTYPE hkCTex(ID3D11Device* d, const D3D11_TEXTURE2D_DESC* a, const D3D11_SUBRESOURCE_DATA* b, ID3D11Texture2D** c) {
    double t = FtNowMs(); HRESULT r = oCTex(d, a, b, c); D3dAdd(1, FtNowMs() - t); return r;
}
HRESULT STDMETHODCALLTYPE hkCSrv(ID3D11Device* d, ID3D11Resource* a, const D3D11_SHADER_RESOURCE_VIEW_DESC* b, ID3D11ShaderResourceView** c) {
    double t = FtNowMs(); HRESULT r = oCSrv(d, a, b, c); D3dAdd(2, FtNowMs() - t); return r;
}
HRESULT STDMETHODCALLTYPE hkCIl(ID3D11Device* d, const D3D11_INPUT_ELEMENT_DESC* a, UINT n, const void* bc, SIZE_T len, ID3D11InputLayout** o) {
    double t = FtNowMs(); HRESULT r = oCIl(d, a, n, bc, len, o); D3dAdd(3, FtNowMs() - t); return r;
}
HRESULT STDMETHODCALLTYPE hkCVs(ID3D11Device* d, const void* a, SIZE_T b, ID3D11ClassLinkage* c, void** o) {
    double t = FtNowMs(); HRESULT r = oCVs(d, a, b, c, o); D3dAdd(4, FtNowMs() - t); return r;
}
HRESULT STDMETHODCALLTYPE hkCGs(ID3D11Device* d, const void* a, SIZE_T b, ID3D11ClassLinkage* c, void** o) {
    double t = FtNowMs(); HRESULT r = oCGs(d, a, b, c, o); D3dAdd(5, FtNowMs() - t); return r;
}
HRESULT STDMETHODCALLTYPE hkCPs(ID3D11Device* d, const void* a, SIZE_T b, ID3D11ClassLinkage* c, void** o) {
    double t = FtNowMs(); HRESULT r = oCPs(d, a, b, c, o); D3dAdd(6, FtNowMs() - t); return r;
}

}  // namespace

// ================================================================ public
bool DkSpikeOn() { return g_on; }
unsigned long long DkGameTid() { return g_gameTid; }
unsigned long long DkFrameSeq() { return (unsigned long long)g_seq; }
void DkGameThread() { if (!g_gameTid) g_gameTid = GetCurrentThreadId(); }

int DkScopeId(const char* name) { return Register(nullptr, name); }
void DkScopeAdd(int id, double ms) {
    if (id >= 0 && id < kScopes) InterlockedExchangeAdd64(&g_scopeUs[id], (LONG64)(ms * 1000.0));
}
void DkScopeNamed(const char* name, double ms, const char* prefix) {
    if (!g_on || !name) return;
    LONG n = g_nScopes;
    int id = -1;
    for (LONG i = 0; i < n; i++) if (g_scopeKey[i] == name) { id = i; break; }
    if (id < 0) id = Register(name, std::string(prefix ? prefix : "") + name);
    DkScopeAdd(id, ms);
}

bool DkResourceTiming() { return g_on; }
void DkNoteResource(const char* cls, const char* path, unsigned flags, double ms) {
    if (!g_on) return;
    InterlockedIncrement64(&g_cnt[C_RES]);
    if (flags & 0x01) InterlockedIncrement64(&g_cnt[C_RESFILE]);
    InterlockedExchangeAdd64(&g_cnt[C_RESUS], (LONG64)(ms * 1000));
    NoteIoThread();
    if (ms < 1.0) return;
    EnterCriticalSection(&g_slowCs);
    int k = g_nSlow < 8 ? g_nSlow++ : -1;
    if (k < 0) {  // keep the 8 slowest
        k = 0;
        for (int i = 1; i < 8; i++) if (g_slow[i].ms < g_slow[k].ms) k = i;
        if (g_slow[k].ms >= ms) k = -1;
    }
    if (k >= 0) {
        SlowRes& s = g_slow[k];
        strncpy_s(s.cls, cls ? cls : "?", _TRUNCATE);
        strncpy_s(s.path, path ? path : "?", _TRUNCATE);
        s.ms = ms;
        s.tid = GetCurrentThreadId();
    }
    LeaveCriticalSection(&g_slowCs);
}

volatile double g_fbTotalMs, g_fbMaxMs;
volatile LONG64 g_fbCalls;
HANDLE g_samplerThread;
double ThreadCpuMs(HANDLE h) {
    FILETIME c, e, k, u;
    if (!h || !GetThreadTimes(h, &c, &e, &k, &u)) return -1;
    return (((ULONGLONG)k.dwHighDateTime << 32 | k.dwLowDateTime) + ((ULONGLONG)u.dwHighDateTime << 32 | u.dwLowDateTime)) / 10000.0;
}

void DkFrameBoundary() {
    if (!g_on) return;
    double now = FtNowMs();
    struct Cost {  // measured overhead of this function (door read spikes: overhead)
        double t0;
        Cost() : t0(FtNowMs()) {}
        ~Cost() { double d = FtNowMs() - t0; g_fbTotalMs += d; if (d > g_fbMaxMs) g_fbMaxMs = d; g_fbCalls++; }
    } cost;
    g_presentTid = GetCurrentThreadId();
    unsigned long long seq = (unsigned long long)g_seq;
    FrameRec& r = g_rec[seq & 7];
    r.seq = seq;
    r.start = g_frameStart;
    r.ms = g_frameStart ? now - g_frameStart : 0;
    for (int i = 0; i < C_COUNT; i++) r.cnt[i] = InterlockedExchange64(&g_cnt[i], 0);
    LONG ns = g_nScopes;
    r.nScopes = ns;
    for (LONG i = 0; i < ns; i++) r.scopeMs[i] = InterlockedExchange64(&g_scopeUs[i], 0) / 1000.0;
    EnterCriticalSection(&g_slowCs);
    r.nSlow = g_nSlow;
    for (int i = 0; i < g_nSlow; i++) r.slow[i] = g_slow[i];
    g_nSlow = 0;
    LeaveCriticalSection(&g_slowCs);
    std::sort(r.slow, r.slow + r.nSlow, [](const SlowRes& a, const SlowRes& b) { return a.ms > b.ms; });
    r.scenes0 = g_scenesAtStart;
    r.exits0 = g_exitsAtStart;
    r.scenes1 = g_scenesAtStart = SceneSwitchCount();
    r.exits1 = g_exitsAtStart = AreaExitCount();
    g_frameStart = now;
    MemoryBarrier();
    InterlockedIncrement64(&g_seq);   // the sampler sees the frame end after its record is complete
}

door::Json DkBlameFor(unsigned long long seq) {
    std::lock_guard<std::mutex> l(g_spM);
    for (auto& s : g_spikes) {
        if (s.seq != seq) continue;
        door::Json j = door::Json::Object();
        j["self"] = NamedJ(s.self, true);
        j["stack"] = NamedJ(s.stack, true);
        j["wait_pct"] = std::floor(s.waitPct + 0.5);
        j["workers_self"] = NamedJ(s.wself, true);
        j["ours"] = NamedJ(s.ours, false);
        j["lp2_phases"] = NamedJ(s.lp2, false);
        j["line"] = s.line;
        return j;
    }
    return door::Json();
}

void SpikeSafePoint() {
    NetLogSafePoint();   // door netlog test, on the game thread (netlog.cpp)
    if (!g_forceMs) return;
    LONG ms = InterlockedExchange(&g_forceMs, 0);
    if (ms <= 0) return;
    DK_SCOPE("ours: debugkit test spike");
    Log("debugkit: test spike, the game thread sleeps %ld ms now", ms);
    Sleep((DWORD)ms);
}

door::Json SpikeRead(int n) {
    door::Json j = door::Json::Object();
    j["ok"] = true;
    j["on"] = g_on;
    j["sample_after_ms"] = g_sampleMs;
    j["log_over_ms"] = g_logMs;
    j["frame"] = (unsigned long long)g_seq;
    j["game_thread"] = (unsigned long)g_gameTid;
    door::Json wk = door::Json::Array();
    for (int i = 0; i < g_nWorkers; i++) wk.push(door::Json((unsigned long)g_workers[i]));
    j["job_worker_threads"] = wk;
    std::lock_guard<std::mutex> l(g_spM);
    j["spikes_total"] = g_spikeCount;
    j["sampled_frames"] = g_sampledFrames;
    door::Json a = door::Json::Array();
    size_t from = g_spikes.size() > (size_t)n ? g_spikes.size() - n : 0;
    for (size_t i = from; i < g_spikes.size(); i++) a.push(SpikeJ(g_spikes[i]));
    j["spikes"] = a;
    door::Json sc = door::Json::Array();
    for (LONG i = 0; i < g_nScopes; i++) sc.push(door::Json(g_scopeName[i]));
    j["scopes"] = sc;
    door::Json o = door::Json::Object();   // measured cost of the spike watch itself
    o["frame_boundary_calls"] = (long long)g_fbCalls;
    o["frame_boundary_avg_us"] = g_fbCalls ? std::floor(g_fbTotalMs * 1000.0 / g_fbCalls * 100 + 0.5) / 100 : 0.0;
    o["frame_boundary_max_us"] = std::floor(g_fbMaxMs * 1000.0 * 10 + 0.5) / 10;
    o["scopes_registered"] = (long)g_nScopes;
    o["sampler_cpu_ms"] = std::floor(ThreadCpuMs(g_samplerThread) * 10 + 0.5) / 10;
    o["sampler_faults"] = (long)g_samplerFaults;     // DebugKit2: faults caught around a sampled frame (3 = sampling stopped)
    o["analyse_faults"] = (long)g_analyseFaults;     // samples dropped because their analysis faulted
    j["overhead"] = o;
    return j;
}

// ---------------------------------------------------------------- self test (DebugKit2 2026-11-30)
// The LP2m crash case on purpose: a thread spinning with EBP = 0xFFFFFFFF (and other bad frame pointers) is sampled
// N times through the real SampleInto path; the sampler must take every sample without a fault. Then a thread that
// exits while it is being sampled (handle opened, thread gone before the next round).
namespace {
volatile LONG g_stStop, g_stRunning;
volatile DWORD g_stEbp;
#pragma warning(push)
#pragma warning(disable : 4731)  // EBP changed by inline asm: on purpose, restored before the function returns
DWORD WINAPI EbpThread(void*) {
    InterlockedExchange(&g_stRunning, 1);
    __asm {
        push ebp
        mov ebp, g_stEbp
    spin:
        pause
        cmp g_stStop, 0
        je spin
        pop ebp
    }
    return 0;
}
#pragma warning(pop)
DWORD WINAPI ShortThread(void*) { Sleep(30); return 0; }
}  // namespace

door::Json SpikeSelfTest(int n) {
    door::Json j = door::Json::Object();
    j["ok"] = true;
    door::Json cases = door::Json::Array();
    static const DWORD ebps[] = {0xFFFFFFFFu, 0xFFFFFFF8u, 0xFFFFFFFCu, 0x00000000u, 0x7FFFFFFFu, 0x80000001u};
    static DWORD buf[512];
    bool all = true;
    for (DWORD e : ebps) {
        g_stStop = 0;
        g_stRunning = 0;
        g_stEbp = e;
        DWORD tid = 0;
        HANDLE th = CreateThread(nullptr, 64 * 1024, EbpThread, nullptr, 0, &tid);
        for (int i = 0; i < 200 && !g_stRunning; i++) Sleep(1);
        Sleep(2);
        Target t;
        int taken = 0, tried = 0;
        LONG f0 = g_analyseFaults;
        bool opened = OpenTarget(tid, "selftest", &t);
        for (int i = 0; opened && i < n; i++) {
            Sample s;
            tried++;
            if (SampleInto(t, 0, s, buf)) taken++;
        }
        CloseTargets(&t, 1);
        InterlockedExchange(&g_stStop, 1);
        if (th) { WaitForSingleObject(th, 2000); CloseHandle(th); }
        door::Json c = door::Json::Object();
        char h[16];
        _snprintf_s(h, _TRUNCATE, "0x%08lX", e);
        c["ebp"] = h;
        c["opened"] = opened;
        c["samples"] = taken;
        c["of"] = tried;
        c["analyse_faults"] = (long)(g_analyseFaults - f0);
        bool ok = opened && taken == tried && g_analyseFaults == f0;
        all &= ok;
        c["ok"] = ok;
        cases.push(c);
    }
    // a thread that exits between rounds: SuspendThread fails, no sample, no fault
    {
        DWORD tid = 0;
        HANDLE th = CreateThread(nullptr, 64 * 1024, ShortThread, nullptr, 0, &tid);
        Target t;
        bool opened = OpenTarget(tid, "selftest", &t);
        int taken = 0, tried = 0;
        double t0 = FtNowMs();
        while (opened && FtNowMs() - t0 < 120) { Sample s; tried++; if (SampleInto(t, 0, s, buf)) taken++; Sleep(1); }
        CloseTargets(&t, 1);
        if (th) { WaitForSingleObject(th, 2000); CloseHandle(th); }
        door::Json c = door::Json::Object();
        c["case"] = "thread exits while sampled";
        c["opened"] = opened;
        c["samples_while_alive"] = taken;
        c["rounds"] = tried;
        c["ok"] = opened && taken > 0 && taken < tried;
        all &= opened;
        cases.push(c);
    }
    j["cases"] = cases;
    j["pass"] = all;
    Log("spike watch: self test %s (bad frame pointers 0xFFFFFFFF ... sampled %d times each; an exiting thread)", all ? "PASS" : "FAIL", n);
    return j;
}

door::Json SpikeCommand(const std::vector<std::string>& args) {
    std::string sub = args.empty() ? "read" : args[0];
    if (sub == "selftest") return SpikeSelfTest(args.size() > 1 ? atoi(args[1].c_str()) : 500);
    if (sub == "test") {
        int ms = args.size() > 1 ? atoi(args[1].c_str()) : 250;
        if (ms < 1 || ms > 5000) ms = 250;
        door::Json j = door::Json::Object();
        if (!g_on) { j["ok"] = false; j["error"] = "spike watch is off ([Dev] SpikeWatch=1)"; return j; }
        InterlockedExchange(&g_forceMs, ms);
        j["ok"] = true;
        j["queued_ms"] = ms;
        j["note"] = "the game thread sleeps that long at the next safe point; see read spikes / LPC.log 'spike:'";
        return j;
    }
    if (sub == "reset") {
        std::lock_guard<std::mutex> l(g_spM);
        g_spikes.clear();
        door::Json j = door::Json::Object();
        j["ok"] = true;
        return j;
    }
    return SpikeRead(args.size() > 1 ? atoi(args[1].c_str()) : 10);
}

void SpikeAttachDevice(IDXGISwapChain* sc) {
    if (!g_on || !sc) return;
    ID3D11Device* dev = nullptr;
    if (FAILED(((IDXGISwapChain*)sc)->GetDevice(__uuidof(ID3D11Device), (void**)&dev)) || !dev) return;
    void** vt = *(void***)dev;
    HookCode(vt[3], (void*)hkCBuf, (void**)&oCBuf, "ID3D11Device::CreateBuffer (spike watch)");
    HookCode(vt[5], (void*)hkCTex, (void**)&oCTex, "ID3D11Device::CreateTexture2D (spike watch)");
    HookCode(vt[7], (void*)hkCSrv, (void**)&oCSrv, "ID3D11Device::CreateShaderResourceView (spike watch)");
    HookCode(vt[11], (void*)hkCIl, (void**)&oCIl, "ID3D11Device::CreateInputLayout (spike watch)");
    HookCode(vt[12], (void*)hkCVs, (void**)&oCVs, "ID3D11Device::CreateVertexShader (spike watch)");
    HookCode(vt[13], (void*)hkCGs, (void**)&oCGs, "ID3D11Device::CreateGeometryShader (spike watch)");
    HookCode(vt[15], (void*)hkCPs, (void**)&oCPs, "ID3D11Device::CreatePixelShader (spike watch)");
    dev->Release();
}

void SpikeInstall() {
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    int noAct = GetPrivateProfileIntW(L"Dev", L"NoActivate", 0, ini.c_str());
    g_on = GetPrivateProfileIntW(L"Dev", L"SpikeWatch", noAct ? 1 : 0, ini.c_str()) != 0;
    g_logMs = GetPrivateProfileIntW(L"Dev", L"SpikeMs", 100, ini.c_str());
    g_sampleMs = GetPrivateProfileIntW(L"Dev", L"SpikeSampleMs", 40, ini.c_str());
    g_everyMs = GetPrivateProfileIntW(L"Dev", L"SpikeSampleEveryMs", 1, ini.c_str());
    if (g_sampleMs < 10) g_sampleMs = 10;
    if (g_logMs < g_sampleMs) g_logMs = g_sampleMs;
    if (g_everyMs < 1) g_everyMs = 1;
    InitializeCriticalSection(&g_slowCs);
    if (!g_on) { Log("spike watch: off ([Dev] SpikeWatch=1 turns it on; default on in copies)"); return; }
    HMODULE exe = GetModuleHandleW(nullptr);
    HookIat(exe, "KERNEL32.dll", "ReadFile", (void*)hkReadFile, (void**)&oReadFile);
    HookIat(exe, "KERNEL32.dll", "CreateFileA", (void*)hkCreateFileA, (void**)&oCreateFileA);
    HookIat(exe, "KERNEL32.dll", "CreateFileW", (void*)hkCreateFileW, (void**)&oCreateFileW);
    HookCode((void*)0x004A1380, (void*)hkMoveAll, (void**)&oMoveAll, "sUnit::moveAllLines 0x004A1380 (spike watch)");
    g_samplerThread = CreateThread(nullptr, 256 * 1024, Sampler, nullptr, 0, nullptr);  // kept: its CPU time is reported
    Log("spike watch: on: frames over %.0f ms are sampled every %d ms, frames over %.0f ms logged ('spike:') "
        "([Dev] SpikeWatch / SpikeSampleMs / SpikeSampleEveryMs / SpikeMs; door read spikes, spikes test <ms>)",
        g_sampleMs, g_everyMs, g_logMs);
}
