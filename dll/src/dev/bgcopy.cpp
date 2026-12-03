// Background game copies (Gate 2026-11-06). Agents run test copies (game\LP2b..LP2z) in the background while Chris
// uses the PC. Two incidents on 2026-11-05: a copy took the focus and Chris's keyboard drove it, and background
// copies played along with his Xbox pad. This file makes a copy harmless while it is not the foreground window.
//
// [Dev] BackgroundInput=0 (input gate; default 1 = read input in the background as before):
//   - DirectInput mouse / keyboard (overlay.cpp's GetDeviceState / GetDeviceData hooks call us right after the real
//     read): zeroed state, no buffered events. The door's test inputs come after this (quick-start keys are injected
//     after our clear; dev.keys / dev.turn / dev.fire act on LP2's key test, sMouse counts and the pad record), so
//     agents still drive the copy.
//   - XInput: ui_input.cpp's XInputGetState hook calls us first: zero buttons / sticks / triggers (still "connected",
//     so LP2 doesn't pop a controller-lost message), one stable packet number while gated. XInputSetState (rumble)
//     is dropped; a rumble we started is stopped once.
//   - GetAsyncKeyState / GetKeyState / GetKeyboardState (whole process, user32 hooked in place): nothing held.
//   - the exe's cursor calls: ClipCursor(rect) and SetCursorPos ignored; ClipCursor(NULL) only releases a clip this
//     copy made (sMouse::vfunc_06 0x00693320 calls ClipCursor(NULL) EVERY frame otherwise, which kept releasing
//     Chris's own game's clip); ShowCursor(FALSE) is held back and applied when the copy is in front again;
//     GetCursorPos returns the last position seen in front.
// [Dev] NoActivate=1 (focus guard; default 0):
//   - the exe's own focus grabs are refused while another process is in front: SetForegroundWindow /
//     SetActiveWindow / AttachThreadInput (window creation 0x0045DCD0 does the AttachThreadInput + foreground-lock-
//     timeout trick; sRender::initDevice 0x00493550 and 0x00F84900 call SetForegroundWindow too),
//     SystemParametersInfoA(SPI_SETFOREGROUNDLOCKTIMEOUT), activating ShowWindow commands (mapped to the no-activate
//     ones), SetWindowPos without SWP_NOACTIVATE / raising to the top.
//   - the window sinks to the bottom of the z-order whenever it is shown / loses the focus / is found above the
//     window in front, so it is never second in Alt+Tab's list (a quick Alt+Tab landed in a copy on the first test).
//   - the main window is subclassed: if a program activates it within the first [Dev] NoActivateGuard seconds
//     (default 30; -1 = the whole session), it hands the foreground straight back to the window that had it (it can:
//     the foreground process may set the foreground). The user's own ways in are always allowed: a click on the copy
//     (WM_MOUSEACTIVATE / WA_CLICKACTIVE), Alt+Tab, Task View or the taskbar (activation coming from Windows' switching
//     UI). Chris can look at a copy; it reads input only after a click into its window ("armed") until it loses the
//     focus (Alt+Tab puts a new window right after the one in front, so one Alt+Tab lands in it by accident).
// Door fields input.* (door\fields.cpp) show the state; LPC.log logs every change of state and the first blocked call
// of each kind with its caller.
#include "../lpc.h"
#include "bgcopy.h"
#define DIRECTINPUT_VERSION 0x0800
#include <dinput.h>
#include <intrin.h>
#include <atomic>
#include <cstdio>
#include <cstring>

namespace ui { void InputInstall(); }  // ui\ui_input.cpp: hooks XInputGetState once xinput1_3.dll is loaded

namespace {

int g_bgInput = 1;      // [Dev] BackgroundInput
int g_noActivate = 0;   // [Dev] NoActivate
int g_guardSec = 30;    // [Dev] NoActivateGuard
// [Dev] HideWindow (Guard2 2026-11-24; default = NoActivate, so on in every copy): the main window is created as a tool
// window that never activates (WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, no WS_EX_APPWINDOW): not in Alt+Tab, not on the
// taskbar, not activated by a click or when the window in front closes / minimises; it is shown at the bottom of the
// z-order and never raised; any activation that still happens is handed back for the whole session. The cause it
// fixes: every "window activated (from ... ForegroundStaging '')" of 2026-11-24 was Chris's own Alt+Tab landing in a
// copy (Windows 11's switcher hands the foreground over through explorer's ForegroundStaging window; start_copy's
// watcher saw 'Task Switching' in the same 30 ms each time). 9 of the 15 windows in his Alt+Tab list were our copies.
int g_hide = 0;
constexpr DWORD kHideEx = WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE;
std::atomic<long> g_raisesBlocked, g_styleKept;
// [Dev] HangReport (Guard2 2026-11-24; seconds, default 20 in copies, 0 = off): if no frame reaches Present for that
// long, crash.cpp writes crash\<time>-hang.txt (all threads' stacks) + .dmp once; again only after frames came back.
// Why: Parity's LP2x froze at 17:39:10 five seconds after Chris's Alt+Tab activated it, and left nothing to look at.
int g_hangSec = 0;
int g_testHangSec = 0;  // [Debug] TestHang=N: stall one frame N s after the start (tests the report)
std::atomic<long> g_frames, g_hangReports;
volatile ULONGLONG g_lastActivationMs;
ULONGLONG g_startMs;
HWND g_mainWnd;
WNDPROC g_oldProc;
// Click to arm (found on the second test, 15:03:40): Alt+Tab's list is the shell's own most-recently-used order, and a
// window shown without activation is put right after the window in front, so a single Alt+Tab from Chris's program
// lands in the copy whatever its z-order. So in front is not enough: a copy reads input only after a click into its
// window (WM_MOUSEACTIVATE / a button press on it), until it loses the focus again. Alt+Tab / taskbar = look, not play.
volatile bool g_armed;
HWND g_lastOtherFg;     // the last foreground window that wasn't ours (where a hand-back goes)

std::atomic<long> g_dropMouse, g_dropKeys, g_dropPad, g_dropVib, g_blockedFocus, g_blockedCursor, g_handBacks,
    g_activations, g_clickActivations, g_sinks, g_bClip, g_bPos, g_bShow;
std::atomic<long> g_lastGated{-1};

void LogCaller(const char* what, void* ret) {
    DWORD off = 0;
    const char* n = SymbolNear((DWORD)(uintptr_t)ret, &off);
    Log("bgcopy: %s (caller %p %s+0x%lX)", what, ret, n ? n : "?", off);
}

// ---------------------------------------------------------------- user32: keys (hooked in place, whole process)
using GetAsyncKeyState_t = SHORT(WINAPI*)(int);
using GetKeyState_t = SHORT(WINAPI*)(int);
using GetKeyboardState_t = BOOL(WINAPI*)(PBYTE);
GetAsyncKeyState_t oGetAsyncKeyState;
GetKeyState_t oGetKeyState;
GetKeyboardState_t oGetKeyboardState;

// Report 2026-11-29: while the bug report's note box is up (ui\ui_bugnote.cpp) every key reads as "up" for the rest of
// the process (sprint, first person, demo skip, F-keys ...); the box reads the real keys through BgCopyKeyRaw.
std::atomic<bool> g_swallowKeys{false};
SHORT WINAPI hkGetAsyncKeyState(int vk) {
    SHORT r = oGetAsyncKeyState(vk);
    if (r && BgInputGated()) { g_dropKeys++; return 0; }
    if (r && g_swallowKeys) return 0;  // Report 2026-11-29
    return r;
}
SHORT WINAPI hkGetKeyState(int vk) {
    SHORT r = oGetKeyState(vk);
    if ((r & 0x8000) && BgInputGated()) { g_dropKeys++; return (SHORT)(r & 1); }  // keep the toggle bit (Caps Lock)
    if ((r & 0x8000) && g_swallowKeys) return (SHORT)(r & 1);  // Report 2026-11-29
    return r;
}
BOOL WINAPI hkGetKeyboardState(PBYTE k) {
    BOOL ok = oGetKeyboardState(k);
    if (ok && k && g_swallowKeys && !BgInputGated()) for (int i = 0; i < 256; i++) k[i] &= 0x01;  // Report 2026-11-29
    if (ok && k && BgInputGated()) {
        bool any = false;
        for (int i = 0; i < 256; i++) { any |= (k[i] & 0x80) != 0; k[i] &= 0x01; }
        if (any) g_dropKeys++;
    }
    return ok;
}

// ---------------------------------------------------------------- exe imports: cursor
using ClipCursor_t = BOOL(WINAPI*)(const RECT*);
using SetCursorPos_t = BOOL(WINAPI*)(int, int);
using GetCursorPos_t = BOOL(WINAPI*)(LPPOINT);
using ShowCursor_t = int(WINAPI*)(BOOL);
ClipCursor_t oClipCursor;
SetCursorPos_t oSetCursorPos;
GetCursorPos_t oGetCursorPos;
ShowCursor_t oShowCursor;
bool g_weClipped;
POINT g_lastCursor;
bool g_haveCursor;
// ShowCursor: one held-back hide at most (the UI's and sCursor's calls come every frame; a count would run away).
// The display count and SetCursor belong to the calling thread's input queue: they only show while the mouse is over
// this copy's window, so SetCursor is left alone. They would leak onto Chris's window only through AttachThreadInput,
// which the focus guard refuses.
volatile bool g_hidePending;
DWORD g_hideThread;

void CatchUpCursor() {        // in front again: apply the held-back hide, on the thread that asked for it
    if (g_hidePending && GetCurrentThreadId() == g_hideThread && oShowCursor) { g_hidePending = false; oShowCursor(FALSE); }
}

BOOL WINAPI hkClipCursor(const RECT* r) {
    if (BgInputGated()) {
        if (r) {
            static long n;
            if (n++ == 0) LogCaller("ClipCursor(rect) ignored while in the background", _ReturnAddress());
            g_blockedCursor++; g_bClip++;
            return TRUE;
        }
        if (!g_weClipped) return TRUE;  // never release somebody else's clip (sMouse calls this every frame)
    }
    BOOL ok = oClipCursor(r);
    g_weClipped = r != nullptr && ok;
    return ok;
}
BOOL WINAPI hkSetCursorPos(int x, int y) {
    if (BgInputGated()) {
        static long n;
        if (n++ == 0) LogCaller("SetCursorPos ignored while in the background", _ReturnAddress());
        g_blockedCursor++; g_bPos++;
        return TRUE;
    }
    return oSetCursorPos(x, y);
}
BOOL WINAPI hkGetCursorPos(LPPOINT p) {
    if (BgInputGated() && p && g_haveCursor) { *p = g_lastCursor; return TRUE; }
    BOOL ok = oGetCursorPos(p);
    if (ok && p && !BgInputGated()) { g_lastCursor = *p; g_haveCursor = true; }
    else if (ok && p && !g_haveCursor) { g_lastCursor = *p; g_haveCursor = true; }  // first read: freeze here
    return ok;
}
int WINAPI hkShowCursor(BOOL show) {
    if (BgInputGated()) {
        if (!show) {
            static long n;
            if (n++ == 0) LogCaller("ShowCursor(FALSE) held back while in the background", _ReturnAddress());
            g_hidePending = true;
            g_hideThread = GetCurrentThreadId();
            g_blockedCursor++; g_bShow++;
            return -1;  // "hidden": ends the usual while (ShowCursor(FALSE) >= 0) loops
        }
        g_hidePending = false;  // a show cancels the held-back hide
        return oShowCursor(TRUE);
    }
    CatchUpCursor();
    return oShowCursor(show);
}

// ---------------------------------------------------------------- exe imports: focus
using SetForegroundWindow_t = BOOL(WINAPI*)(HWND);
using SetActiveWindow_t = HWND(WINAPI*)(HWND);
using AttachThreadInput_t = BOOL(WINAPI*)(DWORD, DWORD, BOOL);
using ShowWindow_t = BOOL(WINAPI*)(HWND, int);
using SetWindowPos_t = BOOL(WINAPI*)(HWND, HWND, int, int, int, int, UINT);
using SPI_t = BOOL(WINAPI*)(UINT, UINT, PVOID, UINT);
using CreateWindowExW_t = HWND(WINAPI*)(DWORD, LPCWSTR, LPCWSTR, DWORD, int, int, int, int, HWND, HMENU, HINSTANCE, LPVOID);
SetForegroundWindow_t oSetForegroundWindow;
SetActiveWindow_t oSetActiveWindow;
AttachThreadInput_t oAttachThreadInput;
ShowWindow_t oShowWindow;
SetWindowPos_t oSetWindowPos;
SPI_t oSystemParametersInfoA;
CreateWindowExW_t oCreateWindowExW;
int g_attachPassed;  // attaches we let through (their detach goes through too)

void Blocked(const char* what, void* ret) {
    long n = g_blockedFocus++;
    if (n < 20) LogCaller(what, ret);
}

BOOL WINAPI hkSetForegroundWindow(HWND h) {
    if (!BgCopyFront()) { Blocked("SetForegroundWindow refused (another program is in front)", _ReturnAddress()); return TRUE; }
    return oSetForegroundWindow(h);
}
HWND WINAPI hkSetActiveWindow(HWND h) {
    if (!BgCopyFront()) { Blocked("SetActiveWindow refused (another program is in front)", _ReturnAddress()); return nullptr; }
    return oSetActiveWindow(h);
}
BOOL WINAPI hkAttachThreadInput(DWORD a, DWORD b, BOOL attach) {
    if (attach && !BgCopyFront()) { Blocked("AttachThreadInput refused (another program is in front)", _ReturnAddress()); return TRUE; }
    if (!attach && g_attachPassed <= 0) return TRUE;  // the detach of an attach we refused
    g_attachPassed += attach ? 1 : -1;
    return oAttachThreadInput(a, b, attach);
}
void Sink(HWND self);  // below
int NoActivateCmd(int cmd) {
    switch (cmd) {
    case SW_SHOWNORMAL: case SW_RESTORE: case SW_SHOWDEFAULT: return SW_SHOWNOACTIVATE;
    case SW_SHOW: case SW_SHOWMAXIMIZED: return SW_SHOWNA;  // (maximize always activates: shown as it is instead)
    case SW_SHOWMINIMIZED: return SW_SHOWMINNOACTIVE;
    default: return cmd;  // SW_HIDE, SW_MINIMIZE, SW_SHOWNOACTIVATE, SW_SHOWNA, SW_SHOWMINNOACTIVE, SW_FORCEMINIMIZE
    }
}
void ToBottom(HWND h);  // below
int VisibleAbove(HWND self);
BOOL WINAPI hkShowWindow(HWND h, int cmd) {
    // Guard2 2026-11-24: a new window is linked in at the TOP of the z-order; push it down while it is still hidden, so
    // it becomes visible already behind every other window (ShowWindow's no-activate commands keep the z-order)
    if (g_hide && h == g_mainWnd && cmd != SW_HIDE && !BgCopyFront()) ToBottom(h);
    if (!BgCopyFront()) {
        int c = NoActivateCmd(cmd);
        if (c != cmd) {
            char buf[96];
            sprintf_s(buf, "ShowWindow(%d) -> %d (no activation: another program is in front)", cmd, c);
            Blocked(buf, _ReturnAddress());
            cmd = c;
        }
    }
    BOOL r = oShowWindow(h, cmd);
    if (h == g_mainWnd && cmd != SW_HIDE && !BgCopyFront()) {
        Sink(h);  // not second in Alt+Tab's list
        static long n;
        if (g_hide && n++ < 3)
            Log("bgcopy: main window shown (ShowWindow %d) %d visible window(s) above it, ex style 0x%08lX%s", cmd,
                VisibleAbove(h), (unsigned long)GetWindowLongW(h, GWL_EXSTYLE),
                (GetWindowLongW(h, GWL_EXSTYLE) & kHideEx) == kHideEx ? " (tool window, no activation: not in Alt+Tab / taskbar)" : " (STYLE LOST)");
    }
    return r;
}
BOOL WINAPI hkSetWindowPos(HWND h, HWND after, int x, int y, int cx, int cy, UINT flags) {
    if (!BgCopyFront()) {
        if (!(flags & SWP_NOACTIVATE)) flags |= SWP_NOACTIVATE;
        if (after == HWND_TOPMOST) after = HWND_NOTOPMOST;
        if (after == HWND_TOP) flags |= SWP_NOZORDER;  // no raising over the window Chris is using
    }
    return oSetWindowPos(h, after, x, y, cx, cy, flags);
}
BOOL WINAPI hkSystemParametersInfoA(UINT action, UINT ui, PVOID pv, UINT win) {
    if (action == SPI_SETFOREGROUNDLOCKTIMEOUT && !BgCopyFront()) {
        Blocked("SPI_SETFOREGROUNDLOCKTIMEOUT refused (system-wide focus-steal setting)", _ReturnAddress());
        return TRUE;
    }
    return oSystemParametersInfoA(action, ui, pv, win);
}

// ---------------------------------------------------------------- main window: hand an unwanted activation back
// Found on the first test (2026-11-06 14:54): a window shown without activation still goes to the TOP of the z-order,
// i.e. second in Alt+Tab's list, so Chris's quick Alt+Tab between two of his programs landed in the copy (twice,
// "Task Switching" was the window it took over from). So a copy in the background also sinks to the bottom of the
// z-order: when it is shown, when it loses the focus, and whenever it is found above the window Chris is using.
constexpr UINT kHandBackMsg = WM_APP + 0x6A7E;  // posted to ourselves (after WM_ACTIVATE has been handled)
constexpr UINT kSinkMsg = WM_APP + 0x6A7F;
ULONGLONG g_clickMs;
HWND g_prevFgAny;  // the foreground window last seen before ours (any kind, also the Alt+Tab switcher)

void Utf8(const wchar_t* w, char* out, int n) { WideCharToMultiByte(CP_UTF8, 0, w, -1, out, n, nullptr, nullptr); }
bool OtherProcessWindow(HWND w) {
    if (!w || !IsWindow(w)) return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(w, &pid);
    return pid != GetCurrentProcessId();
}
// Windows' own switching UI: Alt+Tab, Task View, the taskbar. Coming from one of these = the user picked this window.
bool ShellUi(HWND w) {
    if (!w || !IsWindow(w)) return false;
    wchar_t c[64] = L"", t[64] = L"";
    GetClassNameW(w, c, 64);
    GetWindowTextW(w, t, 64);
    static const wchar_t* cls[] = {L"XamlExplorerHostIslandWindow", L"MultitaskingViewFrame", L"TaskSwitcherWnd",
                                   L"TaskSwitcherOverlayWnd", L"Shell_TrayWnd", L"Shell_SecondaryTrayWnd", L"TaskListThumbnailWnd"};
    for (auto* k : cls) if (!_wcsicmp(c, k)) return true;
    // Guard2 2026-11-24: Windows 11's Alt+Tab activates the picked window through explorer's hidden ForegroundStaging
    // window (every such activation on 2026-11-24 came with 'Task Switching' in front 10-30 ms before)
    if (!_wcsicmp(c, L"ForegroundStaging")) return true;
    return !_wcsicmp(t, L"Task Switching") || !_wcsicmp(t, L"Task View");
}
bool RealAppWindow(HWND w) {  // a window of another program the user works in (where the focus can go back to)
    if (!OtherProcessWindow(w) || !IsWindowVisible(w) || IsIconic(w)) return false;
    wchar_t t[8];
    if (GetWindowTextW(w, t, 8) <= 0) return false;
    if (GetWindowLongW(w, GWL_EXSTYLE) & WS_EX_TOOLWINDOW) return false;
    return !ShellUi(w);
}
HWND NextRealWindow(HWND from) {
    for (HWND w = GetWindow(from, GW_HWNDNEXT); w; w = GetWindow(w, GW_HWNDNEXT))
        if (RealAppWindow(w)) return w;
    return nullptr;
}
void Describe(HWND w, char* out, int n) {
    wchar_t c[64] = L"", t[64] = L"";
    if (w) { GetClassNameW(w, c, 64); GetWindowTextW(w, t, 64); }
    char cc[96], tt[96];
    Utf8(c, cc, sizeof(cc));
    Utf8(t, tt, sizeof(tt));
    _snprintf_s(out, n, _TRUNCATE, "%p %s '%s'", w, cc, tt);
}
void Sink(HWND self) {  // to the bottom of the z-order, without activating, without waiting for the window thread
    SetWindowPos(self, HWND_BOTTOM, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_ASYNCWINDOWPOS);
}
void ToBottom(HWND h) {  // the same, at once (also for a hidden window: its place is kept for when it is shown)
    SetWindowPos(h, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
}
int VisibleAbove(HWND self) {  // visible top-level windows above this one (for the log)
    int n = 0;
    for (HWND w = GetTopWindow(nullptr); w && w != self; w = GetWindow(w, GW_HWNDNEXT))
        if (IsWindowVisible(w)) n++;
    return n;
}
bool Live() { return BgCopyFront() && g_armed; }  // the user clicked into the copy in front: it may be raised
bool AboveForeground(HWND self) {  // is this copy's window above the window Chris is using?
    HWND fg = GetForegroundWindow();
    if (!RealAppWindow(fg) || !IsWindowVisible(self)) return false;
    for (HWND w = GetTopWindow(nullptr); w; w = GetWindow(w, GW_HWNDNEXT)) {
        if (w == fg) return false;
        if (w == self) return true;
    }
    return false;
}
bool GuardActive() {
    if (!g_noActivate) return false;
    if (g_guardSec < 0) return true;
    return GetTickCount64() - g_startMs < (ULONGLONG)g_guardSec * 1000ULL;
}
void HandBack(HWND self, HWND prev) {
    if (!BgCopyFront()) return;  // already gone
    if (!RealAppWindow(prev)) prev = RealAppWindow(g_lastOtherFg) ? g_lastOtherFg : NextRealWindow(self);
    SetWindowPos(self, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    BOOL ok = prev ? SetForegroundWindow(prev) : FALSE;
    g_handBacks++;
    char d[200];
    Describe(prev, d, sizeof(d));
    Log("bgcopy: foreground handed back to %s (%s); in front now: %s", d,
        ok ? "ok" : "refused", BgCopyFront() ? "STILL THIS COPY" : "not this copy");
}
LRESULT CALLBACK SubProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (g_hide) {  // Guard2 2026-11-24
        if (m == WM_MOUSEACTIVATE) return MA_NOACTIVATE;  // a click never activates a hidden copy (WS_EX_NOACTIVATE, too)
        if (m == WM_STYLECHANGING && w == (WPARAM)GWL_EXSTYLE && l) {  // nobody takes the tool-window bits off again
            auto* s = (STYLESTRUCT*)l;
            DWORD want = (s->styleNew | kHideEx) & ~(DWORD)WS_EX_APPWINDOW & ~(DWORD)WS_EX_TOPMOST;
            if (want != s->styleNew) {
                if (g_styleKept++ < 5) Log("bgcopy: ex style change 0x%08lX -> 0x%08lX kept out of Alt+Tab", s->styleNew, want);
                s->styleNew = want;
            }
        }
        if (m == WM_WINDOWPOSCHANGING && l && !Live()) {  // never raised: any z-order change goes to the bottom instead
            auto* p = (WINDOWPOS*)l;
            if (!(p->flags & SWP_NOZORDER) && p->hwndInsertAfter != HWND_BOTTOM) {
                if (g_raisesBlocked++ < 5) Log("bgcopy: z-order change (insert after %p, flags 0x%X) sent to the bottom instead", p->hwndInsertAfter, p->flags);
                p->hwndInsertAfter = HWND_BOTTOM;
            }
            p->flags |= SWP_NOACTIVATE;
        }
    }
    if (m == WM_MOUSEACTIVATE) g_clickMs = GetTickCount64();
    if ((m == WM_LBUTTONDOWN || m == WM_RBUTTONDOWN || m == WM_MBUTTONDOWN || m == WM_NCLBUTTONDOWN) && !g_armed && BgCopyFront()) {
        g_armed = true;
        Log("bgcopy: clicked into the window: input live");
    }
    // keys typed into a copy that is in front but not armed (e.g. after an Alt+Tab) go nowhere; Alt+... (WM_SYS*) stays
    if ((m == WM_KEYDOWN || m == WM_KEYUP || m == WM_CHAR) && g_bgInput == 0 && !g_armed) return 0;
    if (m == kHandBackMsg) { HandBack(h, (HWND)l); return 0; }
    if (m == kSinkMsg) { if (!BgCopyFront()) Sink(h); return 0; }
    LRESULT r = CallWindowProcW(g_oldProc, h, m, w, l);
    if (m == WM_ACTIVATE && LOWORD(w) == WA_INACTIVE) { g_armed = false; PostMessageW(h, kSinkMsg, 0, 0); }
    if (m == WM_ACTIVATE && LOWORD(w) != WA_INACTIVE) {
        g_activations++;
        g_lastActivationMs = GetTickCount64();
        HWND from = (HWND)l;
        bool click = LOWORD(w) == WA_CLICKACTIVE || GetTickCount64() - g_clickMs < 1500;
        bool shell = ShellUi(from) || ShellUi(g_prevFgAny);
        char d[200];
        Describe(from ? from : g_prevFgAny, d, sizeof(d));
        if (click) {
            g_clickActivations++;
            g_armed = true;
            Log("bgcopy: window activated by a click (from %s): allowed, input live", d);
        } else if (g_hide) {  // Guard2 2026-11-24: out of Alt+Tab / taskbar, so no activation is the user's: whole session
            Log("bgcopy: window activated (from %s%s) although it is hidden from Alt+Tab: handing back", d,
                shell ? ", Windows' switching UI" : "");
            PostMessageW(h, kHandBackMsg, 0, (LPARAM)from);
        } else if (shell && !GuardActive()) {
            g_clickActivations++;
            Log("bgcopy: window activated by Alt+Tab / taskbar (from %s): shown; input stays off until a click into it", d);
        } else if (shell) {
            Log("bgcopy: window activated by Alt+Tab / taskbar (from %s) within the guard time (most likely a quick Alt+Tab "
                "meant for another window): handing back", d);
            PostMessageW(h, kHandBackMsg, 0, (LPARAM)from);
        } else if (GuardActive()) {
            Log("bgcopy: window activated by a program (from %s) within the guard time: handing back", d);
            PostMessageW(h, kHandBackMsg, 0, (LPARAM)from);
        } else {
            Log("bgcopy: window activated (from %s) after the guard time: shown; input stays off until a click into it", d);
        }
    }
    return r;
}

HWND WINAPI hkCreateWindowExW(DWORD ex, LPCWSTR cls, LPCWSTR title, DWORD style, int x, int y, int w, int h,
                              HWND parent, HMENU menu, HINSTANCE inst, LPVOID param) {
    bool main = !g_mainWnd && !parent && !(style & WS_CHILD);
    bool vis = false;
    if (main && g_hide) {  // Guard2 2026-11-24: a tool window that never activates, created hidden (shown below)
        ex = (ex | kHideEx) & ~(DWORD)WS_EX_APPWINDOW & ~(DWORD)WS_EX_TOPMOST;
        vis = (style & WS_VISIBLE) != 0;
        style &= ~(DWORD)WS_VISIBLE;
    }
    HWND r = oCreateWindowExW(ex, cls, title, style, x, y, w, h, parent, menu, inst, param);
    if (r && main) {
        g_mainWnd = r;
        if (g_noActivate) {
            g_oldProc = (WNDPROC)SetWindowLongPtrW(r, GWLP_WNDPROC, (LONG_PTR)SubProc);
            if (g_hide)
                Log("bgcopy: main window %p is a tool window that never activates (ex 0x%08lX): not in Alt+Tab or on the "
                    "taskbar, shown at the bottom of the z-order, any activation handed back ([Dev] HideWindow=1)", r,
                    (unsigned long)GetWindowLongW(r, GWL_EXSTYLE));
            else
                Log("bgcopy: main window %p watched (no activation without a click for %d s%s)", r, g_guardSec,
                    g_guardSec < 0 ? ": whole session" : "");
        }
        if (g_hide) {
            ToBottom(r);
            if (vis) hkShowWindow(r, SW_SHOWNOACTIVATE);
        }
    }
    return r;
}

// ---------------------------------------------------------------- XInput rumble
struct XVib { WORD l, r; };
using XInputSetState_t = DWORD(WINAPI*)(DWORD, XVib*);
XInputSetState_t oXInputSetState;
bool g_vibOn[4];
DWORD WINAPI hkXInputSetState(DWORD idx, XVib* v) {
    if (idx < 4 && BgInputGated()) {
        if (v && (v->l || v->r)) g_dropVib++;
        if (g_vibOn[idx]) { XVib z{0, 0}; oXInputSetState(idx, &z); g_vibOn[idx] = false; }  // stop our own rumble once
        return ERROR_SUCCESS;
    }
    DWORD r = oXInputSetState(idx, v);
    if (idx < 4 && r == ERROR_SUCCESS && v) g_vibOn[idx] = v->l || v->r;
    return r;
}
bool g_xsetDone;
void TryHookXInputSet() {
    if (g_xsetDone) return;
    HMODULE x = GetModuleHandleW(L"xinput1_3.dll");
    void* f = x ? (void*)GetProcAddress(x, "XInputSetState") : nullptr;
    if (!f) return;
    g_xsetDone = true;
    HookCode(f, (void*)hkXInputSetState, (void**)&oXInputSetState, "xinput1_3!XInputSetState (bgcopy)");
}

// pad gate state
DWORD g_lastPacket[4], g_gatedPacket[4];
bool g_padWasGated[4];

}  // namespace

// ---------------------------------------------------------------- API
bool BgCopyFront() {
    HWND h = GetForegroundWindow();
    if (!h) return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    return pid == GetCurrentProcessId();
}

// gated = BackgroundInput=0 and (another program is in front, or this copy is in front without a click into it). Without
// the window watch (NoActivate=0) there is no click tracking: in front = live, as before.
bool BgInputGated() { return g_bgInput == 0 && !(BgCopyFront() && (g_armed || !g_oldProc)); }

// Report 2026-11-29 (ui\ui_bugnote.cpp): swallow every key for the others while the note box types; the box's own reads
// (real keys, never while gated: a background copy only gets the door's injected text)
void BgCopySwallowKeys(bool on) { g_swallowKeys = on; }
SHORT BgCopyKeyRaw(int vk) {
    if (BgInputGated()) return 0;
    return oGetAsyncKeyState ? oGetAsyncKeyState(vk) : GetAsyncKeyState(vk);
}
SHORT BgCopyKeyStateRaw(int vk) {
    if (BgInputGated()) return 0;
    return oGetKeyState ? oGetKeyState(vk) : GetKeyState(vk);
}

void BgCopyDeviceState(int kind, DWORD size, void* data) {
    if (!data || !BgInputGated()) {
        if (data && kind == 1) CatchUpCursor();  // sMouse's thread: the same one that calls ShowCursor
        return;
    }
    if (kind == 1 && size >= sizeof(DIMOUSESTATE)) {
        auto* m = (DIMOUSESTATE*)data;
        bool any = m->lX || m->lY || m->lZ;
        for (int i = 0; i < 4; i++) any |= (m->rgbButtons[i] & 0x80) != 0;
        if (any) g_dropMouse++;
        memset(data, 0, size);
    } else if (kind == 2) {
        const BYTE* k = (const BYTE*)data;
        bool any = false;
        for (DWORD i = 0; i < size; i++) any |= (k[i] & 0x80) != 0;
        if (any) g_dropKeys++;
        memset(data, 0, size);
    } else {
        static bool logged;
        if (!logged) { logged = true; Log("bgcopy: DirectInput read of an unknown device (%lu bytes) left as it is", size); }
    }
}

void BgCopyDeviceData(int kind, DWORD* count) {
    if (!count || !*count || kind == 0 || !BgInputGated()) return;
    if (kind == 1) g_dropMouse++; else g_dropKeys++;
    *count = 0;
}

void BgCopyPadState(DWORD idx, DWORD* packet, void* gamepad, DWORD size) {
    if (idx >= 4 || !packet || !gamepad) return;
    if (!BgInputGated()) {
        g_lastPacket[idx] = *packet;
        g_padWasGated[idx] = false;
        return;
    }
    if (!g_padWasGated[idx]) { g_padWasGated[idx] = true; g_gatedPacket[idx] = g_lastPacket[idx] + 0x10000; }
    const BYTE* p = (const BYTE*)gamepad;
    bool any = false;
    // XINPUT_GAMEPAD: buttons, triggers and sticks; LP2's own dead zones apply after us, so any non-zero counts here
    for (DWORD i = 0; i < size; i++) any |= p[i] != 0;
    if (any) g_dropPad++;
    memset(gamepad, 0, size);
    *packet = g_gatedPacket[idx];  // one packet number while gated: LP2 sees one change to "nothing", then no input
}

// Smooth 2026-11-06: yield to Chris's game (bgcopy.h)
static int g_yieldIni = 60;
static char g_yieldMutex[64] = "sPlanetMain";  // [Dev] YieldMutex: another name only for tests (so a test never blocks Chris's start)
static volatile long g_yieldNow;     // the cap in force (0 none)
static volatile long g_chrisRunning;
static void YieldCheck() {
    if (!g_noActivate || !g_yieldIni) return;  // Chris's own copy has NoActivate=0: never yields
    HANDLE h = OpenMutexA(SYNCHRONIZE, FALSE, g_yieldMutex);  // copies (MultiInstance=1) rename theirs; only an un-renamed LP2 has it
    long on = h ? 1 : 0;
    if (h) CloseHandle(h);
    if (InterlockedExchange(&g_chrisRunning, on) != on)
        Log(on ? "bgcopy: Chris's game (game\\LP2) is running: this copy yields, frame cap %d fps ([Dev] YieldFps)"
               : "bgcopy: Chris's game is not running any more: frame cap back to normal (was %d fps)", g_yieldIni);
    InterlockedExchange(&g_yieldNow, on ? g_yieldIni : 0);
}
// Turbo2 2026-12-02: [Dev] LightFps = a frame cap that is always on in a test copy (gamecopy\light.py: copies that run
// only `novisual` scenarios start at 640x360 and LightFps=60); the YieldFps cap above wins when it is lower. Copies only
// (NoActivate=1): never in Chris's game.
static int g_lightFps = 0;
int BgCopyYieldFps() {
    int y = (int)g_yieldNow;
    if (g_lightFps > 0 && (y == 0 || g_lightFps < y)) return g_lightFps;
    return y;
}

// Guard2 2026-11-24: the frame watchdog (see g_hangSec)
void CrashHangReport(const char* detail);  // crash.cpp
#include "../lp2_locks.h"  // Hang 2026-11-25: lock owners in the hang report
static int AppActiveByte() {  // LP2's own "window active" flag, sApp +0x20 (set by WM_ACTIVATEAPP / WM_NCACTIVATE)
    __try {
        BYTE* app = *(BYTE**)0x018D0CC0;
        return app ? app[0x20] : -1;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return -2; }
}
static DWORD WINAPI HangWatch(void*) {
    long last = -1;
    ULONGLONG since = GetTickCount64();
    bool reported = false;
    for (;;) {
        Sleep(1000);
        long f = g_frames.load();
        ULONGLONG now = GetTickCount64();
        if (f != last) {
            if (reported) Log("bgcopy: frames again after %.1f s without one (hang report above)", (now - since) / 1000.0);
            last = f; since = now; reported = false;
            continue;
        }
        if (reported || f <= 0 || now - since < (ULONGLONG)g_hangSec * 1000ULL) continue;
        reported = true;
        g_hangReports++;
        char d[700];
        ULONGLONG la = g_lastActivationMs;
        _snprintf_s(d, _TRUNCATE, "no frame for %.0f s (frame %ld); this copy in front %d, LP2 active byte %d, activations %ld "
                    "(last %s%.1f s ago), hand-backs %ld, hidden %d, Chris's game running %ld",
                    (now - since) / 1000.0, f, BgCopyFront() ? 1 : 0, AppActiveByte(), g_activations.load(),
                    la ? "" : "never, ", la ? (now - la) / 1000.0 : 0.0, g_handBacks.load(),
                    g_mainWnd && (GetWindowLongW(g_mainWnd, GWL_EXSTYLE) & kHideEx) == kHideEx ? 1 : 0, (long)g_chrisRunning);
        {   // Hang 2026-11-25: who holds LP2's sound / resource locks (a leaked one freezes the job workers)
            char locks[300];
            Lp2LockOwners(locks, sizeof(locks));
            strncat_s(d, "; LP2 locks: ", _TRUNCATE);
            strncat_s(d, locks, _TRUNCATE);
        }
        Log("bgcopy: HANG: %s: writing a hang report", d);
        CrashHangReport(d);
    }
}

void BgCopyFrame() {
    g_frames++;  // Guard2 2026-11-24: frame watchdog
    if (g_testHangSec > 0 && GetTickCount64() - g_startMs > (ULONGLONG)g_testHangSec * 1000ULL) {  // [Debug] TestHang=N
        g_testHangSec = 0;
        Log("bgcopy: [Debug] TestHang: this frame stalls for %d s on purpose", g_hangSec + 5);
        Sleep((DWORD)(g_hangSec + 5) * 1000);
    }
    bool front = BgCopyFront();
    if (!front) {
        HWND fg = GetForegroundWindow();
        if (fg) g_prevFgAny = fg;
        if (RealAppWindow(fg)) g_lastOtherFg = fg;
    }
    long gated = BgInputGated() ? 1 : 0;
    long was = g_lastGated.exchange(gated);
    if (was != gated && g_bgInput == 0)
        Log("bgcopy: input %s", gated ? (front ? "GATED (in front, but not clicked into)" : "GATED (another program is in front: keyboard / mouse / pad dropped)")
                                      : "live (this copy is in front and was clicked into)");
    static ULONGLONG next;
    ULONGLONG now = GetTickCount64();
    if (now >= next) {
        next = now + 500;
        static int yieldTick;
        if ((yieldTick++ & 3) == 0) YieldCheck();  // Smooth 2026-11-06: every 2 s
        if (g_noActivate && g_mainWnd && !front && AboveForeground(g_mainWnd)) {
            static long n;
            if (n++ < 5) Log("bgcopy: window found above the window in front: sent to the bottom of the z-order");
            g_sinks++;
            Sink(g_mainWnd);
        }
        if (g_bgInput == 0) {
            ui::InputInstall();  // XInputGetState (ui_input.cpp) as soon as xinput1_3.dll is there, not only in menus
            TryHookXInputSet();
        }
    }
}

void BgCopyInstall() {
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    g_bgInput = GetPrivateProfileIntW(L"Dev", L"BackgroundInput", 1, ini.c_str());
    g_noActivate = GetPrivateProfileIntW(L"Dev", L"NoActivate", 0, ini.c_str());
    g_guardSec = GetPrivateProfileIntW(L"Dev", L"NoActivateGuard", 30, ini.c_str());
    g_hide = g_noActivate ? GetPrivateProfileIntW(L"Dev", L"HideWindow", 1, ini.c_str()) : 0;  // Guard2 2026-11-24
    g_hangSec = g_noActivate ? GetPrivateProfileIntW(L"Dev", L"HangReport", 20, ini.c_str()) : 0;  // Guard2 2026-11-24
    if (g_hangSec > 0) CloseHandle(CreateThread(nullptr, 0, HangWatch, nullptr, 0, nullptr));
    if (g_hangSec > 0) g_testHangSec = GetPrivateProfileIntW(L"Debug", L"TestHang", 0, ini.c_str());
    g_startMs = GetTickCount64();
    g_yieldIni = GetPrivateProfileIntW(L"Dev", L"YieldFps", 60, ini.c_str());  // Smooth 2026-11-06
    g_lightFps = g_noActivate ? GetPrivateProfileIntW(L"Dev", L"LightFps", 0, ini.c_str()) : 0;  // Turbo2 2026-12-02 (light.py)
    if (g_lightFps > 0 && g_lightFps < 20) g_lightFps = 20;
    {  // Smooth 2026-11-06
        std::string a(ini.begin(), ini.end());
        GetPrivateProfileStringA("Dev", "YieldMutex", "sPlanetMain", g_yieldMutex, sizeof(g_yieldMutex), a.c_str());
    }
    Log("bgcopy: [Dev] BackgroundInput=%d NoActivate=%d NoActivateGuard=%d HideWindow=%d YieldFps=%d LightFps=%d", g_bgInput, g_noActivate,
        g_guardSec, g_hide, g_noActivate ? g_yieldIni : 0, g_lightFps);  // Smooth 2026-11-06: YieldFps; Turbo2: LightFps
    HMODULE exe = GetModuleHandleW(nullptr);
    {  // Report 2026-11-29: the key reads are hooked in every copy (pass-through unless gated or the note box is up)
        HMODULE u = GetModuleHandleW(L"user32.dll");
        HookCode((void*)GetProcAddress(u, "GetAsyncKeyState"), (void*)hkGetAsyncKeyState, (void**)&oGetAsyncKeyState, "user32!GetAsyncKeyState (bgcopy)");
        HookCode((void*)GetProcAddress(u, "GetKeyState"), (void*)hkGetKeyState, (void**)&oGetKeyState, "user32!GetKeyState (bgcopy)");
        HookCode((void*)GetProcAddress(u, "GetKeyboardState"), (void*)hkGetKeyboardState, (void**)&oGetKeyboardState, "user32!GetKeyboardState (bgcopy)");
    }
    if (g_bgInput == 0) {
        HookIat(exe, "USER32.dll", "ClipCursor", (void*)hkClipCursor, (void**)&oClipCursor);
        HookIat(exe, "USER32.dll", "SetCursorPos", (void*)hkSetCursorPos, (void**)&oSetCursorPos);
        HookIat(exe, "USER32.dll", "GetCursorPos", (void*)hkGetCursorPos, (void**)&oGetCursorPos);
        HookIat(exe, "USER32.dll", "ShowCursor", (void*)hkShowCursor, (void**)&oShowCursor);  // (ui_main.cpp chains on top)
    }
    if (g_noActivate) {
        HookIat(exe, "USER32.dll", "SetForegroundWindow", (void*)hkSetForegroundWindow, (void**)&oSetForegroundWindow);
        HookIat(exe, "USER32.dll", "SetActiveWindow", (void*)hkSetActiveWindow, (void**)&oSetActiveWindow);
        HookIat(exe, "USER32.dll", "AttachThreadInput", (void*)hkAttachThreadInput, (void**)&oAttachThreadInput);
        HookIat(exe, "USER32.dll", "ShowWindow", (void*)hkShowWindow, (void**)&oShowWindow);
        HookIat(exe, "USER32.dll", "SetWindowPos", (void*)hkSetWindowPos, (void**)&oSetWindowPos);  // after window.cpp's
        HookIat(exe, "USER32.dll", "SystemParametersInfoA", (void*)hkSystemParametersInfoA, (void**)&oSystemParametersInfoA);
        HookIat(exe, "USER32.dll", "CreateWindowExW", (void*)hkCreateWindowExW, (void**)&oCreateWindowExW);  // after window.cpp's
    }
}

// door input.selfTest 1: feeds fake input through the same filters the game's reads go through and checks that a
// background copy drops it. Needs to be gated (in the background). Safe for the desktop: the cursor calls aim at where
// the cursor already is / the whole screen, and only run when the import slot really is our hook.
static long g_selfTest = -1;  // -1 not run; else bits of the checks that passed (see the log), 0x80000000 = not gated
static void** IatSlot(const char* func) {
    auto base = (BYTE*)GetModuleHandleW(nullptr);
    auto nt = (IMAGE_NT_HEADERS32*)(base + ((IMAGE_DOS_HEADER*)base)->e_lfanew);
    auto& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    for (auto imp = (IMAGE_IMPORT_DESCRIPTOR*)(base + dir.VirtualAddress); imp->Name; imp++) {
        if (_stricmp((char*)(base + imp->Name), "USER32.dll")) continue;
        auto names = (IMAGE_THUNK_DATA32*)(base + imp->OriginalFirstThunk);
        auto slots = (IMAGE_THUNK_DATA32*)(base + imp->FirstThunk);
        for (; names->u1.AddressOfData; names++, slots++) {
            if (IMAGE_SNAP_BY_ORDINAL32(names->u1.Ordinal)) continue;
            if (!strcmp((char*)((IMAGE_IMPORT_BY_NAME*)(base + names->u1.AddressOfData))->Name, func)) return (void**)&slots->u1.Function;
        }
    }
    return nullptr;
}
static long SelfTest() {
    if (!BgInputGated()) { Log("bgcopy: self-test needs the copy in the background (not gated now)"); return (long)0x80000000; }
    long ok = 0;
    DIMOUSESTATE2 m = {};
    m.lX = 7; m.lY = -3; m.rgbButtons[0] = 0x80;
    long d0 = g_dropMouse;
    BgCopyDeviceState(1, sizeof(m), &m);
    if (!m.lX && !m.lY && !m.rgbButtons[0] && g_dropMouse == d0 + 1) ok |= 1;
    BYTE keys[256] = {};
    keys[DIK_W] = 0x80; keys[DIK_LSHIFT] = 0x80;
    long k0 = g_dropKeys;
    BgCopyDeviceState(2, sizeof(keys), keys);
    if (!keys[DIK_W] && !keys[DIK_LSHIFT] && g_dropKeys == k0 + 1) ok |= 2;
    DWORD n = 5;
    BgCopyDeviceData(1, &n);
    if (n == 0) ok |= 4;
    struct { WORD b; BYTE lt, rt; SHORT lx, ly, rx, ry; } pad = {0x1000, 200, 0, 30000, 0, 0, -20000};  // A, LT, sticks
    DWORD pk1 = 1234, pk2 = 1240;
    long p0 = g_dropPad;
    BgCopyPadState(3, &pk1, &pad, sizeof(pad));
    bool zero = !pad.b && !pad.lt && !pad.lx && !pad.ry;
    pad.b = 0x2000;
    BgCopyPadState(3, &pk2, &pad, sizeof(pad));
    if (zero && !pad.b && pk1 == pk2 && g_dropPad == p0 + 2) ok |= 8;
    // the real controller 0 through LP2's hooked XInputGetState (zeroed if a pad is connected and held)
    HMODULE x = GetModuleHandleW(L"xinput1_3.dll");
    using XGet = DWORD(WINAPI*)(DWORD, void*);
    auto xget = x ? (XGet)GetProcAddress(x, "XInputGetState") : nullptr;
    BYTE xs[16] = {};
    DWORD xr = xget ? xget(0, xs) : 0xFFFFFFFF;
    bool xzero = true;
    for (int i = 4; i < 16; i++) xzero &= xs[i] == 0;
    if (xr != ERROR_SUCCESS || xzero) ok |= 16;
    // GetAsyncKeyState / GetKeyboardState hooks are in place
    if (oGetAsyncKeyState && oGetKeyState && oGetKeyboardState) ok |= 32;
    // the exe's cursor calls (only through our hook; aimed so that nothing would change even if they went through)
    void** sp = IatSlot("SetCursorPos");
    void** cp = IatSlot("ClipCursor");
    POINT c0 = {}, c1 = {};
    GetCursorPos(&c0);
    RECT clip0 = {}, clip1 = {};
    GetClipCursor(&clip0);
    long b0 = g_blockedCursor;
    if (sp && *sp == (void*)hkSetCursorPos) ((SetCursorPos_t)*sp)(c0.x, c0.y);
    if (cp && *cp == (void*)hkClipCursor) ((ClipCursor_t)*cp)(&clip0);
    GetCursorPos(&c1);
    GetClipCursor(&clip1);
    if (sp && cp && *sp == (void*)hkSetCursorPos && *cp == (void*)hkClipCursor && g_blockedCursor == b0 + 2 && EqualRect(&clip0, &clip1)) ok |= 64;
    // the exe's focus calls go through our hooks
    void* f1 = IatSlot("SetForegroundWindow") ? *IatSlot("SetForegroundWindow") : nullptr;
    void* f2 = IatSlot("AttachThreadInput") ? *IatSlot("AttachThreadInput") : nullptr;
    if (!g_noActivate || (f1 == (void*)hkSetForegroundWindow && f2 == (void*)hkAttachThreadInput)) ok |= 128;
    Log("bgcopy: self-test 0x%02lX of 0xFF: mouse %s, keyboard %s, buffered %s, pad filter %s, real pad 0 %s (XInputGetState %lu), "
        "key hooks %s, cursor calls %s, focus hooks %s", ok, ok & 1 ? "dropped" : "FAIL", ok & 2 ? "dropped" : "FAIL",
        ok & 4 ? "dropped" : "FAIL", ok & 8 ? "zeroed" : "FAIL", ok & 16 ? "nothing" : "FAIL", xr, ok & 32 ? "in" : "FAIL",
        ok & 64 ? "held back" : "FAIL", ok & 128 ? "in" : "FAIL");
    return ok;
}
bool BgCopyDoorSet(const char* n, double v) {
    if (!strcmp(n, "selfTest") && v == 1) { g_selfTest = SelfTest(); return true; }
    return false;
}

bool BgCopyDoorGet(const char* n, double* v) {
    if (!strcmp(n, "gated")) *v = BgInputGated() ? 1 : 0;
    else if (!strcmp(n, "front")) *v = BgCopyFront() ? 1 : 0;
    else if (!strcmp(n, "backgroundInput")) *v = g_bgInput;
    else if (!strcmp(n, "noActivate")) *v = g_noActivate ? (GuardActive() ? 2 : 1) : 0;
    else if (!strcmp(n, "droppedMouse")) *v = g_dropMouse;
    else if (!strcmp(n, "droppedKeys")) *v = g_dropKeys;
    else if (!strcmp(n, "droppedPad")) *v = g_dropPad;
    else if (!strcmp(n, "droppedRumble")) *v = g_dropVib;
    else if (!strcmp(n, "blockedCursor")) *v = g_blockedCursor;
    else if (!strcmp(n, "blockedClip")) *v = g_bClip;
    else if (!strcmp(n, "blockedCursorPos")) *v = g_bPos;
    else if (!strcmp(n, "blockedHide")) *v = g_bShow;
    else if (!strcmp(n, "blockedFocus")) *v = g_blockedFocus;
    else if (!strcmp(n, "handBacks")) *v = g_handBacks;
    else if (!strcmp(n, "activations")) *v = g_activations;
    else if (!strcmp(n, "clickActivations")) *v = g_clickActivations;
    else if (!strcmp(n, "xinputHooked")) *v = g_xsetDone ? 1 : 0;
    else if (!strcmp(n, "sinks")) *v = g_sinks;
    else if (!strcmp(n, "hidden")) *v = g_hide && g_mainWnd && (GetWindowLongW(g_mainWnd, GWL_EXSTYLE) & kHideEx) == kHideEx ? 1 : 0;  // Guard2 2026-11-24
    else if (!strcmp(n, "raisesBlocked")) *v = g_raisesBlocked;  // Guard2 2026-11-24
    else if (!strcmp(n, "hangReports")) *v = g_hangReports;  // Guard2 2026-11-24
    else if (!strcmp(n, "armed")) *v = g_armed ? 1 : 0;
    else if (!strcmp(n, "selfTest")) *v = g_selfTest;
    else if (!strcmp(n, "yieldFps")) *v = g_yieldNow;          // Smooth 2026-11-06
    else if (!strcmp(n, "chrisRunning")) *v = g_chrisRunning;  // Smooth 2026-11-06
    else return false;
    return true;
}
