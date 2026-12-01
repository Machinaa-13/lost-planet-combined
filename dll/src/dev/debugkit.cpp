// DebugKit (2026-11-29): memory watch, first-chance fault log, CRT failure hooks, door commands. See debugkit.h.
// Ideas (not code) from FlawedOberron/xlive-steamworks-lp2 src/mods/crashlog.cpp (MIT): the address-space reporter
// and the first-chance fault log; notes\..\side-session-notes Scout.md "Debugging tools".
//
// Memory watch: a VirtualQuery walk of the whole 32-bit address space (4 GB with LAA under WOW64): free total, the
// largest free block (what a big allocation needs: LP2's "Memory overrun" / a failed texture load comes when it is
// too small, long before free total is low), free blocks >= 64 MB, reserved / committed private, image, mapped, plus
// the process counters. One `memory:` LPC.log line every [Dev] MemWatchSeconds (30), one 3 s after each stage change,
// a WARNING (and door event mem_low) when the largest free block drops under [Dev] MemLowMB (256; re-armed 64 MB
// above). The walk runs on DebugKit's own thread (about 1-3 ms), never on the game thread.
//
// First-chance faults: a vectored handler sees every access violation / illegal instruction / divide / stack
// overflow / breakpoint / heap corruption / C++ throw before any __try / catch swallows it. It only records (no
// allocation, no lock, no log) into a fixed table of distinct sites (code + eip); DebugKit's thread names them
// (LPC.sym for LP2, export tables for system DLLs, dll+rva for ours: hangdump.py sym) and logs each new site once:
// `first-chance #3: 0xC0000005 write 0x00000010 at LP2DX11.exe+... FUN_x+0x1C (game thread) <- callers`, at most
// 5 a second, 128 sites; repeats are summed in one line every 30 s. Door: `faults`, event first_chance. Crash reports
// end with the last 8 faults (a swallowed fault right before a crash is often its cause).
//
// CRT hooks: LP2's static VS2008 CRT (_purecall 0x01224E1D, terminate 0x01235481, _invalid_parameter 0x01226E05,
// _amsg_exit 0x0122A564, abort 0x01231826; all cdecl, plain RET or no return) write a crash report with the stack
// (reason purecall / terminate / invalidparam / crtexit / abort) and then run as before. Our own CRT: purecall and
// SIGABRT write a report; an invalid parameter in OUR code writes a report once and returns (the CRT call then fails
// with EINVAL instead of the process being killed without a trace).
#include "lpc.h"
#include "dev/debugkit.h"
#include "MinHook.h"
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <eh.h>
#include <intrin.h>
#include <mutex>
#include <psapi.h>
#include <string>

void CrashReportNow(const char* reason, const char* detail);  // crash.cpp
namespace door { void ProbeEvent(const char* kind, const Json& data); }  // door\probe.cpp (no-op with the door off)
unsigned long long DkGameTid();  // spikewatch.cpp

namespace {

std::wstring Ini() { return g_gameDir + L"\\LPC.ini"; }
int IniInt(const wchar_t* key, int def) { return GetPrivateProfileIntW(L"Dev", key, def, Ini().c_str()); }

// ================================================================ names
DWORD g_dllLo, g_dllHi;          // this DLL (dinput8.dll)
const DWORD kExeLo = 0x00401000, kExeHi = 0x01300000;  // LP2DX11.exe .text (memwatch.cpp uses the same range)

bool InOurCode(DWORD v) { return (v >= kExeLo && v < kExeHi) || (v >= g_dllLo && v < g_dllHi); }

bool AfterCall(DWORD r) {  // a return address: a call instruction ends right before it (memwatch.cpp's test)
    BYTE p[8];
    SIZE_T got = 0;
    if (!ReadProcessMemory(GetCurrentProcess(), (void*)(r - 7), p, 7, &got) || got != 7) return false;
    // p[7 - k] = byte at r - k
    if (p[2] == 0xE8) return true;                                    // call rel32 (r-5)
    if (p[5] == 0xFF && ((p[6] >> 3) & 7) == 2) return true;          // call r/m (r-2)
    if (p[4] == 0xFF && ((p[5] >> 3) & 7) == 2) return true;          // r-3
    if (p[1] == 0xFF && ((p[2] >> 3) & 7) == 2) return true;          // r-6
    if (p[0] == 0xFF && ((p[1] >> 3) & 7) == 2) return true;          // r-7
    return false;
}

// nearest export at or below rva (system DLLs, d3d11, the driver): "NtReadFile" (or nullptr)
const char* NearestExport(HMODULE mod, DWORD rva, DWORD* expRva) {
    __try {
        BYTE* b = (BYTE*)mod;
        auto nt = (IMAGE_NT_HEADERS32*)(b + ((IMAGE_DOS_HEADER*)b)->e_lfanew);
        auto& d = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT];
        if (!d.VirtualAddress || !d.Size) return nullptr;
        auto ex = (IMAGE_EXPORT_DIRECTORY*)(b + d.VirtualAddress);
        DWORD* funcs = (DWORD*)(b + ex->AddressOfFunctions);
        DWORD* names = (DWORD*)(b + ex->AddressOfNames);
        WORD* ords = (WORD*)(b + ex->AddressOfNameOrdinals);
        const char* best = nullptr;
        DWORD bestRva = 0;
        for (DWORD i = 0; i < ex->NumberOfNames; i++) {
            DWORD f = funcs[ords[i]];
            if (f <= rva && f >= bestRva && !(f >= d.VirtualAddress && f < d.VirtualAddress + d.Size)) {
                bestRva = f;
                best = (const char*)(b + names[i]);
            }
        }
        if (best && rva - bestRva < 0x10000) { *expRva = bestRva; return best; }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    return nullptr;
}

}  // namespace

// "FUN_00452b50+0x1C" (LP2, LPC.sym), "ntdll.dll!NtReadFile+0xC", "dinput8.dll+0x1A2B0" (ours: hangdump.py sym),
// "0x12345678" (no module). *func = the function's start (aggregation key), 0 when unknown.
// Not for use while another thread is suspended (GetModuleHandleEx takes the loader lock).
std::string DkNameOf(DWORD a, bool withOffset, DWORD* func) {
    char b[200];
    if (func) *func = 0;
    if (a >= kExeLo && a < kExeHi) {
        DWORD off = 0;
        const char* s = SymbolNear(a, &off);
        if (s) {
            if (func) *func = a - off;
            if (withOffset) _snprintf_s(b, _TRUNCATE, "%s+0x%lX", s, off); else _snprintf_s(b, _TRUNCATE, "%s", s);
            return b;
        }
        _snprintf_s(b, _TRUNCATE, "LP2DX11.exe 0x%08lX", a);
        if (func) *func = a;
        return b;
    }
    HMODULE m = nullptr;
    if (!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)a, &m) || !m) {
        _snprintf_s(b, _TRUNCATE, "0x%08lX", a);
        if (func) *func = a;
        return b;
    }
    char path[MAX_PATH] = "?";
    GetModuleFileNameA(m, path, MAX_PATH);
    const char* mn = strrchr(path, '\\');
    mn = mn ? mn + 1 : path;
    DWORD rva = a - (DWORD)m, er = 0;
    const char* ex = (m == (HMODULE)(uintptr_t)g_dllLo) ? nullptr : NearestExport(m, rva, &er);
    if (ex) {
        if (func) *func = (DWORD)m + er;
        if (withOffset) _snprintf_s(b, _TRUNCATE, "%s!%s+0x%lX", mn, ex, rva - er); else _snprintf_s(b, _TRUNCATE, "%s!%s", mn, ex);
    } else {
        if (func) *func = a;
        _snprintf_s(b, _TRUNCATE, "%s+0x%lX", mn, rva);
    }
    return b;
}
bool DkInOurCode(DWORD v) { return InOurCode(v); }
bool DkAfterCall(DWORD r) { return AfterCall(r); }

// ================================================================ memory watch
namespace {

struct MemStat {
    double freeMB = 0, largestMB = 0, reservedMB = 0, privMB = 0, imageMB = 0, mappedMB = 0, limitMB = 0;
    int free64 = 0, regions = 0;
    double pagefileMB = 0, wsMB = 0, peakPagefileMB = 0;
    DWORD largestAt = 0;
    double walkMs = 0;
};
bool g_laa;
double g_lowMB = 256;
bool g_lowActive;           // under the threshold now (warned once; re-armed 64 MB above)
double g_minLargestMB = 1e9;
MemStat g_lastMem;
std::mutex g_memM;

MemStat MemWalk() {
    MemStat s;
    double t0 = FtNowMs();
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    DWORD top = (DWORD)(uintptr_t)si.lpMaximumApplicationAddress;
    s.limitMB = (top + 1.0) / 1048576.0;
    MEMORY_BASIC_INFORMATION mi;
    DWORD a = 0x10000;
    double largest = 0;
    while (a < top && VirtualQuery((void*)(uintptr_t)a, &mi, sizeof(mi))) {
        double mb = mi.RegionSize / 1048576.0;
        s.regions++;
        if (mi.State == MEM_FREE) {
            s.freeMB += mb;
            if (mi.RegionSize >= 64u * 1048576u) s.free64++;
            if (mb > largest) { largest = mb; s.largestAt = (DWORD)(uintptr_t)mi.BaseAddress; }
        } else if (mi.State == MEM_RESERVE) {
            s.reservedMB += mb;
        } else if (mi.State == MEM_COMMIT) {
            if (mi.Type == MEM_IMAGE) s.imageMB += mb;
            else if (mi.Type == MEM_MAPPED) s.mappedMB += mb;
            else s.privMB += mb;
        }
        DWORD next = (DWORD)(uintptr_t)mi.BaseAddress + (DWORD)mi.RegionSize;
        if (next <= a) break;
        a = next;
    }
    s.largestMB = largest;
    PROCESS_MEMORY_COUNTERS_EX pc{};
    pc.cb = sizeof(pc);
    if (K32GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS*)&pc, sizeof(pc))) {
        s.pagefileMB = pc.PrivateUsage / 1048576.0;
        s.peakPagefileMB = pc.PeakPagefileUsage / 1048576.0;
        s.wsMB = pc.WorkingSetSize / 1048576.0;
    }
    s.walkMs = FtNowMs() - t0;
    return s;
}

std::string MemLine(const MemStat& s, const char* why) {
    char b[600];
    _snprintf_s(b, _TRUNCATE,
                "memory%s%s: free %.0f MB of %.0f, largest free block %.0f MB at 0x%08lX (lowest %.0f), %d free blocks >= 64 MB; "
                "committed private %.0f MB, image %.0f, mapped %.0f, reserved %.0f; private bytes %.0f MB (peak %.0f), "
                "working set %.0f MB; %d regions, walk %.1f ms%s",
                why && *why ? " " : "", why ? why : "", s.freeMB, s.limitMB, s.largestMB, s.largestAt,
                g_minLargestMB < 1e8 ? g_minLargestMB : s.largestMB, s.free64, s.privMB, s.imageMB, s.mappedMB,
                s.reservedMB, s.pagefileMB, s.peakPagefileMB, s.wsMB, s.regions, s.walkMs, g_laa ? "" : " (exe NOT large address aware)");
    return b;
}

door::Json MemJson(const MemStat& s) {
    door::Json j = door::Json::Object();
    auto r1 = [](double v) { return std::floor(v * 10 + 0.5) / 10; };
    j["free_mb"] = r1(s.freeMB);
    j["limit_mb"] = r1(s.limitMB);
    j["largest_free_mb"] = r1(s.largestMB);
    char at[16];
    _snprintf_s(at, _TRUNCATE, "0x%08lX", s.largestAt);
    j["largest_free_at"] = at;
    j["lowest_largest_free_mb"] = r1(g_minLargestMB < 1e8 ? g_minLargestMB : s.largestMB);
    j["free_blocks_64mb"] = s.free64;
    j["committed_private_mb"] = r1(s.privMB);
    j["image_mb"] = r1(s.imageMB);
    j["mapped_mb"] = r1(s.mappedMB);
    j["reserved_mb"] = r1(s.reservedMB);
    j["private_bytes_mb"] = r1(s.pagefileMB);
    j["peak_private_bytes_mb"] = r1(s.peakPagefileMB);
    j["working_set_mb"] = r1(s.wsMB);
    j["regions"] = s.regions;
    j["walk_ms"] = std::floor(s.walkMs * 100 + 0.5) / 100;
    j["laa"] = g_laa;
    j["low_threshold_mb"] = g_lowMB;
    j["low"] = g_lowActive;
    return j;
}

// one walk + low check; logs the WARNING itself; returns the stats (worker thread or a door pipe thread)
MemStat MemCheck() {
    MemStat s = MemWalk();
    bool warn = false, clear = false;
    {
        std::lock_guard<std::mutex> l(g_memM);
        g_lastMem = s;
        if (s.largestMB < g_minLargestMB) g_minLargestMB = s.largestMB;
        if (!g_lowActive && s.largestMB < g_lowMB) { g_lowActive = true; warn = true; }
        else if (g_lowActive && s.largestMB > g_lowMB + 64) { g_lowActive = false; clear = true; }
    }
    if (warn) {
        char d[120];
        _snprintf_s(d, _TRUNCATE, "WARNING largest free block %.0f MB < %.0f MB ([Dev] MemLowMB; big loads may fail)", s.largestMB, g_lowMB);
        Log("%s", MemLine(s, d).c_str());
        door::Json e = MemJson(s);
        e["scene"] = CurrentScene() ? CurrentScene() : "";
        door::ProbeEvent("mem_low", e);
    }
    if (clear) Log("memory: largest free block back to %.0f MB (above %.0f MB + 64)", s.largestMB, g_lowMB);
    return s;
}

// ================================================================ first-chance faults
struct Site {
    DWORD code, eip, addr, rw, tid, esp;
    DWORD regs[8];             // eax ebx ecx edx esi edi ebp esp
    DWORD cand[16];            // code addresses found on the stack (return-address candidates)
    int ncand;
    char cxx[64];              // a C++ throw: the thrown type's decorated name
    bool gameThread;
    volatile LONG count;       // hits so far
    LONG reported;             // hits already written to the log
    volatile LONG ready;       // filled (the handler is done with it)
    LONG logged;               // the worker wrote its detail line
    double firstMs;
};
constexpr int kSites = 128;
Site g_sites[kSites];
volatile LONG g_nSites;
volatile LONG g_total, g_overflow, g_ignoredOther;
struct Recent { DWORD code, eip, addr, tid; double ms; LONG site; };
Recent g_recent[8];
volatile LONG g_recentN;
PVOID g_veh;
HANDLE g_wake;
bool g_fcOn;
int g_fcPerSecond = 5;
thread_local int t_inVeh;

bool Interesting(DWORD c) {
    switch (c) {
    case EXCEPTION_ACCESS_VIOLATION: case EXCEPTION_ILLEGAL_INSTRUCTION: case EXCEPTION_PRIV_INSTRUCTION:
    case EXCEPTION_INT_DIVIDE_BY_ZERO: case EXCEPTION_INT_OVERFLOW: case EXCEPTION_STACK_OVERFLOW:
    case EXCEPTION_ARRAY_BOUNDS_EXCEEDED: case EXCEPTION_DATATYPE_MISALIGNMENT: case EXCEPTION_IN_PAGE_ERROR:
    case EXCEPTION_FLT_DIVIDE_BY_ZERO: case EXCEPTION_FLT_INVALID_OPERATION: case EXCEPTION_FLT_OVERFLOW:
    case EXCEPTION_FLT_STACK_CHECK: case EXCEPTION_NONCONTINUABLE_EXCEPTION: case EXCEPTION_INVALID_DISPOSITION:
    case EXCEPTION_BREAKPOINT: case EXCEPTION_GUARD_PAGE:
    case 0xC0000374:  // heap corruption
    case 0xC0000409:  // stack buffer overrun / fast fail
    case 0xC0000417:  // invalid CRT parameter
    case 0xE06D7363:  // C++ throw
        return true;
    }
    return false;  // single step (memwatch / sprint watchpoints), OutputDebugString, thread names, RPC ...
}

void CxxTypeName(const EXCEPTION_RECORD* er, char* out, size_t n) {
    out[0] = 0;
    if (er->ExceptionCode != 0xE06D7363 || er->NumberParameters < 3) return;
    // x86 ThrowInfo: +0xC pCatchableTypeArray -> [+4] CatchableType* -> +4 TypeDescriptor* -> +8 name
    DWORD ti = (DWORD)er->ExceptionInformation[2], cta = 0, ct = 0, td = 0;
    HANDLE p = GetCurrentProcess();
    SIZE_T g;
    if (!ti || !ReadProcessMemory(p, (void*)(ti + 0xC), &cta, 4, &g) || !cta) return;
    if (!ReadProcessMemory(p, (void*)(cta + 4), &ct, 4, &g) || !ct) return;
    if (!ReadProcessMemory(p, (void*)(ct + 4), &td, 4, &g) || !td) return;
    char nm[64] = {};
    if (ReadProcessMemory(p, (void*)(td + 8), nm, sizeof(nm) - 1, &g)) { nm[sizeof(nm) - 1] = 0; strncpy_s(out, n, nm, _TRUNCATE); }
}

LONG CALLBACK FirstChance(EXCEPTION_POINTERS* e) {
    DWORD code = e->ExceptionRecord->ExceptionCode;
    if (!Interesting(code)) return EXCEPTION_CONTINUE_SEARCH;
    if (t_inVeh) return EXCEPTION_CONTINUE_SEARCH;  // a fault inside this handler (or a nested dispatch)
    t_inVeh++;
    InterlockedIncrement(&g_total);
    DWORD eip = (DWORD)(uintptr_t)e->ExceptionRecord->ExceptionAddress;
    LONG have = g_nSites;
    LONG hit = -1;
    for (LONG i = 0; i < have && i < kSites; i++)
        if (g_sites[i].ready && g_sites[i].eip == eip && g_sites[i].code == code) { hit = i; InterlockedIncrement(&g_sites[i].count); break; }
    if (hit < 0) {
        LONG i = InterlockedIncrement(&g_nSites) - 1;
        if (i >= kSites) {
            InterlockedDecrement(&g_nSites);
            InterlockedIncrement(&g_overflow);
        } else {
            Site& s = g_sites[i];
            CONTEXT* c = e->ContextRecord;
            s.code = code;
            s.eip = eip;
            s.tid = GetCurrentThreadId();
            s.gameThread = s.tid == (DWORD)DkGameTid();
            s.addr = s.rw = 0;
            if ((code == EXCEPTION_ACCESS_VIOLATION || code == EXCEPTION_IN_PAGE_ERROR) && e->ExceptionRecord->NumberParameters >= 2) {
                s.rw = (DWORD)e->ExceptionRecord->ExceptionInformation[0];
                s.addr = (DWORD)e->ExceptionRecord->ExceptionInformation[1];
            }
            DWORD r[8] = {c->Eax, c->Ebx, c->Ecx, c->Edx, c->Esi, c->Edi, c->Ebp, c->Esp};
            memcpy(s.regs, r, sizeof(r));
            s.esp = c->Esp;
            s.ncand = 0;
            DWORD stack[256];
            SIZE_T got = 0;
            // ReadProcessMemory on our own process: a bad address fails instead of raising a nested fault
            if (ReadProcessMemory(GetCurrentProcess(), (void*)(uintptr_t)c->Esp, stack, sizeof(stack), &got) ||
                ReadProcessMemory(GetCurrentProcess(), (void*)(uintptr_t)c->Esp, stack, 256, &got)) {
                for (SIZE_T k = 0; k < got / 4 && s.ncand < 16; k++) if (InOurCode(stack[k])) s.cand[s.ncand++] = stack[k];
            }
            CxxTypeName(e->ExceptionRecord, s.cxx, sizeof(s.cxx));
            s.count = 1;
            s.reported = 0;
            s.logged = 0;
            s.firstMs = FtNowMs();
            hit = i;
            InterlockedExchange(&s.ready, 1);
            if (g_wake) SetEvent(g_wake);
        }
    }
    LONG k = InterlockedIncrement(&g_recentN) - 1;
    Recent& rc = g_recent[k & 7];
    rc.code = code;
    rc.eip = eip;
    rc.addr = (code == EXCEPTION_ACCESS_VIOLATION && e->ExceptionRecord->NumberParameters >= 2) ? (DWORD)e->ExceptionRecord->ExceptionInformation[1] : 0;
    rc.tid = GetCurrentThreadId();
    rc.ms = FtNowMs();
    rc.site = hit;
    t_inVeh--;
    return EXCEPTION_CONTINUE_SEARCH;
}

const char* CodeName(DWORD c) {
    switch (c) {
    case EXCEPTION_ACCESS_VIOLATION: return "access violation";
    case EXCEPTION_ILLEGAL_INSTRUCTION: return "illegal instruction";
    case EXCEPTION_PRIV_INSTRUCTION: return "privileged instruction";
    case EXCEPTION_INT_DIVIDE_BY_ZERO: return "integer divide by zero";
    case EXCEPTION_STACK_OVERFLOW: return "stack overflow";
    case EXCEPTION_BREAKPOINT: return "breakpoint (int 3 / DebugBreak)";
    case EXCEPTION_GUARD_PAGE: return "guard page";
    case EXCEPTION_IN_PAGE_ERROR: return "in-page error";
    case 0xC0000374: return "heap corruption";
    case 0xC0000409: return "stack buffer overrun / fast fail";
    case 0xC0000417: return "invalid CRT parameter";
    case 0xE06D7363: return "C++ throw";
    }
    return "fault";
}

std::string Callers(const Site& s, int max) {
    std::string r;
    int n = 0;
    for (int i = 0; i < s.ncand && n < max; i++) {
        if (!AfterCall(s.cand[i])) continue;
        r += n ? " <- " : "";
        r += DkNameOf(s.cand[i], true, nullptr);
        n++;
    }
    return r.empty() ? "(no return addresses found)" : r;
}

std::string SiteLine(int i, const Site& s, bool full) {
    char b[1200];
    std::string where = DkNameOf(s.eip, true, nullptr);
    char what[160] = "";
    if (s.code == EXCEPTION_ACCESS_VIOLATION || s.code == EXCEPTION_IN_PAGE_ERROR)
        _snprintf_s(what, _TRUNCATE, " %s 0x%08lX", s.rw == 0 ? "read" : s.rw == 1 ? "write" : "execute", s.addr);
    else if (s.cxx[0]) _snprintf_s(what, _TRUNCATE, " type %s", s.cxx);
    _snprintf_s(b, _TRUNCATE, "first-chance #%d: 0x%08lX %s%s at %s (thread %lu%s)", i + 1, s.code, CodeName(s.code), what,
                where.c_str(), s.tid, s.gameThread ? ", game thread" : "");
    std::string r = b;
    if (full) {
        _snprintf_s(b, _TRUNCATE, "; EAX=%08lX EBX=%08lX ECX=%08lX EDX=%08lX ESI=%08lX EDI=%08lX EBP=%08lX ESP=%08lX; callers: ",
                    s.regs[0], s.regs[1], s.regs[2], s.regs[3], s.regs[4], s.regs[5], s.regs[6], s.regs[7]);
        r += b;
        r += Callers(s, 6);
    }
    return r;
}

door::Json SiteJson(int i, const Site& s) {
    door::Json j = door::Json::Object();
    char h[16];
    j["n"] = i + 1;
    _snprintf_s(h, _TRUNCATE, "0x%08lX", s.code); j["code"] = h;
    j["what"] = CodeName(s.code);
    _snprintf_s(h, _TRUNCATE, "0x%08lX", s.eip); j["eip"] = h;
    j["at"] = DkNameOf(s.eip, true, nullptr);
    if (s.code == EXCEPTION_ACCESS_VIOLATION) {
        j["access"] = s.rw == 0 ? "read" : s.rw == 1 ? "write" : "execute";
        _snprintf_s(h, _TRUNCATE, "0x%08lX", s.addr); j["address"] = h;
    }
    if (s.cxx[0]) j["cxx_type"] = s.cxx;
    j["thread"] = (unsigned long)s.tid;
    j["game_thread"] = s.gameThread;
    j["count"] = (long)s.count;
    j["callers"] = Callers(s, 6);
    return j;
}

// worker: new sites (rate-limited), repeat summary
double g_secStart;
int g_secCount;
double g_lastSummary;
void FlushFaults(double now) {
    if (now - g_secStart >= 1000) { g_secStart = now; g_secCount = 0; }
    LONG have = g_nSites;
    for (LONG i = 0; i < have && i < kSites; i++) {
        Site& s = g_sites[i];
        if (!s.ready || s.logged) continue;
        if (g_secCount >= g_fcPerSecond) break;  // the rest next second (kept, not lost)
        g_secCount++;
        s.logged = 1;
        s.reported = s.count;
        Log("%s", SiteLine(i, s, true).c_str());
        door::ProbeEvent("first_chance", SiteJson(i, s));
    }
    if (now - g_lastSummary >= 30000) {
        g_lastSummary = now;
        std::string r;
        int n = 0;
        for (LONG i = 0; i < have && i < kSites; i++) {
            Site& s = g_sites[i];
            if (!s.logged) continue;
            LONG c = s.count;
            if (c > s.reported) {
                char b[64];
                _snprintf_s(b, _TRUNCATE, "%s#%ld +%ld", n ? ", " : "", i + 1, c - s.reported);
                r += b;
                s.reported = c;
                n++;
            }
        }
        if (n || g_overflow) Log("first-chance: repeats in the last 30 s: %s%s (total %ld faults, %ld sites%s)", r.c_str(),
                                 n ? "" : "none", (long)g_total, (long)(have < kSites ? have : kSites),
                                 g_overflow ? ", more sites than the table holds: counted only" : "");
    }
}

// ================================================================ CRT hooks
volatile LONG g_crtReported;
void CrtReport(const char* reason, const char* detail) {
    if (InterlockedExchange(&g_crtReported, 1)) return;  // terminate -> abort: one report
    Log("crt: %s (%s): writing a crash report", reason, detail);
    CrashReportNow(reason, detail);
}

using V_t = void(__cdecl*)();
using IP_t = void(__cdecl*)(const wchar_t*, const wchar_t*, const wchar_t*, unsigned, uintptr_t);
using AE_t = void(__cdecl*)(int);
V_t oPurecall, oTerminate, oAbort;
IP_t oInvalidParam;
AE_t oAmsgExit;
char g_callerBuf[200];
const char* CallerOf(void* ret) {
    std::string n = DkNameOf((DWORD)(uintptr_t)ret, true, nullptr);
    _snprintf_s(g_callerBuf, _TRUNCATE, "called from 0x%08lX %s", (DWORD)(uintptr_t)ret, n.c_str());
    return g_callerBuf;
}
void __cdecl hkPurecall() { CrtReport("purecall", CallerOf(_ReturnAddress())); oPurecall(); }
void __cdecl hkTerminate() { CrtReport("terminate", CallerOf(_ReturnAddress())); oTerminate(); }
void __cdecl hkAbort() { CrtReport("abort", CallerOf(_ReturnAddress())); oAbort(); }
void __cdecl hkAmsgExit(int n) {
    char d[160];
    _snprintf_s(d, _TRUNCATE, "CRT runtime error R60%02d, %s", n, CallerOf(_ReturnAddress()));
    CrtReport("crtexit", d);
    oAmsgExit(n);
}
volatile LONG g_ipReports;
void __cdecl hkInvalidParam(const wchar_t* e, const wchar_t* f, const wchar_t* fl, unsigned line, uintptr_t r) {
    if (InterlockedIncrement(&g_ipReports) <= 1) {
        Log("crt: LP2 invalid parameter, %s", CallerOf(_ReturnAddress()));
        CrashReportNow("invalidparam", CallerOf(_ReturnAddress()));
    }
    oInvalidParam(e, f, fl, line, r);
}
// ours
void __cdecl OurPurecall() { CrtReport("purecall", "LPC code (dinput8.dll CRT)"); abort(); }
volatile LONG g_ourIp;
void __cdecl OurInvalidParam(const wchar_t*, const wchar_t*, const wchar_t*, unsigned, uintptr_t) {
    LONG n = InterlockedIncrement(&g_ourIp);
    if (n <= 3) Log("crt: invalid parameter in LPC code (dinput8.dll CRT), called from %s: the call fails with EINVAL",
                    DkNameOf((DWORD)(uintptr_t)_ReturnAddress(), true, nullptr).c_str());
    if (n == 1) CrashReportNow("invalidparam", "LPC code (dinput8.dll CRT); the game goes on");
}
void __cdecl OurAbort(int) { CrtReport("abort", "LPC code (dinput8.dll CRT): abort() / std::terminate"); }
void OurTerminate() { CrtReport("terminate", "LPC code (dinput8.dll CRT): std::terminate"); abort(); }

void CrtHooksInstall() {
    struct H { DWORD at; void* hk; void** o; const char* what; } hs[] = {
        {0x01224E1D, (void*)hkPurecall, (void**)&oPurecall, "LP2 CRT __purecall 0x01224E1D (debugkit)"},
        {0x01235481, (void*)hkTerminate, (void**)&oTerminate, "LP2 CRT terminate 0x01235481 (debugkit)"},
        {0x01226E05, (void*)hkInvalidParam, (void**)&oInvalidParam, "LP2 CRT __invalid_parameter 0x01226E05 (debugkit)"},
        {0x0122A564, (void*)hkAmsgExit, (void**)&oAmsgExit, "LP2 CRT __amsg_exit 0x0122A564 (debugkit)"},
        {0x01231826, (void*)hkAbort, (void**)&oAbort, "LP2 CRT abort 0x01231826 (debugkit)"},
    };
    for (auto& h : hs) HookCode((void*)(uintptr_t)h.at, h.hk, h.o, h.what);
    _set_purecall_handler(OurPurecall);
    _set_invalid_parameter_handler(OurInvalidParam);
    signal(SIGABRT, OurAbort);
    set_terminate(OurTerminate);
}

// ================================================================ worker thread
int g_memSecs = 30;
bool g_memOn;
DWORD WINAPI Worker(void*) {
    double lastLog = 0, lastCheck = 0;
    unsigned exits = AreaExitCount();
    double exitAt = 0;
    for (;;) {
        WaitForSingleObject(g_wake, 250);
        double now = FtNowMs();
        if (g_fcOn) FlushFaults(now);
        if (!g_memOn) continue;
        unsigned ex = AreaExitCount();
        if (ex != exits) { exits = ex; exitAt = now; }
        if (exitAt && now - exitAt >= 3000) {
            exitAt = 0;
            MemStat s = MemCheck();
            lastCheck = now;
            Log("%s", MemLine(s, "(3 s after a stage change)").c_str());
        }
        if (now - lastCheck >= 10000) {   // a walk is 1-10 ms of this thread (3,700 regions in an LP1 stage)
            lastCheck = now;
            MemStat s = MemCheck();
            if (now - lastLog >= g_memSecs * 1000.0) { lastLog = now; Log("%s", MemLine(s, nullptr).c_str()); }
        }
    }
}

}  // namespace

// ================================================================ public
static HANDLE g_worker;
static double WorkerCpuMs() {
    FILETIME c, e, k, u;
    if (!g_worker || !GetThreadTimes(g_worker, &c, &e, &k, &u)) return -1;
    return (((ULONGLONG)k.dwHighDateTime << 32 | k.dwLowDateTime) + ((ULONGLONG)u.dwHighDateTime << 32 | u.dwLowDateTime)) / 10000.0;
}

void DebugKitInstall() {
    HMODULE self = nullptr;
    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)&DebugKitInstall, &self);
    if (self) {
        auto nt = (IMAGE_NT_HEADERS32*)((BYTE*)self + ((IMAGE_DOS_HEADER*)self)->e_lfanew);
        g_dllLo = (DWORD)(uintptr_t)self;
        g_dllHi = g_dllLo + nt->OptionalHeader.SizeOfImage;
    }
    {
        BYTE* b = (BYTE*)GetModuleHandleW(nullptr);
        auto nt = (IMAGE_NT_HEADERS32*)(b + ((IMAGE_DOS_HEADER*)b)->e_lfanew);
        g_laa = (nt->FileHeader.Characteristics & IMAGE_FILE_LARGE_ADDRESS_AWARE) != 0;
    }
    g_memOn = IniInt(L"MemWatch", 1) != 0;
    g_memSecs = IniInt(L"MemWatchSeconds", 30);
    if (g_memSecs < 5) g_memSecs = 5;
    g_lowMB = IniInt(L"MemLowMB", 256);
    g_fcOn = IniInt(L"FirstChance", 1) != 0;
    g_fcPerSecond = IniInt(L"FirstChancePerSecond", 5);
    if (g_fcPerSecond < 1) g_fcPerSecond = 1;
    bool crt = IniInt(L"CrtHooks", 1) != 0;
    g_wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    TracerSweepIgnore(g_sites, sizeof(g_sites), "debugkit fault records (register / stack snapshots)");   // LiveUnit 2026-11-30
    if (g_fcOn) g_veh = AddVectoredExceptionHandler(0, FirstChance);  // last in the list: memwatch / sprint go first
    if (crt) CrtHooksInstall();
    if (g_memOn) {
        MemStat s = MemCheck();
        Log("%s", MemLine(s, "(start)").c_str());
    }
    g_worker = CreateThread(nullptr, 64 * 1024, Worker, nullptr, 0, nullptr);  // kept: its CPU time is reported
    Log("debugkit: memory watch %s (every %d s, low < %.0f MB), first-chance log %s (%d/s, %d sites), CRT hooks %s "
        "([Dev] MemWatch / MemWatchSeconds / MemLowMB / FirstChance / CrtHooks; door memory / faults)",
        g_memOn ? "on" : "off", g_memSecs, g_lowMB, g_fcOn ? "on" : "off", g_fcPerSecond, kSites, crt ? "on" : "off");
    SpikeInstall();
    NetLogInstall();
}

std::string DebugKitCrashTail() {
    std::string r = "\r\nrecent first-chance faults (DebugKit, newest last):\r\n";
    LONG n = g_recentN;
    if (!n) r += "  (none)\r\n";
    double now = FtNowMs();
    for (LONG i = n > 8 ? n - 8 : 0; i < n; i++) {
        const Recent& c = g_recent[i & 7];
        char b[400];
        std::string at = DkNameOf(c.eip, true, nullptr);
        _snprintf_s(b, _TRUNCATE, "  %.2f s ago: 0x%08lX %s at %s, address 0x%08lX, thread %lu%s\r\n", (now - c.ms) / 1000.0,
                    c.code, CodeName(c.code), at.c_str(), c.addr, c.tid, c.site >= 0 ? "" : " (site table full)");
        r += b;
    }
    char b[200];
    _snprintf_s(b, _TRUNCATE, "  total %ld first-chance faults, %ld distinct sites\r\n", (long)g_total, (long)g_nSites);
    r += b;
    MemStat s;
    {  // the last walk (no walk inside the crash handler; never wait for the lock there)
        std::unique_lock<std::mutex> l(g_memM, std::try_to_lock);
        if (l.owns_lock()) s = g_lastMem;
    }
    if (s.regions) r += "  last " + MemLine(s, nullptr) + "\r\n";
    return r;
}

static __declspec(noinline) int TestFault() {   // no C++ objects here (__try)
    volatile int* p = (volatile int*)(uintptr_t)0x10;
    int caught = 0;
    __try { *p = 0x4C5043; } __except (EXCEPTION_EXECUTE_HANDLER) { caught = 1; }
    return caught;
}

bool DebugKitWants(const std::string& c) {
    return c == "memory" || c == "faults" || c == "spikes" || c == "netlog" || c == "debugkit";
}

door::Json DebugKitCommand(const std::string& cmd, const std::vector<std::string>& args) {
    auto arg = [&](size_t i) { return i < args.size() ? args[i] : std::string(); };
    door::Json j = door::Json::Object();
    j["ok"] = true;
    if (cmd == "memory") {
        if (arg(0) == "low" && !arg(1).empty()) {  // the warning threshold, live (tests: memory low 4096 -> mem_low)
            double mb = atof(arg(1).c_str());
            if (mb < 16 || mb > 4096) { j["ok"] = false; j["error"] = "memory low <16..4096 MB>"; return j; }
            g_lowMB = mb;
            Log("memory: warning threshold now %.0f MB (door)", mb);
        }
        MemStat s = MemCheck();
        if (arg(0) == "log") Log("%s", MemLine(s, "(door)").c_str());
        j["memory"] = MemJson(s);
        j["on"] = g_memOn;
        j["worker_cpu_ms"] = std::floor(WorkerCpuMs() * 10 + 0.5) / 10;
        return j;
    }
    if (cmd == "faults") {
        if (arg(0) == "test") {
            // a caught fault on purpose, in our code, on this (pipe) thread: the handler sees it, the __except swallows it
            j["caught"] = TestFault() != 0;
            j["note"] = "a write to 0x00000010 inside __try (DebugKit test); see LPC.log first-chance";
            return j;
        }
        LONG have = g_nSites;
        door::Json a = door::Json::Array();
        for (LONG i = 0; i < have && i < kSites; i++) if (g_sites[i].ready) a.push(SiteJson(i, g_sites[i]));
        j["on"] = g_fcOn;
        j["total"] = (long)g_total;
        j["sites"] = (long)(have < kSites ? have : kSites);
        j["overflow"] = (long)g_overflow;
        j["list"] = a;
        return j;
    }
    if (cmd == "spikes") return SpikeCommand(args);
    if (cmd == "netlog") return NetLogCommand(args);
    if (cmd == "debugkit") {
        if (arg(0) == "spike") { std::vector<std::string> a{"test", arg(1)}; return SpikeCommand(a); }
        j["memory_watch"] = g_memOn;
        j["first_chance"] = g_fcOn;
        j["spike_watch"] = DkSpikeOn();
        j["commands"] = "memory [log]; faults [test]; spikes [read N|test <ms>|reset|selftest [N]]; netlog [status|on|off|tail N]; "
                        "read memory|faults|spikes";
        return j;
    }
    j["ok"] = false;
    j["error"] = "unknown debugkit command";
    return j;
}
