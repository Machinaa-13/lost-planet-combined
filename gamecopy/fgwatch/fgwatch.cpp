// fgwatch (Guard2 2026-11-24): a passive foreground / window-event logger. It never activates, moves, shows or sends
// input to any window: it only listens (SetWinEventHook, out of context) and reads state.
//   fgwatch.exe <log file> [seconds (0 = until STOP)] [stop file]
// One line per event: time, event, hwnd, class, title, pid, exe, and the Alt / Tab / mouse-button state at that moment
// (GetAsyncKeyState: read only). Events: EVENT_SYSTEM_FOREGROUND (who is in front), EVENT_SYSTEM_SWITCHSTART/END
// (Alt+Tab UI), MINIMIZESTART/END, and SHOW / HIDE / DESTROY of the window that is in front or of an LP2 / LP1 window.
// Built as a windows-subsystem program: no console window ever appears.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <psapi.h>
#include <shellapi.h>
#include <cstdio>
#include <share.h>
#include <cwchar>
#include <string>

static FILE* g_log;
static HWND g_fg;
static wchar_t g_stop[MAX_PATH];

static void ExeOf(DWORD pid, wchar_t* out, int n) {
    out[0] = 0;
    HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!p) return;
    wchar_t path[MAX_PATH];
    DWORD len = MAX_PATH;
    if (QueryFullProcessImageNameW(p, 0, path, &len)) {
        const wchar_t* b = wcsrchr(path, L'\\');
        wcsncpy_s(out, n, b ? b + 1 : path, _TRUNCATE);
    }
    CloseHandle(p);
}
static bool GameExe(const wchar_t* e) { return !_wcsicmp(e, L"LP2DX11.exe") || !_wcsnicmp(e, L"LostPlanet", 10); }

static void Line(const char* ev, HWND h, const char* extra = "") {
    if (!g_log) return;
    SYSTEMTIME t;
    GetLocalTime(&t);
    wchar_t cls[96] = L"", title[128] = L"", exe[64] = L"";
    DWORD pid = 0;
    if (h) {
        GetClassNameW(h, cls, 96);
        GetWindowTextW(h, title, 128);
        GetWindowThreadProcessId(h, &pid);
        ExeOf(pid, exe, 64);
    }
    char c8[200], t8[300], e8[100];
    WideCharToMultiByte(CP_UTF8, 0, cls, -1, c8, sizeof(c8), nullptr, nullptr);
    WideCharToMultiByte(CP_UTF8, 0, title, -1, t8, sizeof(t8), nullptr, nullptr);
    WideCharToMultiByte(CP_UTF8, 0, exe, -1, e8, sizeof(e8), nullptr, nullptr);
    bool alt = GetAsyncKeyState(VK_MENU) & 0x8000, tab = GetAsyncKeyState(VK_TAB) & 0x8000,
         win = (GetAsyncKeyState(VK_LWIN) | GetAsyncKeyState(VK_RWIN)) & 0x8000,
         btn = (GetAsyncKeyState(VK_LBUTTON) | GetAsyncKeyState(VK_RBUTTON)) & 0x8000;
    LONG ex = h ? GetWindowLongW(h, GWL_EXSTYLE) : 0;
    fprintf(g_log, "[%02d:%02d:%02d.%03d] %-10s %p pid %-6lu %-18s cls '%s' title '%s' ex %08lX keys%s%s%s%s %s\n", t.wHour, t.wMinute,
            t.wSecond, t.wMilliseconds, ev, h, pid, e8, c8, t8, (unsigned long)ex, alt ? " Alt" : "", tab ? " Tab" : "",
            win ? " Win" : "", btn ? " Btn" : "", extra);
    fflush(g_log);
}

static void CALLBACK OnEvent(HWINEVENTHOOK, DWORD ev, HWND h, LONG obj, LONG child, DWORD, DWORD) {
    if (ev == EVENT_SYSTEM_FOREGROUND) {
        char prev[64];
        sprintf_s(prev, "(prev %p)", g_fg);
        Line("FOREGROUND", h, prev);
        g_fg = h;
        return;
    }
    if (ev == EVENT_SYSTEM_SWITCHSTART) { Line("ALTTAB-ON", h); return; }
    if (ev == EVENT_SYSTEM_SWITCHEND) { Line("ALTTAB-OFF", h); return; }
    if (obj != OBJID_WINDOW || child != CHILDID_SELF || !h) return;
    if (ev == EVENT_SYSTEM_MINIMIZESTART) { Line("MINIMIZE", h); return; }
    if (ev == EVENT_SYSTEM_MINIMIZEEND) { Line("RESTORE", h); return; }
    if (GetAncestor(h, GA_ROOT) != h && ev != EVENT_OBJECT_DESTROY) return;  // top-level windows only
    bool front = h == g_fg;
    bool game = false;
    if (ev != EVENT_OBJECT_DESTROY) {
        DWORD pid = 0;
        GetWindowThreadProcessId(h, &pid);
        wchar_t exe[64];
        ExeOf(pid, exe, 64);
        game = GameExe(exe);
        if (!game) {  // also the shell's staging window, whenever it shows
            wchar_t cls[64] = L"";
            GetClassNameW(h, cls, 64);
            game = !_wcsicmp(cls, L"ForegroundStaging");
        }
    }
    if (!front && !game) return;
    const char* n = ev == EVENT_OBJECT_SHOW ? "SHOW" : ev == EVENT_OBJECT_HIDE ? "HIDE" : ev == EVENT_OBJECT_DESTROY ? "DESTROY" : "CREATE";
    Line(n, ev == EVENT_OBJECT_DESTROY ? nullptr : h, front ? "(the foreground window)" : "");
    if (ev == EVENT_OBJECT_DESTROY && front) g_fg = nullptr;
}

int WINAPI wWinMain(HINSTANCE, HINSTANCE, LPWSTR, int) {
    int argc = 0;
    wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argc < 2) return 1;
    g_log = _wfsopen(argv[1], L"ab", _SH_DENYNO);  // plain bytes (UTF-8 written by us); readable while it runs
    if (!g_log) return 2;
    int secs = argc > 2 ? _wtoi(argv[2]) : 0;
    if (argc > 3) wcsncpy_s(g_stop, argv[3], _TRUNCATE);
    g_fg = GetForegroundWindow();
    Line("START", g_fg, "(foreground at start)");
    HWINEVENTHOOK h1 = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr, OnEvent, 0, 0, WINEVENT_OUTOFCONTEXT);
    HWINEVENTHOOK h2 = SetWinEventHook(EVENT_SYSTEM_SWITCHSTART, EVENT_SYSTEM_MINIMIZEEND, nullptr, OnEvent, 0, 0, WINEVENT_OUTOFCONTEXT);
    HWINEVENTHOOK h3 = SetWinEventHook(EVENT_OBJECT_CREATE, EVENT_OBJECT_HIDE, nullptr, OnEvent, 0, 0, WINEVENT_OUTOFCONTEXT);
    ULONGLONG end = secs > 0 ? GetTickCount64() + (ULONGLONG)secs * 1000 : 0;
    SetTimer(nullptr, 1, 250, nullptr);
    MSG m;
    while (GetMessageW(&m, nullptr, 0, 0) > 0) {
        if (m.message == WM_TIMER) {
            if (end && GetTickCount64() >= end) break;
            if (g_stop[0] && GetFileAttributesW(g_stop) != INVALID_FILE_ATTRIBUTES) break;
            continue;
        }
        DispatchMessageW(&m);
    }
    Line("END", GetForegroundWindow());
    UnhookWinEvent(h1);
    UnhookWinEvent(h2);
    UnhookWinEvent(h3);
    fclose(g_log);
    return 0;
}
