// Entry point and dinput8.dll proxy. The game imports DirectInput8Create from DINPUT8.dll, so this DLL is
// loaded from the game folder before the exe starts. We forward the dinput8 exports to the real system DLL
// and install our hooks, but only if the exe is the unwrapped 2010-08-03 LP2DX11.exe.
#include "lpc.h"
#include "rebuild/rebuild.h"
#include "feel/feel.h"
#include "dev/quickstart.h"
#include "dev/warp.h"  // Warp
#include "dev/coop.h"  // coopdoor 2026-12-23
#include "dev/cheats.h"  // god mode, infinite T-ENG (lead, job 08)
#include "dev/photo.h"   // photo mode (lead, 2026-11-02)
#include "dev/spawn.h"  // Armory 2026-11-02: spawn weapons / VS / enemies
#include "door/door.h"   // dev door (Keel, job 08)
#include "lp1/mission.h" // Forge 2026-11-02: LP1 mission runtime
#include "mods.h"  // Mods1 2026-12-23: gameplay modifiers
#include "teng_supplier.h"  // Supplier 2026-11-26: T-ENG SUPPLIER host rule
#include "dev/bgcopy.h"  // Gate 2026-11-06: background copies (input gate, no focus grabs)
#include "dev/frametimes.h"  // Smooth 2026-11-06: frame-time recorder
#include "dev/rdoc.h"        // Rig 2026-11-24: [Dev] RenderDoc=1 in test copies
#include "dev/debugkit.h"    // DebugKit 2026-11-29: memory watch, first-chance log, CRT hooks, spike watch, net log
void ModuleHostInit();   // module\modhost.cpp (split build)
#include "ui/ui.h"  // LPC UI
#include "dev/bugreport.h"  // Report 2026-11-29: bug report key (F9)
#include <unknwn.h>
#include "MinHook.h"

static HMODULE g_realDinput8;
static FARPROC Real(const char* name) {
    if (!g_realDinput8) {
        wchar_t path[MAX_PATH];
        GetSystemDirectoryW(path, MAX_PATH);  // a 32-bit process gets SysWOW64 through the redirector
        wcscat_s(path, L"\\dinput8.dll");
        g_realDinput8 = LoadLibraryW(path);
        if (!g_realDinput8) Log("ERROR: could not load real dinput8.dll (%lu)", GetLastError());
    }
    return g_realDinput8 ? GetProcAddress(g_realDinput8, name) : nullptr;
}

extern "C" HRESULT WINAPI LPC_DirectInput8Create(HINSTANCE inst, DWORD ver, REFIID riid, LPVOID* out, LPUNKNOWN outer) {
    using Fn = HRESULT(WINAPI*)(HINSTANCE, DWORD, REFIID, LPVOID*, LPUNKNOWN);
    auto f = (Fn)Real("DirectInput8Create");
    HRESULT hr = f ? f(inst, ver, riid, out, outer) : E_FAIL;
    if (SUCCEEDED(hr) && out && *out) OverlayWrapDirectInput(*out);
    return hr;
}
extern "C" HRESULT WINAPI LPC_DllCanUnloadNow() {
    auto f = (HRESULT(WINAPI*)())Real("DllCanUnloadNow");
    return f ? f() : S_FALSE;
}
extern "C" HRESULT WINAPI LPC_DllGetClassObject(REFCLSID c, REFIID r, LPVOID* p) {
    auto f = (HRESULT(WINAPI*)(REFCLSID, REFIID, LPVOID*))Real("DllGetClassObject");
    return f ? f(c, r, p) : CLASS_E_CLASSNOTAVAILABLE;
}
extern "C" HRESULT WINAPI LPC_DllRegisterServer() { auto f = (HRESULT(WINAPI*)())Real("DllRegisterServer"); return f ? f() : E_FAIL; }
extern "C" HRESULT WINAPI LPC_DllUnregisterServer() { auto f = (HRESULT(WINAPI*)())Real("DllUnregisterServer"); return f ? f() : E_FAIL; }

static std::wstring ExeDir() {
    wchar_t p[MAX_PATH];
    GetModuleFileNameW(nullptr, p, MAX_PATH);
    std::wstring s(p);
    return s.substr(0, s.find_last_of(L"\\/"));
}

static bool ExeMatches(DWORD* ts, DWORD* soi) {
    auto base = (BYTE*)GetModuleHandleW(nullptr);
    auto dos = (IMAGE_DOS_HEADER*)base;
    auto nt = (IMAGE_NT_HEADERS32*)(base + dos->e_lfanew);
    *ts = nt->FileHeader.TimeDateStamp;
    *soi = nt->OptionalHeader.SizeOfImage;
    return *ts == kExeTimestamp && *soi == kExeSizeOfImage;
}

static DWORD WINAPI LateThread(void*) {
    Sleep(8000);  // systems exist by then; log what the game decided
    LogGameState();
    for (int i = 0; i < 360; i++) {  // 30 minutes of camera samples every 5 s (FOV / aspect handling)
        CameraSample();
        rb::LogCameraState();
        Sleep(i < 360 ? 2000 : 5000);
    }
    return 0;
}

static void Init() {
    g_gameDir = ExeDir();
    LogOpen(g_gameDir);
    ConfigLoad();
    FrameTimesInstall();  // Smooth 2026-11-06: frame-time recorder ([Dev] FrameTimes, src\dev\frametimes.cpp)
    DWORD ts = 0, soi = 0;
    bool ok = ExeMatches(&ts, &soi);
    SYSTEMTIME st;
    {
        // exe build time from the PE timestamp
        ULARGE_INTEGER u; u.QuadPart = (ULONGLONG)ts * 10000000ULL + 116444736000000000ULL;
        FILETIME ft{u.LowPart, u.HighPart};
        FileTimeToSystemTime(&ft, &st);
    }
    Log("Lost Planet Combined %s loaded. exe timestamp 0x%08lX (%04d-%02d-%02d %02d:%02d:%02d UTC), SizeOfImage 0x%08lX",
        LPC_VERSION, ts, st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, soi);
    CrashInstall();  // crash logging is safe for any exe
    if (!ok) {
        Log("exe does not match the unwrapped LP2DX11.exe (expected timestamp 0x%08lX, SizeOfImage 0x%08lX): no game hooks installed",
            kExeTimestamp, kExeSizeOfImage);
        return;
    }
    SymbolsLoad(g_gameDir + L"\\LPC.sym");
    MH_STATUS mh = MH_Initialize();  // CrashInstall may already have done it
    if (mh != MH_OK && mh != MH_ERROR_ALREADY_INITIALIZED) { Log("ERROR: MinHook init failed"); return; }
    DebugKitInstall();  // DebugKit 2026-11-29: [Dev] MemWatch / FirstChance / CrtHooks / SpikeWatch / NetLog (src/dev/debugkit.cpp)
    RdocInstall();  // Rig 2026-11-24: RenderDoc before any D3D hook ([Dev] RenderDoc, default 0; never game\LP2)
    LanguageInstall();
    SaveBackupInstall();  // before the game touches its save (savebak.cpp)
    WindowInstall();
    { void MsgLoopInstall(); MsgLoopInstall(); }  // Crash4 2026-12-03: LP2's main loop never waits in GetMessageW ([Window] NonBlockingLoop, src/msgloop.cpp)
    MouseClipInstall();  // Mouse 2026-11-07: one owner of the cursor clip (before BgCopyInstall: bgcopy's hooks sit above ours)
    BgCopyInstall();  // Gate 2026-11-06: [Dev] BackgroundInput / NoActivate (after WindowInstall: chains its imports)
    CameraInstall();
    FilesInstall();
    Lp1RedirectInstall();
    { void Lp1Lm7Install(); Lp1Lm7Install(); }  // Look7 2026-12-22: [LP1Look] SmoothLightmaps, BC7 lightmaps on LP1 stages (src/lp1/lp1_lm7.cpp)
    Lp1HavokInstall();
    Lp1AreaScriptInstall();
    Lp1CharsInstall();  // Kin 2026-11-02: LP1 characters, [LP1Test] Characters=1 (src/lp1/lp1_chars.cpp, notes\lp1-characters.md)
    Lp1MissionInstall();  // Forge 2026-11-02: LP1 mission runtime, [LP1Test] Mission=1 (src/lp1, notes\lp1-missions.md)
    ModsInstall();  // Mods1 2026-12-23: gameplay modifiers, [Rules] EnemySenses .. LifeSteal (src/mods.cpp)
    TengSupplierInstall();  // Supplier 2026-11-26: [Rules] TEngSupplier, the T-ENG Supplier in players' loadouts (src/teng_supplier.cpp)
    IntroInstall();
    { void FpsSafeInstall(); FpsSafeInstall(); }  // Turbo3 2026-12-23: [General] FpsSafe, the exe's fixed values per call follow the frame time (src/fpssafe.cpp)
    { void AreaExitInstall(); AreaExitInstall(); }  // Cine14 2026-12-23: [General] AreaExitSafe, no call into deleted area schedulers (src/areaexit.cpp)
    { void EngagedGuardInstall(); EngagedGuardInstall(); }  // Squad7 2026-12-24: [General] EngagedTargetGuard, no target = not engaged (src/engagedguard.cpp)
    QuickStartInstall();  // LPC.ini [Dev] QuickStart: play the menu path into a level (src/dev)
    DoorInstall();     // dev door ([Dev] Door=1): local control pipe for agents (src/door, notes\door.md)  (before the hooks that ask DoorEnabled)
    { void QuarantineInstall(); QuarantineInstall(); }  // Crash 2026-11-28: [Dev] FreeQuarantine (src/dev/quarantine.cpp): use-after-free finder
    { void HeapGuardInstall(); HeapGuardInstall(); }  // Crash4 2026-12-03: [Dev] HeapGuard (src/dev/heapguard.cpp): overwritten joint / cEfcMotSync vtables caught live
    { void TracerInstall(); TracerInstall(); }  // Tracer 2026-11-29: who started a sound / effect, stale-pointer sweep (src/dev/tracer.cpp; test copies)
    QuickStartDoorInstall();   // Turbo3 2026-12-24: door warp keys (presses in LP2's menus; Door=1 only)
    WarpInstall();
    { void Lp1CoopInstall(); Lp1CoopInstall(); }  // CoopSync 2026-12-23: LP1 missions in co-op, host's stage orders (src/lp1/lp1_coop.cpp)
    CoopInstall();        // coopdoor 2026-12-23: door coop host / join ([Dev] Door=1 only; src/dev/coop.cpp)        // Warp: load a level now (F11 picker, overlay "Load now", API for the main menu) (src/dev)
#ifdef LPC_SPLIT_HOST
    ModuleHostInit();  // split build: lpc_game.dll (feel hooks, dev fly/speed, party, rebuilt functions) from a versioned copy (src/module)
#else
    FeelInstall();     // mouse/camera feel: raw mouse, locked reticle, blur off, quick-turn (src/feel)
    DevInstall();      // before rb::InstallAll, which hooks the camera update the dev tools run in
#endif
    SpawnInstall();    // Armory 2026-11-02: [Dev] spawn weapons / VS / enemies (src/dev/spawn.cpp)
    CheatsInstall();   // [Dev] God / InfiniteEnergy, same camera update (src/dev/cheats.cpp)
    PhotoInstall();    // F11 Photo / [Dev] PhotoKey: free camera, hide HUD / weather / squad (src/dev/photo.cpp)
#ifndef LPC_SPLIT_HOST
    PartyInstall();    // same camera update
#endif
    ShotInstall();     // F12 screenshot (drawn from the overlay's Present hook)
    BugReportInstall();  // Report 2026-11-29: [Dev] ReportKey (F9) bug report -> reports\ (dev\bugreport.cpp)
    UiInstall();       // LPC UI: our front-end menus over the title scene, [UI] NewMenus (src/ui)
    { void ConstructInstall(); ConstructInstall(); }  // Forge1 2026-12-08: [Construct] Enabled=1, map editing mode (src/dev/construct.cpp)
    { void ConstructProfileInstall(); ConstructProfileInstall(); }  // Forge9m 2026-12-22: Construct's EMPTY / MISSION runtime profile + progress block (src/dev/construct_profile.cpp)
    ExposureInstall();  // Expo 2026-11-07: [Display] Exposure / Gamma, Settings > DISPLAY (src/exposure.cpp)
#ifndef LPC_SPLIT_HOST
    rb::InstallAll();  // rebuilt game functions (LPC.ini [Rebuild])
#endif
    CloseHandle(CreateThread(nullptr, 0, LateThread, nullptr, 0, nullptr));
    Log("init done");
}

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(inst);
        Init();
    } else if (reason == DLL_PROCESS_DETACH) {
        Log("process exit");
        MouseClipRelease();  // Mouse 2026-11-07: never leave the desktop's mouse confined to a closed game
    }
    return TRUE;
}
