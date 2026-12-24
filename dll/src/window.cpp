// Main window and display mode.
//  - title "Lost Planet Combined" (step 1)
//  - LPC.ini [Display] Mode / Resolution (step 4):
//      Borderless: the game is told FullScreen=OFF and Resolution=<desktop or LPC value> (Config.ini reads are
//                  intercepted; those two keys are never written back), the window is a WS_POPUP covering the
//                  monitor, the swapchain stays windowed, DXGI alt-enter is off, and SetFullscreenState(TRUE) /
//                  ResizeTarget are ignored. Alt-tab is then an ordinary window switch.
//      Windowed:   FullScreen=OFF, the game's own captioned window; ResizeTarget ignored.
//      Fullscreen: the game's exclusive mode; ResizeTarget gets RefreshRate 0 so DXGI picks a mode that exists
//                  (the "Fatal error" was DXGI_ERROR_NOT_FOUND from ResizeTarget with a 48 Hz mode).
#include "lpc.h"
#include "dev/debugkit.h"  // DebugKit 2026-11-29
#include <d3d11.h>
#include <dxgi.h>
#include "dev/rdoc.h"  // Rig 2026-11-24: RenderDoc in test copies
#include <cstdio>

static HWND g_mainWnd;
static RECT g_mon;  // monitor rectangle for borderless

static bool Borderless() { return g_cfg.mode == DisplayMode::Borderless; }

static void TargetSize(int* w, int* h) {
    if (g_cfg.resW) { *w = g_cfg.resW; *h = g_cfg.resH; }
    else { *w = g_mon.right - g_mon.left; *h = g_mon.bottom - g_mon.top; }
}

// ---------------------------------------------------------------- window
using CreateWindowExW_t = HWND(WINAPI*)(DWORD, LPCWSTR, LPCWSTR, DWORD, int, int, int, int, HWND, HMENU, HINSTANCE, LPVOID);
static CreateWindowExW_t oCreateWindowExW;
using SetWindowLongA_t = LONG(WINAPI*)(HWND, int, LONG);
static SetWindowLongA_t oSetWindowLongA;
using SetWindowPos_t = BOOL(WINAPI*)(HWND, HWND, int, int, int, int, UINT);
static SetWindowPos_t oSetWindowPos;

static HWND WINAPI hkCreateWindowExW(DWORD ex, LPCWSTR cls, LPCWSTR title, DWORD style, int x, int y, int w, int h,
                                     HWND parent, HMENU menu, HINSTANCE inst, LPVOID param) {
    bool main = !g_mainWnd && !parent && !(style & WS_CHILD);
    if (main) {
        title = L"Lost Planet Combined";
        Log("main window requested: style 0x%08lX pos %d,%d size %dx%d", style, x, y, w, h);
        if (Borderless()) {
            style = (style & WS_VISIBLE) | WS_POPUP;
            x = g_mon.left; y = g_mon.top; w = g_mon.right - g_mon.left; h = g_mon.bottom - g_mon.top;
        }
    }
    HWND r = oCreateWindowExW(ex, cls, title, style, x, y, w, h, parent, menu, inst, param);
    if (main && r) {
        g_mainWnd = r;
        Log("main window %p created: style 0x%08lX pos %d,%d size %dx%d", r, style, x, y, w, h);
    }
    return r;
}

static LONG WINAPI hkSetWindowLongA(HWND h, int idx, LONG v) {
    if (h == g_mainWnd && idx == GWL_STYLE && Borderless()) {
        LONG want = (v & WS_VISIBLE) | WS_POPUP;
        if (v != want) Log("window style 0x%08lX -> 0x%08lX (borderless)", v, want);
        v = want;
    }
    return oSetWindowLongA(h, idx, v);
}

static BOOL WINAPI hkSetWindowPos(HWND h, HWND after, int x, int y, int cx, int cy, UINT flags) {
    if (h == g_mainWnd && Borderless()) {
        x = g_mon.left; y = g_mon.top; cx = g_mon.right - g_mon.left; cy = g_mon.bottom - g_mon.top;
        flags &= ~(SWP_NOMOVE | SWP_NOSIZE);
        if (after == HWND_TOPMOST) after = HWND_NOTOPMOST;  // a topmost window fights alt-tab
    }
    return oSetWindowPos(h, after, x, y, cx, cy, flags);
}

// ---------------------------------------------------------------- Config.ini overrides
using GetPPS_t = DWORD(WINAPI*)(LPCSTR, LPCSTR, LPCSTR, LPSTR, DWORD, LPCSTR);
static GetPPS_t oGetPrivateProfileStringA;
using WritePPS_t = BOOL(WINAPI*)(LPCSTR, LPCSTR, LPCSTR, LPCSTR);
static WritePPS_t oWritePrivateProfileStringA;

static bool IsGameConfig(LPCSTR file) {
    if (!file) return false;
    size_t n = strlen(file);
    return n >= 10 && !_stricmp(file + n - 10, "config.ini");
}

// the value we force for DISPLAY/<key>, or nullptr to leave the game's
static const char* Override(LPCSTR sec, LPCSTR key) {
    static char res[32];
    if (!sec || !key || _stricmp(sec, "DISPLAY")) return nullptr;
    if (!_stricmp(key, "FullScreen"))
        return g_cfg.mode == DisplayMode::Fullscreen ? nullptr : "OFF";
    if (!_stricmp(key, "Resolution") && !g_cfg.resGame && (Borderless() || g_cfg.resW)) {
        int w, h;
        TargetSize(&w, &h);
        sprintf_s(res, "%dx%d", w, h);
        return res;
    }
    return nullptr;
}

static DWORD WINAPI hkGetPrivateProfileStringA(LPCSTR sec, LPCSTR key, LPCSTR def, LPSTR out, DWORD size, LPCSTR file) {
    if (IsGameConfig(file)) {
        if (const char* v = Override(sec, key)) {
            char game[64] = "";
            oGetPrivateProfileStringA(sec, key, "", game, sizeof(game), file);
            strncpy_s(out, size, v, _TRUNCATE);
            Log("Config.ini [%s] %s: game has '%s', using '%s'", sec, key, game, v);
            return (DWORD)strlen(out);
        }
    }
    return oGetPrivateProfileStringA(sec, key, def, out, size, file);
}

static BOOL WINAPI hkWritePrivateProfileStringA(LPCSTR sec, LPCSTR key, LPCSTR val, LPCSTR file) {
    if (IsGameConfig(file) && Override(sec, key)) {
        Log("Config.ini [%s] %s='%s' not written (LPC.ini controls it)", sec, key, val ? val : "");
        return TRUE;
    }
    return oWritePrivateProfileStringA(sec, key, val, file);
}

// ---------------------------------------------------------------- DXGI / D3D11
using SetFullscreenState_t = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*, BOOL, IDXGIOutput*);
static SetFullscreenState_t oSetFullscreenState;
using ResizeTarget_t = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*, const DXGI_MODE_DESC*);
static ResizeTarget_t oResizeTarget;
using ResizeBuffers_t = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*, UINT, UINT, UINT, DXGI_FORMAT, UINT);
static ResizeBuffers_t oResizeBuffers;
using CreateDevSC_t = HRESULT(WINAPI*)(IDXGIAdapter*, D3D_DRIVER_TYPE, HMODULE, UINT, const D3D_FEATURE_LEVEL*, UINT, UINT,
                                       const DXGI_SWAP_CHAIN_DESC*, IDXGISwapChain**, ID3D11Device**, D3D_FEATURE_LEVEL*,
                                       ID3D11DeviceContext**);
static CreateDevSC_t oCreateDevSC;

static HRESULT STDMETHODCALLTYPE hkSetFullscreenState(IDXGISwapChain* sc, BOOL full, IDXGIOutput* out) {
    if (full && g_cfg.mode != DisplayMode::Fullscreen) {
        Log("SetFullscreenState(TRUE) ignored (%s)", Borderless() ? "borderless" : "windowed");
        return S_OK;
    }
    HRESULT hr = oSetFullscreenState(sc, full, out);
    Log("SetFullscreenState(%d) -> 0x%08lX", full, hr);
    return hr;
}

static HRESULT STDMETHODCALLTYPE hkResizeTarget(IDXGISwapChain* sc, const DXGI_MODE_DESC* d) {
    if (g_cfg.mode != DisplayMode::Fullscreen) {
        Log("ResizeTarget(%ux%u @ %u/%u) ignored (window managed by LPC)", d->Width, d->Height,
            d->RefreshRate.Numerator, d->RefreshRate.Denominator);
        return S_OK;
    }
    DXGI_MODE_DESC m = *d;
    m.RefreshRate.Numerator = m.RefreshRate.Denominator = 0;  // let DXGI pick a rate the output supports
    HRESULT hr = oResizeTarget(sc, &m);
    Log("ResizeTarget(%ux%u, game asked %u/%u Hz, sent 0) -> 0x%08lX", m.Width, m.Height,
        d->RefreshRate.Numerator, d->RefreshRate.Denominator, hr);
    return hr;
}

static HRESULT STDMETHODCALLTYPE hkResizeBuffers(IDXGISwapChain* sc, UINT n, UINT w, UINT h, DXGI_FORMAT f, UINT fl) {
    HRESULT hr = oResizeBuffers(sc, n, w, h, f, fl);
    Log("ResizeBuffers(%u, %ux%u, fmt %d) -> 0x%08lX", n, w, h, (int)f, hr);
    return hr;
}

void Lp1GlareAttachDevice(IDXGISwapChain* sc);  // lp1_glare.cpp (Room1)
static void HookSwapChain(IDXGISwapChain* sc) {
    void** vt = *(void***)sc;
    static bool done = false;
    if (done) return;
    done = true;
    HookCode(vt[10], (void*)hkSetFullscreenState, (void**)&oSetFullscreenState, "IDXGISwapChain::SetFullscreenState");
    HookCode(vt[13], (void*)hkResizeBuffers, (void**)&oResizeBuffers, "IDXGISwapChain::ResizeBuffers");
    HookCode(vt[14], (void*)hkResizeTarget, (void**)&oResizeTarget, "IDXGISwapChain::ResizeTarget");
}

void Hdr16AttachDevice(IDXGISwapChain* sc);   // hdr16.cpp (Lumen15)
void Lp1Lm7CheckDevice(IDXGISwapChain* sc);   // lp1_lm7.cpp (Look7)
void Lp1MeterAttachDevice(IDXGISwapChain* sc);  // lp1_meter.cpp (Look9)
void Lp1SeaAttachDevice(IDXGISwapChain* sc);  // lp1_sea.cpp (Look7)
void Lp1DemoShadowAttachDevice(IDXGISwapChain* sc);  // lp1_demoshadow.cpp (Cine9)
static HRESULT WINAPI hkD3D11CreateDeviceAndSwapChain(IDXGIAdapter* ad, D3D_DRIVER_TYPE dt, HMODULE sw, UINT flags,
        const D3D_FEATURE_LEVEL* fl, UINT nfl, UINT sdk, const DXGI_SWAP_CHAIN_DESC* desc, IDXGISwapChain** sc,
        ID3D11Device** dev, D3D_FEATURE_LEVEL* got, ID3D11DeviceContext** ctx) {
    DXGI_SWAP_CHAIN_DESC d = {};
    if (desc) {
        d = *desc;
        Log("swapchain requested: %ux%u fmt %d refresh %u/%u windowed %d buffers %u swap effect %d flags 0x%X",
            d.BufferDesc.Width, d.BufferDesc.Height, (int)d.BufferDesc.Format, d.BufferDesc.RefreshRate.Numerator,
            d.BufferDesc.RefreshRate.Denominator, d.Windowed, d.BufferCount, (int)d.SwapEffect, d.Flags);
        if (g_cfg.mode != DisplayMode::Fullscreen && !d.Windowed) { d.Windowed = TRUE; Log("swapchain forced windowed"); }
        desc = &d;
    }
    HRESULT hr = oCreateDevSC(ad, dt, sw, flags, fl, nfl, sdk, desc, sc, dev, got, ctx);
    Log("D3D11CreateDeviceAndSwapChain -> 0x%08lX feature level 0x%X", hr, got ? (int)*got : 0);
    if (SUCCEEDED(hr) && sc && *sc) {
        HookSwapChain(*sc);
        OverlayAttach(*sc);
        Lp1MeterAttachDevice(*sc);  // Look9 2026-12-23: LP1's picture average for the exposure
        Lp1SeaAttachDevice(*sc);  // Look7 2026-12-22: [LP1Look] SeaShader, LP1's water shader on the converted sea
        Lp1DemoShadowAttachDevice(*sc);  // Cine9 2026-12-23: [LP1Test] DemoShadowSoft, LP1 cut-scene shadows
        Lp1Lm7CheckDevice(*sc);  // Look7 2026-12-22: BC7 lightmaps need a feature level 11 GPU
        Hdr16AttachDevice(*sc);  // Lumen15 2026-12-03: HDR scene targets 16-bit float (hdr16.cpp, [Display] HdrFloat16)
        SpikeAttachDevice(*sc);  // DebugKit 2026-11-29: D3D11 Create* counts / time for the spike watch ([Dev] SpikeWatch)
        Lp1GlareAttachDevice(*sc);  // Room1 2026-12-23: LP1's star filter / soft bloom in its cut-scenes
        IDXGIFactory* f = nullptr;
        if (SUCCEEDED((*sc)->GetParent(__uuidof(IDXGIFactory), (void**)&f)) && f) {
            if (g_cfg.mode != DisplayMode::Fullscreen)
                Log("MakeWindowAssociation(no alt-enter) -> 0x%08lX",
                    f->MakeWindowAssociation(d.OutputWindow, DXGI_MWA_NO_ALT_ENTER | DXGI_MWA_NO_WINDOW_CHANGES));
            f->Release();
        }
    }
    return hr;
}

void WindowInstall() {
    HMONITOR m = MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(m, &mi);
    g_mon = mi.rcMonitor;
    Log("primary monitor %ldx%ld at %ld,%ld", g_mon.right - g_mon.left, g_mon.bottom - g_mon.top, g_mon.left, g_mon.top);

    HMODULE exe = GetModuleHandleW(nullptr);
    HookIat(exe, "USER32.dll", "CreateWindowExW", (void*)hkCreateWindowExW, (void**)&oCreateWindowExW);
    HookIat(exe, "USER32.dll", "SetWindowLongA", (void*)hkSetWindowLongA, (void**)&oSetWindowLongA);
    HookIat(exe, "USER32.dll", "SetWindowPos", (void*)hkSetWindowPos, (void**)&oSetWindowPos);
    HookIat(exe, "KERNEL32.dll", "GetPrivateProfileStringA", (void*)hkGetPrivateProfileStringA, (void**)&oGetPrivateProfileStringA);
    HookIat(exe, "KERNEL32.dll", "WritePrivateProfileStringA", (void*)hkWritePrivateProfileStringA, (void**)&oWritePrivateProfileStringA);
    // RenderDoc (dev\rdoc.cpp) re-patches this import slot on every LoadLibrary, so with it loaded we hook its hook
    if (!RdocHookCreateDevice((void*)hkD3D11CreateDeviceAndSwapChain, (void**)&oCreateDevSC))
        HookIat(exe, "d3d11.dll", "D3D11CreateDeviceAndSwapChain", (void*)hkD3D11CreateDeviceAndSwapChain, (void**)&oCreateDevSC);
}
