// The seam between the host (dinput8.dll: proxy, MinHook, door, crash, log, overlay/UI, Warp, LP1 loading) and the
// hot-swappable feature module (lpc_game.dll: rebuilt functions, feel hooks, dev fly/speed, party). Split build only
// (build.bat <out> split). Notes: notes\door.md "Hot-swappable module".
//
// Calls across the seam go by name: each side keeps a table name -> function and the other side looks names up once
// (module_shim.cpp / host_forward.cpp). Feature files don't change: in lpc_game.dll, Log / HookCode / OverlayOpen ...
// are small shims that call the host; in the host, DevPosition / PartyRead / rb::Camera ... call the module (guarded,
// counted, with a default when no module is loaded).
#pragma once
#include <windows.h>

constexpr int kLpcModuleAbi = 3;  // bump when a shared struct or a shim signature changes (needs a restart)

struct LpcHostApi {
    int abi;
    void* (*sym)(const char* name);  // host function by name (null = unknown)
    const wchar_t* gameDir;
    int feelSettingsSize;            // sizeof(feel::Settings) in the host: the module refuses to start on a mismatch
};

// exported by lpc_game.dll
using LpcModuleStart_t = int(__cdecl*)(const LpcHostApi* host, char* why, int whyLen);  // 1 = started
using LpcModuleStop_t = void(__cdecl*)();                                             // stop threads, hand state over
using LpcModuleSym_t = void*(__cdecl*)(const char* name);                              // module function by name
using LpcModuleInfo_t = const char*(__cdecl*)();                                       // build stamp

// host: lpc_game.dll's hooks go through host-owned slots (module\modhost.cpp)
bool HostHookSlot(void* target, void* detour, void** original, const char* what);
