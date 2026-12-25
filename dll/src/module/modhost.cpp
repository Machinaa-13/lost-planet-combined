// Host side of the hot-swappable feature module (split build only: build.bat <out> split). See module_api.h and
// notes\door.md "Hot-swappable module".
//
// Hooks: lpc_game.dll's HookCode lands in HostHookSlot. The host owns one MinHook hook per game function, from the
// function to a 10-byte thunk (push slot; jmp ModEntry); the trampoline stays with the host, so it survives module
// reloads. ModEntry sends the call to the module's detour while a module is active (else straight to the game's
// original), after noting a per-thread record (return address, entry stack, registers, SEH head) and counting the
// call in flight; ModLeave pops it on return.
// Guard: a fault inside a module call that nobody handles reaches crash.cpp's filter, which calls
// ModuleFaultRecover: the registers of the innermost record are restored and the call resumes in the game's
// original function, as if our detour had never run. Every slot then routes to the originals (module inactive) and
// the fault is a severe door error, so the door rolls the last module swap back (gate.cpp error watch).
// Swap ("door reload-module", game thread at the safe point): the new DLL is copied to door-modules\ (the build can
// overwrite lpc_game.dll any time) -> module inactive -> old module's stop() -> wait until no call is in flight
// (other threads included; max 1.5 s, else the old DLL is left loaded instead of freed) -> FreeLibrary -> load the
// copy -> start() (it hooks again: the slots point at the new detours) -> active. One swap at a time, then a 10 s
// stability wait with the error watch on; errors in it load the previous copy back.
#include "../lpc.h"
#include "module_api.h"
#include "../door/door_internal.h"
#include "../feel/feel.h"
#include "../dev/cheats.h"
#include "../dev/freecam.h"
#include "../dev/shotcam.h"
#include "MinHook.h"
#include "../hooklock.h"  // Starthang 2026-12-24
#include <intrin.h>
#include <map>
bool Lp1DemoBlurAllowed(void* self);   // Cine9 2026-12-02: lp1\lp1_demopost.cpp (feel\blur.cpp through the shim)

namespace {

// ---------------------------------------------------------------- slots
struct HSlot {
    void* target;
    uint8_t* thunk;
    void* tramp;
    void* volatile detour;
    char what[96];
};
constexpr int kMaxSlots = 256;
HSlot g_hs[kMaxSlots];
volatile LONG g_hsCount;
CRITICAL_SECTION g_lock;
bool g_init;
volatile bool g_active;            // module detours in use
volatile LONG g_inflight;          // module detour calls in progress (all threads)
volatile LONG g_fwdInflight;       // host -> module forward calls in progress
volatile LONG g_faults;
DWORD g_tls = TLS_OUT_OF_INDEXES;

struct Frame { DWORD entryEsp, origRet, eax, ecx, edx, ebx, esi, edi, ebp, eflags, seh; int slot; };
struct Shadow { int depth; Frame f[64]; };

Shadow* MyShadow(bool create) {
    auto s = (Shadow*)TlsGetValue(g_tls);
    if (!s && create) {
        s = (Shadow*)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(Shadow));
        TlsSetValue(g_tls, s);
    }
    return s;
}

// ---------------------------------------------------------------- module state
HMODULE g_mod;
LpcModuleStop_t g_stop;
LpcModuleSym_t g_msym;
std::string g_info = "(none)";
std::wstring g_modPath;            // the versioned copy loaded now
std::wstring g_prevPath;           // the one before (rollback target)
int g_gen;                         // copies made this session
double g_loadedAt;
std::string g_lastFault, g_lastError;
std::map<std::string, int> g_stash;  // state handed from one module to the next

LpcHostApi g_api;

}  // namespace

// ================================================================ thunks
void ModLeave();

// st: [0] eflags [1] edi [2] esi [3] ebp [4] esp [5] ebx [6] edx [7] ecx [8] eax [9] slot [10] return address
extern "C" void* __cdecl ModEnterC(DWORD* st) {
    HSlot& s = g_hs[st[9]];
    InterlockedIncrement(&g_inflight);  // before reading the detour: the unloader waits for this count
    void* d = g_active ? s.detour : nullptr;
    if (!d) { InterlockedDecrement(&g_inflight); return s.tramp; }
    DWORD le = GetLastError();
    Shadow* sh = MyShadow(true);
    DWORD entryEsp = (DWORD)&st[10];
    while (sh && sh->depth > 0 && sh->f[sh->depth - 1].entryEsp <= entryEsp) { sh->depth--; InterlockedDecrement(&g_inflight); }
    if (!sh || sh->depth >= 64) { InterlockedDecrement(&g_inflight); SetLastError(le); return s.tramp; }
    Frame& f = sh->f[sh->depth++];
    f.entryEsp = entryEsp;
    f.origRet = st[10];
    f.eflags = st[0]; f.edi = st[1]; f.esi = st[2]; f.ebp = st[3]; f.ebx = st[5]; f.edx = st[6]; f.ecx = st[7]; f.eax = st[8];
    f.seh = __readfsdword(0);
    f.slot = (int)st[9];
    st[10] = (DWORD)&ModLeave;
    SetLastError(le);
    return d;
}

// st: [0] eflags [1..8] registers [9] return slot
extern "C" DWORD __cdecl ModLeaveC(DWORD* st) {
    Shadow* sh = MyShadow(false);
    DWORD here = (DWORD)&st[9];
    DWORD ret = 0;
    while (sh && sh->depth > 0 && sh->f[sh->depth - 1].entryEsp <= here) {
        ret = sh->f[--sh->depth].origRet;
        InterlockedDecrement(&g_inflight);
    }
    return ret;
}

__declspec(naked) void ModEntry() {
    __asm {
        pushad
        pushfd
        mov eax, esp
        push eax
        call ModEnterC
        add esp, 4
        mov [esp + 36], eax
        popfd
        popad
        ret
    }
}

__declspec(naked) void ModLeave() {
    __asm {
        push 0
        pushad
        pushfd
        mov eax, esp
        push eax
        call ModLeaveC  // touches no x87 register: a float result in st(0) passes through
        add esp, 4
        mov [esp + 36], eax
        popfd
        popad
        ret
    }
}

bool HostHookSlot(void* target, void* detour, void** original, const char* what) {
    EnterCriticalSection(&g_lock);
    int i = 0;
    for (; i < g_hsCount; i++) if (g_hs[i].target == target) break;
    if (i == g_hsCount) {
        if (i >= kMaxSlots) { LeaveCriticalSection(&g_lock); Log("module: ERROR no free hook slot for %s", what); return false; }
        HSlot& s = g_hs[i];
        s.target = target;
        s.thunk = (uint8_t*)VirtualAlloc(nullptr, 16, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
        s.thunk[0] = 0x68;
        *(DWORD*)(s.thunk + 1) = (DWORD)i;
        s.thunk[5] = 0xE9;
        *(DWORD*)(s.thunk + 6) = (DWORD)&ModEntry - (DWORD)(s.thunk + 10);
        FlushInstructionCache(GetCurrentProcess(), s.thunk, 16);
        MH_STATUS st = MH_CreateHook(target, s.thunk, &s.tramp);
        if (st == MH_OK) st = LpcMhEnable(target);   // Starthang 2026-12-24: under the hook / suspend lock
        if (st != MH_OK) {
            LeaveCriticalSection(&g_lock);
            Log("module: ERROR hook %s at %p failed: %s", what, target, MH_StatusToString(st));
            return false;
        }
        strncpy_s(s.what, what, _TRUNCATE);
        g_hsCount = i + 1;
        Log("module: hooked %s at %p (slot %d)", what, target, i);
    }
    g_hs[i].detour = detour;
    *original = g_hs[i].tramp;
    LeaveCriticalSection(&g_lock);
    return true;
}

// door watch: the trampoline (game's original code) of a function a module slot hooks; null if none
void* HostSlotTrampoline(void* target) {
    for (int i = 0; i < g_hsCount; i++) if (g_hs[i].target == target) return g_hs[i].tramp;
    return nullptr;
}

// crash.cpp's unhandled-exception filter: resume a faulting module call in the game's original function
bool ModuleFaultRecover(EXCEPTION_POINTERS* ep) {
    if (!g_init || !ep || !ep->ContextRecord) return false;
    Shadow* sh = MyShadow(false);
    if (!sh || sh->depth == 0) return false;
    CONTEXT* c = ep->ContextRecord;
    // stale records (their call already returned) lie strictly below the fault's stack; == is a live call that faulted
    // before pushing anything (a detour without a stack frame, as in the LPC_BAD_MODULE test: found 2026-11-02)
    while (sh->depth > 0 && sh->f[sh->depth - 1].entryEsp < c->Esp) { sh->depth--; InterlockedDecrement(&g_inflight); }
    if (sh->depth == 0) return false;
    Frame f = sh->f[--sh->depth];
    InterlockedDecrement(&g_inflight);
    g_active = false;  // every slot to the game's originals now
    InterlockedIncrement(&g_faults);
    *(DWORD*)f.entryEsp = f.origRet;
    c->Esp = f.entryEsp;
    c->Eip = (DWORD)g_hs[f.slot].tramp;
    c->Eax = f.eax; c->Ecx = f.ecx; c->Edx = f.edx; c->Ebx = f.ebx; c->Esi = f.esi; c->Edi = f.edi; c->Ebp = f.ebp;
    c->EFlags = f.eflags & ~0x400u;  // direction flag clear, as at any call
    c->FloatSave.TagWord = 0xFFFF;   // x87 stack empty, as at any call
    c->FloatSave.StatusWord &= ~0x3800u;
    __writefsdword(0, f.seh);        // drop SEH frames the module call registered
    char b[256];
    _snprintf_s(b, _TRUNCATE, "exception 0x%08lX at %p in a call to %s (thread %lu): resumed in the game's original; module off",
                ep->ExceptionRecord->ExceptionCode, ep->ExceptionRecord->ExceptionAddress, g_hs[f.slot].what, GetCurrentThreadId());
    g_lastFault = b;
    DoorNoteError("module-fault", b);
    return true;
}

bool HostSetActVeto(BYTE* unit, int mode, int step, void* caller);   // lp1_akreact.cpp (Foes)
// ================================================================ host symbols for the module
namespace {

void LogLine(const char* s) { Log("%s", s); }
bool HostHookSlotC(void* t, void* d, void** o, const char* w) { return HostHookSlot(t, d, o, w); }
bool OverlayOpenC() { return OverlayOpen(); }
bool Lp1DemoBlurAllowedC(void* self) { return ::Lp1DemoBlurAllowed(self); }   // Cine9 2026-12-02: lp1\lp1_demopost.cpp
bool DoorEnabledC() { return DoorEnabled(); }
const char* CurrentSceneC() { return CurrentScene(); }
const char* CurrentAreaC() { return CurrentArea(); }
void CheatsFrameC(void* c) { CheatsFrame(c); }
void FreeCamBeforeC(void* c) { FreeCamBefore(c); }
void FreeCamAfterC(void* c) { FreeCamAfter(c); }
void FreeCamQuakeAfterC(void* c) { FreeCamQuakeAfter(c); }   // Crumble6 2026-11-29
void ShotCamFrameC(void* c) { ShotCamFrame(c); }
bool CheatGetC(const char* n) { return CheatGet(n); }
const char* SymbolNearC(DWORD a, DWORD* o) { return SymbolNear(a, o); }
bool RedirectAlwaysC(const char* c, const char* p) { return RedirectAlways(c, p); }
unsigned AreaExitCountC() { return AreaExitCount(); }
bool LpcSuspendTryForC(DWORD ms) { return LpcSuspendTryFor(ms); }   // Starthang 2026-12-24
void LpcSuspendDoneC() { LpcSuspendDone(); }
bool HostSetActVetoC(BYTE* u, int m, int st, void* c) { return HostSetActVeto(u, m, st, c); }   // Foes 2026-12-02   // LiveUnit 2026-11-30: LiveUnit in the module (liveunit.h)
feel::Settings* SharedSettingsC() { return &feel::g_set; }
int StashC(const char* key, int* v, int set) {
    EnterCriticalSection(&g_lock);
    int r = 1;
    if (set) g_stash[key] = *v;
    else if (g_stash.count(key)) *v = g_stash[key];
    else r = 0;
    LeaveCriticalSection(&g_lock);
    return r;
}

struct HSym { const char* name; void* fn; };
const HSym kHostSyms[] = {
    {"LogLine", (void*)&LogLine},
    {"HostHookSlot", (void*)&HostHookSlotC},
    {"OverlayOpen", (void*)&OverlayOpenC},
    {"Lp1DemoBlurAllowed", (void*)&Lp1DemoBlurAllowedC},   // Cine9 2026-12-02
    {"DoorEnabled", (void*)&DoorEnabledC},
    {"CurrentScene", (void*)&CurrentSceneC},
    {"CurrentArea", (void*)&CurrentAreaC},
    {"CheatsFrame", (void*)&CheatsFrameC},
    {"FreeCamBefore", (void*)&FreeCamBeforeC},
    {"FreeCamAfter", (void*)&FreeCamAfterC},
    {"FreeCamQuakeAfter", (void*)&FreeCamQuakeAfterC},   // Crumble6 2026-11-29
    {"ShotCamFrame", (void*)&ShotCamFrameC},
    {"CheatGet", (void*)&CheatGetC},
    {"feel::SharedSettings", (void*)&SharedSettingsC},
    {"Stash", (void*)&StashC},
    {"SymbolNear", (void*)&SymbolNearC},
    {"RedirectAlways", (void*)&RedirectAlwaysC},
    {"AreaExitCount", (void*)&AreaExitCountC},
    {"LpcSuspendTryFor", (void*)&LpcSuspendTryForC},   // Starthang 2026-12-24 (feel\sprint.cpp)
    {"LpcSuspendDone", (void*)&LpcSuspendDoneC},
    {"HostSetActVeto", (void*)&HostSetActVetoC},   // Foes 2026-12-02 (swapmove.cpp -> lp1_akreact.cpp)
};

void* HostSym(const char* name) {
    for (auto& s : kHostSyms) if (!strcmp(s.name, name)) return s.fn;
    Log("module: ERROR the module asked for an unknown host function '%s'", name);
    return nullptr;
}

std::string Narrow(const std::wstring& w) {
    char b[1024];
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, b, sizeof(b), nullptr, nullptr);
    return b;
}
std::string FileOf(const std::wstring& p) { size_t s = p.find_last_of(L"\\/"); return Narrow(s == std::wstring::npos ? p : p.substr(s + 1)); }

// copy src to door-modules\lpc_game.<n>.dll (and its .pdb); returns the copy's path
bool MakeCopy(const std::wstring& src, std::wstring* out, std::string* why) {
    if (GetFileAttributesW(src.c_str()) == INVALID_FILE_ATTRIBUTES) { *why = "not found: " + Narrow(src); return false; }
    std::wstring dir = g_gameDir + L"\\door-modules";
    CreateDirectoryW(dir.c_str(), nullptr);
    wchar_t name[64];
    swprintf_s(name, L"lpc_game.%lu.%d.dll", GetCurrentProcessId(), ++g_gen);
    std::wstring dst = dir + L"\\" + name;
    if (!CopyFileW(src.c_str(), dst.c_str(), FALSE)) { *why = "copy failed (" + std::to_string(GetLastError()) + ")"; return false; }
    *out = dst;
    return true;
}

// load + start a copy; on failure nothing stays loaded
bool LoadCopy(const std::wstring& path, std::string* why) {
    HMODULE m = LoadLibraryW(path.c_str());
    if (!m) { *why = "LoadLibrary failed (" + std::to_string(GetLastError()) + ")"; return false; }
    auto start = (LpcModuleStart_t)GetProcAddress(m, "LpcModuleStart");
    auto stop = (LpcModuleStop_t)GetProcAddress(m, "LpcModuleStop");
    auto sym = (LpcModuleSym_t)GetProcAddress(m, "LpcModuleSym");
    auto info = (LpcModuleInfo_t)GetProcAddress(m, "LpcModuleInfo");
    if (!start || !stop || !sym || !info) { FreeLibrary(m); *why = "not an lpc_game.dll (exports missing)"; return false; }
    // the module's hooks must route to it as soon as start() sets them: make it the active module first
    HMODULE oldMod = g_mod;
    LpcModuleSym_t oldSym = g_msym;
    g_mod = m;
    g_msym = sym;
    g_active = true;
    char err[256] = "";
    int ok = 0;
    try { ok = start(&g_api, err, sizeof(err)); } catch (...) { ok = 0; strcpy_s(err, "start() raised an exception"); }
    if (!ok || g_faults && !g_active) {
        g_active = false;
        for (int i = 0; i < g_hsCount; i++) g_hs[i].detour = nullptr;
        try { stop(); } catch (...) {}
        g_mod = oldMod;
        g_msym = oldSym;
        FreeLibrary(m);
        *why = std::string("start failed: ") + err;
        return false;
    }
    g_stop = stop;
    g_info = info();
    g_modPath = path;
    g_loadedAt = door::Now();
    return true;
}

// stop the current module and unload it (game thread at the safe point, or start-up)
void Unload() {
    if (!g_mod) return;
    g_active = false;
    for (int i = 0; i < g_hsCount; i++) g_hs[i].detour = nullptr;
    try { if (g_stop) g_stop(); } catch (...) { Log("module: stop() raised an exception"); }
    // wait until no module call is in flight on any thread (this thread holds none at the safe point)
    double until = door::Now() + 1.5;
    while ((g_inflight > 0 || g_fwdInflight > 0) && door::Now() < until) Sleep(1);
    HMODULE m = g_mod;
    g_mod = nullptr;
    g_msym = nullptr;
    g_stop = nullptr;
    if (g_inflight > 0 || g_fwdInflight > 0)
        Log("module: %ld calls still in flight after 1.5 s: the old copy stays loaded (not freed)", (long)(g_inflight + g_fwdInflight));
    else
        FreeLibrary(m);
}

// the swap itself; restores the old copy if the new one doesn't start
bool SwapTo(const std::wstring& path, std::string* why) {
    std::wstring old = g_modPath;
    Unload();
    g_faults = 0;
    if (LoadCopy(path, why)) {
        if (!old.empty() && old != path) g_prevPath = old;
        return true;
    }
    std::string why2;
    if (!old.empty() && LoadCopy(old, &why2)) { *why += " (the previous copy is running again)"; return false; }
    *why += " (no module running now: the game's own code runs)";
    return false;
}

}  // namespace

// ================================================================ start-up (main.cpp Init, split host)
void ModuleHostInit() {
    InitializeCriticalSection(&g_lock);
    g_tls = TlsAlloc();
    g_api.abi = kLpcModuleAbi;
    g_api.sym = &HostSym;
    g_api.gameDir = g_gameDir.c_str();
    g_api.feelSettingsSize = (int)sizeof(feel::Settings);
    g_init = true;
    // old copies from earlier sessions
    WIN32_FIND_DATAW fd;
    std::wstring dir = g_gameDir + L"\\door-modules\\";
    HANDLE h = FindFirstFileW((dir + L"lpc_game.*.dll").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do DeleteFileW((dir + fd.cFileName).c_str()); while (FindNextFileW(h, &fd));  // in-use ones just stay
        FindClose(h);
    }
    std::wstring copy;
    std::string why;
    if (!MakeCopy(g_gameDir + L"\\lpc_game.dll", &copy, &why) || !LoadCopy(copy, &why)) {
        Log("module: ERROR lpc_game.dll not running: %s (the game's own code runs where it would hook)", why.c_str());
        return;
    }
    Log("module: %s loaded from %s", g_info.c_str(), FileOf(copy).c_str());
}

// ================================================================ forwards (host_forward.cpp)
void* ModuleSymForward(const char* name) {  // caller holds ModuleForwardEnter
    return g_active && g_msym ? g_msym(name) : nullptr;
}
void ModuleForwardEnter() { InterlockedIncrement(&g_fwdInflight); }
void ModuleForwardLeave() { InterlockedDecrement(&g_fwdInflight); }
void ModuleForwardFault(const char* name) {
    g_active = false;
    InterlockedIncrement(&g_faults);
    std::string s = std::string("exception in the module's ") + name + " (called by the host): module off";
    g_lastFault = s;
    Log("module: %s", s.c_str());
    DoorNoteError("module-fault", s.c_str());
}

// ================================================================ door commands
namespace door {

Json ModuleStatus() {
    Json j = Json::Object();
    j["split"] = true;
    j["loaded"] = g_mod != nullptr;
    j["active"] = (bool)g_active;
    j["info"] = g_info;
    j["copy"] = FileOf(g_modPath);
    if (!g_prevPath.empty()) j["previous"] = FileOf(g_prevPath);
    j["hooks"] = (long)g_hsCount;
    j["calls_in_flight"] = (long)g_inflight;
    j["faults"] = (long)g_faults;
    if (!g_lastFault.empty()) j["last_fault"] = g_lastFault;
    if (g_mod) j["running_s"] = Now() - g_loadedAt;
    return j;
}

Json ModuleReload(const std::string& agent, const std::string& path, std::string* why) {
    std::wstring src = g_gameDir + L"\\lpc_game.dll";
    if (!path.empty()) {
        wchar_t w[MAX_PATH];
        MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, w, MAX_PATH);
        src = w;
        if (src.size() > 4 && _wcsicmp(src.c_str() + src.size() - 4, L".dll")) src += L"\\lpc_game.dll";  // a build folder
    }
    std::wstring copy;
    if (!MakeCopy(src, &copy, why)) return Json();
    if (!ModuleSwapAllowed(why)) { DeleteFileW(copy.c_str()); return Json(); }
    Job j;
    j.agent = agent;
    j.kind = "module";
    j.area = "module";
    j.target = Narrow(src);
    j.timeout = 60;
    j.apply = [copy](Applied& a, std::string* why) -> Step {
        a.isModuleSwap = true;
        a.oldv = g_mod ? FileOf(g_modPath) + " (" + g_info + ")" : "(none)";
        std::wstring before = g_modPath;
        double t0 = Now();
        if (!SwapTo(copy, why)) return Step::Failed;
        a.newv = FileOf(copy) + " (" + g_info + ")";
        char b[64];
        _snprintf_s(b, _TRUNCATE, "%.0f ms", (Now() - t0) * 1000.0);
        a.extra["swap_time"] = b;
        a.extra["hooks"] = (long)g_hsCount;
        a.watchSeconds = 10;
        if (!before.empty())
            a.undo = [before](std::string* why) {
                bool ok = SwapTo(before, why);
                if (ok) Log("module: back on %s", FileOf(before).c_str());
                return ok;
            };
        return Step::Done;
    };
    Json r = Submit(j);
    if (!r.flag("ok") && r.str("status") != "running" && r.str("kind") != "module") ModuleSwapAbort();  // never started
    return r;
}

}  // namespace door
