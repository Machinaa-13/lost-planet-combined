// xlive.log: one line per call (throttled), plus a per-ordinal call count summary every 60 s and at exit.
#include "common.h"
#include <cstdio>
#include <cstdarg>
#include <map>

static HANDLE g_log = INVALID_HANDLE_VALUE;
static CRITICAL_SECTION g_lock;
static bool g_lockInit;

struct OrdInfo { int ord; const char* name; int bytes; int wrapped; };
static const OrdInfo kOrds[] = {
#define ORD(o, n, b, w) {o, n, b, w},
#include "ordinals.inc"
#undef ORD
};

const char* OrdName(int ord) {
    for (auto& o : kOrds)
        if (o.ord == ord) return o.name;
    return "?";
}

struct Stat { uint32_t calls = 0, logged = 0, last = 0xFFFFFFFF, changes = 0; DWORD changeTick = 0; };
static Stat g_stat[5400];
static DWORD g_lastSummary;

void LogOpen(const std::wstring& path) {
    if (!g_lockInit) { InitializeCriticalSection(&g_lock); g_lockInit = true; }
    // FILE_SHARE_WRITE too, so a second instance that ends up with the same file name still starts
    g_log = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, CREATE_ALWAYS,
                        FILE_ATTRIBUTE_NORMAL, nullptr);
    g_lastSummary = GetTickCount();
}

static void Write(const char* s, int n) {
    if (g_log == INVALID_HANDLE_VALUE) return;
    DWORD w;
    WriteFile(g_log, s, n, &w, nullptr);
}

static void VLog(const char* prefix, const char* fmt, va_list a) {
    char buf[2048];
    SYSTEMTIME t;
    GetLocalTime(&t);
    int n = _snprintf_s(buf, _TRUNCATE, "[%02d:%02d:%02d.%03d] T%05lu %s", t.wHour, t.wMinute, t.wSecond,
                        t.wMilliseconds, GetCurrentThreadId(), prefix);
    int m = _vsnprintf_s(buf + n, sizeof(buf) - n - 3, _TRUNCATE, fmt, a);
    n += m < 0 ? (int)strlen(buf + n) : m;
    buf[n++] = '\r';
    buf[n++] = '\n';
    if (!g_lockInit) return;
    EnterCriticalSection(&g_lock);
    Write(buf, n);
    LeaveCriticalSection(&g_lock);
}

void Logf(const char* fmt, ...) {
    va_list a;
    va_start(a, fmt);
    VLog("", fmt, a);
    va_end(a);
}

// Log the first 40 calls of each ordinal, then: whenever the result changes (at most 10 changes per 10 s),
// and every 2^n-th call. Log=2 logs everything.
bool LogWant(int ord, uint32_t result) {
    if (ord <= 0 || ord >= 5400) return true;
    if (!g_lockInit) return false;
    EnterCriticalSection(&g_lock);
    Stat& s = g_stat[ord];
    s.calls++;
    bool want = g_cfg.log >= 2 || s.calls <= 40 || (s.calls & (s.calls - 1)) == 0;
    if (!want && result != s.last) {
        DWORD now = GetTickCount();
        if (now - s.changeTick > 10000) { s.changeTick = now; s.changes = 0; }
        if (s.changes++ < 10) want = true;
    }
    s.last = result;
    if (want) s.logged++;
    DWORD now = GetTickCount();
    bool summary = now - g_lastSummary > 60000;
    LeaveCriticalSection(&g_lock);
    if (summary) LogSummary("periodic");
    return want;
}

void LogCall(int ord, uint32_t result, const char* fmt, ...) {
    char pre[96];
    _snprintf_s(pre, _TRUNCATE, "#%-4d %s(", ord, OrdName(ord));
    char args[1500];
    va_list a;
    va_start(a, fmt);
    _vsnprintf_s(args, _TRUNCATE, fmt, a);
    va_end(a);
    uint32_t n = g_stat[ord].calls;
    if (n > 40)
        Logf("%s%s) -> 0x%X (%d)  [call %u]", pre, args, result, (int)result, n);
    else
        Logf("%s%s) -> 0x%X (%d)", pre, args, result, (int)result);
}

void LogSummary(const char* why) {
    if (!g_lockInit) return;
    std::string s;
    EnterCriticalSection(&g_lock);
    g_lastSummary = GetTickCount();
    for (auto& o : kOrds) {
        const Stat& st = g_stat[o.ord];
        if (!st.calls) continue;
        char line[128];
        _snprintf_s(line, _TRUNCATE, "  #%-4d %-34s %10u calls, last result 0x%X\r\n", o.ord, o.name, st.calls, st.last);
        s += line;
    }
    LeaveCriticalSection(&g_lock);
    Logf("call summary (%s):\r\n%s", why, s.c_str());
}

std::string HexBytes(const void* p, int n) {
    std::string s;
    char b[4];
    if (!p) return "null";
    for (int i = 0; i < n; i++) { _snprintf_s(b, _TRUNCATE, "%02x", ((const BYTE*)p)[i]); s += b; }
    return s;
}

std::string AddrStr(const sockaddr* a, int len) {
    if (!a) return "null";
    if (len < (int)sizeof(sockaddr_in) || a->sa_family != AF_INET) return "fam" + std::to_string(a->sa_family);
    auto in = (const sockaddr_in*)a;
    char b[64];
    const BYTE* ip = (const BYTE*)&in->sin_addr;
    _snprintf_s(b, _TRUNCATE, "%u.%u.%u.%u:%u", ip[0], ip[1], ip[2], ip[3], ntohs(in->sin_port));
    return b;
}

std::string XnStr(const XNADDR* x) {
    if (!x) return "null";
    char b[160];
    const BYTE* i = (const BYTE*)&x->ina;
    const BYTE* o = (const BYTE*)&x->inaOnline;
    _snprintf_s(b, _TRUNCATE, "{ina %u.%u.%u.%u online %u.%u.%u.%u:%u enet %s id %s}", i[0], i[1], i[2], i[3], o[0],
                o[1], o[2], o[3], ntohs(x->wPortOnline), HexBytes(x->abEnet, 6).c_str(),
                HexBytes(x->abOnline, 12).c_str());
    return b;
}

std::string KidStr(const XNKID* k) { return k ? HexBytes(k->ab, 8) : "null"; }
