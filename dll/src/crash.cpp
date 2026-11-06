// Crash logs: writes game\LP2\crash\<time>-<reason>.txt (exception, registers, call stack with module+offset and
// the nearest function from LPC.sym) and a minidump .dmp next to it.
// Triggers: unhandled exceptions (our filter stays installed even if the game/CRT sets its own; we chain to
// theirs), error message boxes (the "fatal error" box comes from one), and ExitProcess (logged with a stack).
#include "lpc.h"
#include "door/door.h"
bool ModuleFaultRecover(EXCEPTION_POINTERS* ep);  // module\modhost.cpp (split host) / module\nomodule.cpp (single DLL)
#include "MinHook.h"
#include <intrin.h>
#include <dbghelp.h>
#include <cstdio>
#include <string>

static LPTOP_LEVEL_EXCEPTION_FILTER g_chained;
std::string DoorCommandTail();  // Clock 2026-11-06: door\clock.cpp, the last 50 door commands

// Clock 2026-11-06: the minidump is written by its own thread (MiniDumpWriteDump on the faulting thread's stack can
// fail or hang); the handler waits at most kDumpWaitMs for it. At most kDumpsKept .dmp files stay in crash\.
static const DWORD kDumpWaitMs = 20000;
static const int kDumpsKept = 5;
struct DumpJob { HANDLE file; DWORD tid; EXCEPTION_POINTERS* ep; BOOL ok; DWORD err; };
static DWORD WINAPI DumpThread(void* p) {
    auto* d = (DumpJob*)p;
    MINIDUMP_EXCEPTION_INFORMATION mei{d->tid, d->ep, FALSE};
    d->ok = MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), d->file,
                              (MINIDUMP_TYPE)(MiniDumpWithIndirectlyReferencedMemory | MiniDumpWithDataSegs |
                                              MiniDumpWithThreadInfo | MiniDumpWithUnloadedModules),
                              d->ep ? &mei : nullptr, nullptr, nullptr);
    d->err = d->ok ? 0 : GetLastError();
    return 0;
}
static void PruneDumps(const std::wstring& dir) {  // keep the kDumpsKept newest crash\*.dmp
    struct F { std::wstring name; ULONGLONG t; };
    F list[256];
    int n = 0;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((dir + L"\\*.dmp").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (n < 256) list[n++] = {fd.cFileName, ((ULONGLONG)fd.ftLastWriteTime.dwHighDateTime << 32) | fd.ftLastWriteTime.dwLowDateTime};
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    while (n > kDumpsKept) {  // drop the oldest
        int o = 0;
        for (int i = 1; i < n; i++) if (list[i].t < list[o].t) o = i;
        DeleteFileW((dir + L"\\" + list[o].name).c_str());
        list[o] = list[--n];
    }
}
static volatile LONG g_inCrash;

using SetUEF_t = LPTOP_LEVEL_EXCEPTION_FILTER(WINAPI*)(LPTOP_LEVEL_EXCEPTION_FILTER);
static SetUEF_t oSetUnhandledExceptionFilter;
using MessageBoxA_t = int(WINAPI*)(HWND, LPCSTR, LPCSTR, UINT);
using MessageBoxW_t = int(WINAPI*)(HWND, LPCWSTR, LPCWSTR, UINT);
static MessageBoxA_t oMessageBoxA;
static MessageBoxW_t oMessageBoxW;
using ExitProcess_t = void(WINAPI*)(UINT);
static ExitProcess_t oExitProcess;

static std::string Describe(DWORD addr) {
    char buf[512];
    HMODULE mod = nullptr;
    char modName[MAX_PATH] = "?";
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           (LPCSTR)addr, &mod) && mod) {
        GetModuleFileNameA(mod, modName, MAX_PATH);
        char* slash = strrchr(modName, '\\');
        if (slash) memmove(modName, slash + 1, strlen(slash));
    }
    DWORD off = 0;
    const char* sym = nullptr;
    if (mod == GetModuleHandleW(nullptr)) sym = SymbolNear(addr, &off);
    if (sym) {
        _snprintf_s(buf, _TRUNCATE, "%08lX  %s+0x%lX  %s+0x%lX", addr, modName, addr - (DWORD)mod, sym, off);
    } else {
        // exported names for system / middleware DLLs
        char sbuf[sizeof(SYMBOL_INFO) + 256] = {};
        auto si = (SYMBOL_INFO*)sbuf;
        si->SizeOfStruct = sizeof(SYMBOL_INFO);
        si->MaxNameLen = 255;
        DWORD64 d = 0;
        if (mod && SymFromAddr(GetCurrentProcess(), addr, &d, si))
            _snprintf_s(buf, _TRUNCATE, "%08lX  %s+0x%lX  %s+0x%llX", addr, modName, addr - (DWORD)mod, si->Name, d);
        else
            _snprintf_s(buf, _TRUNCATE, "%08lX  %s+0x%lX", addr, modName, mod ? addr - (DWORD)mod : addr);
    }
    return buf;
}

static void WriteReport(const char* reason, const char* detail, EXCEPTION_POINTERS* ep, CONTEXT* ctxIn,
                        void** frames = nullptr, int nframes = 0) {
    std::wstring dir = g_gameDir + L"\\crash";
    CreateDirectoryW(dir.c_str(), nullptr);
    SYSTEMTIME t;
    GetLocalTime(&t);
    wchar_t stem[128];
    swprintf_s(stem, L"%04d%02d%02d-%02d%02d%02d-%hs", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, reason);
    std::wstring base = dir + L"\\" + stem;

    HANDLE proc = GetCurrentProcess();
    static bool symInit = false;
    if (!symInit) { SymSetOptions(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS); SymInitialize(proc, nullptr, TRUE); symInit = true; }

    std::string r;
    char line[1024];
    _snprintf_s(line, _TRUNCATE, "Lost Planet Combined %s crash report\r\nreason: %s\r\n", LPC_VERSION, reason); r += line;
    if (detail) { r += "detail: "; r += detail; r += "\r\n"; }
    CONTEXT ctx = {};
    if (ctxIn) ctx = *ctxIn; else if (ep) ctx = *ep->ContextRecord;
    if (ep) {
        auto er = ep->ExceptionRecord;
        _snprintf_s(line, _TRUNCATE, "exception: 0x%08lX at %s\r\n", er->ExceptionCode, Describe((DWORD)er->ExceptionAddress).c_str()); r += line;
        if (er->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && er->NumberParameters >= 2) {
            _snprintf_s(line, _TRUNCATE, "access violation: %s address 0x%08lX\r\n",
                        er->ExceptionInformation[0] == 0 ? "read" : er->ExceptionInformation[0] == 1 ? "write" : "execute",
                        (DWORD)er->ExceptionInformation[1]); r += line;
        }
    }
    _snprintf_s(line, _TRUNCATE, "thread: %lu\r\n", GetCurrentThreadId()); r += line;
    r += "call stack:\r\n";
    if (frames) {
        // captured with CaptureStackBackTrace (message boxes, no exception context)
        for (int i = 0; i < nframes; i++) {
            _snprintf_s(line, _TRUNCATE, "  #%02d %s\r\n", i, Describe((DWORD)frames[i]).c_str());
            r += line;
        }
    } else {
    _snprintf_s(line, _TRUNCATE, "EAX=%08lX EBX=%08lX ECX=%08lX EDX=%08lX ESI=%08lX EDI=%08lX\r\nEBP=%08lX ESP=%08lX EIP=%08lX\r\n",
                ctx.Eax, ctx.Ebx, ctx.Ecx, ctx.Edx, ctx.Esi, ctx.Edi, ctx.Ebp, ctx.Esp, ctx.Eip); r += line;
    STACKFRAME64 sf = {};
    sf.AddrPC.Offset = ctx.Eip; sf.AddrPC.Mode = AddrModeFlat;
    sf.AddrFrame.Offset = ctx.Ebp; sf.AddrFrame.Mode = AddrModeFlat;
    sf.AddrStack.Offset = ctx.Esp; sf.AddrStack.Mode = AddrModeFlat;
    CONTEXT walk = ctx;
    for (int i = 0; i < 64; i++) {
        if (!StackWalk64(IMAGE_FILE_MACHINE_I386, proc, GetCurrentThread(), &sf, &walk, nullptr,
                         SymFunctionTableAccess64, SymGetModuleBase64, nullptr) || !sf.AddrPC.Offset) break;
        _snprintf_s(line, _TRUNCATE, "  #%02d %s\r\n", i, Describe((DWORD)sf.AddrPC.Offset).c_str());
        r += line;
    }
    }
    r += DoorCrashSummary();  // dev door: the last changes and which agents made them
    r += DoorCommandTail();   // Clock 2026-11-06: and the last 50 door commands (reads too)
    HANDLE f = CreateFileW((base + L".txt").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (f != INVALID_HANDLE_VALUE) { DWORD w; WriteFile(f, r.data(), (DWORD)r.size(), &w, nullptr); CloseHandle(f); }

    HANDLE d = CreateFileW((base + L".dmp").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (d != INVALID_HANDLE_VALUE) {
        // Clock 2026-11-06: on its own thread, with a time limit (was: inline on the faulting thread)
        static DumpJob job;  // static: a writer that outlives the wait must not see a dead stack
        job = {d, GetCurrentThreadId(), ep, FALSE, 0};
        HANDLE t = CreateThread(nullptr, 256 * 1024, DumpThread, &job, 0, nullptr);
        DWORD w = WAIT_FAILED;
        if (t) { w = WaitForSingleObject(t, kDumpWaitMs); CloseHandle(t); }
        else DumpThread(&job);  // no thread (out of memory?): write it here
        if (!t || w == WAIT_OBJECT_0) {
            CloseHandle(d);
            if (!job.ok) Log("crash: minidump failed (error %lu)", job.err);
        } else {
            Log("crash: minidump still writing after %lu s; going on without it", kDumpWaitMs / 1000);  // file left open
        }
        PruneDumps(dir);
    }
    Log("crash report written: %ls.txt (%s)", stem, reason);
    // also put the summary in the log
    size_t cut = r.find("call stack:");
    Log("%s", r.substr(0, cut == std::string::npos ? 400 : cut + 600).c_str());
}

static LONG WINAPI OurFilter(EXCEPTION_POINTERS* ep) {
    // split build: a fault inside lpc_game.dll code resumes in the game's original function instead (module host)
    static volatile LONG reports;
    if (ModuleFaultRecover(ep)) {
        if (InterlockedIncrement(&reports) <= 3) WriteReport("modulefault", "recovered: the game's original function ran instead", ep, nullptr);
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    MouseClipRelease();  // never leave the desktop mouse trapped in a dead window
    if (InterlockedExchange(&g_inCrash, 1) == 0) WriteReport("exception", nullptr, ep, nullptr);
    return g_chained ? g_chained(ep) : EXCEPTION_CONTINUE_SEARCH;
}

static LPTOP_LEVEL_EXCEPTION_FILTER WINAPI hkSetUnhandledExceptionFilter(LPTOP_LEVEL_EXCEPTION_FILTER f) {
    // keep ours on top; remember theirs and call it after writing our report
    LPTOP_LEVEL_EXCEPTION_FILTER prev = g_chained;
    if (f != OurFilter) g_chained = f;
    return prev;
}

static bool LooksLikeError(const char* text, const char* cap, UINT type) {
    if ((type & 0xF0) == MB_ICONERROR) return true;
    std::string s = std::string(text ? text : "") + " " + (cap ? cap : "");
    for (auto& c : s) c = (char)tolower((unsigned char)c);
    return s.find("error") != std::string::npos || s.find("fatal") != std::string::npos;
}

static void ReportBox(const char* text, const char* cap, UINT type) {
    char detail[1024];
    _snprintf_s(detail, _TRUNCATE, "MessageBox caption '%s' text '%s' type 0x%X", cap ? cap : "", text ? text : "", type);
    Log("%s", detail);
    if (LooksLikeError(text, cap, type)) {
        void* frames[48];
        int n = CaptureStackBackTrace(1, 48, frames, nullptr);
        WriteReport("messagebox", detail, nullptr, nullptr, frames, n);
    }
}

static int WINAPI hkMessageBoxA(HWND h, LPCSTR text, LPCSTR cap, UINT type) {
    ReportBox(text, cap, type);
    return oMessageBoxA(h, text, cap, type);
}

static int WINAPI hkMessageBoxW(HWND h, LPCWSTR text, LPCWSTR cap, UINT type) {
    char t[512] = "", c[256] = "";
    if (text) WideCharToMultiByte(CP_UTF8, 0, text, -1, t, sizeof(t), nullptr, nullptr);
    if (cap) WideCharToMultiByte(CP_UTF8, 0, cap, -1, c, sizeof(c), nullptr, nullptr);
    ReportBox(t, c, type);
    return oMessageBoxW(h, text, cap, type);
}

static void WINAPI hkExitProcess(UINT code) {
    Log("ExitProcess(%u) called from %s", code, Describe((DWORD)_ReturnAddress()).c_str());
    oExitProcess(code);
}

static DWORD WINAPI TestCrashThread(void* p) {
    Sleep((DWORD)(UINT_PTR)p * 1000);
    Log("Debug TestCrash: writing to address 0 on purpose");
    *(volatile int*)nullptr = 0x4C5043;
    return 0;
}

void CrashInstall() {
    MH_STATUS s = MH_Initialize();
    if (s != MH_OK && s != MH_ERROR_ALREADY_INITIALIZED) { Log("ERROR: MinHook init failed: %s", MH_StatusToString(s)); return; }
    HMODULE k32 = GetModuleHandleW(L"kernel32.dll"), u32 = LoadLibraryW(L"user32.dll");
    HookCode((void*)GetProcAddress(k32, "SetUnhandledExceptionFilter"), (void*)hkSetUnhandledExceptionFilter,
             (void**)&oSetUnhandledExceptionFilter, "SetUnhandledExceptionFilter");
    oSetUnhandledExceptionFilter(OurFilter);
    HookCode((void*)GetProcAddress(u32, "MessageBoxA"), (void*)hkMessageBoxA, (void**)&oMessageBoxA, "MessageBoxA");
    HookCode((void*)GetProcAddress(u32, "MessageBoxW"), (void*)hkMessageBoxW, (void**)&oMessageBoxW, "MessageBoxW");
    HookCode((void*)GetProcAddress(k32, "ExitProcess"), (void*)hkExitProcess, (void**)&oExitProcess, "ExitProcess");
    int secs = GetPrivateProfileIntW(L"Debug", L"TestCrash", 0, (g_gameDir + L"\\LPC.ini").c_str());
    if (secs > 0) CloseHandle(CreateThread(nullptr, 0, TestCrashThread, (void*)(UINT_PTR)secs, 0, nullptr));
    Log("crash handler installed (reports in crash\\)");
}
