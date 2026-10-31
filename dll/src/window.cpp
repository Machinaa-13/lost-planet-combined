// Main window: title (step 1). Display modes come in step 4.
#include "lpc.h"

static HWND g_mainWnd;
using CreateWindowExW_t = HWND(WINAPI*)(DWORD, LPCWSTR, LPCWSTR, DWORD, int, int, int, int, HWND, HMENU, HINSTANCE, LPVOID);
static CreateWindowExW_t oCreateWindowExW;

static HWND WINAPI hkCreateWindowExW(DWORD ex, LPCWSTR cls, LPCWSTR title, DWORD style, int x, int y, int w, int h,
                                     HWND parent, HMENU menu, HINSTANCE inst, LPVOID param) {
    bool main = !g_mainWnd && !parent && !(style & WS_CHILD);
    if (main) title = L"Lost Planet Combined";
    HWND r = oCreateWindowExW(ex, cls, title, style, x, y, w, h, parent, menu, inst, param);
    if (main && r) {
        g_mainWnd = r;
        Log("main window %p created: style 0x%08lX pos %d,%d size %dx%d", r, style, x, y, w, h);
    }
    return r;
}

void WindowInstall() {
    HookIat(GetModuleHandleW(nullptr), "USER32.dll", "CreateWindowExW", (void*)hkCreateWindowExW, (void**)&oCreateWindowExW);
}
