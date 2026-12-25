// lpc_game.dll side of the seam: the host functions the module's feature files call, as small shims that look the
// host function up by name (module_api.h). Split build only. Add a line here (and to modhost.cpp's kHostSyms) when
// a module file starts calling another host function; the linker names it.
#include "../lpc.h"
#include "module_api.h"
#include "../feel/feel.h"
#include <cstdarg>
#include <cstdio>

const LpcHostApi* g_host;
std::wstring g_gameDir;

static void* H(const char* name) { return g_host ? g_host->sym(name) : nullptr; }
// looked up once per call site (host functions never move while this module is loaded)
#define HOSTFN(name, ...) using F_ = __VA_ARGS__; static F_ f = nullptr; if (!f) f = (F_)H(name)

void Log(const char* fmt, ...) {
    char buf[2000];
    va_list a;
    va_start(a, fmt);
    _vsnprintf_s(buf, _TRUNCATE, fmt, a);
    va_end(a);
    HOSTFN("LogLine", void(__cdecl*)(const char*));
    if (f) f(buf);
}

bool HookCode(void* target, void* detour, void** original, const char* what) {
    HOSTFN("HostHookSlot", bool(__cdecl*)(void*, void*, void**, const char*));
    return f && f(target, detour, original, what);
}

bool OverlayOpen() { HOSTFN("OverlayOpen", bool(__cdecl*)()); return f && f(); }
bool Lp1DemoBlurAllowed(void* self) { HOSTFN("Lp1DemoBlurAllowed", bool(__cdecl*)(void*)); return f && f(self); }   // Cine9 2026-12-02
bool DoorEnabled() { HOSTFN("DoorEnabled", bool(__cdecl*)()); return f && f(); }
const char* CurrentScene() { HOSTFN("CurrentScene", const char*(__cdecl*)()); return f ? f() : ""; }
const char* CurrentArea() { HOSTFN("CurrentArea", const char*(__cdecl*)()); return f ? f() : ""; }

// Foes 2026-12-02: swapmove.cpp's action-request veto lives in the host (lp1\lp1_akreact.cpp)
bool HostSetActVeto(BYTE* u, int mode, int step, void* caller) {
    HOSTFN("HostSetActVeto", bool(__cdecl*)(BYTE*, int, int, void*));
    return f && f(u, mode, step, caller);
}

const char* SymbolNear(DWORD addr, DWORD* offset) {
    HOSTFN("SymbolNear", const char*(__cdecl*)(DWORD, DWORD*));
    return f ? f(addr, offset) : nullptr;
}
bool RedirectAlways(const char* cls, const char* path) {
    HOSTFN("RedirectAlways", bool(__cdecl*)(const char*, const char*));
    return f && f(cls, path);
}
// LiveUnit 2026-11-30: campaign areas exited so far (dev\warp.cpp), for LiveUnit (liveunit.h) in module files. 0 before
// the host is known: a LiveUnit then never goes stale by area, its vtable / flags / move-line checks still apply.
unsigned AreaExitCount() { HOSTFN("AreaExitCount", unsigned(__cdecl*)()); return f ? f() : 0; }
// Starthang 2026-12-24: the host's hook / suspend lock (hooks.cpp) for feel\sprint.cpp's watchpoint thread
bool LpcSuspendTryFor(DWORD ms) { HOSTFN("LpcSuspendTryFor", bool(__cdecl*)(DWORD)); return f && f(ms); }
void LpcSuspendDone() { HOSTFN("LpcSuspendDone", void(__cdecl*)()); if (f) f(); }

// host features the camera update (rebuild.cpp) drives
void CheatsFrame(void* c) { HOSTFN("CheatsFrame", void(__cdecl*)(void*)); if (f) f(c); }
void FreeCamBefore(void* c) { HOSTFN("FreeCamBefore", void(__cdecl*)(void*)); if (f) f(c); }
void FreeCamAfter(void* c) { HOSTFN("FreeCamAfter", void(__cdecl*)(void*)); if (f) f(c); }
void FreeCamQuakeAfter(void* c) { HOSTFN("FreeCamQuakeAfter", void(__cdecl*)(void*)); if (f) f(c); }   // Crumble6 2026-11-29
void ShotCamFrame(void* c) { HOSTFN("ShotCamFrame", void(__cdecl*)(void*)); if (f) f(c); }
bool CheatGet(const char* n) { HOSTFN("CheatGet", bool(__cdecl*)(const char*)); return f && f(n); }  // dev.cpp: god mode

namespace feel {
Settings& SharedSettings() {
    static Settings fallback;  // only before the host is known (never in practice)
    static Settings* s = nullptr;
    if (!s) { HOSTFN("feel::SharedSettings", Settings*(__cdecl*)()); s = f ? f() : nullptr; }
    return s ? *s : fallback;
}
}  // namespace feel
