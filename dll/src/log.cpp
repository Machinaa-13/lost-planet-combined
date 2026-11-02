// LPC.log in the game folder. Truncated at each start; every line is flushed (we want it after a crash).
#include "lpc.h"
#include "door/door.h"
#include <cstdio>
#include <cstdarg>

static HANDLE g_log = INVALID_HANDLE_VALUE;
static CRITICAL_SECTION g_logLock;

void LogOpen(const std::wstring& dir) {
    InitializeCriticalSection(&g_logLock);
    g_log = CreateFileW((dir + L"\\LPC.log").c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS,
                        FILE_ATTRIBUTE_NORMAL, nullptr);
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
    EnterCriticalSection(&g_logLock);
    DWORD w;
    WriteFile(g_log, buf, n, &w, nullptr);
    FlushFileBuffers(g_log);
    LeaveCriticalSection(&g_logLock);
    buf[n - 2] = 0;
    DoorNoteLog(buf);  // dev door: ERROR / MISMATCH lines feed the rollback watch
}
