// UI module entry points (see ui.h).
#include "ui_internal.h"
#include "../feel/feel.h"
#include "../door/door.h"  // DoorEnabled (Lens 2026-11-02)
#include "ui_ingame.h"     // Atrium 2026-11-02
#include "ui_custom.h"     // Tailor 2026-11-02: loadout screen over the customize room
#include "ui_volume.h"     // Volume 2026-11-07
#include "ui_cutscene.h"   // Cine2 2026-11-08: HUD hidden in cut-scenes
#include "ui_intermission.h"  // Flow 2026-11-24: LP1's InterMission screen between missions
#include <dxgi.h>
#include "../dev/construct.h"  // Forge1 2026-12-08
#include <d3d11.h>
#include <cmath>

namespace ui {
bool g_enabled;
}
using namespace ui;

bool UiEnabled() { return g_enabled; }

static void CursorHooksInstall();

void UiInstall() {
    VolumeInstall();  // Volume 2026-11-07: [Audio] volumes (ui_volume.cpp), also with LP2's old menus
    if (IniStr(L"UI", L"NewMenus", "").empty()) IniWrite(L"UI", L"NewMenus", "1");  // make the switch visible in LPC.ini
    g_enabled = IniInt(L"UI", L"NewMenus", 1) != 0;
    Log("ui: new menus %s ([UI] NewMenus)", g_enabled ? "on" : "off");
    if (!g_enabled) {
        if (DoorEnabled()) GameInstall();  // Lens 2026-11-02: the Flash-draw hook for door shot.hideHud (title hook checks g_enabled)
        return;
    }
    ThemeInit();  // MenuTheme2 2026-12-03: menu theme ([UI] Theme)
    GameInit();
    GameInstall();
    EmoteInit();  // Tailor 2026-11-02: emote wheel ([UI] EmoteWheel)
    SideArtInstall();  // Tailor 2026-11-02: LP2's 32:9 side art off under the loadout room (also used by the report)
    HudInstall();  // Vista 2026-11-02: in-game HUD ([UI] NewHud)
    IngameInstall();  // Atrium 2026-11-02: in-game pause menu ([UI] NewPause)
    MusicInstall();   // Chorus 2026-11-02: menu music ([Audio] MenuMusic, ui_music.cpp)
    TitleVideoInstall();  // Reel 2026-11-05: title video per game ([UI] TitleVideo, ui_titlevideo.cpp)
    InputInstall();
    CursorHooksInstall();  // the game's own SetCursor / ShowCursor calls (see SystemCursorHidden)
    MenuSetBlurHooked(feel::g_set.blurOff);  // FeelInstall ran before us
}

// Windows' own cursor over the game window (Chris, 2026-11-02: "two mouses" in our menu: ours is drawn from raw
// mouse movement, the system arrow moved on its own). While our menu or the F11 overlay is up: the window class gets
// no cursor (so DefWindowProc draws none), and the game's own SetCursor / ShowCursor calls are overridden (it sets
// the arrow and shows the cursor itself; v1 with only the class cursor still showed two). Restored afterwards.
static HWND g_wnd;
static volatile bool g_cursorHidden;
using SetCursor_t = HCURSOR(WINAPI*)(HCURSOR);
using ShowCursor_t = int(WINAPI*)(BOOL);
static SetCursor_t oSetCursor = SetCursor;
static ShowCursor_t oShowCursor = ShowCursor;
static HCURSOR WINAPI hkSetCursor(HCURSOR c) { return oSetCursor(g_cursorHidden ? nullptr : c); }
static int WINAPI hkShowCursor(BOOL show) {
    if (g_cursorHidden && show) return -1;  // the game asks for the cursor while our menu is up: keep it hidden
    return oShowCursor(show);
}
static void CursorHooksInstall() {
    HMODULE exe = GetModuleHandleW(nullptr);
    HookIat(exe, "USER32.dll", "SetCursor", (void*)hkSetCursor, (void**)&oSetCursor);
    HookIat(exe, "USER32.dll", "ShowCursor", (void*)hkShowCursor, (void**)&oShowCursor);
}
// v3 (Chris still saw the Windows arrow): cursor visibility belongs to the thread that owns the window, and our
// calls above run on the render thread. So the window is subclassed: WM_SETCURSOR over the client area answers
// "no cursor" while hidden, and the ShowCursor counting runs on the window's thread through a posted message.
static WNDPROC g_oldProc;
static const UINT kCursorMsg = WM_APP + 0x4C7;
static LRESULT CALLBACK CursorWndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    static int shows;  // how many ShowCursor(FALSE) we needed, to give back (window thread only)
    if (msg == WM_SETCURSOR && g_cursorHidden && LOWORD(lp) == HTCLIENT) { oSetCursor(nullptr); return TRUE; }
    if (msg == kCursorMsg) {
        if (wp) { for (shows = 0; shows < 16 && oShowCursor(FALSE) >= 0;) shows++; shows++; oSetCursor(nullptr); }
        else while (shows > 0) { oShowCursor(TRUE); shows--; }
        return 0;
    }
    return CallWindowProcW(g_oldProc, h, msg, wp, lp);
}
static void SystemCursorHidden(bool hide) {
    static bool hidden;
    static LONG_PTR saved;
    if (!g_wnd) return;
    if (!g_oldProc) g_oldProc = (WNDPROC)SetWindowLongPtrW(g_wnd, GWLP_WNDPROC, (LONG_PTR)CursorWndProc);
    if (hide == hidden) return;
    if (hide) {
        saved = GetClassLongPtrW(g_wnd, GCLP_HCURSOR);
        SetClassLongPtrW(g_wnd, GCLP_HCURSOR, 0);
        g_cursorHidden = true;
    } else {
        g_cursorHidden = false;
        SetClassLongPtrW(g_wnd, GCLP_HCURSOR, saved);
    }
    PostMessageW(g_wnd, kCursorMsg, hide ? 1 : 0, 0);
    hidden = hide;
}

bool UiVisible() {
    if (!g_enabled) return false;
    bool on = InTitle() || StartStatus(nullptr) == StartState::Running || CustomInRoom();  // Tailor 2026-11-02: + the customize room
    bool ig = IngameVisible();  // Atrium 2026-11-02: our in-game pause menu (ui_ingame.cpp)
    bool tab = TabVisible();    // Atrium 2026-11-02: hold-Tab scoreboard + map (ui_tab.cpp; no input capture)
    bool al = IngameAlertVisible() || ReportVisible() || IntermissionVisible() || Lp1HintCardModal();  // Atrium 2026-11-02 (Flow 2026-11-24: + the InterMission screen; Hint 2026-11-24: + LP1's solo hint page): LP2's alert boxes in our style; the Action Report
    bool lc = Lp1ContinueVisible();  // Continue 2026-11-25: LP1's MISSION FAILED screen (ui_lp1continue.cpp)
    SetHideFlash(on || ig || tab || al || lc);
    bool ew = EmoteWheelVisible();  // Tailor 2026-11-02: the emote wheel takes the mouse while it is up
    SetCapture(on || ig || ew || al || Lp1ContinueCapturing() || BugNoteVisible());  // Report 2026-11-29: + the bug report's note box. Continue: from the death on (LP2's respawn press never reaches the game)
    // with the new menus nothing needs the Windows arrow over the game window: our menus draw their own cursor (Chris
    // still saw it "in the back of the game" during gameplay, where LP2's sCursor re-shows it every frame)
    SystemCursorHidden(true);
    if (BugNoteVisible()) return true;  // Report 2026-11-29: the note box (overlay.cpp draws it after UiDraw)
    return on || ig || tab || al || lc || Lp1ContinueCapturing() || Lp1HintCardVisible() || TabCardVisible() || EmoteEnabled() || IngameHintVisible() || MenuWantsFrame() || HudWantsFrame() || ReloadBarWanted();  // Snap: + active reload bar; Vista 2026-11-02: + the in-game HUD; Atrium: + hint cards
}

static void UiDrawFrame(IDXGISwapChain* sc);
// MenuTheme2 2026-12-03: door ui.drawHash = FNV-1a over every vertex our UI drew last frame (position at 1/16 px, uv,
// colour). Two builds drawing the same screen with the same hash draw the same pixels (the theme refactor's proof).
namespace ui { unsigned g_drawHash; int g_drawVerts; }
void UiDraw(IDXGISwapChain* sc) {
    if (!g_enabled) return;
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    int v0 = dl->VtxBuffer.Size;
    ImVec2 ds = ImGui::GetIO().DisplaySize;
    SkinFrameBegin(dl, ds.x, ds.y, ImGui::GetIO().DeltaTime);  // MenuTheme2: the skin's per-frame state (draws nothing)
    UiDrawFrame(sc);
    SkinFrameEnd(dl, ds.x, ds.y);  // Lost Planet: vignette, scanlines, letterbox bands over a full menu screen
    unsigned h = 2166136261u;
    for (int i = v0; i < dl->VtxBuffer.Size; i++) {
        const ImDrawVert& v = dl->VtxBuffer[i];
        int q[5] = {(int)lroundf(v.pos.x * 16.f), (int)lroundf(v.pos.y * 16.f), (int)lroundf(v.uv.x * 65536.f),
                    (int)lroundf(v.uv.y * 65536.f), (int)v.col};
        const unsigned char* p = (const unsigned char*)q;
        for (int k = 0; k < (int)sizeof(q); k++) h = (h ^ p[k]) * 16777619u;
    }
    g_drawHash = h;
    g_drawVerts = dl->VtxBuffer.Size - v0;
}

static void UiDrawFrame(IDXGISwapChain* sc) {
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
        if (SUCCEEDED(sc->GetDevice(__uuidof(ID3D11Device), (void**)&dev))) { PicturesSetDevice(dev); SkinSetDevice(dev); dev->Release(); devSet = true; }
    }
    float W = (float)d.BufferDesc.Width, H = (float)d.BufferDesc.Height;
    ThemeFrame(dt);  // MenuTheme2 2026-12-03: theme clocks, the second accent follows the game
    bool starting = StartStatus(nullptr) == StartState::Running;
    if (IntermissionVisible() && !IngameAlertVisible()) {  // Flow 2026-11-24: LP1's InterMission screen (it covers the stage)
        InputFrame in;
        if (!OverlayOpen()) InputBegin(W, H, dt, &in);
        SkinMark(SkinFull);
        IntermissionFrame(ImGui::GetBackgroundDrawList(), W, H, dt, in);
        if (MenuWantsFrame()) MenuFrame(ImGui::GetBackgroundDrawList(), W, H, dt, InputFrame());  // toasts (Saving...)
        return;
    }
    if (ReportVisible() && !IngameAlertVisible()) {  // Atrium 2026-11-02: Action Report over LP2's (hidden) results flow
        InputFrame in;
        if (!OverlayOpen()) InputBegin(W, H, dt, &in);
        SkinMark(SkinFull | SkinGrid);
        ReportFrame(ImGui::GetBackgroundDrawList(), W, H, dt, in);
        if (MenuWantsFrame()) MenuFrame(ImGui::GetBackgroundDrawList(), W, H, dt, InputFrame());  // toasts (Saving...)
        return;
    }
    if (IngameAlertVisible()) {  // Atrium 2026-11-02: LP2's alert box in our style, over anything (it holds the game)
        InputFrame in;
        if (!OverlayOpen()) InputBegin(W, H, dt, &in);
        SkinMark(SkinGrid);
        IngameAlertFrame(ImGui::GetBackgroundDrawList(), W, H, dt, in);
        return;
    }
    if (!InTitle() && !starting && Lp1ContinueVisible()) {  // Continue 2026-11-25: LP1's MISSION FAILED (no HUD under it)
        InputFrame in;
        if (!OverlayOpen()) InputBegin(W, H, dt, &in);
        Lp1ContinueFrame(ImGui::GetBackgroundDrawList(), W, H, dt, in);
        return;
    }
    if (!InTitle() && !starting && Lp1HintCardModal()) {  // LP1's hint screen (ui_lp1hint.cpp): holds the game, no HUD under it
        InputFrame in;
        if (!OverlayOpen()) InputBegin(W, H, dt, &in);
        Lp1HintFrame(ImGui::GetBackgroundDrawList(), W, H, dt, in);
        return;
    }
    if (CustomInRoom()) {  // Tailor 2026-11-02: our loadout screen over LP2's customize room (the live soldier)
        InputFrame in;
        if (!OverlayOpen()) InputBegin(W, H, dt, &in);
        SkinMark(SkinFull | SkinGrid);
        CustomRoomFrame(ImGui::GetBackgroundDrawList(), W, H, dt, in);
        return;
    }
    if (!InTitle() && !starting && IngameVisible()) {  // Atrium 2026-11-02: in-game pause menu (no HUD under it)
        InputFrame in;
        if (!OverlayOpen()) InputBegin(W, H, dt, &in);
        SkinMark(SkinFull | SkinGrid);
        IngameFrame(ImGui::GetBackgroundDrawList(), W, H, dt, in);
        if (MenuWantsFrame()) MenuFrame(ImGui::GetBackgroundDrawList(), W, H, dt, InputFrame());  // toasts
        return;
    }
    if (!InTitle() && !starting) {  // Vista 2026-11-02: the in-game HUD; a HUD-only frame takes no menu input
        // Cine2 2026-11-08: in a cut-scene everything below but the subtitles fades out (ui_cutscene.cpp)
        ImDrawList* cutDl = ImGui::GetBackgroundDrawList();
        int cutV0 = cutDl->VtxBuffer.Size;
        float cutA = CutsceneHudAlpha();
        struct CutFade { ImDrawList* dl; int v0; float a; ~CutFade() {
            int from = g_hudSubsEnd >= v0 ? g_hudSubsEnd : v0;   // HudFrame's subtitle lines stay
            CutsceneFadeVerts(dl, from, a); } } cutFade{cutDl, cutV0, cutA};
        if (TabVisible()) TabFrame(ImGui::GetBackgroundDrawList(), W, H, dt);  // Atrium 2026-11-02: Tab overlay instead of the HUD
        else if (!ConstructCapturing()) HudFrame(ImGui::GetBackgroundDrawList(), W, H, dt);  // Forge1 2026-12-08: no HUD in Construct edit mode
        IngameHintFrame(ImGui::GetBackgroundDrawList(), W, H, dt);  // Atrium 2026-11-02: hint cards (message posts)
        TabCardFrame(ImGui::GetBackgroundDrawList(), W, H, dt);     // Atrium 2026-11-02: "data post activated" map card
        ReloadBarFrame(ImGui::GetBackgroundDrawList(), W, H, dt);  // Snap 2026-11-02: active reload bar (ui_reload.cpp)
        if (Lp1HintCardVisible() && !EmoteWheelVisible()) {  // LP1's hint page in co-op: over the HUD, input stays with the game
            InputFrame hin;
            if (!OverlayOpen()) InputBegin(W, H, dt, &hin);
            Lp1HintFrame(ImGui::GetBackgroundDrawList(), W, H, dt, hin);
        }
        {  // Tailor 2026-11-02: emote wheel (tap / hold the emote key)
            InputFrame ein;
            if (EmoteWheelVisible() && !OverlayOpen()) InputBegin(W, H, dt, &ein);
            EmoteFrame(ImGui::GetBackgroundDrawList(), W, H, dt, ein);
        }
        if (!MenuWantsFrame()) return;
        if (cutA < 0.999f) {   // Cine2 2026-11-08: corner toasts too (no menu is open here: the pause menu returned above)
            MenuFrame(ImGui::GetBackgroundDrawList(), W, H, dt, InputFrame());
            return;
        }
    }
    if (InTitleScene() && !starting && !TitleVideoHold()) BackdropCapture(sc, true);  // the title video, fresh every frame
                                                                 // (Reel 2026-11-05: not while the next clip opens)
    else if (starting || InTitle()) BackdropCapture(sc, false);  // keep the last title frame behind the loading panel
                                                                 // (Relay: and while the profile loads at the title)
    InputFrame in;
    if (!OverlayOpen()) InputBegin(W, H, dt, &in);
    SkinMark(SkinFull);
    MenuFrame(ImGui::GetBackgroundDrawList(), W, H, dt, in);
}
