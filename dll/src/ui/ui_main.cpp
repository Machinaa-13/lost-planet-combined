// UI module entry points (see ui.h).
#include "ui_internal.h"
#include "../feel/feel.h"
#include <dxgi.h>

namespace ui {
bool g_enabled;
}
using namespace ui;

bool UiEnabled() { return g_enabled; }

void UiInstall() {
    if (IniStr(L"UI", L"NewMenus", "").empty()) IniWrite(L"UI", L"NewMenus", "1");  // make the switch visible in LPC.ini
    g_enabled = IniInt(L"UI", L"NewMenus", 1) != 0;
    Log("ui: new menus %s ([UI] NewMenus)", g_enabled ? "on" : "off");
    if (!g_enabled) return;
    GameInit();
    GameInstall();
    InputInstall();
    MenuSetBlurHooked(feel::g_set.blurOff);  // FeelInstall ran before us
}

bool UiVisible() {
    if (!g_enabled) return false;
    bool on = InTitle() || StartStatus(nullptr) == StartState::Running;
    SetHideFlash(on);
    SetCapture(on);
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
    float W = (float)d.BufferDesc.Width, H = (float)d.BufferDesc.Height;
    bool starting = StartStatus(nullptr) == StartState::Running;
    if (InTitle() && !starting) BackdropCapture(sc, true);  // the title video, fresh every frame
    else if (starting) BackdropCapture(sc, false);          // keep the last title frame behind the loading panel
    InputFrame in;
    if (!OverlayOpen()) InputBegin(W, H, dt, &in);
    MenuFrame(ImGui::GetBackgroundDrawList(), W, H, dt, in);
}
