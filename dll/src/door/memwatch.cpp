// Dev door "memwatch": hardware data watchpoints (DR0..DR3) on every thread of the game (Crash, 2026-11-28).
// Finds who writes (or reads) an address: a use-after-free across an area change, a stray write into a unit.
//
//   memwatch <addr> [len 1|2|4] [w|rw] [seconds]    arm one slot (up to 4; default 4 bytes, writes, 60 s)
//   memwatch                                         read: slots + distinct hits (eip, thread, caller chain, count)
//   memwatch off                                     clear every slot on every thread
//
// How: a helper thread puts the slots into every thread's debug registers (suspend / Get/SetThreadContext /
// resume; again every 0.5 s so new threads get them too). A vectored handler takes the single-step trap, records
// eip + a short stack scan (return addresses into LP2DX11.exe or our DLL), clears DR6 and continues; the helper
// thread logs each new distinct hit to LPC.log ("memwatch: ..."). Nothing is patched; the game runs on.
// Dev builds only (the door is [Dev] Door=1).
#include "door_internal.h"
#include "../lpc.h"
#include <tlhelp32.h>
#include <cstdio>
#include <string>

namespace door {

namespace {

struct Slot { volatile DWORD addr; int len; int rw; };   // rw: 1 = write, 3 = read/write (DR7 RW bits)
struct Hit { DWORD slot, eip, tid, value; DWORD chain[6]; volatile LONG count; volatile LONG ready; };
constexpr int kMaxHits = 96;
Slot g_slot[4];
Hit g_hits[kMaxHits];
volatile LONG g_nHits;
volatile LONG g_total;
volatile LONG g_dropped;
volatile bool g_active;
volatile double g_until;
volatile LONG g_gen;      // bumped on every change: the helper re-applies the registers
HANDLE g_thread;
PVOID g_veh;
DWORD g_helperTid;
DWORD g_dllLo, g_dllHi;
int g_logged;

bool InCode(DWORD v) {
    return (v >= 0x00401000 && v < 0x01300000) || (v >= g_dllLo && v < g_dllHi);
}
bool AfterCall(DWORD r) {   // a return address: a call instruction ends right before it
    __try {
        const BYTE* p = (const BYTE*)r;
        if (p[-5] == 0xE8) return true;
        if (p[-2] == 0xFF && ((p[-1] >> 3) & 7) == 2) return true;
        if (p[-3] == 0xFF && ((p[-2] >> 3) & 7) == 2) return true;
        if (p[-6] == 0xFF && ((p[-5] >> 3) & 7) == 2) return true;
        if (p[-7] == 0xFF && ((p[-6] >> 3) & 7) == 2) return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    return false;
}

// Roar3 2026-12-22: the debug registers stay armed while this handler runs, so its own read of a "rw" slot's
// address (the value below) trapped again inside the handler, which read it again ... -> stack overflow on the
// first hit (LP2v, Handler+0x13A = the value read). A trap raised while this thread is already in the handler is
// ours: swallow it.
thread_local int t_inHandler;

LONG HandleHit(CONTEXT* c, DWORD bits);

LONG CALLBACK Handler(EXCEPTION_POINTERS* e) {
    if (e->ExceptionRecord->ExceptionCode != EXCEPTION_SINGLE_STEP) return EXCEPTION_CONTINUE_SEARCH;
    CONTEXT* c = e->ContextRecord;
    DWORD bits = c->Dr6 & 0xF;
    if (!bits) return EXCEPTION_CONTINUE_SEARCH;
    if (t_inHandler) { c->Dr6 = 0; return EXCEPTION_CONTINUE_EXECUTION; }
    // a trap still armed on a thread the helper hasn't cleared yet (just switched off): swallow it, never let it
    // reach LP2 as an unhandled 0x80000004
    if (!g_active) { c->Dr6 = 0; c->Dr7 &= ~0xFFu; return EXCEPTION_CONTINUE_EXECUTION; }
    ++t_inHandler;
    LONG r = HandleHit(c, bits);
    --t_inHandler;
    return r;
}

LONG HandleHit(CONTEXT* c, DWORD bits) {
    DWORD chain[6] = {};
    int n = 0;
    __try {
        const DWORD* sp = (const DWORD*)c->Esp;
        for (int i = 0; i < 256 && n < 6; i++) if (InCode(sp[i]) && AfterCall(sp[i])) chain[n++] = sp[i];
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    for (DWORD s = 0; s < 4; s++) {
        if (!(bits & (1u << s))) continue;
        InterlockedIncrement(&g_total);
        DWORD val = 0;
        __try { val = *(const DWORD*)g_slot[s].addr; } __except (EXCEPTION_EXECUTE_HANDLER) {}
        LONG have = g_nHits;
        bool found = false;
        for (LONG i = 0; i < have && i < kMaxHits; i++) {
            Hit& h = g_hits[i];
            if (h.ready && h.slot == s && h.eip == c->Eip && h.chain[0] == chain[0]) { InterlockedIncrement(&h.count); h.value = val; found = true; break; }
        }
        if (found) continue;
        LONG i = InterlockedIncrement(&g_nHits) - 1;
        if (i >= kMaxHits) { InterlockedIncrement(&g_dropped); continue; }
        Hit& h = g_hits[i];
        h.slot = s; h.eip = c->Eip; h.tid = GetCurrentThreadId(); h.value = val; h.count = 1;
        memcpy(h.chain, chain, sizeof chain);
        InterlockedExchange(&h.ready, 1);
    }
    c->Dr6 = 0;
    return EXCEPTION_CONTINUE_EXECUTION;
}

DWORD Dr7() {
    DWORD d = 0;
    for (int s = 0; s < 4; s++) {
        if (!g_slot[s].addr || !g_active) continue;
        DWORD lenBits = g_slot[s].len == 1 ? 0 : g_slot[s].len == 2 ? 1 : 3;
        d |= 1u << (s * 2);
        d |= (DWORD)g_slot[s].rw << (16 + s * 4);
        d |= lenBits << (18 + s * 4);
    }
    return d;
}

void ApplyAll() {
    // Starthang 2026-12-24: the hook / suspend lock (hooks.cpp) for up to 1 s, never an open wait
    if (!LpcSuspendTryFor(1000)) { Log("memwatch: debug registers not applied: the hook / suspend lock stayed busy"); return; }
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (snap == INVALID_HANDLE_VALUE) { LpcSuspendDone(); return; }
    DWORD pid = GetCurrentProcessId(), me = GetCurrentThreadId();
    DWORD dr7 = Dr7();
    THREADENTRY32 te = {sizeof te};
    for (BOOL ok = Thread32First(snap, &te); ok; ok = Thread32Next(snap, &te)) {
        if (te.th32OwnerProcessID != pid || te.th32ThreadID == me) continue;
        HANDLE h = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_SET_CONTEXT, FALSE, te.th32ThreadID);
        if (!h) continue;
        if (SuspendThread(h) != (DWORD)-1) {
            CONTEXT c = {};
            c.ContextFlags = CONTEXT_DEBUG_REGISTERS;
            if (GetThreadContext(h, &c)) {
                c.Dr0 = g_active ? g_slot[0].addr : 0; c.Dr1 = g_active ? g_slot[1].addr : 0;
                c.Dr2 = g_active ? g_slot[2].addr : 0; c.Dr3 = g_active ? g_slot[3].addr : 0;
                c.Dr7 = dr7; c.Dr6 = 0;
                SetThreadContext(h, &c);
            }
            ResumeThread(h);
        }
        CloseHandle(h);
    }
    CloseHandle(snap);
    LpcSuspendDone();
}

std::string Sym(DWORD a) {
    char b[160];
    if (a >= g_dllLo && a < g_dllHi) { snprintf(b, sizeof b, "%08X dll+0x%X", (unsigned)a, (unsigned)(a - g_dllLo)); return b; }
    DWORD off = 0;
    const char* s = SymbolNear(a, &off);
    snprintf(b, sizeof b, "%08X %s+0x%X", (unsigned)a, s ? s : "?", (unsigned)off);
    return b;
}
std::string HitText(const Hit& h) {
    std::string t = "slot " + std::to_string(h.slot) + " tid " + std::to_string(h.tid) + " eip " + Sym(h.eip) + " <-";
    for (DWORD r : h.chain) if (r) t += " " + Sym(r);
    char b[48];
    snprintf(b, sizeof b, " (value now %08X, x%ld)", (unsigned)h.value, h.count);
    return t + b;
}

DWORD WINAPI Helper(void*) {
    LONG gen = -1;
    double next = 0;
    while (true) {
        double now = Now();
        if (g_active && g_until && now > g_until) { g_active = false; InterlockedIncrement(&g_gen); Log("memwatch: time up, off"); }
        if (gen != g_gen || now >= next) { gen = g_gen; ApplyAll(); next = now + 0.5; }
        LONG n = g_nHits;
        for (; g_logged < n && g_logged < kMaxHits; g_logged++) {
            if (!g_hits[g_logged].ready) break;
            Log("memwatch: %#x hit: %s", (unsigned)g_slot[g_hits[g_logged].slot].addr, HitText(g_hits[g_logged]).c_str());
        }
        Sleep(50);
    }
    return 0;
}

void Init() {
    if (g_veh) return;
    HMODULE m = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)&Init, &m);
    if (m) {
        auto* dos = (IMAGE_DOS_HEADER*)m;
        auto* nt = (IMAGE_NT_HEADERS*)((BYTE*)m + dos->e_lfanew);
        g_dllLo = (DWORD)(uintptr_t)m; g_dllHi = g_dllLo + nt->OptionalHeader.SizeOfImage;
    }
    g_veh = AddVectoredExceptionHandler(1, Handler);
    g_thread = CreateThread(nullptr, 0, Helper, nullptr, 0, &g_helperTid);
}

Json J(bool ok) { Json j = Json::Object(); j["ok"] = ok; return j; }

}  // namespace

Json MemWatchCommand(const std::vector<std::string>& args) {
    auto arg = [&](size_t i) { return i < args.size() ? args[i] : std::string(); };
    std::string a0 = Lower(arg(0));
    if (a0 == "off") {
        g_active = false;
        for (auto& s : g_slot) s.addr = 0;
        InterlockedIncrement(&g_gen);
        Log("memwatch: off (%ld hits, %ld distinct)", g_total, g_nHits);
        return J(true);
    }
    if (!a0.empty()) {
        DWORD addr = strtoul(a0.c_str(), nullptr, 0);
        int len = arg(1).empty() ? 4 : atoi(arg(1).c_str());
        int rw = Lower(arg(2)) == "rw" ? 3 : 1;
        double secs = arg(3).empty() ? 60.0 : atof(arg(3).c_str());
        if (!addr || (len != 1 && len != 2 && len != 4) || (addr & (len - 1))) {
            Json j = J(false); j["error"] = "memwatch <addr> [1|2|4] [w|rw] [seconds]: addr aligned to len"; return j;
        }
        Init();
        int s = -1;
        for (int i = 0; i < 4; i++) if (g_slot[i].addr == addr || (s < 0 && !g_slot[i].addr)) { s = i; if (g_slot[i].addr == addr) break; }
        if (s < 0) { Json j = J(false); j["error"] = "4 slots in use (memwatch off)"; return j; }
        if (!g_active) { g_nHits = 0; g_total = 0; g_dropped = 0; g_logged = 0; for (auto& h : g_hits) h.ready = 0; }
        g_slot[s].len = len; g_slot[s].rw = rw; g_slot[s].addr = addr;
        g_until = Now() + secs;
        g_active = true;
        InterlockedIncrement(&g_gen);
        Log("memwatch: slot %d on %#x (%d bytes, %s) for %.0f s", s, (unsigned)addr, len, rw == 3 ? "read/write" : "write", secs);
        Json j = J(true); j["slot"] = (double)s; return j;
    }
    Json j = J(true);
    j["active"] = (bool)g_active;
    j["total"] = (double)g_total;
    j["dropped"] = (double)g_dropped;
    Json sl = Json::Array();
    for (int i = 0; i < 4; i++) {
        if (!g_slot[i].addr) continue;
        char b[64]; snprintf(b, sizeof b, "%d: %#x len %d %s", i, (unsigned)g_slot[i].addr, g_slot[i].len, g_slot[i].rw == 3 ? "rw" : "w");
        sl.push(Json(std::string(b)));
    }
    j["slots"] = sl;
    Json hl = Json::Array();
    LONG n = g_nHits;
    for (LONG i = 0; i < n && i < kMaxHits; i++) if (g_hits[i].ready) hl.push(Json(HitText(g_hits[i])));
    j["hits"] = hl;
    return j;
}

}  // namespace door
