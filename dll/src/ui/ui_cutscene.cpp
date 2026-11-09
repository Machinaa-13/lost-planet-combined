// Cine2 2026-11-08: Chris, "hide HUD during cutscenes except subtitles". Header: ui_cutscene.h.
// A cut-scene is on screen when
//   - one of our LP1 demos plays (lp1_demo.cpp: fade out .. last frame), or
//   - LP2 runs its event scene (CurrentScene() "aEvent"), or
//   - viewport 0 looks through LP2's event camera (uEventMotionCamera, vtable 0x0138C250: LP2's in-area events and
//     our LP1 demos both point the viewport at one).
// Then everything HUD-like fades out over 0.3 s and back in over 0.3 s at the end: our HUD (ui_hud.cpp: vitals,
// weapons, reticle, compass, boss bars, partners, toasts, death notices, objective notices), hint cards, the map card,
// the reload bar, the emote wheel, corner toasts (ui_main.cpp) and LP1's HUD prompt (mission.cpp). Subtitles stay:
// ui_hud.cpp's subtitle / radio-call lines (drawn first, kept out of the fade), LP1 demo subtitles (lp1_demo.cpp) and
// LP1 radio lines (lp1_radio_ui.cpp) are never faded. LP2's own Flash HUD during an LP2 cut-scene: the movie classes
// in [UI] CutsceneFlashHide are skipped (LP1 demos already skip every Flash draw: shot.hideHud).
// After an LP1 demo's skip the HUD is back at once (LP2's own scenes fade back in: a skip looks like an end there).
// [UI] CutsceneHud=0 turns all of it off. The F11 dev overlay is not touched.
#include "ui_cutscene.h"
#include "ui_internal.h"
#include "../lp1/lp1_demo.h"
#include <cstring>
#include <string>
#include <windows.h>

namespace ui {

const char* HudMovieClass(void* movie);                          // ui_hud.cpp (Cine2 2026-11-08)
int HudDrawnClasses(char* out, int n, unsigned long long within);  // ui_hud.cpp (Cine2 2026-11-08)

namespace {

constexpr DWORD kEventCameraVt = 0x0138C250;   // uEventMotionCamera
int g_on = -1;                                  // [UI] CutsceneHud (read once)
std::string g_hide;                             // [UI] CutsceneFlashHide: ",cls,cls,"
float g_alpha = 1.f;
LARGE_INTEGER g_last;
bool g_was;
int g_skips = -1;
ULONGLONG g_since, g_logAt;

void ReadIni() {
    if (g_on >= 0) return;
    g_on = IniInt(L"UI", L"CutsceneHud", 1) != 0;
    wchar_t buf[512];
    GetPrivateProfileStringW(L"UI", L"CutsceneFlashHide", L"", buf, 512, (g_gameDir + L"\\LPC.ini").c_str());
    std::wstring w(buf);
    g_hide = ",";
    for (wchar_t c : w) g_hide += c == L' ' ? ',' : (char)c;
    g_hide += ",";
}

bool EventCamera() {
    __try {
        BYTE* cam = *(BYTE**)0x018D0CDC;              // g_sCamera: mViewport[0] at +0x30, mpCamera +4
        if (!cam) return false;
        BYTE* c = *(BYTE**)(cam + 0x30 + 4);
        return c && *(DWORD*)c == kEventCameraVt;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

bool EventScene() { const char* s = CurrentScene(); return s && !strcmp(s, "aEvent"); }

}  // namespace

bool CutsceneActive() {
    return Lp1DemoPlaying() || EventScene() || EventCamera();
}

float CutsceneHudAlpha() {
    ReadIni();
    if (!g_on) return 1.f;
    LARGE_INTEGER f, now;
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&now);
    float dt = g_last.QuadPart ? (float)(now.QuadPart - g_last.QuadPart) / (float)f.QuadPart : 0.f;
    g_last = now;
    if (dt < 0.f || dt > 0.25f) dt = 0.f;
    bool ev = EventScene();
    bool on = Lp1DemoPlaying() || ev || EventCamera();
    int skips = Lp1DemoSkipCount();
    bool snap = false;
    if (g_skips >= 0 && skips != g_skips) snap = true;          // an LP1 demo was skipped: the HUD is back at once
    g_skips = skips;
    if (on != g_was) {
        g_was = on;
        g_since = GetTickCount64();
        g_logAt = on ? g_since + 1000 : 0;
        Log("cutscene hud: %s (%s)", on ? "cut-scene: HUD fades out" : snap ? "over (skipped): HUD back" : "over: HUD fades in",
            Lp1DemoPlaying() ? "LP1 demo" : ev ? "aEvent" : on ? "event camera" : "-");
    }
    if (g_logAt && GetTickCount64() >= g_logAt) {                 // which Flash movies LP2 still draws in the scene
        g_logAt = 0;
        char cls[400];
        HudDrawnClasses(cls, sizeof(cls), 500);
        Log("cutscene hud: Flash drawn in the scene: %s", cls[0] ? cls : "(none)");
    }
    if (on) g_alpha = (g_alpha - dt / 0.3f) < 0.f ? 0.f : g_alpha - dt / 0.3f;
    else if (snap) g_alpha = 1.f;
    else g_alpha = (g_alpha + dt / 0.3f) > 1.f ? 1.f : g_alpha + dt / 0.3f;
    return g_alpha;
}

void CutsceneFadeVerts(ImDrawList* dl, int from, float a) {
    if (!dl || a >= 0.999f) return;
    if (a < 0.f) a = 0.f;
    for (int i = from; i < dl->VtxBuffer.Size; i++) {
        ImU32& col = dl->VtxBuffer[i].col;
        ImU32 al = (ImU32)(((col >> IM_COL32_A_SHIFT) & 0xFF) * a);
        col = (col & ~IM_COL32_A_MASK) | (al << IM_COL32_A_SHIFT);
    }
}

bool CutsceneHideFlash(void* movie) {
    ReadIni();
    if (!g_on || g_hide.size() <= 2 || Lp1DemoPlaying() || !(EventScene() || EventCamera())) return false;
    const char* cls = HudMovieClass(movie);
    if (!cls || !cls[0]) return false;
    std::string k = std::string(",") + cls + ",";
    return g_hide.find(k) != std::string::npos;
}

}  // namespace ui
