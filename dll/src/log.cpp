// LPC.log in the game folder. Truncated at each start. Every line goes straight to the OS with WriteFile (no buffering in
// our process), so it is in the file even when the game crashes or is killed.
// Smooth 2026-11-06: no FlushFileBuffers per line any more. It forced a disk-wide cache flush on the game thread for
// every line: 2-10 ms on D: (a SATA QLC SSD), 100-270 ms while other copies / builds write to the same disk, which
// was Chris's stutter (notes\engine\performance.md). Only a Windows crash or power loss can lose the last seconds now.
// [Dev] LogFlush=1 brings the old per-line flush back (for chasing a blue screen).
#include "lpc.h"
#include "door/door.h"
#include "dev/frametimes.h"  // Smooth 2026-11-06: time spent writing the log, per frame
#include <cstdio>
#include <cstdarg>

static HANDLE g_log = INVALID_HANDLE_VALUE;
static CRITICAL_SECTION g_logLock;
static int g_flush = 0;  // Smooth 2026-11-06: [Dev] LogFlush (1 = FlushFileBuffers after every line; default 0 = never)

void LogOpen(const std::wstring& dir) {
    InitializeCriticalSection(&g_logLock);
    g_log = CreateFileW((dir + L"\\LPC.log").c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS,
                        FILE_ATTRIBUTE_NORMAL, nullptr);
    g_flush = GetPrivateProfileIntW(L"Dev", L"LogFlush", 0, (dir + L"\\LPC.ini").c_str());  // Smooth 2026-11-06
}

void Log(const char* fmt, ...) {
    if (g_log == INVALID_HANDLE_VALUE) return;
    char buf[2048];
    SYSTEMTIME t;
    GetLocalTime(&t);
    int n = _snprintf_s(buf, _TRUNCATE, "[%02d:%02d:%02d.%03d] ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
    va_list a;
    va_start(a, fmt);
    int m = _vsnprintf_s(buf + n, sizeof(buf) - n - 2, _TRUNCATE, fmt, a);
    va_end(a);
    n += m < 0 ? (int)strlen(buf + n) : m;
    buf[n++] = '\r';
    buf[n++] = '\n';
    double t0 = FtNowMs();  // Smooth 2026-11-06 (includes waiting for another thread's write)
    EnterCriticalSection(&g_logLock);
    DWORD w;
    WriteFile(g_log, buf, n, &w, nullptr);
    if (g_flush) FlushFileBuffers(g_log);  // Smooth 2026-11-06: was unconditional
    LeaveCriticalSection(&g_logLock);
    FrameTimesAdd(FT_LOG, FtNowMs() - t0);  // Smooth 2026-11-06
    buf[n - 2] = 0;
    DoorNoteLog(buf);  // dev door: ERROR / MISMATCH lines feed the rollback watch
}
