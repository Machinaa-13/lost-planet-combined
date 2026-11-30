// DebugKit net log (2026-11-29): LP2's own network library messages into LPC.log. See debugkit.h.
// Adapted from FlawedOberron/xlive-steamworks-lp2 src/mods/gamelog.cpp, MIT (the idea, the three slots, the repeat /
// rate rules and the caller scan on close-leave); our xlive.dll has the same patch into xlive.log (LPCNet.ini
// GameNetLog=1, work\xlive\src\main.cpp).
//
// sNetworkLibraryXbox (singleton 0x018DE398, vtable 0x016D6460) has three print methods its ~2,600 call sites use;
// in the retail exe all three are the stub 0x004A5540 (`xor eax, eax; ret`). cdecl varargs (the caller pushes this
// and pops, e.g. NetworkConnectionStable close-leave 0x00452B50: push edx / fmt / 3 / this; call [vt+0x20];
// add esp, 0x10):
//   +0x20 (this, int level, const char* fmt, ...)   stats / state ("NetworkConnectionStable[%d] close-leave")
//   +0x24 (this, const char* fmt, ...)              errors ("CRC error")
//   +0x28 (this, const char* fmt, ...)              warnings ("recv buf over", "Upstream disconnected")
// [Dev] NetLog=1 (default 0; door `netlog on|off` live) points the three vtable slots here: `game net <kind>: text`
// lines in LPC.log, repeats folded, at most 20 lines a second, the format string accepted only from the exe's
// read-only data. On a lost connection (close-leave, disconnect, connection lost, timeout) the caller chain is logged
// once a second at most (`game net: connection lost ... callers: ...`) and the door gets an event net_lost.
// Off: the slots point back at what they held. If our xlive.dll's GameNetLog (LPCNet.ini GameNetLog=1, on in the test
// copies) already took them, each line is passed on to it too ("%s", text), so xlive.log keeps its copy.
#include "lpc.h"
#include "dev/debugkit.h"
#include <intrin.h>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <deque>
#include <mutex>
#include <string>

std::string DkNameOf(DWORD a, bool withOffset, DWORD* func);  // debugkit.cpp
bool DkInOurCode(DWORD v);
bool DkAfterCall(DWORD r);
namespace door { void ProbeEvent(const char* kind, const Json& data); }

namespace {

const DWORD kSingleton = 0x018DE398, kVtable = 0x016D6460, kStub = 0x004A5540;
const int kSlotLevel = 8, kSlotError = 9, kSlotWarn = 10;   // +0x20 / +0x24 / +0x28
const int kPerSecond = 20;

bool g_on;
volatile LONG g_testPending, g_testsDone;   // door netlog test (run on the game thread)
DWORD g_rdLo, g_rdHi;         // the exe's read-only data (format strings live there)
std::mutex g_m;
char g_last[512];
unsigned g_repeats;
LONG g_second, g_count, g_dropped;
unsigned long long g_lines, g_lost;
std::deque<std::string> g_tail;

bool FormatOk(const char* f) { DWORD a = (DWORD)(uintptr_t)f; return a >= g_rdLo && a < g_rdHi; }

bool LostText(const char* t) {
    return strstr(t, "close-leave") && !strstr(t, "send control") ? true
         : strstr(t, "isconnect") || strstr(t, "Connection Lost") || strstr(t, "connection lost") || strstr(t, "imeout") ||
           strstr(t, "imed out");
}

__declspec(noinline) void LogCallers(const char* text) {
    static volatile LONG last;
    LONG now = (LONG)(GetTickCount() / 1000);
    if (InterlockedExchange(&last, now) == now) return;
    DWORD* sp = (DWORD*)_AddressOfReturnAddress();
    DWORD stack[1024];
    SIZE_T got = 0;
    if (!ReadProcessMemory(GetCurrentProcess(), sp, stack, sizeof(stack), &got))
        ReadProcessMemory(GetCurrentProcess(), sp, stack, 1024, &got);
    std::string r;
    int n = 0;
    for (SIZE_T i = 0; i < got / 4 && n < 12; i++) {
        DWORD v = stack[i];
        if (v < 0x00401000 || v >= 0x01300000 || !DkAfterCall(v)) continue;   // LP2's code only
        r += n ? " <- " : "";
        r += DkNameOf(v, true, nullptr);
        n++;
    }
    g_lost++;
    Log("game net: connection lost / closed (\"%s\"), callers: %s", text, r.empty() ? "(none found)" : r.c_str());
    door::Json e = door::Json::Object();
    e["text"] = text;
    e["callers"] = r;
    door::ProbeEvent("net_lost", e);
}

void Format(char* text, size_t n, const char* fmt, va_list a) {   // no C++ objects here (__try)
    if (!FormatOk(fmt)) { _snprintf_s(text, n, _TRUNCATE, "(format not from the exe's data: %p)", fmt); return; }
    __try { _vsnprintf_s(text, n, _TRUNCATE, fmt, a); }
    __except (EXCEPTION_EXECUTE_HANDLER) { _snprintf_s(text, n, _TRUNCATE, "(bad arguments) %.200s", fmt); }
}

DWORD g_prev[3];   // what the slots held before us (0 = the stub; else e.g. our xlive.dll GameNetLog -> xlive.log): still called

void Emit(const char* kind, int level, char* text, size_t cap, const char* fmt, va_list a) {
    text[0] = 0;
    if (!fmt) return;
    Format(text, cap, fmt, a);
    size_t n = strlen(text);
    while (n && (text[n - 1] == '\n' || text[n - 1] == '\r')) text[--n] = 0;
    unsigned rep = 0;
    LONG dropped = 0;
    {
        std::lock_guard<std::mutex> l(g_m);
        if (!strcmp(text, g_last)) { g_repeats++; return; }
        rep = g_repeats;
        g_repeats = 0;
        strcpy_s(g_last, text);
        LONG now = (LONG)(GetTickCount() / 1000);
        if (now != g_second) { dropped = g_dropped; g_second = now; g_count = 0; g_dropped = 0; }
        if (g_count >= kPerSecond) { g_dropped++; rep = 0; goto out; }
        g_count++;
        g_lines++;
        char t[600];
        if (level >= 0) _snprintf_s(t, _TRUNCATE, "%s %d: %s", kind, level, text);
        else _snprintf_s(t, _TRUNCATE, "%s: %s", kind, text);
        g_tail.push_back(t);
        while (g_tail.size() > 200) g_tail.pop_front();
    }
    if (dropped) Log("game net: (%ld lines over %d a second not logged)", dropped, kPerSecond);
    if (rep) Log("game net: (previous line repeated %u more times)", rep);
    if (level >= 0) Log("game net %s %d: %s", kind, level, text);
    else Log("game net %s: %s", kind, text);
    if (LostText(text)) LogCallers(text);
    return;
out:
    if (dropped) Log("game net: (%ld lines over %d a second not logged)", dropped, kPerSecond);
}

using PL_t = int(__cdecl*)(void*, int, const char*, ...);
using PE_t = int(__cdecl*)(void*, const char*, ...);
int __cdecl PrintLevel(void* self, int level, const char* fmt, ...) {
    char text[512];
    va_list a;
    va_start(a, fmt);
    Emit("info", level, text, sizeof(text), fmt, a);
    va_end(a);
    if (g_prev[0] && fmt) ((PL_t)(uintptr_t)g_prev[0])(self, level, "%s", text);
    return 0;
}
int __cdecl PrintError(void* self, const char* fmt, ...) {
    char text[512];
    va_list a;
    va_start(a, fmt);
    Emit("error", -1, text, sizeof(text), fmt, a);
    va_end(a);
    if (g_prev[1] && fmt) ((PE_t)(uintptr_t)g_prev[1])(self, "%s", text);
    return 0;
}
int __cdecl PrintWarn(void* self, const char* fmt, ...) {
    char text[512];
    va_list a;
    va_start(a, fmt);
    Emit("warning", -1, text, sizeof(text), fmt, a);
    va_end(a);
    if (g_prev[2] && fmt) ((PE_t)(uintptr_t)g_prev[2])(self, "%s", text);
    return 0;
}

std::string Owner(DWORD v) {
    if (v == kStub) return "stub";
    if (v == (DWORD)(uintptr_t)&PrintLevel || v == (DWORD)(uintptr_t)&PrintError || v == (DWORD)(uintptr_t)&PrintWarn) return "LPC.log";
    return DkNameOf(v, true, nullptr);   // e.g. xlive.dll+0x... (our xlive.dll's GameNetLog)
}

bool Patch(bool on, std::string* why) {
    DWORD* vt = (DWORD*)(uintptr_t)kVtable;
    DWORD want[3] = {(DWORD)(uintptr_t)&PrintLevel, (DWORD)(uintptr_t)&PrintError, (DWORD)(uintptr_t)&PrintWarn};
    DWORD cur[3] = {vt[kSlotLevel], vt[kSlotError], vt[kSlotWarn]};
    if (on)  // remember what was there (the stub, or another logger: chained)
        for (int i = 0; i < 3; i++) if (cur[i] != want[i]) g_prev[i] = cur[i] == kStub ? 0 : cur[i];
    DWORD old;
    if (!VirtualProtect(&vt[kSlotLevel], 12, PAGE_READWRITE, &old)) { *why = "VirtualProtect failed"; return false; }
    for (int i = 0; i < 3; i++)
        InterlockedExchange((volatile LONG*)&vt[kSlotLevel + i], (LONG)(on ? want[i] : (g_prev[i] ? g_prev[i] : kStub)));
    VirtualProtect(&vt[kSlotLevel], 12, old, &old);
    g_on = on;
    return true;
}

}  // namespace

void NetLogInstall() {
    BYTE* b = (BYTE*)GetModuleHandleW(nullptr);
    auto nt = (IMAGE_NT_HEADERS32*)(b + ((IMAGE_DOS_HEADER*)b)->e_lfanew);
    auto sec = IMAGE_FIRST_SECTION(nt);
    for (int i = 0; i < nt->FileHeader.NumberOfSections; i++, sec++) {
        if (!strncmp((const char*)sec->Name, ".rdata", 6)) {
            g_rdLo = (DWORD)(uintptr_t)(b + sec->VirtualAddress);
            g_rdHi = g_rdLo + sec->Misc.VirtualSize;
        }
    }
    if (!g_rdLo) { g_rdLo = 0x01300000; g_rdHi = 0x01800000; }
    int on = GetPrivateProfileIntW(L"Dev", L"NetLog", 0, (g_gameDir + L"\\LPC.ini").c_str());
    if (!on) { Log("net log: off ([Dev] NetLog=1 or door netlog on: LP2's network library messages into LPC.log)"); return; }
    std::string why;
    if (Patch(true, &why))
        Log("net log: on: LP2's network library prints (vtable 0x%08lX +0x20/+0x24/+0x28) go to LPC.log ('game net ...')%s", kVtable,
            g_prev[0] ? ", and on to the logger that had them" : "");
    else Log("net log: not patched: %s", why.c_str());
}

void NetLogSafePoint() {
    if (!g_testPending || !InterlockedExchange(&g_testPending, 0)) return;
    DWORD lib = 0;
    SIZE_T g;
    ReadProcessMemory(GetCurrentProcess(), (void*)(uintptr_t)kSingleton, &lib, 4, &g);
    using P = int(__cdecl*)(void*, int, const char*, ...);
    P f = (P)(uintptr_t)((DWORD*)(uintptr_t)kVtable)[kSlotLevel];
    f((void*)(uintptr_t)lib, 3, (const char*)(uintptr_t)0x016DCC7C, 7);
    InterlockedIncrement(&g_testsDone);
}

door::Json NetLogCommand(const std::vector<std::string>& args) {
    std::string sub = args.empty() ? "status" : args[0];
    door::Json j = door::Json::Object();
    j["ok"] = true;
    std::string why;
    if (sub == "test") {
        // through the real vtable slot +0x20, with the exe's own "NetworkConnectionStable[%d] close-leave" (0x016DCC7C),
        // as NetworkConnectionStable 0x00452B50 calls it: one info line and the connection-lost caller scan
        // On the game thread at the next area update (dev\warp.cpp hkAreaMove -> SpikeSafePoint -> NetLogSafePoint), so
        // the caller scan finds LP2's frame code above it, as for a real close-leave
        if (!g_on) { j["ok"] = false; j["error"] = "net log is off (netlog on)"; return j; }
        LONG before = g_testsDone;
        InterlockedExchange(&g_testPending, 1);
        for (int i = 0; i < 200 && g_testsDone == before; i++) Sleep(10);
        j["ran"] = g_testsDone != before;
        j["called"] = "vtable +0x20 (lib, 3, \"NetworkConnectionStable[%d] close-leave\", 7) on the game thread";
    }
    if (sub == "on" || sub == "off") {
        if (!Patch(sub == "on", &why)) { j["ok"] = false; j["error"] = why; return j; }
        Log("net log: %s (door)", sub.c_str());
    }
    DWORD* vt = (DWORD*)(uintptr_t)kVtable;
    j["on"] = g_on;
    j["slots"] = Owner(vt[kSlotLevel]) + ", " + Owner(vt[kSlotError]) + ", " + Owner(vt[kSlotWarn]);
    j["chained"] = g_prev[0] ? Owner(g_prev[0]) : std::string("none (stub)");
    DWORD obj = 0, ovt = 0;
    SIZE_T g;
    ReadProcessMemory(GetCurrentProcess(), (void*)(uintptr_t)kSingleton, &obj, 4, &g);
    if (obj) ReadProcessMemory(GetCurrentProcess(), (void*)(uintptr_t)obj, &ovt, 4, &g);
    char h[16];
    _snprintf_s(h, _TRUNCATE, "0x%08lX", obj); j["library"] = h;
    _snprintf_s(h, _TRUNCATE, "0x%08lX", ovt); j["library_vtable"] = h;
    j["library_vtable_expected"] = ovt == kVtable;
    std::lock_guard<std::mutex> l(g_m);
    j["lines"] = g_lines;
    j["lost"] = g_lost;
    if (sub == "tail" || sub == "status") {
        int n = args.size() > 1 ? atoi(args[1].c_str()) : 20;
        door::Json a = door::Json::Array();
        size_t from = g_tail.size() > (size_t)n ? g_tail.size() - n : 0;
        for (size_t i = from; i < g_tail.size(); i++) a.push(door::Json(g_tail[i]));
        j["tail"] = a;
    }
    return j;
}
