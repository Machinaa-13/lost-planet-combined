// RenderDoc in a test copy (Rig, 2026-11-24). See rdoc.h. What this does, in order:
//  1. [Dev] RenderDoc=1 (default 0), never in game\LP2: load renderdoc.dll ([Dev] RenderDocPath, default
//     <project>\tools\renderdoc\RenderDoc_1.47_64\x86\renderdoc.dll) from main.cpp's Init, i.e. before the exe runs
//     and long before LP2 calls D3D11CreateDeviceAndSwapChain. RenderDoc patches the import tables of all modules.
//  2. While it loads, two things RenderDoc does on its own are stopped, both on the loading thread only:
//     - it starts renderdoccmd.exe crashhandle (a console process with CREATE_NEW_CONSOLE): CreateProcessW is refused;
//     - it listens for its UI on 0.0.0.0:38920+ (a first listen on all interfaces can raise the Windows Firewall
//       "allow access" box over Chris's game): bind() to INADDR_ANY is changed to 127.0.0.1.
//     Then UnloadCrashHandler() removes its breakpad handler (our crash.cpp stays the top-level filter anyway).
//  3. In-app API 1.6: no capture keys, no focus-toggle keys, no overlay, no callstacks, no API validation, no child
//     hooking; captures go to <copy>\shots\rdc\.
//  4. Door `rdoc capture [name] [frames]` -> TriggerCapture / TriggerMultiFrameCapture, waits for the file, renames it
//     to <name>.rdc. No window, no key, no focus change at any point.
#include "../lpc.h"
#include "rdoc.h"
#include "MinHook.h"
#include "hooklock.h"  // Starthang 2026-12-24
#include <winsock2.h>
#include <atomic>
#include <mutex>
#include <cstdint>

#ifndef LPC_NO_DOOR

namespace {

// RENDERDOC_API_1_6_0 (renderdoc_app.h, RenderDoc's in-app API, MIT): a table of __cdecl function pointers, in order.
struct RdocApi {
    void(__cdecl* GetAPIVersion)(int*, int*, int*);
    int(__cdecl* SetCaptureOptionU32)(int opt, uint32_t val);
    int(__cdecl* SetCaptureOptionF32)(int opt, float val);
    uint32_t(__cdecl* GetCaptureOptionU32)(int opt);
    float(__cdecl* GetCaptureOptionF32)(int opt);
    void(__cdecl* SetFocusToggleKeys)(int* keys, int num);
    void(__cdecl* SetCaptureKeys)(int* keys, int num);
    uint32_t(__cdecl* GetOverlayBits)();
    void(__cdecl* MaskOverlayBits)(uint32_t andBits, uint32_t orBits);
    void(__cdecl* RemoveHooks)();
    void(__cdecl* UnloadCrashHandler)();
    void(__cdecl* SetCaptureFilePathTemplate)(const char*);
    const char*(__cdecl* GetCaptureFilePathTemplate)();
    uint32_t(__cdecl* GetNumCaptures)();
    uint32_t(__cdecl* GetCapture)(uint32_t idx, char* filename, uint32_t* pathlength, uint64_t* timestamp);
    void(__cdecl* TriggerCapture)();
    uint32_t(__cdecl* IsTargetControlConnected)();
    uint32_t(__cdecl* LaunchReplayUI)(uint32_t, const char*);  // never called (it opens a window)
    void(__cdecl* SetActiveWindow)(void*, void*);
    void(__cdecl* StartFrameCapture)(void*, void*);
    uint32_t(__cdecl* IsFrameCapturing)();
    uint32_t(__cdecl* EndFrameCapture)(void*, void*);
    void(__cdecl* TriggerMultiFrameCapture)(uint32_t);
    void(__cdecl* SetCaptureFileComments)(const char* path, const char* comments);
    uint32_t(__cdecl* DiscardFrameCapture)(void*, void*);
    uint32_t(__cdecl* ShowReplayUI)();  // never called
    void(__cdecl* SetCaptureTitle)(const char*);
};
constexpr int kApi_1_6_0 = 10600;
enum { kOptAPIValidation = 2, kOptCaptureCallstacks = 3, kOptCallstacksOnlyActions = 4, kOptDelayForDebugger = 5,
       kOptHookIntoChildren = 7, kOptDebugOutputMute = 11 };

RdocApi* g_api;
HMODULE g_mod;
std::string g_dll, g_dir, g_last, g_refused;
int g_bindFixed;
DWORD g_loaderThread;
std::mutex g_captureLock;
std::atomic<bool> g_busy{false};

std::string Narrow(const std::wstring& w) {
    char b[1024];
    int n = WideCharToMultiByte(CP_ACP, 0, w.c_str(), -1, b, sizeof(b), nullptr, nullptr);
    return n > 0 ? std::string(b) : std::string();
}

// ---- temporary hooks, active only while renderdoc.dll loads, acting only on the loading thread
using CreateProcessW_t = BOOL(WINAPI*)(LPCWSTR, LPWSTR, LPSECURITY_ATTRIBUTES, LPSECURITY_ATTRIBUTES, BOOL, DWORD,
                                       LPVOID, LPCWSTR, LPSTARTUPINFOW, LPPROCESS_INFORMATION);
using CreateProcessA_t = BOOL(WINAPI*)(LPCSTR, LPSTR, LPSECURITY_ATTRIBUTES, LPSECURITY_ATTRIBUTES, BOOL, DWORD,
                                       LPVOID, LPCSTR, LPSTARTUPINFOA, LPPROCESS_INFORMATION);
using bind_t = int(WSAAPI*)(SOCKET, const sockaddr*, int);
CreateProcessW_t oCpwK32, oCpwKb;
CreateProcessA_t oCpaK32, oCpaKb;
bind_t oBind;
void* g_tmpTargets[5];
int g_tmpCount;

BOOL Refuse(const char* what) {
    if (!g_refused.empty()) g_refused += "; ";
    g_refused += what;
    SetLastError(ERROR_ACCESS_DENIED);
    return FALSE;
}
BOOL WINAPI hkCpwK32(LPCWSTR a, LPWSTR c, LPSECURITY_ATTRIBUTES p, LPSECURITY_ATTRIBUTES t, BOOL i, DWORD f, LPVOID e,
                     LPCWSTR d, LPSTARTUPINFOW s, LPPROCESS_INFORMATION pi) {
    if (GetCurrentThreadId() == g_loaderThread) return Refuse(c ? Narrow(c).c_str() : "CreateProcessW");
    return oCpwK32(a, c, p, t, i, f, e, d, s, pi);
}
BOOL WINAPI hkCpwKb(LPCWSTR a, LPWSTR c, LPSECURITY_ATTRIBUTES p, LPSECURITY_ATTRIBUTES t, BOOL i, DWORD f, LPVOID e,
                    LPCWSTR d, LPSTARTUPINFOW s, LPPROCESS_INFORMATION pi) {
    if (GetCurrentThreadId() == g_loaderThread) return Refuse(c ? Narrow(c).c_str() : "CreateProcessW");
    return oCpwKb(a, c, p, t, i, f, e, d, s, pi);
}
BOOL WINAPI hkCpaK32(LPCSTR a, LPSTR c, LPSECURITY_ATTRIBUTES p, LPSECURITY_ATTRIBUTES t, BOOL i, DWORD f, LPVOID e,
                     LPCSTR d, LPSTARTUPINFOA s, LPPROCESS_INFORMATION pi) {
    if (GetCurrentThreadId() == g_loaderThread) return Refuse(c ? c : "CreateProcessA");
    return oCpaK32(a, c, p, t, i, f, e, d, s, pi);
}
BOOL WINAPI hkCpaKb(LPCSTR a, LPSTR c, LPSECURITY_ATTRIBUTES p, LPSECURITY_ATTRIBUTES t, BOOL i, DWORD f, LPVOID e,
                    LPCSTR d, LPSTARTUPINFOA s, LPPROCESS_INFORMATION pi) {
    if (GetCurrentThreadId() == g_loaderThread) return Refuse(c ? c : "CreateProcessA");
    return oCpaKb(a, c, p, t, i, f, e, d, s, pi);
}
int WSAAPI hkBind(SOCKET s, const sockaddr* a, int len) {
    if (GetCurrentThreadId() == g_loaderThread && a && a->sa_family == AF_INET && len >= (int)sizeof(sockaddr_in) &&
        ((const sockaddr_in*)a)->sin_addr.s_addr == INADDR_ANY) {
        sockaddr_in in = *(const sockaddr_in*)a;
        in.sin_addr.s_addr = 0x0100007F;  // 127.0.0.1, network byte order
        g_bindFixed++;
        return oBind(s, (const sockaddr*)&in, sizeof(in));
    }
    return oBind(s, a, len);
}

void TmpHook(void* target, void* detour, void** orig) {
    if (!target || g_tmpCount >= 5) return;
    for (int i = 0; i < g_tmpCount; i++) if (g_tmpTargets[i] == target) return;  // kernel32 == kernelbase export
    if (MH_CreateHook(target, detour, orig) == MH_OK && LpcMhEnable(target) == MH_OK) g_tmpTargets[g_tmpCount++] = target;
    else Log("rdoc: WARNING: temporary hook at %p failed", target);
}
void TmpUnhookAll() {
    for (int i = 0; i < g_tmpCount; i++) { LpcMhDisable(g_tmpTargets[i]); LpcMhRemove(g_tmpTargets[i]); }
    g_tmpCount = 0;
}

void* IatSlotValue(HMODULE mod, const char* dll, const char* func) {
    auto base = (BYTE*)mod;
    auto nt = (IMAGE_NT_HEADERS32*)(base + ((IMAGE_DOS_HEADER*)base)->e_lfanew);
    auto& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    for (auto imp = (IMAGE_IMPORT_DESCRIPTOR*)(base + dir.VirtualAddress); imp->Name; imp++) {
        if (_stricmp((char*)(base + imp->Name), dll)) continue;
        auto names = (IMAGE_THUNK_DATA32*)(base + imp->OriginalFirstThunk);
        auto slots = (IMAGE_THUNK_DATA32*)(base + imp->FirstThunk);
        for (; names->u1.AddressOfData; names++, slots++) {
            if (IMAGE_SNAP_BY_ORDINAL32(names->u1.Ordinal)) continue;
            if (!strcmp((char*)((IMAGE_IMPORT_BY_NAME*)(base + names->u1.AddressOfData))->Name, func))
                return (void*)slots->u1.Function;
        }
    }
    return nullptr;
}

std::string Lc(std::string s) { for (auto& c : s) c = (char)tolower((unsigned char)c); return s; }
std::string SafeName(const std::string& s) {
    std::string o;
    for (char c : s) o += (isalnum((unsigned char)c) || c == '-' || c == '_' || c == '.') ? c : '_';
    return o.substr(0, 80);
}
std::string CapturePath(uint32_t idx) {
    uint32_t len = 0;
    uint64_t ts = 0;
    if (!g_api->GetCapture(idx, nullptr, &len, &ts) || !len) return "";
    std::string p(len + 1, '\0');
    g_api->GetCapture(idx, &p[0], &len, &ts);
    p.resize(strlen(p.c_str()));
    for (auto& c : p) if (c == '/') c = '\\';
    return p;
}
double FileMB(const std::string& p) {
    WIN32_FILE_ATTRIBUTE_DATA a;
    if (!GetFileAttributesExA(p.c_str(), GetFileExInfoStandard, &a)) return -1;
    return ((double)a.nFileSizeHigh * 4294967296.0 + a.nFileSizeLow) / (1024.0 * 1024.0);
}

// LP2's anti-PIX check: sRender::sRender calls 0x004934D0, which loads d3d9.dll and keeps D3DPERF_GetStatus in
// 0x018DE7D0; sRender::initDevice then ends the game with "ERR0A : Failed to initialize PIX." when it returns non-zero,
// and under RenderDoc it does. With RenderDoc loaded we keep the D3DPERF pointers but answer GetStatus with 0.
constexpr uintptr_t kPerfLoad = 0x004934D0, kPerfGetStatus = 0x018DE7D0;  // void(void), plain RET
void(__cdecl* oPerfLoad)();
int WINAPI NoProfiler() { return 0; }
void __cdecl hkPerfLoad() {
    oPerfLoad();
    void** slot = (void**)kPerfGetStatus;
    if (*slot) { *slot = (void*)NoProfiler; Log("rdoc: LP2's anti-PIX check (D3DPERF_GetStatus at 0x018DE7D0) answered with 0"); }
}

}  // namespace

bool RdocLoaded() { return g_api != nullptr; }

void RdocInstall() {
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    if (GetPrivateProfileIntW(L"Dev", L"RenderDoc", 0, ini.c_str()) == 0) return;
    std::wstring inst = g_gameDir.substr(g_gameDir.find_last_of(L"\\/") + 1);
    if (!_wcsicmp(inst.c_str(), L"LP2")) {
        Log("rdoc: [Dev] RenderDoc=1 ignored: game\\LP2 is Chris's copy (test copies only)");
        return;
    }
    wchar_t path[MAX_PATH] = L"";
    GetPrivateProfileStringW(L"Dev", L"RenderDocPath", L"", path, MAX_PATH, ini.c_str());
    std::wstring dll = path;
    if (dll.empty()) {  // <project>\tools\renderdoc\RenderDoc_1.47_64\x86\renderdoc.dll (game copies are <project>\game\<copy>)
        std::wstring root = g_gameDir.substr(0, g_gameDir.find_last_of(L"\\/"));
        root = root.substr(0, root.find_last_of(L"\\/"));
        dll = root + L"\\tools\\renderdoc\\RenderDoc_1.47_64\\x86\\renderdoc.dll";
    }
    g_dll = Narrow(dll);
    if (GetFileAttributesW(dll.c_str()) == INVALID_FILE_ATTRIBUTES) { Log("rdoc: ERROR: %s not found; RenderDoc off", g_dll.c_str()); return; }
    if (GetModuleHandleW(L"renderdoc.dll")) Log("rdoc: renderdoc.dll is already in the process (injected?)");

    // the two things RenderDoc would do by itself while it loads: start a console process, listen on all interfaces
    g_loaderThread = GetCurrentThreadId();
    HMODULE k32 = GetModuleHandleW(L"kernel32.dll"), kb = GetModuleHandleW(L"kernelbase.dll");
    HMODULE ws = LoadLibraryW(L"ws2_32.dll");
    TmpHook((void*)GetProcAddress(k32, "CreateProcessW"), (void*)hkCpwK32, (void**)&oCpwK32);
    if (kb) TmpHook((void*)GetProcAddress(kb, "CreateProcessW"), (void*)hkCpwKb, (void**)&oCpwKb);
    TmpHook((void*)GetProcAddress(k32, "CreateProcessA"), (void*)hkCpaK32, (void**)&oCpaK32);
    if (kb) TmpHook((void*)GetProcAddress(kb, "CreateProcessA"), (void*)hkCpaKb, (void**)&oCpaKb);
    if (ws) TmpHook((void*)GetProcAddress(ws, "bind"), (void*)hkBind, (void**)&oBind);
    DWORD t0 = GetTickCount();
    g_mod = LoadLibraryExW(dll.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    DWORD loadMs = GetTickCount() - t0;
    TmpUnhookAll();
    g_loaderThread = 0;
    if (!g_mod) { Log("rdoc: ERROR: LoadLibrary(%s) failed (%lu)", g_dll.c_str(), GetLastError()); return; }
    Log("rdoc: renderdoc.dll loaded in %lu ms from %s; refused while loading: %s; listen sockets moved to 127.0.0.1: %d",
        loadMs, g_dll.c_str(), g_refused.empty() ? "nothing" : g_refused.c_str(), g_bindFixed);

    auto getApi = (int(__cdecl*)(int, void**))GetProcAddress(g_mod, "RENDERDOC_GetAPI");
    RdocApi* api = nullptr;
    if (!getApi || !getApi(kApi_1_6_0, (void**)&api) || !api) { Log("rdoc: ERROR: RENDERDOC_GetAPI(1.6.0) failed"); return; }
    api->UnloadCrashHandler();                 // no breakpad in the game
    api->SetCaptureKeys(nullptr, 0);           // never reacts to F12 / PrtScn (Chris's keys)
    api->SetFocusToggleKeys(nullptr, 0);
    api->MaskOverlayBits(0, 0);                // no overlay in frames or door shots
    api->SetCaptureOptionU32(kOptCaptureCallstacks, 0);  // our dbghelp use would spoil them anyway
    api->SetCaptureOptionU32(kOptCallstacksOnlyActions, 0);
    api->SetCaptureOptionU32(kOptAPIValidation, 0);
    api->SetCaptureOptionU32(kOptDelayForDebugger, 0);
    api->SetCaptureOptionU32(kOptHookIntoChildren, 0);
    api->SetCaptureOptionU32(kOptDebugOutputMute, 1);
    std::wstring dir = g_gameDir + L"\\shots\\rdc";
    CreateDirectoryW((g_gameDir + L"\\shots").c_str(), nullptr);
    CreateDirectoryW(dir.c_str(), nullptr);
    g_dir = Narrow(dir);
    api->SetCaptureFilePathTemplate((g_dir + "\\lp2").c_str());
    int ma = 0, mi = 0, pa = 0;
    api->GetAPIVersion(&ma, &mi, &pa);
    g_api = api;
    HookCode((void*)kPerfLoad, (void*)hkPerfLoad, (void**)&oPerfLoad, "D3DPERF loader 0x004934D0 (rdoc: anti-PIX check off)");
    Log("rdoc: in-app API %d.%d.%d ready: capture keys, focus keys, overlay, callstacks, validation off; captures -> %s "
        "(door: rdoc capture [name])", ma, mi, pa, g_dir.c_str());
}

bool RdocHookCreateDevice(void* detour, void** original) {
    if (!g_api) return false;
    void* cur = IatSlotValue(GetModuleHandleW(nullptr), "d3d11.dll", "D3D11CreateDeviceAndSwapChain");
    HMODULE owner = nullptr;
    if (cur) GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                (LPCWSTR)cur, &owner);
    if (!cur || owner != g_mod) {
        Log("rdoc: WARNING: the exe's D3D11CreateDeviceAndSwapChain import (%p) is not RenderDoc's; import hook as usual", cur);
        return false;
    }
    return HookCode(cur, detour, original, "D3D11CreateDeviceAndSwapChain (RenderDoc's hook, rdoc)");
}

door::Json RdocCommand(const std::vector<std::string>& args) {
    using door::Json;
    auto arg = [&](size_t i) { return i < args.size() ? args[i] : std::string(); };
    std::string sub = Lc(arg(0));
    Json j = Json::Object();
    if (sub.empty() || sub == "status") {
        j["ok"] = true;
        j["loaded"] = g_api != nullptr;
        j["dll"] = g_dll;
        if (g_api) {
            int ma = 0, mi = 0, pa = 0;
            g_api->GetAPIVersion(&ma, &mi, &pa);
            char v[32];
            _snprintf_s(v, _TRUNCATE, "%d.%d.%d", ma, mi, pa);
            j["api"] = v;
            j["captures"] = (unsigned)g_api->GetNumCaptures();
            j["folder"] = g_dir;
            j["last"] = g_last;
            j["capturing"] = g_api->IsFrameCapturing() != 0;
            j["uiConnected"] = g_api->IsTargetControlConnected() != 0;
        } else {
            j["note"] = "off: set [Dev] RenderDoc=1 in this copy's LPC.ini and restart it (never game\\LP2)";
        }
        return j;
    }
    if (sub != "capture") { j["ok"] = false; j["error"] = "rdoc status | rdoc capture [name] [frames 1-10]"; return j; }
    if (!g_api) { j["ok"] = false; j["error"] = "RenderDoc is not loaded in this copy ([Dev] RenderDoc=1, then restart)"; return j; }
    bool expected = false;
    if (!g_busy.compare_exchange_strong(expected, true)) { j["ok"] = false; j["error"] = "a capture is already running"; return j; }
    std::lock_guard<std::mutex> lk(g_captureLock);
    std::string name = SafeName(arg(1));
    int frames = args.size() > 2 ? atoi(arg(2).c_str()) : 1;
    if (frames < 1) frames = 1;
    if (frames > 10) frames = 10;
    uint32_t n0 = g_api->GetNumCaptures();
    DWORD t0 = GetTickCount();
    if (frames == 1) g_api->TriggerCapture(); else g_api->TriggerMultiFrameCapture((uint32_t)frames);
    while (g_api->GetNumCaptures() < n0 + (uint32_t)frames && GetTickCount() - t0 < 45000) Sleep(20);
    uint32_t got = g_api->GetNumCaptures() - n0;
    Json files = Json::Array();
    for (uint32_t k = 0; k < got; k++) {
        std::string p = CapturePath(n0 + k);
        if (!name.empty() && !p.empty()) {
            std::string to = g_dir + "\\" + name + (got > 1 ? "_" + std::to_string(k) : std::string()) + ".rdc";
            if (GetFileAttributesA(to.c_str()) != INVALID_FILE_ATTRIBUTES) {  // keep the old one: add the time
                SYSTEMTIME st; GetLocalTime(&st);
                char b[32]; _snprintf_s(b, _TRUNCATE, "_%02d%02d%02d", st.wHour, st.wMinute, st.wSecond);
                to = to.substr(0, to.size() - 4) + b + ".rdc";
            }
            for (int tries = 0; tries < 50 && !MoveFileA(p.c_str(), to.c_str()); tries++) Sleep(100);  // still being closed
            if (GetFileAttributesA(to.c_str()) != INVALID_FILE_ATTRIBUTES) p = to;
        }
        Json f = Json::Object();
        f["file"] = p;
        f["mb"] = FileMB(p);
        files.push(f);
        g_last = p;
        Log("rdoc: capture %u -> %s (%.1f MB, %.1f s after the request)", n0 + k, p.c_str(), FileMB(p), (GetTickCount() - t0) / 1000.0);
    }
    g_busy = false;
    if (got < (uint32_t)frames) {
        j["ok"] = false;
        j["error"] = got ? "only part of the captures arrived within 45 s" : "no capture within 45 s (no Present? minimised?)";
        j["files"] = files;
        return j;
    }
    j["ok"] = true;
    j["files"] = files;
    j["seconds"] = (GetTickCount() - t0) / 1000.0;
    j["note"] = "export headless: python work\\tools\\rdoc_export.py <file.rdc> (notes\\tool-scout.md)";
    return j;
}

#else  // LPC_NO_DOOR: the shell build has no RenderDoc

void RdocInstall() {}
bool RdocLoaded() { return false; }
bool RdocHookCreateDevice(void*, void**) { return false; }
door::Json RdocCommand(const std::vector<std::string>&) {
    door::Json j = door::Json::Object(); j["ok"] = false; j["error"] = "no RenderDoc in this build"; return j;
}

#endif
