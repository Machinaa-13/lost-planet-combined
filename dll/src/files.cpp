// Diagnostics: log every file the game tries to open but can't find (missing game data shows up here,
// e.g. aArea_1_01_v.arc, which was missing from the install). Only the exe's own CreateFile calls are hooked.
#include "lpc.h"
#include "shell/fileuse.h"  // Hearth (job 08 B): file-use log for the shell
#include <set>
#include <string>

using CreateFileA_t = HANDLE(WINAPI*)(LPCSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE);
using CreateFileW_t = HANDLE(WINAPI*)(LPCWSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE);
static CreateFileA_t oCreateFileA;
static CreateFileW_t oCreateFileW;
static CRITICAL_SECTION g_lock;
static std::set<std::string> g_seen;

static void Missing(const std::string& path, DWORD err) {
    EnterCriticalSection(&g_lock);
    bool first = g_seen.size() < 500 && g_seen.insert(path).second;
    LeaveCriticalSection(&g_lock);
    if (first) Log("file not found (error %lu): %s", err, path.c_str());
}

// Hearth (job 08 B): opened for writing / creating (config, saves) vs reading
static bool IsWrite(DWORD access, DWORD disp) {
    return (access & (GENERIC_WRITE | GENERIC_ALL | FILE_WRITE_DATA | FILE_APPEND_DATA)) != 0 || disp == CREATE_ALWAYS || disp == CREATE_NEW;
}

static HANDLE WINAPI hkCreateFileA(LPCSTR name, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES sa, DWORD disp,
                                   DWORD flags, HANDLE tmpl) {
    HANDLE h = oCreateFileA(name, access, share, sa, disp, flags, tmpl);
    if (FileUseOn() && name) {  // Hearth (job 08 B): file-use log
        DWORD e = GetLastError();
        FileUseOpen(name, IsWrite(access, disp), h != INVALID_HANDLE_VALUE);
        SetLastError(e);
    }
    if (h == INVALID_HANDLE_VALUE) {
        DWORD e = GetLastError();
        if ((e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND) && disp == OPEN_EXISTING && name) Missing(name, e);
        SetLastError(e);
    }
    return h;
}

static HANDLE WINAPI hkCreateFileW(LPCWSTR name, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES sa, DWORD disp,
                                   DWORD flags, HANDLE tmpl) {
    HANDLE h = oCreateFileW(name, access, share, sa, disp, flags, tmpl);
    if (FileUseOn() && name) {  // Hearth (job 08 B): file-use log
        DWORD e = GetLastError();
        char buf[MAX_PATH * 3];
        WideCharToMultiByte(CP_UTF8, 0, name, -1, buf, sizeof(buf), nullptr, nullptr);
        FileUseOpen(buf, IsWrite(access, disp), h != INVALID_HANDLE_VALUE);
        SetLastError(e);
    }
    if (h == INVALID_HANDLE_VALUE) {
        DWORD e = GetLastError();
        if ((e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND) && disp == OPEN_EXISTING && name) {
            char buf[MAX_PATH * 3];
            WideCharToMultiByte(CP_UTF8, 0, name, -1, buf, sizeof(buf), nullptr, nullptr);
            Missing(buf, e);
        }
        SetLastError(e);
    }
    return h;
}

void FilesInstall() {
    InitializeCriticalSection(&g_lock);
    FileUseInstall();  // Hearth (job 08 B): [Dev] FileUseLog, before the hooks below go live
    HMODULE exe = GetModuleHandleW(nullptr);
    HookIat(exe, "KERNEL32.dll", "CreateFileA", (void*)hkCreateFileA, (void**)&oCreateFileA);
    HookIat(exe, "KERNEL32.dll", "CreateFileW", (void*)hkCreateFileW, (void**)&oCreateFileW);
}
