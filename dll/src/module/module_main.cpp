// lpc_game.dll entry points (split build only): start / stop / symbol table / build stamp. See module_api.h.
#include "../lpc.h"
#include "module_api.h"
#include "../feel/feel.h"
#include "../rebuild/rebuild.h"
#include <cstring>
#include <deque>
#include <string>

extern const LpcHostApi* g_host;  // module_shim.cpp

#ifdef LPC_BAD_MODULE
// Deliberately broken build for the rollback test (build.bat <out> split bad): a camera parameter getter that the
// game calls ~230 times a second from two threads (watched 2026-11-02) gets a detour that writes through a null
// pointer. The host must resume each fault in the game's original function and roll the swap back.
static void* oBad;
static void __fastcall BadDetour(void*, void*) { *(volatile int*)nullptr = 0xBAD; }
#endif

// ---- flat (C-type) wrappers for the host, so no std:: object crosses the seam
static int SwitchList(rb::SwitchInfo* out, int max) {
    std::vector<rb::SwitchInfo> v = rb::Switches();
    int n = 0;
    for (auto& s : v) if (n < max) out[n++] = s;
    return (int)v.size();
}
static bool SwitchSet(const char* name, bool use, char* before, int beforeLen, char* why, int whyLen) {
    std::string b, w;
    bool ok = rb::Switch(name, use, &b, &w);
    strncpy_s(before, beforeLen, b.c_str(), _TRUNCATE);
    strncpy_s(why, whyLen, w.c_str(), _TRUNCATE);
    return ok;
}
static void* CameraIfFresh() { return rb::CameraIfFresh(); }
static void* CameraAny() { return rb::Camera(); }
static void LogCameraState() { rb::LogCameraState(); }
static void NoteFrame() { rb::NoteFrame(); }   // Turbo3 2026-12-23
static void LoadFeel() { feel::LoadSettings(); }

struct Sym { const char* name; void* fn; };
static const Sym kSyms[] = {
    {"DevPosition", (void*)&DevPosition},
    {"DevEnabled", (void*)&DevEnabled},
    {"DevFly", (void*)&DevFly},
    {"DevSetFly", (void*)&DevSetFly},
    {"DevSpeedLevel", (void*)&DevSpeedLevel},
    {"DevSetSpeedLevel", (void*)&DevSetSpeedLevel},
    {"DevTeleported", (void*)&DevTeleported},
    {"PartyRead", (void*)&PartyRead},
    {"PartyEngageGet", (void*)&PartyEngageGet},   // Squad 2026-11-02
    {"PartyEngageSet", (void*)&PartyEngageSet},
    {"PartyGatherAcross", (void*)&PartyGatherAcross},   // Roar4 2026-12-22
    {"rb::CameraIfFresh", (void*)&CameraIfFresh},
    {"rb::Camera", (void*)&CameraAny},
    {"rb::LogCameraState", (void*)&LogCameraState},
    {"rb::NoteFrame", (void*)&NoteFrame},
    {"rb::SwitchList", (void*)&SwitchList},
    {"rb::SwitchSet", (void*)&SwitchSet},
    {"feel::LoadSettings", (void*)&LoadFeel},
};

extern "C" __declspec(dllexport) void* __cdecl LpcModuleSym(const char* name) {
    for (auto& s : kSyms) if (!strcmp(s.name, name)) return s.fn;
    return nullptr;
}

extern "C" __declspec(dllexport) const char* __cdecl LpcModuleInfo() {
#ifdef LPC_BAD_MODULE
    return "lpc_game.dll " __DATE__ " " __TIME__ " (LPC_BAD_MODULE: deliberately faulting test build)";
#else
    return "lpc_game.dll " __DATE__ " " __TIME__;
#endif
}

extern "C" __declspec(dllexport) int __cdecl LpcModuleStart(const LpcHostApi* host, char* why, int whyLen) {
    if (!host || host->abi != kLpcModuleAbi) {
        _snprintf_s(why, whyLen, _TRUNCATE, "module ABI %d, host ABI %d: rebuild both (restart)", kLpcModuleAbi, host ? host->abi : -1);
        return 0;
    }
    if (host->feelSettingsSize != (int)sizeof(feel::Settings)) {
        _snprintf_s(why, whyLen, _TRUNCATE, "feel::Settings is %d bytes here, %d in the host: the struct changed, restart with a new host",
                    (int)sizeof(feel::Settings), host->feelSettingsSize);
        return 0;
    }
    g_host = host;
    g_gameDir = host->gameDir;
    // same order as the single DLL's Init(): feel, dev (before rb::InstallAll, which hooks the camera update), party
    FeelInstall();
    DevInstall();
    PartyInstall();
    rb::InstallAll();
#ifdef LPC_BAD_MODULE
    HookCode((void*)0x008DF1C0, (void*)BadDetour, &oBad, "LPC_BAD_MODULE: faulting detour on 0x008DF1C0");
#endif
    // state handed over from the previous module (dev fly / speed level)
    using Stash_t = int(__cdecl*)(const char*, int*, int);
    if (auto stash = (Stash_t)host->sym("Stash")) {
        int v;
        if (stash("dev.fly", &v, 0)) DevSetFly(v != 0);
        if (stash("dev.speed", &v, 0)) DevSetSpeedLevel(v);
    }
    Log("module: %s started", LpcModuleInfo());
    return 1;
}

extern "C" __declspec(dllexport) void __cdecl LpcModuleStop() {
    using Stash_t = int(__cdecl*)(const char*, int*, int);
    // only a module that ran gameplay frames hands its state on (one that faulted at once never applied the stash
    // it was given: dev fly requests apply at the next camera update)
    if (auto stash = g_host && rb::CameraIfFresh() ? (Stash_t)g_host->sym("Stash") : nullptr) {
        int v = DevFly() ? 1 : 0;
        stash("dev.fly", &v, 1);
        v = DevSpeedLevel();
        stash("dev.speed", &v, 1);
    }
    rb::Shutdown();
    Log("module: stopped");
}


BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) DisableThreadLibraryCalls(inst);
    return TRUE;
}
