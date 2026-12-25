// DllMain, config, loading the dummy, the stack-safe caller, and the single-instance mutex patch.
#include "common.h"
#include "emu.h"
#include <cstdio>
#include <intrin.h>

Config g_cfg;
std::wstring g_gameDir;
#include "forwards.inc"  // the 81 ordinals forwarded to xlive_dummy.dll

static HMODULE g_self, g_dummy;
static INIT_ONCE g_dummyOnce = INIT_ONCE_STATIC_INIT;

// Pushes n dwords (args[0] last, so it ends up first), calls fn, then restores ESP from EBP. That keeps us safe when
// the dummy pops a different number of bytes than the XDK prototype (it declares XShowMessageBoxUI and
// XNetGetXnAddrPlatform with 0 bytes, for example).
__declspec(naked) uint32_t __cdecl CallStd(void*, const uint32_t*, uint32_t) {
    __asm {
        push ebp
        mov ebp, esp
        push esi
        push edi
        mov ecx, [ebp + 16]
        mov esi, [ebp + 12]
    L1:
        test ecx, ecx
        jz L2
        dec ecx
        push dword ptr [esi + ecx * 4]
        jmp L1
    L2:
        call dword ptr [ebp + 8]
        lea esp, [ebp - 8]
        pop edi
        pop esi
        pop ebp
        ret
    }
}

// Kit 2026-12-04: without xlive_dummy.dll in the game folder (the tester kit never ships it: third-party, no licence)
// every dummy ordinal is answered by our built-in offline layer (builtin.cpp). [Net] Dummy=0 forces that mode.
void* BuiltinProc(int ord);
void BuiltinSelfCheck();
static BOOL CALLBACK LoadDummy(PINIT_ONCE, PVOID, PVOID*) {
    std::wstring path = g_gameDir + L"\\xlive_dummy.dll";
    bool allowed = GetPrivateProfileIntW(L"Net", L"Dummy", 1, (g_gameDir + L"\\LPCNet.ini").c_str()) != 0;
    if (allowed && GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES) {
        g_dummy = GetModuleHandleW(L"xlive_dummy.dll");
        if (!g_dummy) g_dummy = LoadLibraryW(path.c_str());
        if (!g_dummy) Logf("ERROR: xlive_dummy.dll could not be loaded (error %lu): using the built-in offline layer", GetLastError());
    }
    if (!g_dummy) {
        Logf("xlive_dummy.dll %s: the built-in offline layer answers its ordinals",
             allowed ? "not in the game folder" : "off ([Net] Dummy=0)");
        BuiltinSelfCheck();
    }
    return TRUE;
}

void* DummyProc(int ord) {
    static void* cache[5400];
    if (ord <= 0 || ord >= 5400) return nullptr;
    if (cache[ord]) return cache[ord];
    InitOnceExecuteOnce(&g_dummyOnce, LoadDummy, nullptr, nullptr);
    void* p = g_dummy ? (void*)GetProcAddress(g_dummy, MAKEINTRESOURCEA(ord)) : BuiltinProc(ord);
    if (!p) Logf("ERROR: %s has no ordinal %d (%s)", g_dummy ? "xlive_dummy.dll" : "the built-in layer", ord, OrdName(ord));
    cache[ord] = p;
    return p;
}

// forwards.inc thunks: the first call of a forwarded ordinal resolves it here (dummy or built-in); later calls jump
// straight to the cached target. Only EAX/ECX/EDX change, which a stdcall callee may clobber anyway.
extern "C" void* __cdecl FwdResolve(int ord) {
    void* p = DummyProc(ord);
    if (!p) { Logf("FATAL: forwarded ordinal %d (%s) has no target", ord, OrdName(ord)); ExitProcess(0xC0000139); }
    return p;
}

bool Emulating() { return g_cfg.backend != Backend::Dummy; }

static std::string IniStr(const wchar_t* ini, const char* key, const char* def) {
    wchar_t k[64], d[256], v[256];
    MultiByteToWideChar(CP_UTF8, 0, key, -1, k, 64);
    MultiByteToWideChar(CP_UTF8, 0, def, -1, d, 256);
    GetPrivateProfileStringW(L"Net", k, d, v, 256, ini);
    char out[512];
    WideCharToMultiByte(CP_UTF8, 0, v, -1, out, sizeof(out), nullptr, nullptr);
    std::string s(out);
    size_t c = s.find(';');
    if (c != std::string::npos) s = s.substr(0, c);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t')) s.pop_back();
    return s;
}

static void ConfigLoad() {
#ifdef LPC_STEP1
    struct Force { ~Force() { g_cfg.backend = Backend::Dummy; } } force;  // step-1 build: Dummy only
#endif
    std::wstring ini = g_gameDir + L"\\LPCNet.ini";
    if (GetFileAttributesW(ini.c_str()) == INVALID_FILE_ATTRIBUTES) {
        FILE* f = _wfopen(ini.c_str(), L"wb");
        if (f) {
            fputs("; Lost Planet Combined network layer (our xlive.dll). See notes\\steam-coop.md.\r\n"
                  "[Net]\r\n"
                  "Backend=Dummy        ; Dummy = old behaviour + call log | Local = two instances on this PC | Steam\r\n"
                  "Log=1                ; 0 off, 1 throttled call log (xlive.log), 2 every call\r\n"
                  "MultiInstance=0      ; 1 = allow a second LP2 on this PC (needed for Backend=Local tests)\r\n"
                  "SignInLive=1         ; Local/Steam: report the player as signed in online\r\n"
                  "VersionKey=lpc-net-1 ; only lobbies with the same key are listed\r\n"
                  "SteamAppId=480       ; Steam: Spacewar\r\n",
                  f);
            fclose(f);
        }
    }
    std::string b = IniStr(ini.c_str(), "Backend", "Dummy");
    g_cfg.backend = !_stricmp(b.c_str(), "Local") ? Backend::Local : !_stricmp(b.c_str(), "Steam") ? Backend::Steam
                                                                                                  : Backend::Dummy;
    g_cfg.log = atoi(IniStr(ini.c_str(), "Log", "1").c_str());
    g_cfg.multiInstance = atoi(IniStr(ini.c_str(), "MultiInstance", "0").c_str()) != 0;
    g_cfg.signInLive = atoi(IniStr(ini.c_str(), "SignInLive", "1").c_str()) != 0;
    g_cfg.versionKey = IniStr(ini.c_str(), "VersionKey", "lpc-net-1");
    g_cfg.localSlotHint = atoi(IniStr(ini.c_str(), "LocalSlot", "-1").c_str());
    g_cfg.steamAppId = (unsigned)atoi(IniStr(ini.c_str(), "SteamAppId", "480").c_str());
    if (!g_cfg.steamAppId) g_cfg.steamAppId = 480;
    g_cfg.gameNetLog = atoi(IniStr(ini.c_str(), "GameNetLog", "1").c_str()) != 0;
    g_cfg.profileName = IniStr(ini.c_str(), "ProfileName", "");
    g_cfg.steamSimulate = IniStr(ini.c_str(), "SteamSimulate", "");
    std::string sr = IniStr(ini.c_str(), "SaveRoot", "");
    if (!sr.empty()) {
        wchar_t w[MAX_PATH] = {};
        MultiByteToWideChar(CP_ACP, 0, sr.c_str(), -1, w, MAX_PATH);
        std::wstring s = w;
        if (s.size() < 2 || s[1] != L':') s = g_gameDir + L"\\" + s;   // relative = inside the game folder
        while (!s.empty() && (s.back() == L'\\' || s.back() == L'/')) s.pop_back();
        g_cfg.saveRoot = s;
    }
}

// XliveSetup: tools and our DLL look for this in the file (gamecopy\saveguard.py, dll savebak.cpp SaveGuard)
extern "C" const char kLpcNetFeatures[] = "LPCNET_FEATURES=" LPCNET_VERSION ";saveroot;profilename;netstatus;";

volatile DWORD g_qmSearchTick;

void NetStatus(const char* state, const char* reason, const char* detail) {
    char v[512];
    _snprintf_s(v, _TRUNCATE, "%s|%s|%s", state, reason, detail ? detail : "");
    SetEnvironmentVariableA("LPC_NET_STATUS", v);
    Logf("net status: %s", v);
}
void NetNote(const char* kind, const char* detail) {
    static LONG seq;
    char v[512];
    _snprintf_s(v, _TRUNCATE, "%ld|%s|%s", InterlockedIncrement(&seq), kind, detail ? detail : "");
    SetEnvironmentVariableA("LPC_NET_NOTE", v);
    Logf("net note: %s", v);
}

// ---- single-instance mutex ----
// FUN_0045D630 calls CreateMutexA(NULL, TRUE, name); on ERROR_ALREADY_EXISTS it finds the running game's window,
// restores it and quits. With MultiInstance=1 we give that one call a per-process name.
static const DWORD kExeTimestamp = 0x4C57AB89, kExeSizeOfImage = 0x1623000;
static const uintptr_t kMutexCallRet = 0x0045D646;  // return address of the CreateMutexA call at 0x0045D640
typedef HANDLE(WINAPI* CreateMutexA_t)(LPSECURITY_ATTRIBUTES, BOOL, LPCSTR);
static CreateMutexA_t oCreateMutexA;
static HANDLE WINAPI hkCreateMutexA(LPSECURITY_ATTRIBUTES sa, BOOL own, LPCSTR name) {
    uintptr_t ret = (uintptr_t)_ReturnAddress();
    if (ret == kMutexCallRet && name) {
        char n[300];
        _snprintf_s(n, _TRUNCATE, "%s_lpc%lu", name, GetCurrentProcessId());
        Logf("single-instance mutex '%s' renamed to '%s' (MultiInstance=1)", name, n);
        return oCreateMutexA(sa, own, n);
    }
    return oCreateMutexA(sa, own, name);
}

static bool PatchIat(HMODULE mod, const char* dll, const char* func, void* rep, void** orig) {
    auto base = (BYTE*)mod;
    auto nt = (IMAGE_NT_HEADERS32*)(base + ((IMAGE_DOS_HEADER*)base)->e_lfanew);
    auto& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    for (auto d = (IMAGE_IMPORT_DESCRIPTOR*)(base + dir.VirtualAddress); d->Name; d++) {
        if (_stricmp((char*)(base + d->Name), dll)) continue;
        auto names = (IMAGE_THUNK_DATA32*)(base + (d->OriginalFirstThunk ? d->OriginalFirstThunk : d->FirstThunk));
        auto iat = (IMAGE_THUNK_DATA32*)(base + d->FirstThunk);
        for (; names->u1.AddressOfData; names++, iat++) {
            if (names->u1.Ordinal & IMAGE_ORDINAL_FLAG32) continue;
            if (strcmp((char*)((IMAGE_IMPORT_BY_NAME*)(base + names->u1.AddressOfData))->Name, func)) continue;
            DWORD old;
            VirtualProtect(&iat->u1.Function, 4, PAGE_READWRITE, &old);
            *orig = (void*)iat->u1.Function;
            iat->u1.Function = (DWORD)rep;
            VirtualProtect(&iat->u1.Function, 4, old, &old);
            return true;
        }
    }
    return false;
}

// ---- SaveRoot (XliveSetup 2026-12-24) ----
// LP2 keeps its save and config.ini under SHGetFolderPathA(CSIDL_PERSONAL) + "\\capcom\\LOST PLANET 2" (built once at
// start, 0x007CD370; the exe's only SHELL32 import is SHGetFolderPathA). [Net] SaveRoot points the exe's Documents
// folder somewhere else, so a test copy never reads or writes the player's own save or settings. Env LPC_SAVE_ROOT
// tells our DLL (save backups) the same folder.
typedef HRESULT(WINAPI* SHGetFolderPathA_t)(HWND, int, HANDLE, DWORD, LPSTR);
static SHGetFolderPathA_t oSHGetFolderPathA;
static HRESULT WINAPI hkSHGetFolderPathA(HWND w, int csidl, HANDLE tok, DWORD flags, LPSTR path) {
    if ((csidl & 0xFF) == 0x05 && path && !g_cfg.saveRoot.empty()) {   // CSIDL_PERSONAL (+ CSIDL_FLAG_CREATE)
        CreateDirectoryW(g_cfg.saveRoot.c_str(), nullptr);
        if (WideCharToMultiByte(CP_ACP, 0, g_cfg.saveRoot.c_str(), -1, path, MAX_PATH, nullptr, nullptr) > 0) {
            Logf("SaveRoot: the game's Documents folder is %s", path);
            return S_OK;
        }
    }
    return oSHGetFolderPathA(w, csidl, tok, flags, path);
}
static void SaveRootInstall() {
    if (g_cfg.saveRoot.empty()) return;
    char a[MAX_PATH] = {};
    WideCharToMultiByte(CP_ACP, 0, g_cfg.saveRoot.c_str(), -1, a, MAX_PATH, nullptr, nullptr);
    SetEnvironmentVariableA("LPC_SAVE_ROOT", a);
    if (PatchIat(GetModuleHandleW(nullptr), "SHELL32.dll", "SHGetFolderPathA", (void*)hkSHGetFolderPathA,
                 (void**)&oSHGetFolderPathA))
        Logf("SaveRoot=%s: save and config.ini go under it", a);
    else
    {   // a test copy must never fall through to the player's own save: stop instead
        Logf("FATAL: SaveRoot=%s but the exe's SHGetFolderPathA import was not found: refusing to run", a);
        ExitProcess(0xC0000135);
    }
}

// ---- LP2's own network debug log ----
// sNetworkLibraryXbox (vtable 0x016D6460) has three log methods, compiled out in the release exe as
// `xor eax,eax; ret` (0x004A5540). Every network class still calls them with its messages ("Not match",
// "Differ OfflineXUID ...", "Search results buffer is full", ...). cdecl:
//   slot 8 (+0x20): (this, level, fmt, ...)    slot 9 (+0x24) and 10 (+0x28): (this, fmt, ...)
// LPCNet.ini GameNetLog=1 points them at xlive.log.
static const uintptr_t kNetLibVtable = 0x016D6460, kLogStub = 0x004A5540;
static void GameLogV(int level, const char* fmt, va_list a) {
    char buf[1024];
    __try {
        _vsnprintf_s(buf, _TRUNCATE, fmt, a);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        _snprintf_s(buf, _TRUNCATE, "(bad log format) %.200s", fmt);
    }
    size_t n = strlen(buf);
    while (n && (buf[n - 1] == '\n' || buf[n - 1] == '\r')) buf[--n] = 0;
    // QmNotice 2026-12-24: Quick Match = LP2's matchmaking search; a host session created right after it means it found
    // nothing and LP2 made us the host (emu_session.cpp SessionCreate says so to the player)
    if (strstr(buf, "MM[") && strstr(buf, "Search")) g_qmSearchTick = GetTickCount();
    // LP2 repeats some messages every frame (e.g. the title-storage poll): log a repeat once, then count it
    static char last[1024];
    static unsigned repeats;
    static CRITICAL_SECTION cs;
    static INIT_ONCE once = INIT_ONCE_STATIC_INIT;
    InitOnceExecuteOnce(&once, [](PINIT_ONCE, PVOID, PVOID*) -> BOOL { InitializeCriticalSection(&cs); return TRUE; },
                        nullptr, nullptr);
    EnterCriticalSection(&cs);
    bool same = !strcmp(buf, last);
    unsigned rep = 0;
    if (same) repeats++;
    else { rep = repeats; repeats = 0; strcpy_s(last, buf); }
    LeaveCriticalSection(&cs);
    if (same) return;
    if (rep) Logf("game: (previous line repeated %u more times)", rep);
    Logf("game[%d]: %s", level, buf);
}
static int __cdecl GameLog8(void*, int level, const char* fmt, ...) {
    va_list a;
    va_start(a, fmt);
    if (fmt) GameLogV(level, fmt, a);
    va_end(a);
    return 0;
}
static int __cdecl GameLog9(void*, const char* fmt, ...) {
    va_list a;
    va_start(a, fmt);
    if (fmt) GameLogV(-1, fmt, a);
    va_end(a);
    return 0;
}
static void PatchGameLog() {
    auto vt = (uintptr_t*)kNetLibVtable;
    if (vt[8] != kLogStub || vt[9] != kLogStub || vt[10] != kLogStub) {
        Logf("GameNetLog: vtable slots are not the expected stubs; not patched");
        return;
    }
    DWORD old;
    VirtualProtect(&vt[8], 12, PAGE_READWRITE, &old);
    vt[8] = (uintptr_t)GameLog8;
    vt[9] = (uintptr_t)GameLog9;
    vt[10] = (uintptr_t)GameLog9;
    VirtualProtect(&vt[8], 12, old, &old);
    Logf("GameNetLog: LP2's network debug log goes to this file (lines 'game[level]: ...')");
}

static bool ExeMatches() {
    auto base = (BYTE*)GetModuleHandleW(nullptr);
    auto nt = (IMAGE_NT_HEADERS32*)(base + ((IMAGE_DOS_HEADER*)base)->e_lfanew);
    return nt->FileHeader.TimeDateStamp == kExeTimestamp && nt->OptionalHeader.SizeOfImage == kExeSizeOfImage;
}

static std::wstring DirOf(HMODULE m) {
    wchar_t p[MAX_PATH];
    GetModuleFileNameW(m, p, MAX_PATH);
    std::wstring s(p);
    return s.substr(0, s.find_last_of(L"\\/"));
}

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_self = inst;
        DisableThreadLibraryCalls(inst);
        g_gameDir = DirOf(inst);
        ConfigLoad();
        // later instances in Local mode get their own log; the slot is claimed in EmuEarlyInit
        int slot = g_cfg.backend == Backend::Local ? EmuEarlyInit() : 0;
        wchar_t ln[64];
        swprintf_s(ln, slot > 0 ? L"\\xlive.%d.log" : L"\\xlive.log", slot);
        LogOpen(g_gameDir + ln);
        const char* bn[] = {"Dummy", "Local", "Steam"};
        Logf("LPC xlive.dll %s (pid %lu). Backend=%s Log=%d MultiInstance=%d SignInLive=%d.", LPCNET_VERSION,
             GetCurrentProcessId(), bn[(int)g_cfg.backend], g_cfg.log, g_cfg.multiInstance, g_cfg.signInLive);
        {
            char xv[64];
            _snprintf_s(xv, _TRUNCATE, "%s|%s", LPCNET_VERSION, bn[(int)g_cfg.backend]);
            SetEnvironmentVariableA("LPC_NET_XLIVE", xv);
            Logf("%s", kLpcNetFeatures);
            if (g_cfg.backend == Backend::Dummy) NetStatus("off", "dummy", "LPCNet.ini Backend=Dummy");
            else NetStatus("starting", bn[(int)g_cfg.backend]);
            if (!g_cfg.profileName.empty()) Logf("ProfileName=%s: the game's profile (save folder) is renamed", g_cfg.profileName.c_str());
            SaveRootInstall();
        }
        if (g_cfg.gameNetLog && ExeMatches()) PatchGameLog();
        if (g_cfg.multiInstance) {
            if (!ExeMatches())
                Logf("MultiInstance: exe is not the unwrapped LP2DX11.exe, mutex patch skipped");
            else if (PatchIat(GetModuleHandleW(nullptr), "KERNEL32.dll", "CreateMutexA", (void*)hkCreateMutexA,
                              (void**)&oCreateMutexA))
                Logf("MultiInstance: CreateMutexA import patched");
            else
                Logf("MultiInstance: CreateMutexA import not found");
        }
    } else if (reason == DLL_PROCESS_DETACH) {
        LogSummary("process exit");
    }
    return TRUE;
}
