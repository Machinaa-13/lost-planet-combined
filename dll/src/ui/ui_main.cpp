// UI module entry points (see ui.h).
#include "ui_internal.h"
#include "../feel/feel.h"
#include "../door/door.h"  // DoorEnabled (Lens 2026-11-02)
#include <dxgi.h>
#include <d3d11.h>

namespace ui {
bool g_enabled;
}
using namespace ui;

bool UiEnabled() { return g_enabled; }

void UiInstall() {
    if (IniStr(L"UI", L"NewMenus", "").empty()) IniWrite(L"UI", L"NewMenus", "1");  // make the switch visible in LPC.ini
    g_enabled = IniInt(L"UI", L"NewMenus", 1) != 0;
    Log("ui: new menus %s ([UI] NewMenus)", g_enabled ? "on" : "off");
    if (!g_enabled) {
        if (DoorEnabled()) GameInstall();  // Lens 2026-11-02: the Flash-draw hook for door shot.hideHud (title hook checks g_enabled)
        return;
    }
    GameInit();
    GameInstall();
    InputInstall();
    MenuSetBlurHooked(feel::g_set.blurOff);  // FeelInstall ran before us
}

// Windows' own cursor over the game window (Chris, 2026-11-02: "two mouses" in our menu: ours is drawn from raw
// mouse movement, the system arrow moved on its own). While our menu or the F11 overlay is up, the window class gets
// no cursor, so Windows draws none over the window; restored afterwards. Takes effect on the next mouse move.
static HWND g_wnd;
static void SystemCursorHidden(bool hide) {
    static bool hidden;
    static LONG_PTR saved;
    if (hide == hidden || !g_wnd) return;
    if (hide) {
        saved = GetClassLongPtrW(g_wnd, GCLP_HCURSOR);
        SetClassLongPtrW(g_wnd, GCLP_HCURSOR, 0);
        SetCursor(nullptr);
    } else {
        SetClassLongPtrW(g_wnd, GCLP_HCURSOR, saved);
        SetCursor((HCURSOR)saved);
    }
    hidden = hide;
}

bool UiVisible() {
    if (!g_enabled) return false;
    bool on = InTitle() || StartStatus(nullptr) == StartState::Running;
    SetHideFlash(on);
    SetCapture(on);
    SystemCursorHidden(on || OverlayOpen());
    return on || MenuWantsFrame();
}

void UiDraw(IDXGISwapChain* sc) {
    if (!g_enabled) return;
    static LARGE_INTEGER freq, last;
    if (!freq.QuadPart) { QueryPerformanceFrequency(&freq); QueryPerformanceCounter(&last); }
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    float dt = (float)(now.QuadPart - last.QuadPart) / (float)freq.QuadPart;
    last = now;
    if (dt <= 0.f || dt > 0.25f) dt = 1.f / 60.f;
    DXGI_SWAP_CHAIN_DESC d;
    if (FAILED(sc->GetDesc(&d))) return;
    g_wnd = d.OutputWindow;
    static bool devSet;
    if (!devSet) {
        ID3D11Device* dev = nullptr;
        if (SUCCEEDED(sc->GetDevice(__uuidof(ID3D11Device), (void**)&dev))) { PicturesSetDevice(dev); dev->Release(); devSet = true; }
    }
    float W = (float)d.BufferDesc.Width, H = (float)d.BufferDesc.Height;
    bool starting = StartStatus(nullptr) == StartState::Running;
    if (InTitle() && !starting) BackdropCapture(sc, true);  // the title video, fresh every frame
    else if (starting) BackdropCapture(sc, false);          // keep the last title frame behind the loading panel
    InputFrame in;
    if (!OverlayOpen()) InputBegin(W, H, dt, &in);
    MenuFrame(ImGui::GetBackgroundDrawList(), W, H, dt, in);
}
