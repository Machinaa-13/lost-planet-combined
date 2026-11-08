// Mouse 2026-11-07: the one owner of the OS cursor clip (rewrite of the 2026-11-02 version of this file).
//
// Chris 2026-11-07 (game\LP2, borderless 5120x1440, a second 2560x1440 monitor left of it): "the cursor still works
// behind the game", in gameplay and in menus. Cause: LP2's sMouse::vfunc_06 0x00693320 calls ClipCursor(NULL) EVERY
// frame unless it clips itself, and it clips only while sMouse +0x29 is set, which sPlanetMouse::vfunc_06 0x00856B30
// makes sApp +0x20 (window active) && sMain mIsMouseMoveLimitWindow (+0x14896). sPlanetPad::vfunc_06 0x00861F20 sets
// that one to "the top area is not aLogo / aPowerOn / aTitle / aGuide, or sRender +0x21". So in the title and the main
// menu LP2 released the clip every frame, and the 2026-11-02 version (clip only when the rect changed) lost every
// time. In gameplay LP2 clips by itself, but anything else that released the clip (another program's ClipCursor(NULL),
// Ctrl+Alt+Del / UAC / Win+L, which reset it) was never put back.
//
// Now (one owner, LPC.ini [Mouse] ConfineCursor=1, the default; the old [Display] ClipCursor is the fallback):
//  - while the game window is in front (and, in a copy, input is live: bgcopy's gate) the cursor is confined to the
//    window's client area: checked every frame from the Present hook (GetClipCursor) and put back at once if anything
//    released or changed it.
//  - the exe's own ClipCursor calls (its import slot; in copies bgcopy's hook sits above ours and filters first) never
//    fight that: NULL is swallowed while we confine, a rect while we don't confine is refused, and NULL while nobody in
//    this process holds a clip is dropped, so an LP2 in the background no longer releases other programs' clips.
//  - not in front / minimised / gated: released at once, also from a 50 ms watchdog thread, so a game stuck in a load
//    never keeps the mouse trapped after Alt+Tab. A clip that isn't ours any more (another program's) is left alone.
//  - visibility: ui_main.cpp keeps the Windows arrow off over the window while our UI is on (our menus and the F11
//    overlay draw their own cursor from raw DirectInput deltas; gameplay shows none); with [UI] NewMenus=0 LP2's sMouse
//    does ShowCursor(+0x28). That stays as it was; the exe's ShowCursor calls are recorded here for the door.
//  - no SetCursorPos from us: the camera takes raw DirectInput counts, there is nothing to recentre.
// ConfineCursor=0: LP2's own behaviour (it clips in gameplay only), still without releasing other programs' clips.
//
// Door (fields.cpp, area "input"): input.confine, input.clip*, input.lp2*, input.show*, input.cursor*,
// input.simulateActive (a background copy runs the whole logic on a virtual clip, never the real one: it never takes
// the foreground or touches the desktop's cursor), input.simulateLoss, input.clipTest.
// Notes: notes\engine\input.md "Cursor owner (Mouse, 2026-11-07)".
#include "lpc.h"
#include "dev/bgcopy.h"
#include "ui/ui.h"
#include <intrin.h>
#include <cstring>

namespace {

CRITICAL_SECTION* Cs() {
    static CRITICAL_SECTION cs;
    static bool once = (InitializeCriticalSection(&cs), true);
    (void)once;
    return &cs;
}
struct Lock {
    Lock() { EnterCriticalSection(Cs()); }
    ~Lock() { LeaveCriticalSection(Cs()); }
};

int g_enabled = -1;          // [Mouse] ConfineCursor
HWND g_wnd;                  // the swapchain's window (first Present)
volatile long g_simActive;   // door input.simulateActive

// real clip (the desktop's)
bool g_realHeld;             // a clip we set is in force (as far as we know)
RECT g_realRect;
bool g_lp2Held;              // ConfineCursor=0: LP2's own rect went through
// virtual clip (simulateActive in a background copy)
bool g_simHeld;
RECT g_simRect, g_simClip;
bool g_simClipInit;

RECT g_want;                 // the client rect in screen coordinates (last frame)
bool g_wantOk;
long g_mode;                 // 0 released, 1 gameplay, 2 our menu / UI capture, 3 F11 overlay, 4 LP2 cursor (Flash)

enum By : long {
    kNone = 0, kClipped = 1, kReapplied = 2, kReleased = 3, kForeignLeft = 4, kWatchReleased = 5,
    kLp2NullSwallowed = 6, kLp2NullDropped = 7, kLp2RectInForce = 8, kLp2RectRefused = 9,
    kLp2Passed = 10, kLp2NullPassed = 11, kSimClipped = 12, kSimReapplied = 13, kSimReleased = 14,
};
long g_lastBy;
DWORD g_lastCaller;          // exe return address of the last ClipCursor call that reached us
long g_lastNull = -1;
long g_ownerClips, g_reapplies, g_releases, g_watchReleases, g_foreignLeft, g_realCalls;
long g_lp2Null, g_lp2NullSwallowed, g_lp2NullDropped, g_lp2Rect, g_lp2RectRefused;
long g_simClips, g_simReapplies, g_simReleases;
long g_showCalls, g_showLast = -1, g_showRet;
DWORD g_showCaller;
long g_clipTest = -1;

using ClipCursor_t = BOOL(WINAPI*)(const RECT*);
using ShowCursor_t = int(WINAPI*)(BOOL);
ClipCursor_t oClipCursor = ClipCursor;
ShowCursor_t oShowCursor = ShowCursor;

void LoadIni() {
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    int old = GetPrivateProfileIntW(L"Display", L"ClipCursor", 1, ini.c_str());
    g_enabled = GetPrivateProfileIntW(L"Mouse", L"ConfineCursor", old, ini.c_str()) != 0 ? 1 : 0;
}

// who called: the exe's return address. Our import hook is called straight from the exe in Chris's copy (ClipCursor);
// with bgcopy / ui_main's hooks above it, the EBP chain is walked through our own DLL's frames (best effort: /O2 code
// may omit frame pointers). 0 = not from the exe (our own code, e.g. ui_main's window-thread ShowCursor loop).
bool InExe(DWORD a) { return a >= 0x00400000 && a < 0x00400000 + kExeSizeOfImage; }
bool InUs(DWORD a) {
    static DWORD lo, hi;
    if (!lo) {
        HMODULE m = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)&InUs, &m);
        auto base = (BYTE*)m;
        auto nt = (IMAGE_NT_HEADERS32*)(base + ((IMAGE_DOS_HEADER*)base)->e_lfanew);
        hi = (DWORD)(uintptr_t)base + nt->OptionalHeader.SizeOfImage;
        lo = (DWORD)(uintptr_t)base;
    }
    return a >= lo && a < hi;
}
DWORD ExeCaller(void* ret) {
    DWORD r = (DWORD)(uintptr_t)ret;
    if (InExe(r)) return r;
    if (!InUs(r)) return 0;
    void* f[8];
    USHORT n = RtlCaptureStackBackTrace(1, 8, f, nullptr);
    for (USHORT i = 0; i < n; i++) {
        DWORD a = (DWORD)(uintptr_t)f[i];
        if (InExe(a)) return a;
        if (!InUs(a)) return 0;  // through Windows (a window procedure): not the exe's call
    }
    return 0;
}

RECT VirtualScreen() {
    RECT v;
    v.left = GetSystemMetrics(SM_XVIRTUALSCREEN);
    v.top = GetSystemMetrics(SM_YVIRTUALSCREEN);
    v.right = v.left + GetSystemMetrics(SM_CXVIRTUALSCREEN);
    v.bottom = v.top + GetSystemMetrics(SM_CYVIRTUALSCREEN);
    return v;
}
RECT Effective(const RECT& r) {  // what GetClipCursor reports after ClipCursor(&r)
    RECT v = VirtualScreen(), o;
    if (!IntersectRect(&o, &r, &v)) o = v;
    return o;
}
bool ClientScreenRect(HWND w, RECT* out) {
    RECT r;
    if (!w || !IsWindow(w) || !GetClientRect(w, &r) || r.right <= 0 || r.bottom <= 0) return false;
    POINT a = {0, 0}, b = {r.right, r.bottom};
    ClientToScreen(w, &a);
    ClientToScreen(w, &b);
    *out = RECT{a.x, a.y, b.x, b.y};
    return true;
}

uint8_t ReadU8(DWORD global, DWORD off, bool* ok) {  // a byte of an LP2 singleton; guarded (pipe thread, any time)
    __try {
        uint8_t* p = *(uint8_t**)global;
        if (!p) { *ok = false; return 0; }
        *ok = true;
        return p[off];
    } __except (EXCEPTION_EXECUTE_HANDLER) { *ok = false; return 0; }
}
bool Lp2CursorWanted() { bool ok; return ReadU8(0x018DE828, 0x28, &ok) != 0 && ok; }  // sPlanetMouse +0x28

void RealClip(const RECT* r) { g_realCalls++; ::ClipCursor(r); }

void ReleaseReal(long by) {
    if (!g_realHeld) return;
    g_realHeld = false;
    RECT cur, e = Effective(g_realRect);
    GetClipCursor(&cur);
    if (EqualRect(&cur, &e)) {
        RealClip(nullptr);
        g_releases++;
        g_lastBy = by;
        Log("mouse: cursor released (%s)", by == kWatchReleased ? "watchdog: the game is not in front" : "not in front / minimised / gated / off");
    } else {
        g_foreignLeft++;
        g_lastBy = kForeignLeft;
        Log("mouse: our clip was already replaced (now %ld,%ld..%ld,%ld): left alone", cur.left, cur.top, cur.right, cur.bottom);
    }
}

bool RealActive(HWND w, bool ok) { return g_enabled && ok && BgCopyFront() && !BgInputGated() && !IsIconic(w); }

// LP2 calls ClipCursor once a frame (sMouse::vfunc_06): a second check per frame between our Present checks, so a clip
// released by someone else (e.g. an old background copy without bgcopy, which calls ClipCursor(NULL) every frame) is
// back within the game update, not only at the next Present.
void RecheckReal() {
    if (!g_realHeld) return;
    RECT cur, e = Effective(g_realRect);
    GetClipCursor(&cur);
    if (EqualRect(&cur, &e)) return;
    if (!BgCopyFront() || BgInputGated() || (g_wnd && IsIconic(g_wnd))) { ReleaseReal(kReleased); return; }
    RealClip(&g_realRect);
    long n = ++g_reapplies;
    g_lastBy = kReapplied;
    if (n <= 5 || (n % 500) == 0)
        Log("mouse: clip had been released / changed (was %ld,%ld..%ld,%ld): put back from the game update (%ld times so far)",
            cur.left, cur.top, cur.right, cur.bottom, n);
}

void FrameLocked(HWND w) {
    if (g_enabled < 0) LoadIni();
    RECT r = {};
    bool ok = ClientScreenRect(w, &r);
    if (ok) g_want = r;
    g_wantOk = ok;
    bool realOn = RealActive(w, ok);
    bool simOn = g_enabled && ok && g_simActive && !realOn && !IsIconic(w);
    if (realOn) {
        RECT cur, e = Effective(r);
        GetClipCursor(&cur);
        if (!g_realHeld || !EqualRect(&g_realRect, &r) || !EqualRect(&cur, &e)) {
            bool again = g_realHeld && EqualRect(&g_realRect, &r);
            RealClip(&r);
            g_realRect = r;
            g_realHeld = true;
            if (again) {
                long n = ++g_reapplies;
                g_lastBy = kReapplied;
                if (n <= 5 || (n % 500) == 0)
                    Log("mouse: clip had been released / changed (was %ld,%ld..%ld,%ld): put back (%ld times so far)",
                        cur.left, cur.top, cur.right, cur.bottom, n);
            } else {
                g_ownerClips++;
                g_lastBy = kClipped;
                Log("mouse: cursor confined to the game window %ld,%ld..%ld,%ld", r.left, r.top, r.right, r.bottom);
            }
        }
    } else if (g_realHeld) {
        ReleaseReal(kReleased);
    }
    if (simOn) {
        if (!g_simClipInit) { GetClipCursor(&g_simClip); g_simClipInit = true; }
        RECT e = Effective(r);
        if (!g_simHeld || !EqualRect(&g_simRect, &r) || !EqualRect(&g_simClip, &e)) {
            bool again = g_simHeld && EqualRect(&g_simRect, &r);
            g_simClip = e;
            g_simRect = r;
            g_simHeld = true;
            if (again) { g_simReapplies++; g_lastBy = kSimReapplied; }
            else { g_simClips++; g_lastBy = kSimClipped; Log("mouse: (simulated) cursor confined to %ld,%ld..%ld,%ld", r.left, r.top, r.right, r.bottom); }
        }
    } else if (g_simHeld) {
        g_simHeld = false;
        g_simClip = VirtualScreen();
        g_simReleases++;
        g_lastBy = kSimReleased;
        Log("mouse: (simulated) cursor released");
    }
    g_mode = !(realOn || simOn) ? 0 : OverlayOpen() ? 3 : UiCapturing() ? 2 : Lp2CursorWanted() ? 4 : 1;
}

// ---------------------------------------------------------------- the exe's imports
BOOL WINAPI hkClipCursor(const RECT* r) {
    DWORD caller = ExeCaller(_ReturnAddress());
    Lock l;
    g_lastCaller = caller;
    g_lastNull = r ? 0 : 1;
    if (g_enabled < 0) LoadIni();
    if (!g_enabled) {  // LP2's own behaviour, minus releasing other programs' clips
        if (r) {
            g_lp2Rect++;
            BOOL ok = oClipCursor(r);
            g_lp2Held = ok != FALSE;
            g_lastBy = kLp2Passed;
            return ok;
        }
        g_lp2Null++;
        if (g_lp2Held) { g_lp2Held = false; g_lastBy = kLp2NullPassed; return oClipCursor(nullptr); }
        g_lp2NullDropped++;
        g_lastBy = kLp2NullDropped;
        return TRUE;
    }
    RecheckReal();
    if (!r) {
        long n = ++g_lp2Null;
        if (g_realHeld || g_simHeld) { g_lp2NullSwallowed++; g_lastBy = kLp2NullSwallowed; }
        else { g_lp2NullDropped++; g_lastBy = kLp2NullDropped; }
        if (n == 1) {
            DWORD off = 0;
            const char* s = SymbolNear(caller, &off);
            Log("mouse: the exe's ClipCursor(NULL) is ours to decide from now on (first from %08lX %s+0x%lX)", caller, s ? s : "?", off);
        }
        return TRUE;
    }
    g_lp2Rect++;
    if (g_realHeld || g_simHeld) g_lastBy = kLp2RectInForce;
    else { g_lp2RectRefused++; g_lastBy = kLp2RectRefused; }
    return TRUE;
}

int WINAPI hkShowCursor(BOOL show) {
    int r = oShowCursor(show);
    g_showCalls++;
    g_showLast = show ? 1 : 0;
    g_showRet = r;
    g_showCaller = ExeCaller(_ReturnAddress());
    return r;
}

DWORD WINAPI WatchThread(void*) {  // release within 50 ms of losing the front, whatever the game thread is doing
    for (;;) {
        Sleep(50);
        if (!g_realHeld) continue;
        Lock l;
        if (g_realHeld && (!BgCopyFront() || BgInputGated() || (g_wnd && IsIconic(g_wnd)) || !g_enabled)) {
            g_watchReleases++;
            ReleaseReal(kWatchReleased);
        }
    }
}

// ---------------------------------------------------------------- door test (copy in the background)
long ClipTest() {
    Lock l;
    if (g_enabled <= 0) { Log("mouse: clip test needs [Mouse] ConfineCursor=1"); return -3; }
    if (RealActive(g_wnd, ClientScreenRect(g_wnd, &g_want))) { Log("mouse: clip test refused: this copy is in front with live input"); return -2; }
    long saveSim = g_simActive, calls0 = g_realCalls, bits = 0;
    RECT real0, real1;
    GetClipCursor(&real0);
    g_simActive = 1;
    FrameLocked(g_wnd);                                                            // 1: simulated confine
    RECT e = Effective(g_want);
    if (g_simHeld && EqualRect(&g_simClip, &e)) bits |= 1;
    long sw0 = g_lp2NullSwallowed;
    for (int i = 0; i < 3; i++) hkClipCursor(nullptr);                             // 2: LP2's per-frame NULL
    if (g_lp2NullSwallowed == sw0 + 3 && g_simHeld && EqualRect(&g_simClip, &e)) bits |= 2;
    long rc0 = g_lp2Rect, rr0 = g_lp2RectRefused;
    RECT w = g_want;
    hkClipCursor(&w);                                                              // 4: LP2's own rect: ours in force
    if (g_lp2Rect == rc0 + 1 && g_lp2RectRefused == rr0 && g_lastBy == kLp2RectInForce) bits |= 4;
    long ra0 = g_simReapplies;
    g_simClip = VirtualScreen();                                                   // 8: something released it
    FrameLocked(g_wnd);
    if (g_simReapplies == ra0 + 1 && EqualRect(&g_simClip, &e)) bits |= 8;
    long rl0 = g_simReleases;
    g_simActive = 0;                                                               // 16: focus lost
    FrameLocked(g_wnd);
    RECT vs = VirtualScreen();
    if (g_simReleases == rl0 + 1 && !g_simHeld && EqualRect(&g_simClip, &vs)) bits |= 16;
    long nd0 = g_lp2NullDropped;
    hkClipCursor(nullptr);                                                         // 32: NULL while not holding: dropped
    if (g_lp2NullDropped == nd0 + 1) bits |= 32;
    rr0 = g_lp2RectRefused;
    hkClipCursor(&w);                                                              // 64: a rect while released: refused
    if (g_lp2RectRefused == rr0 + 1) bits |= 64;
    GetClipCursor(&real1);                                                         // 128: the desktop never touched
    if (g_realCalls == calls0 && EqualRect(&real0, &real1) && !g_realHeld) bits |= 128;
    g_simActive = saveSim;
    FrameLocked(g_wnd);
    Log("mouse: clip test 0x%02lX of 0xFF: confine %s, LP2 NULL swallowed %s, LP2 rect %s, put back %s, released %s, "
        "NULL dropped %s, rect refused %s, desktop clip untouched %s (now %ld,%ld..%ld,%ld)", bits,
        bits & 1 ? "ok" : "FAIL", bits & 2 ? "ok" : "FAIL", bits & 4 ? "ok" : "FAIL", bits & 8 ? "ok" : "FAIL",
        bits & 16 ? "ok" : "FAIL", bits & 32 ? "ok" : "FAIL", bits & 64 ? "ok" : "FAIL", bits & 128 ? "ok" : "FAIL",
        real1.left, real1.top, real1.right, real1.bottom);
    return bits;
}

}  // namespace

void MouseClipInstall() {  // main.cpp, BEFORE BgCopyInstall: in copies bgcopy's import hooks then sit above ours
    LoadIni();
    HMODULE exe = GetModuleHandleW(nullptr);
    HookIat(exe, "USER32.dll", "ClipCursor", (void*)hkClipCursor, (void**)&oClipCursor);
    HookIat(exe, "USER32.dll", "ShowCursor", (void*)hkShowCursor, (void**)&oShowCursor);
    CloseHandle(CreateThread(nullptr, 0, WatchThread, nullptr, 0, nullptr));
    Log("mouse: cursor owner in ([Mouse] ConfineCursor=%d)", g_enabled);
}

void MouseClipFrame(HWND w) {  // overlay.cpp Present hook, every frame
    if (!w) return;
    Lock l;
    g_wnd = w;
    FrameLocked(w);
}

void MouseClipRelease() {  // crash handler / process exit: never leave the desktop's mouse trapped
    bool locked = TryEnterCriticalSection(Cs()) != FALSE;  // (the thread that held it may be gone)
    if (g_realHeld) ReleaseReal(kReleased);
    if (locked) LeaveCriticalSection(Cs());
}

bool MouseClipDoorSet(const char* n, double v) {
    if (!strcmp(n, "confine")) { Lock l; g_enabled = v != 0 ? 1 : 0; return true; }
    if (!strcmp(n, "simulateActive")) { g_simActive = v != 0 ? 1 : 0; return true; }
    if (!strcmp(n, "simulateLoss")) { Lock l; if (g_simHeld) g_simClip = VirtualScreen(); return true; }
    if (!strcmp(n, "clipTest")) { g_clipTest = ClipTest(); return true; }
    return false;
}

bool MouseClipDoorGet(const char* n, double* v) {
    RECT now;
    GetClipCursor(&now);
    bool ok = false;
    if (!strcmp(n, "confine")) *v = g_enabled;
    else if (!strcmp(n, "simulateActive")) *v = g_simActive;
    else if (!strcmp(n, "simulateLoss")) *v = g_simHeld && !EqualRect(&g_simClip, &g_simRect) ? 1 : 0;
    else if (!strcmp(n, "clipTest")) *v = g_clipTest;
    else if (!strcmp(n, "clipMode")) *v = g_mode;
    else if (!strcmp(n, "clipHeld")) *v = g_realHeld ? 1 : g_simHeld ? 2 : 0;
    else if (!strcmp(n, "clipOurs")) { RECT e = Effective(g_realRect); *v = g_realHeld && EqualRect(&now, &e) ? 1 : 0; }
    else if (!strcmp(n, "clipBy")) *v = g_lastBy;
    else if (!strcmp(n, "clipCaller")) *v = g_lastCaller;
    else if (!strcmp(n, "clipLastNull")) *v = g_lastNull;
    else if (!strcmp(n, "clipL")) *v = g_want.left;
    else if (!strcmp(n, "clipT")) *v = g_want.top;
    else if (!strcmp(n, "clipR")) *v = g_want.right;
    else if (!strcmp(n, "clipB")) *v = g_want.bottom;
    else if (!strcmp(n, "clipNowL")) *v = now.left;
    else if (!strcmp(n, "clipNowT")) *v = now.top;
    else if (!strcmp(n, "clipNowR")) *v = now.right;
    else if (!strcmp(n, "clipNowB")) *v = now.bottom;
    else if (!strcmp(n, "simClipL")) *v = g_simClip.left;
    else if (!strcmp(n, "simClipT")) *v = g_simClip.top;
    else if (!strcmp(n, "simClipR")) *v = g_simClip.right;
    else if (!strcmp(n, "simClipB")) *v = g_simClip.bottom;
    else if (!strcmp(n, "ownerClips")) *v = g_ownerClips;
    else if (!strcmp(n, "ownerReapplies")) *v = g_reapplies;
    else if (!strcmp(n, "ownerReleases")) *v = g_releases;
    else if (!strcmp(n, "watchReleases")) *v = g_watchReleases;
    else if (!strcmp(n, "foreignLeft")) *v = g_foreignLeft;
    else if (!strcmp(n, "realCalls")) *v = g_realCalls;
    else if (!strcmp(n, "lp2ClipNull")) *v = g_lp2Null;
    else if (!strcmp(n, "lp2ClipNullSwallowed")) *v = g_lp2NullSwallowed;
    else if (!strcmp(n, "lp2ClipNullDropped")) *v = g_lp2NullDropped;
    else if (!strcmp(n, "lp2ClipRect")) *v = g_lp2Rect;
    else if (!strcmp(n, "lp2ClipRectRefused")) *v = g_lp2RectRefused;
    else if (!strcmp(n, "simClips")) *v = g_simClips;
    else if (!strcmp(n, "simReapplies")) *v = g_simReapplies;
    else if (!strcmp(n, "simReleases")) *v = g_simReleases;
    else if (!strcmp(n, "showCalls")) *v = g_showCalls;
    else if (!strcmp(n, "showLast")) *v = g_showLast;
    else if (!strcmp(n, "showCount")) *v = g_showRet;
    else if (!strcmp(n, "showCaller")) *v = g_showCaller;
    else if (!strcmp(n, "cursorShowing")) {
        CURSORINFO ci = {sizeof(ci)};
        *v = GetCursorInfo(&ci) ? ((ci.flags & CURSOR_SHOWING) ? 1 : 0) : -1;
    } else if (!strcmp(n, "cursorInWindow")) {
        POINT p;
        *v = GetCursorPos(&p) && g_wantOk && PtInRect(&g_want, p) ? 1 : 0;
    }
    else if (!strcmp(n, "lp2CursorWanted")) { *v = ReadU8(0x018DE828, 0x28, &ok); if (!ok) *v = -1; }
    else if (!strcmp(n, "lp2ClipWanted")) { *v = ReadU8(0x018DE828, 0x29, &ok); if (!ok) *v = -1; }
    else if (!strcmp(n, "lp2Active")) { *v = ReadU8(0x018D0CC0, 0x20, &ok); if (!ok) *v = -1; }
    else if (!strcmp(n, "lp2LimitWindow")) { *v = ReadU8(0x018D08AC, 0x14896, &ok); if (!ok) *v = -1; }
    else return false;
    return true;
}
