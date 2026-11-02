// Keep the mouse inside the game window (Chris, 2026-11-02: in windowed mode the mouse can leave the game).
// While the game window is in front, the cursor is confined to its client area (windowed and borderless, multi-monitor
// too); as soon as another window is in front, or the game is minimised, it is released. Rechecked every frame from
// the Present hook, so moving / resizing the window follows. [Display] ClipCursor=0 turns it off.
#include "lpc.h"

static int g_enabled = -1;
static bool g_clipped;
static RECT g_rect;

void MouseClipFrame(HWND w) {
    if (g_enabled < 0) g_enabled = GetPrivateProfileIntW(L"Display", L"ClipCursor", 1, (g_gameDir + L"\\LPC.ini").c_str());
    if (!g_enabled || !w) return;
    RECT r = {};
    bool want = GetForegroundWindow() == w && !IsIconic(w) && GetClientRect(w, &r) && r.right > 0 && r.bottom > 0;
    if (want) {
        POINT a = {r.left, r.top}, b = {r.right, r.bottom};
        ClientToScreen(w, &a);
        ClientToScreen(w, &b);
        RECT s = {a.x, a.y, b.x, b.y};
        if (!g_clipped || !EqualRect(&s, &g_rect)) {
            ClipCursor(&s);
            g_rect = s;
            g_clipped = true;
        }
    } else if (g_clipped) {
        ClipCursor(nullptr);
        g_clipped = false;
    }
}

void MouseClipRelease() {  // crash handler / exit: never leave the desktop's mouse trapped
    if (g_clipped) { ClipCursor(nullptr); g_clipped = false; }
}
