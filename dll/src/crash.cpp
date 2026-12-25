// Crash logs: writes game\LP2\crash\<time>-<reason>.txt (exception, registers, call stack with module+offset and
// the nearest function from LPC.sym) and a minidump .dmp next to it.
// Triggers: unhandled exceptions (our filter stays installed even if the game/CRT sets its own; we chain to
// theirs), error message boxes (the "fatal error" box comes from one), and ExitProcess (logged with a stack).
#include "lpc.h"
#include "door/door.h"
bool ModuleFaultRecover(EXCEPTION_POINTERS* ep);  // module\modhost.cpp (split host) / module\nomodule.cpp (single DLL)
#include "MinHook.h"
#include "hooklock.h"  // Starthang 2026-12-24
#include <intrin.h>
#include <dbghelp.h>
#include <cstdio>
#include <cstdlib>
#include <string>

static LPTOP_LEVEL_EXCEPTION_FILTER g_chained;

// Silent copies (Hush 2026-11-08, Chris: "loads of fatals huh"): in a test copy ([Dev] NoActivate=1, or [Dev]
// SilentFatal=1 explicitly; SilentFatal=0 turns it off) no dialog window ever appears. An error / fatal / assert box
// (LP2's "Fatal error." box, the CRT's "Runtime Error!") writes the crash report + minidump as before, logs its text,
// writes crash\last-fatal.txt and exits with kExitFatalBox without showing anything. Any other box is answered with its
// default button, unseen. An unhandled exception writes its report and ends the process with kExitException (no chained
// filter, no Windows Error Reporting UI: SEM_NOGPFAULTERRORBOX + WerSetFlags(WER_FAULT_REPORTING_NO_UI)).
// Chris's own copy (no NoActivate) keeps the boxes. Exit codes: 0x4C504601 / 0x4C504602 ("LPF" + 1 box / 2 exception).
static bool g_silent;
static const UINT kExitFatalBox = 0x4C504601, kExitException = 0x4C504602;
static thread_local int t_boxDepth;  // MessageBoxA -> MessageBoxExA ... : only the outermost hook acts
static void SilentExitNote(const char* kind, const char* text, UINT code);
std::string DoorCommandTail();  // Clock 2026-11-06: door\clock.cpp, the last 50 door commands
std::string DebugKitCrashTail();  // DebugKit 2026-11-29: dev\debugkit.cpp, the last first-chance faults + memory
bool DkInOurCode(DWORD v);        // DebugKit 2026-11-29
bool DkAfterCall(DWORD r);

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
    r += DebugKitCrashTail(); // DebugKit 2026-11-29: swallowed faults right before this, address space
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
    bool first = InterlockedExchange(&g_inCrash, 1) == 0;
    if (first) WriteReport("exception", nullptr, ep, nullptr);
    if (g_silent) {  // a copy: no chained filter (it may raise a box or WER's dialog); the report is written: end here
        if (!first) Sleep(60000);  // another thread is writing the report and ends the process
        char t[160];
        _snprintf_s(t, _TRUNCATE, "exception 0x%08lX at %s", ep->ExceptionRecord->ExceptionCode,
                    Describe((DWORD)ep->ExceptionRecord->ExceptionAddress).c_str());
        SilentExitNote("exception", t, kExitException);
        TerminateProcess(GetCurrentProcess(), kExitException);  // the state is broken: no DLL detach / atexit
    }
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

// Silent copies: the box's default button (MB_DEFBUTTONn of its button set), as if Enter had been pressed
static int DefaultAnswer(UINT type) {
    static const int ids[7][3] = {{IDOK, IDOK, IDOK}, {IDOK, IDCANCEL, IDCANCEL}, {IDABORT, IDRETRY, IDIGNORE},
                                  {IDYES, IDNO, IDCANCEL}, {IDYES, IDNO, IDNO}, {IDRETRY, IDCANCEL, IDCANCEL},
                                  {IDCANCEL, IDTRYAGAIN, IDCONTINUE}};
    UINT set = type & MB_TYPEMASK, def = (type & MB_DEFMASK) >> 8;
    return ids[set < 7 ? set : 0][def < 3 ? def : 0];
}

// Silent copies: what ended the process, for start_copy.ps1's guard / the scenario runner (crash\last-fatal.txt,
// one line: "<time> pid <pid> code 0x<code> <kind>: <text>"), and the same line in LPC.log
static void SilentExitNote(const char* kind, const char* text, UINT code) {
    std::string one = text ? text : "";
    for (auto& ch : one) if (ch == '\r' || ch == '\n' || ch == '\t') ch = ' ';
    while (!one.empty() && one.back() == ' ') one.pop_back();
    SYSTEMTIME t;
    GetLocalTime(&t);
    char line[1200];
    _snprintf_s(line, _TRUNCATE, "%04d-%02d-%02d %02d:%02d:%02d pid %lu code 0x%08X %s: %s\r\n", t.wYear, t.wMonth, t.wDay,
                t.wHour, t.wMinute, t.wSecond, GetCurrentProcessId(), code, kind, one.c_str());
    std::wstring dir = g_gameDir + L"\\crash";
    CreateDirectoryW(dir.c_str(), nullptr);
    HANDLE f = CreateFileW((dir + L"\\last-fatal.txt").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (f != INVALID_HANDLE_VALUE) { DWORD w; WriteFile(f, line, (DWORD)strlen(line), &w, nullptr); CloseHandle(f); }
    Log("silent copy: %s, no window shown; exiting with code 0x%08X: %s", kind, code, one.c_str());
}

// Every box entry point lands here (outermost hook only). Returns true + *answer when the box must not show.
static bool BoxHook(const char* text, const char* cap, UINT type, int* answer) {
    if (t_boxDepth > 1) return false;  // an inner MessageBox* called by the outer one: the outer hook decided
    ReportBox(text, cap, type);
    if (!g_silent) return false;
    if (LooksLikeError(text, cap, type)) {
        MouseClipRelease();
        SilentExitNote("fatal", (std::string(cap ? cap : "") + " " + (text ? text : "")).c_str(), kExitFatalBox);
        oExitProcess(kExitFatalBox);  // what LP2's fatal path does right after the box (_exit), minus the box
    }
    *answer = DefaultAnswer(type);
    Log("silent copy: message box not shown, answered %d (its default button)", *answer);
    return true;
}

struct BoxDepth { BoxDepth() { ++t_boxDepth; } ~BoxDepth() { --t_boxDepth; } };
static std::string U8(LPCWSTR w) {
    char b[1024] = "";
    if (w) WideCharToMultiByte(CP_UTF8, 0, w, -1, b, sizeof(b), nullptr, nullptr);
    return b;
}

static int WINAPI hkMessageBoxA(HWND h, LPCSTR text, LPCSTR cap, UINT type) {
    BoxDepth d;
    int a;
    if (BoxHook(text, cap, type, &a)) return a;
    return oMessageBoxA(h, text, cap, type);
}

static int WINAPI hkMessageBoxW(HWND h, LPCWSTR text, LPCWSTR cap, UINT type) {
    BoxDepth d;
    int a;
    if (BoxHook(U8(text).c_str(), U8(cap).c_str(), type, &a)) return a;
    return oMessageBoxW(h, text, cap, type);
}

// silent copies only: the other documented box entry points (they don't all go through MessageBoxA/W)
using MessageBoxExA_t = int(WINAPI*)(HWND, LPCSTR, LPCSTR, UINT, WORD);
using MessageBoxExW_t = int(WINAPI*)(HWND, LPCWSTR, LPCWSTR, UINT, WORD);
using MessageBoxIndirectA_t = int(WINAPI*)(const MSGBOXPARAMSA*);
using MessageBoxIndirectW_t = int(WINAPI*)(const MSGBOXPARAMSW*);
static MessageBoxExA_t oMessageBoxExA;
static MessageBoxExW_t oMessageBoxExW;
static MessageBoxIndirectA_t oMessageBoxIndirectA;
static MessageBoxIndirectW_t oMessageBoxIndirectW;
static int WINAPI hkMessageBoxExA(HWND h, LPCSTR text, LPCSTR cap, UINT type, WORD lang) {
    BoxDepth d;
    int a;
    if (BoxHook(text, cap, type, &a)) return a;
    return oMessageBoxExA(h, text, cap, type, lang);
}
static int WINAPI hkMessageBoxExW(HWND h, LPCWSTR text, LPCWSTR cap, UINT type, WORD lang) {
    BoxDepth d;
    int a;
    if (BoxHook(U8(text).c_str(), U8(cap).c_str(), type, &a)) return a;
    return oMessageBoxExW(h, text, cap, type, lang);
}
static int WINAPI hkMessageBoxIndirectA(const MSGBOXPARAMSA* p) {
    BoxDepth d;
    int a;
    // text / caption may be resource ids (IS_INTRESOURCE): logged as empty then
    const char* t = p && !IS_INTRESOURCE(p->lpszText) ? p->lpszText : "";
    const char* c = p && !IS_INTRESOURCE(p->lpszCaption) ? p->lpszCaption : "";
    if (BoxHook(t, c, p ? p->dwStyle : 0, &a)) return a;
    return oMessageBoxIndirectA(p);
}
static int WINAPI hkMessageBoxIndirectW(const MSGBOXPARAMSW* p) {
    BoxDepth d;
    int a;
    std::string t = p && !IS_INTRESOURCE(p->lpszText) ? U8(p->lpszText) : "";
    std::string c = p && !IS_INTRESOURCE(p->lpszCaption) ? U8(p->lpszCaption) : "";
    if (BoxHook(t.c_str(), c.c_str(), p ? p->dwStyle : 0, &a)) return a;
    return oMessageBoxIndirectW(p);
}

// silent copies: whatever the game sets later, keep Windows' own error boxes off for this process
static const UINT kSilentErrorMode = SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX;
using SetErrorMode_t = UINT(WINAPI*)(UINT);
static SetErrorMode_t oSetErrorMode;
static UINT WINAPI hkSetErrorMode(UINT mode) { return oSetErrorMode(mode | kSilentErrorMode); }

static void WINAPI hkExitProcess(UINT code) {
    Log("ExitProcess(%u) called from %s", code, Describe((DWORD)_ReturnAddress()).c_str());
    oExitProcess(code);
}

// DebugKit 2026-11-29: a report from a CRT failure hook (purecall, terminate, invalid parameter, abort, runtime
// error exit; dev\debugkit.cpp), written before the CRT ends the process its own way. The stack: CaptureStackBackTrace,
// plus a scan for return addresses when LP2's frame-pointer-less code stops the walk early.
void CrashReportNow(const char* reason, const char* detail) {
    MouseClipRelease();
    void* frames[48];
    int n = CaptureStackBackTrace(1, 48, frames, nullptr);
    if (n < 6) {
        DWORD* sp = (DWORD*)_AddressOfReturnAddress();
        DWORD stack[512];
        SIZE_T got = 0;
        if (!ReadProcessMemory(GetCurrentProcess(), sp, stack, sizeof(stack), &got))
            ReadProcessMemory(GetCurrentProcess(), sp, stack, 256, &got);
        for (SIZE_T i = 0; i < got / 4 && n < 48; i++) {
            void* v = (void*)(uintptr_t)stack[i];
            bool dup = false;
            for (int k = 0; k < n; k++) dup |= frames[k] == v;
            if (!dup && DkInOurCode(stack[i]) && DkAfterCall(stack[i])) frames[n++] = v;
        }
    }
    WriteReport(reason, detail, nullptr, nullptr, frames, n);
}

static DWORD WINAPI TestCrashThread(void* p) {
    Sleep((DWORD)(UINT_PTR)p * 1000);
    Log("Debug TestCrash: writing to address 0 on purpose");
    *(volatile int*)nullptr = 0x4C5043;
    return 0;
}

// [Debug] TestFatalBox=N: N s after the start, raise a box like LP2's fatal one (caption "Fatal error.", MB_TOPMOST),
// through user32!MessageBoxA (hooked at the function, the same hook the game's call meets). In a silent copy nothing
// shows and the process ends with 0x4C504601; elsewhere the box shows as LP2's would.
static DWORD WINAPI TestFatalBoxThread(void* p) {
    Sleep((DWORD)(UINT_PTR)p * 1000);
    Log("Debug TestFatalBox: raising a 'Fatal error.' box on purpose");
    MessageBoxA(nullptr, "Failed open file. (LPC [Debug] TestFatalBox)\n", "Fatal error.", MB_TOPMOST);
    return 0;
}

// DebugKit 2026-11-29: [Debug] TestPurecall=N: N s after the start, call LP2's own __purecall (0x01224E1D), as a
// pure virtual call on a destroyed object would: the purecall report, then the CRT's R6025 exit.
static DWORD WINAPI TestPurecallThread(void* p) {
    Sleep((DWORD)(UINT_PTR)p * 1000);
    Log("Debug TestPurecall: calling LP2's __purecall on purpose");
    ((void(__cdecl*)())0x01224E1D)();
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
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    int noAct = GetPrivateProfileIntW(L"Dev", L"NoActivate", 0, ini.c_str());
    g_silent = GetPrivateProfileIntW(L"Dev", L"SilentFatal", noAct ? 1 : 0, ini.c_str()) != 0;
    if (g_silent) {
        HookCode((void*)GetProcAddress(u32, "MessageBoxExA"), (void*)hkMessageBoxExA, (void**)&oMessageBoxExA, "MessageBoxExA");
        HookCode((void*)GetProcAddress(u32, "MessageBoxExW"), (void*)hkMessageBoxExW, (void**)&oMessageBoxExW, "MessageBoxExW");
        HookCode((void*)GetProcAddress(u32, "MessageBoxIndirectA"), (void*)hkMessageBoxIndirectA, (void**)&oMessageBoxIndirectA, "MessageBoxIndirectA");
        HookCode((void*)GetProcAddress(u32, "MessageBoxIndirectW"), (void*)hkMessageBoxIndirectW, (void**)&oMessageBoxIndirectW, "MessageBoxIndirectW");
        UINT before = SetErrorMode(kSilentErrorMode);
        SetErrorMode(before | kSilentErrorMode);
        HookCode((void*)GetProcAddress(k32, "SetErrorMode"), (void*)hkSetErrorMode, (void**)&oSetErrorMode, "SetErrorMode");
        using WerSetFlags_t = HRESULT(WINAPI*)(DWORD);
        auto wer = (WerSetFlags_t)GetProcAddress(k32, "WerSetFlags");
        HRESULT hr = wer ? wer(0x20 /* WER_FAULT_REPORTING_NO_UI */) : E_NOTIMPL;
        _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);  // our own CRT: abort() without a box / WER
        Log("crash: silent copy ([Dev] SilentFatal=1%s): no dialog windows; fatal box -> report + exit 0x%08X, "
            "exception -> report + exit 0x%08X; error mode 0x%X, WerSetFlags(NO_UI) 0x%08lX",
            noAct ? ", from NoActivate=1" : "", kExitFatalBox, kExitException, GetErrorMode(), (unsigned long)hr);
    }
    int secs = GetPrivateProfileIntW(L"Debug", L"TestCrash", 0, ini.c_str());
    if (secs > 0) CloseHandle(CreateThread(nullptr, 0, TestCrashThread, (void*)(UINT_PTR)secs, 0, nullptr));
    int pc = GetPrivateProfileIntW(L"Debug", L"TestPurecall", 0, ini.c_str());  // DebugKit 2026-11-29: LP2's __purecall on purpose
    if (pc > 0) CloseHandle(CreateThread(nullptr, 0, TestPurecallThread, (void*)(UINT_PTR)pc, 0, nullptr));
    int box = GetPrivateProfileIntW(L"Debug", L"TestFatalBox", 0, ini.c_str());
    if (box > 0) CloseHandle(CreateThread(nullptr, 0, TestFatalBoxThread, (void*)(UINT_PTR)box, 0, nullptr));
    Log("crash handler installed (reports in crash\\)");
}

// Guard2 2026-11-24: hang report (bgcopy's frame watchdog, copies only). Parity's LP2x froze on 2026-11-24 17:39:10
// (game frames and our Present hook both stopped) and nothing was left to look at. This writes
// crash\<time>-hang.txt (every thread's EIP + EBP chain + likely return addresses, named) and a minidump of the whole
// process (open it in Visual Studio / WinDbg with dinput8.pdb + LPC.sym names). Threads are only suspended while their
// raw addresses are copied (no allocation, no locks while one is suspended); naming happens after the resume.
#include <tlhelp32.h>
static bool ReadDword(DWORD a, DWORD* v) {
    __try { *v = *(volatile DWORD*)a; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
static bool InCode(DWORD a) {  // inside an executable section of a loaded module
    MEMORY_BASIC_INFORMATION mi;
    if (a < 0x10000 || !VirtualQuery((void*)a, &mi, sizeof(mi)) || mi.State != MEM_COMMIT || mi.Type != MEM_IMAGE) return false;
    return (mi.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY)) != 0;
}
void CrashHangReport(const char* detail) {
    std::wstring dir = g_gameDir + L"\\crash";
    CreateDirectoryW(dir.c_str(), nullptr);
    SYSTEMTIME t;
    GetLocalTime(&t);
    wchar_t stem[128];
    swprintf_s(stem, L"%04d%02d%02d-%02d%02d%02d-hang", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    std::wstring base = dir + L"\\" + stem;
    HANDLE proc = GetCurrentProcess();
    static bool symInit = false;
    if (!symInit) { SymSetOptions(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS); SymInitialize(proc, nullptr, TRUE); symInit = true; }

    struct T { DWORD tid, eip, esp, n; DWORD fr[40]; };
    static T th[256];
    int nt = 0;
    DWORD me = GetCurrentThreadId(), pid = GetCurrentProcessId();
    // Starthang 2026-12-24: the hook / suspend lock (hooks.cpp) for up to 2 s; then the stacks are taken without it (a
    // MinHook call that never ends must not cost the report) and the report says who holds it
    DWORD lockOwner = LpcHookLockOwner();
    bool locked = LpcSuspendTryFor(2000);
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    THREADENTRY32 te{sizeof(te)};
    if (snap != INVALID_HANDLE_VALUE && Thread32First(snap, &te)) {
        do {
            if (te.th32OwnerProcessID != pid || te.th32ThreadID == me || nt >= 256) continue;
            HANDLE h = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, te.th32ThreadID);
            if (!h) continue;
            T& x = th[nt];
            x = {te.th32ThreadID, 0, 0, 0, {}};
            if (SuspendThread(h) != (DWORD)-1) {
                CONTEXT c{};
                c.ContextFlags = CONTEXT_CONTROL | CONTEXT_INTEGER;
                if (GetThreadContext(h, &c)) {
                    x.eip = c.Eip; x.esp = c.Esp;
                    DWORD bp = c.Ebp;  // EBP chain
                    for (int i = 0; i < 16 && x.n < 20 && bp > c.Esp && bp - c.Esp < 0x100000; i++) {
                        DWORD ret, next;
                        if (!ReadDword(bp + 4, &ret) || !ReadDword(bp, &next) || !InCode(ret)) break;
                        x.fr[x.n++] = ret;
                        if (next <= bp) break;
                        bp = next;
                    }
                    for (DWORD a = c.Esp; a < c.Esp + 0x800 && x.n < 40; a += 4) {  // likely return addresses (FPO code)
                        DWORD v;
                        if (ReadDword(a, &v) && InCode(v)) x.fr[x.n++] = v;
                    }
                }
                ResumeThread(h);
            }
            CloseHandle(h);
            nt++;
        } while (Thread32Next(snap, &te));
    }
    if (snap != INVALID_HANDLE_VALUE) CloseHandle(snap);
    if (locked) LpcSuspendDone();

    std::string r;
    char line[1024];
    _snprintf_s(line, _TRUNCATE, "Lost Planet Combined %s hang report\r\nreason: hang\r\ndetail: %s\r\nthreads: %d\r\n",
                LPC_VERSION, detail ? detail : "", nt);
    r += line;
    if (!locked) {
        _snprintf_s(line, _TRUNCATE, "hook / suspend lock: held by thread %lu for 2 s+ (stacks taken without it)\r\n", lockOwner ? lockOwner : LpcHookLockOwner());
        r += line;
    }
    for (int i = 0; i < nt; i++) {
        T& x = th[i];
        _snprintf_s(line, _TRUNCATE, "\r\nthread %lu  EIP %s  ESP %08lX\r\n", x.tid, Describe(x.eip).c_str(), x.esp); r += line;
        for (DWORD k = 0; k < x.n; k++) { _snprintf_s(line, _TRUNCATE, "  #%02lu %s\r\n", k, Describe(x.fr[k]).c_str()); r += line; }
    }
    r += DoorCrashSummary();
    r += DoorCommandTail();
    r += DebugKitCrashTail();  // DebugKit 2026-11-29
    HANDLE f = CreateFileW((base + L".txt").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (f != INVALID_HANDLE_VALUE) { DWORD w; WriteFile(f, r.data(), (DWORD)r.size(), &w, nullptr); CloseHandle(f); }
    HANDLE d = CreateFileW((base + L".dmp").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (d != INVALID_HANDLE_VALUE) {
        static DumpJob job;
        job = {d, me, nullptr, FALSE, 0};
        HANDLE ht = CreateThread(nullptr, 256 * 1024, DumpThread, &job, 0, nullptr);
        if (ht && WaitForSingleObject(ht, kDumpWaitMs) == WAIT_OBJECT_0) {
            CloseHandle(d);
            if (!job.ok) Log("hang: minidump failed (error %lu)", job.err);
        } else Log("hang: minidump still writing after %lu s", kDumpWaitMs / 1000);
        if (ht) CloseHandle(ht);
        PruneDumps(dir);
    }
    Log("hang report written: %ls.txt + .dmp (%d threads; %s)", stem, nt, detail ? detail : "");
}
