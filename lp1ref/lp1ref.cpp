// Lumen2 2026-11-03: LP1 reference rig. A dinput8.dll proxy loaded by real LP1 (LostPlanetDX10.exe 1.004) from the
// reference run folder game\LP1run (mirrored read-only from game\LP1ref). Lets agents drive real LP1 in the background
// for reference shots: injected keyboard (real keyboard / mouse / pads ignored), free camera, back-buffer shots,
// memory peeks / pokes. Commands: game\LP1run\lp1ref.cmd (read and deleted every frame), answers in lp1ref.log.
// Never shipped, never installed in any game\LP2* copy. Notes: notes\lp1-reference.md.
#include <windows.h>
#include <intrin.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <math.h>
#include <d3d10.h>
#include <dxgi.h>
#define DIRECTINPUT_VERSION 0x0800
#include <dinput.h>
#include "MinHook.h"

static FILE *g_log;
char g_dir[MAX_PATH];   // Mirror 2026-11-06: shared with lp1door.cpp
static void Log(const char *f, ...)
{
    if (!g_log) return;
    SYSTEMTIME t; GetLocalTime(&t);
    fprintf(g_log, "[%02d:%02d:%02d.%03d] ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
    va_list a; va_start(a, f); vfprintf(g_log, f, a); va_end(a);
    fputc('\n', g_log); fflush(g_log);
}
static bool Readable(const void *p, size_t n) { return p && !IsBadReadPtr(p, n); }

// ------------------------------------------------------------------ state driven by commands
static BYTE g_keys[256];          // injected DirectInput keyboard state (DIK codes)
struct KeyPress { int dik; int frames; int delay; };
static KeyPress g_press[64];
static int g_npress;
// Mirror 2026-11-06: camera / frame / shot state shared with the LP1 door (lp1door.cpp)
bool g_cam;                       // free camera on
float g_camPos[3], g_camTgt[3], g_camFov;
static char g_shot[MAX_PATH];     // pending shot file name
static int g_waitFrames;
volatile unsigned g_frame;
void *g_lastCam;                  // last uPlanetCamera seen in getView
volatile unsigned g_shotSeq;      // shots written
char g_lastShot[MAX_PATH];
static CRITICAL_SECTION g_cmdLock; // g_pending: Present thread + door pipe threads
void DoorInstall(); void DoorMain();
void RefLog(const char *f, ...);

// ------------------------------------------------------------------ LP1 addresses (LostPlanetDX10.exe 1.004)
static const DWORD LP1_WNDPROC = 0x00428440;      // stdcall (hwnd, msg, wp, lp)
static const DWORD LP1_CAM_GETVIEW = 0x006AA250;  // uPlanetCamera vtable slot 13: thiscall (out) ret 4
static const DWORD LP1_APP = 0x00D47AD0;          // pointer; +0x20 = app active
static const DWORD LP1_STAGEWORD = 0x00CD3C50;

// ------------------------------------------------------------------ window: always "active"
typedef LRESULT(WINAPI *WndProc_t)(HWND, UINT, WPARAM, LPARAM);
static WndProc_t oWndProc;
static LRESULT WINAPI hkWndProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == WM_CLOSE || m == WM_DESTROY || m == WM_QUIT || m == WM_ENDSESSION || (m == WM_SYSCOMMAND && (w & 0xFFF0) == SC_CLOSE))
    {
        Log("window message %X wp %X", m, (unsigned)w);
        DWORD *sp = (DWORD *)_AddressOfReturnAddress();
        for (int i = 0; i < 400; i++) if (Readable(sp + i, 4) && sp[i] > 0x401000 && sp[i] < 0x00B40000) Log("  stack[%d] %08X", i, sp[i]);
    }
    if (m == WM_ACTIVATEAPP && !w) w = 1;
    if (m == WM_ACTIVATE && LOWORD(w) == WA_INACTIVE) w = WA_ACTIVE;
    if (m == WM_KILLFOCUS) return 0;
    if (m == WM_NCACTIVATE && !w) w = 1;
    return oWndProc(h, m, w, l);
}

// ------------------------------------------------------------------ DirectInput: injected keyboard, nothing else
typedef HRESULT(STDMETHODCALLTYPE *GetDeviceState_t)(IDirectInputDevice8A *, DWORD, LPVOID);
typedef HRESULT(STDMETHODCALLTYPE *GetDeviceData_t)(IDirectInputDevice8A *, DWORD, LPDIDEVICEOBJECTDATA, LPDWORD, DWORD);
typedef HRESULT(STDMETHODCALLTYPE *SetCoop_t)(IDirectInputDevice8A *, HWND, DWORD);
typedef HRESULT(STDMETHODCALLTYPE *Acquire_t)(IDirectInputDevice8A *);
typedef HRESULT(STDMETHODCALLTYPE *CreateDevice_t)(IDirectInput8A *, REFGUID, LPDIRECTINPUTDEVICE8A *, LPUNKNOWN);
static GetDeviceState_t oGetDeviceState;
static GetDeviceData_t oGetDeviceData;
static SetCoop_t oSetCoop;
static Acquire_t oAcquire;
static CreateDevice_t oCreateDevice;
// Walker 2026-11-08: injected mouse counts (door `mouse dx dy`, per mouse read; walk.py steers with them). The real
// mouse still reads as nothing. Buffered reads of the mouse get the same counts at most once per frame.
volatile int g_mouseDX, g_mouseDY;
volatile unsigned g_mouseReads;          // mouse state / data reads that carried injected counts
// Tough 2026-11-24 (from Akfix's draft): injected mouse buttons, inside LP1's process only. Door `mouse btn <left|right|
// middle|0..2> <down|up|click [frames]>`, ref commands `mbtn <0..2> [frames] [delay]` / `mhold <0..2> 0|1`. Given to
// LP1's own mouse reads: state reads get rgbButtons, buffered reads one press / release event per change. The real
// mouse buttons still read as nothing; the desktop never sees any of it.
volatile int g_mouseBtn[3];              // held by the door / mhold (until up)
static volatile int g_btnClick[3];       // frames left of a timed press (mbtn / click)
static volatile int g_btnDelay[3];       // frames before that press starts
volatile unsigned g_btnEvents;           // press / release events and state reads that carried a pressed button
static int g_btnSent[3];                 // what the buffered reads last reported
static int BtnDown(int b) { return g_mouseBtn[b] || (g_btnClick[b] > 0 && g_btnDelay[b] <= 0); }
void MouseClick(int b, int frames, int delay) { if (b >= 0 && b < 3) { g_btnDelay[b] = delay; g_btnClick[b] = frames > 0 ? frames : 1; } }
// Tough 2026-11-24: injected wheel (door `mouse wheel <notches>`, 120 per notch): the next state read gets lZ once, the
// next buffered read one DIMOFS_Z event
static volatile long g_wheelState, g_wheelData;
void MouseWheel(int notches) { g_wheelState = notches * 120; g_wheelData = notches * 120; }
static IDirectInputDevice8A *g_mouseDev;
static const GUID kSysMouse = { 0x6F1D2B60, 0xD5A0, 0x11CF, { 0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00 } };
static HRESULT STDMETHODCALLTYPE hkGetDeviceState(IDirectInputDevice8A *d, DWORD n, LPVOID out)
{
    if (n == 256) { memcpy(out, g_keys, 256); return DI_OK; }                      // keyboard
    if (n == sizeof(DIMOUSESTATE) || n == sizeof(DIMOUSESTATE2)) {                 // mouse: only injected counts
        memset(out, 0, n);
        DIMOUSESTATE *m = (DIMOUSESTATE *)out; m->lX = g_mouseDX; m->lY = g_mouseDY;
        if (g_mouseDX || g_mouseDY) g_mouseReads++;
        for (int b = 0; b < 3; b++) if (BtnDown(b)) { m->rgbButtons[b] = 0x80; g_btnEvents++; }   // Tough 2026-11-24
        if (g_wheelState) { m->lZ = InterlockedExchange(&g_wheelState, 0); g_btnEvents++; }
        return DI_OK;
    }
    return oGetDeviceState(d, n, out);                                               // pads: foreground only
}
static HRESULT STDMETHODCALLTYPE hkGetDeviceData(IDirectInputDevice8A *d, DWORD sz, LPDIDEVICEOBJECTDATA o, LPDWORD n, DWORD f)
{
    static unsigned lastFrame = ~0u;
    DWORD cap = n ? *n : 0;
    if (n) *n = 0;     // no buffered events from the real devices
    if (d == g_mouseDev && o && cap >= 2 && sz >= sizeof(DIDEVICEOBJECTDATA) && !(f & DIGDD_PEEK) && (g_mouseDX || g_mouseDY) && lastFrame != g_frame) {
        lastFrame = g_frame;
        memset(o, 0, sz * 2);
        o->dwOfs = DIMOFS_X; o->dwData = (DWORD)g_mouseDX;
        LPDIDEVICEOBJECTDATA o2 = (LPDIDEVICEOBJECTDATA)((BYTE *)o + sz); o2->dwOfs = DIMOFS_Y; o2->dwData = (DWORD)g_mouseDY;
        *n = 2; g_mouseReads++;
    }
    if (d == g_mouseDev && o && n && sz >= sizeof(DIDEVICEOBJECTDATA) && !(f & DIGDD_PEEK)) {   // Tough 2026-11-24: buttons
        for (int b = 0; b < 3 && *n < cap; b++) {
            int want = BtnDown(b) ? 1 : 0;
            if (want == g_btnSent[b]) continue;
            LPDIDEVICEOBJECTDATA e = (LPDIDEVICEOBJECTDATA)((BYTE *)o + sz * *n);
            memset(e, 0, sz);
            e->dwOfs = DIMOFS_BUTTON0 + b; e->dwData = want ? 0x80 : 0; e->dwTimeStamp = GetTickCount(); e->dwSequence = g_frame;
            g_btnSent[b] = want; (*n)++; g_btnEvents++;
        }
        if (g_wheelData && *n < cap) {
            LPDIDEVICEOBJECTDATA e = (LPDIDEVICEOBJECTDATA)((BYTE *)o + sz * *n);
            memset(e, 0, sz);
            e->dwOfs = DIMOFS_Z; e->dwData = (DWORD)InterlockedExchange(&g_wheelData, 0); e->dwTimeStamp = GetTickCount(); e->dwSequence = g_frame;
            (*n)++; g_btnEvents++;
        }
    }
    return DI_OK;
}
// every device background + non-exclusive, whatever LP1 asks: it must never own the mouse / keyboard (2026-11-03:
// LP1's exclusive mouse took Chris's cursor)
static HRESULT STDMETHODCALLTYPE hkSetCoop(IDirectInputDevice8A *d, HWND h, DWORD f)
{
    HRESULT hr = oSetCoop(d, h, DISCL_NONEXCLUSIVE | DISCL_BACKGROUND);
    Log("SetCooperativeLevel %08lX -> NONEXCLUSIVE|BACKGROUND (%08lX)", f, hr);
    return hr;
}
static HRESULT STDMETHODCALLTYPE hkAcquire(IDirectInputDevice8A *d)
{
    HRESULT hr = oAcquire(d);
    return FAILED(hr) ? DI_OK : hr;
}
static HRESULT STDMETHODCALLTYPE hkCreateDevice(IDirectInput8A *di, REFGUID g, LPDIRECTINPUTDEVICE8A *dev, LPUNKNOWN u)
{
    HRESULT hr = oCreateDevice(di, g, dev, u);
    if (SUCCEEDED(hr) && dev && *dev && IsEqualGUID(g, kSysMouse)) { g_mouseDev = *dev; Log("mouse device %p", *dev); }  // Walker 2026-11-08
    if (SUCCEEDED(hr) && dev && *dev && !oGetDeviceState) {
        void **vt = *(void ***)*dev;
        MH_CreateHook(vt[9], (void *)hkGetDeviceState, (void **)&oGetDeviceState);
        MH_CreateHook(vt[10], (void *)hkGetDeviceData, (void **)&oGetDeviceData);
        MH_CreateHook(vt[13], (void *)hkSetCoop, (void **)&oSetCoop);
        MH_CreateHook(vt[7], (void *)hkAcquire, (void **)&oAcquire);
        MH_EnableHook(MH_ALL_HOOKS);
        Log("dinput device hooks installed");
    }
    return hr;
}

typedef HRESULT(WINAPI *DI8Create_t)(HINSTANCE, DWORD, REFIID, LPVOID *, LPUNKNOWN);
extern "C" HRESULT WINAPI Proxy_DirectInput8Create(HINSTANCE h, DWORD v, REFIID r, LPVOID *o, LPUNKNOWN u)
{
    static DI8Create_t real;
    if (!real) {
        char p[MAX_PATH]; GetSystemDirectoryA(p, MAX_PATH); strcat(p, "\\dinput8.dll");
        HMODULE m = LoadLibraryA(p);
        real = m ? (DI8Create_t)GetProcAddress(m, "DirectInput8Create") : 0;
        if (!real) { Log("real dinput8 not found (%lu)", GetLastError()); return E_FAIL; }
    }
    HRESULT hr = real(h, v, r, o, u);
    if (SUCCEEDED(hr) && o && *o && !oCreateDevice) {
        void **vt = *(void ***)*o;
        MH_CreateHook(vt[3], (void *)hkCreateDevice, (void **)&oCreateDevice);
        MH_EnableHook(MH_ALL_HOOKS);
    }
    return hr;
}

// ------------------------------------------------------------------ XInput: no real pads
typedef DWORD(WINAPI *XInputGetState_t)(DWORD, void *);
static XInputGetState_t oXInputGetState;
// VsMove 2026-11-26: an injected pad for turn tests (door `pad rx ry [lx ly [buttons]]`, `pad on|off`). Real pads stay
// ignored. Off (the default): every pad reads "not connected", as before. On: pad 0 is a connected gamepad (subtype 1)
// whose sticks / buttons are only the injected values; it stays connected until LP1 quits (an unplug would make LP1
// stop for its "controller disconnected" handling), so `pad off` only centres it.
volatile int g_padOn, g_padRX, g_padRY, g_padLX, g_padLY, g_padButtons;
volatile unsigned g_padReads;
static DWORD g_padPacket;
static DWORD WINAPI hkXInputGetState(DWORD i, void *s)
{
    if (!g_padOn || i != 0 || !s) return ERROR_DEVICE_NOT_CONNECTED;
    BYTE *b = (BYTE *)s;
    memset(b, 0, 16);
    *(DWORD *)b = ++g_padPacket;
    *(WORD *)(b + 4) = (WORD)g_padButtons;
    *(SHORT *)(b + 8) = (SHORT)g_padLX; *(SHORT *)(b + 10) = (SHORT)g_padLY;
    *(SHORT *)(b + 12) = (SHORT)g_padRX; *(SHORT *)(b + 14) = (SHORT)g_padRY;
    if (g_padRX || g_padRY || g_padLX || g_padLY) g_padReads++;
    return ERROR_SUCCESS;
}
typedef DWORD(WINAPI *XInputGetCapabilities_t)(DWORD, DWORD, void *);
static XInputGetCapabilities_t oXInputGetCapabilities;
static DWORD WINAPI hkXInputGetCapabilities(DWORD i, DWORD, void *c)
{
    if (!g_padOn || i != 0 || !c) return ERROR_DEVICE_NOT_CONNECTED;
    memset(c, 0, 20);
    ((BYTE *)c)[0] = 1;   // XINPUT_DEVTYPE_GAMEPAD
    ((BYTE *)c)[1] = 1;   // XINPUT_DEVSUBTYPE_GAMEPAD (LP1 table 0x00CD2578: subtype 1 = XInput pad)
    return ERROR_SUCCESS;
}
typedef HMODULE(WINAPI *LoadLibraryA_t)(LPCSTR);
static LoadLibraryA_t oLoadLibraryA;
static void HookXInput(HMODULE m)
{
    if (!m || oXInputGetState) return;
    void *f = (void *)GetProcAddress(m, "XInputGetState");
    if (f && MH_CreateHook(f, (void *)hkXInputGetState, (void **)&oXInputGetState) == MH_OK) { MH_EnableHook(f); Log("XInputGetState blocked"); }
    void *g = (void *)GetProcAddress(m, "XInputGetCapabilities");   // VsMove 2026-11-26: real pads never detected
    if (g && MH_CreateHook(g, (void *)hkXInputGetCapabilities, (void **)&oXInputGetCapabilities) == MH_OK) { MH_EnableHook(g); Log("XInputGetCapabilities: injected pad only"); }
}
static HMODULE WINAPI hkLoadLibraryA(LPCSTR n)
{
    HMODULE m = oLoadLibraryA(n);
    if (n && m && _strnicmp(n, "xinput", 6) == 0) HookXInput(m);
    return m;
}

// ------------------------------------------------------------------ free camera (uPlanetCamera slot 13 = view matrix)
typedef void *(__fastcall *GetView_t)(void *self, void *edx, void *out);
static GetView_t oGetView;
static void *__fastcall hkGetView(void *self, void *edx, void *out)
{
    g_lastCam = self;
    if (g_cam) {
        float *f = (float *)self;
        memcpy(f + 0x30 / 4, g_camPos, 12);
        memcpy(f + 0x50 / 4, g_camTgt, 12);
        f[0x40 / 4] = 0; f[0x44 / 4] = 1; f[0x48 / 4] = 0;
        if (g_camFov > 0) f[0x24 / 4] = g_camFov;
    }
    return oGetView(self, edx, out);
}

// ------------------------------------------------------------------ commands
static unsigned ParseHex(const char *s) { return (unsigned)strtoul(s, 0, 0); }
// game calls run on LP1's main thread (inside its PeekMessageA), never from Present
static volatile int g_callKind;   // 1 flow advance, 2 area jump
static int g_callA, g_callB;
static float g_jump[4];
static BYTE g_jumpInfo[0x100];
typedef BOOL(WINAPI *PeekMessageA_t)(LPMSG, HWND, UINT, UINT, UINT);
static PeekMessageA_t oPeekMessageA;
static BOOL WINAPI hkPeekMessageA(LPMSG m, HWND h, UINT a, UINT b, UINT r)
{
    DoorMain();   // Mirror 2026-11-06: LP1 door scan / cheats / jobs on LP1's main thread
    int k = g_callKind;
    if (k) {
        g_callKind = 0;
        if (k == 1) {   // campaign flow advance 0x0065EB50, thiscall on [0x00CD2E8C] (n, 1): what uOm8318 does to end Mission 0
            void *self = *(void **)0x00CD2E8C;
            typedef int(__thiscall *Flow_t)(void *, int, int);
            if (self) { ((Flow_t)0x0065EB50)(self, g_callA, g_callB); Log("flow advance (%d, %d) done", g_callA, g_callB); }
        } else if (k == 2) {   // AreaHit area jump 0x00654CE0 (stdcall, zone info: +0x84 stage, +0x88 set, +0x90 pos, +0xA0 angle)
            memset(g_jumpInfo, 0, sizeof g_jumpInfo);
            *(int *)(g_jumpInfo + 0x84) = g_callA;
            g_jumpInfo[0x88] = 1;
            memcpy(g_jumpInfo + 0x90, g_jump, 12);
            *(float *)(g_jumpInfo + 0xA4) = g_jump[3];
            typedef void(__stdcall *Jump_t)(void *);
            ((Jump_t)0x00654CE0)(g_jumpInfo);
            Log("area jump to %03X requested", g_callA);
        }
    }
    return oPeekMessageA(m, h, a, b, r);
}

static void Command(char *line)
{
    char *c = strtok(line, " \t\r\n");
    if (!c || *c == '#') return;
    if (!strcmp(c, "key")) {            // key <dik> [frames] [delay]
        char *a = strtok(0, " \t\r\n"), *b = strtok(0, " \t\r\n"), *d = strtok(0, " \t\r\n");
        if (a && g_npress < 64) { g_press[g_npress++] = { (int)ParseHex(a), b ? atoi(b) : 6, d ? atoi(d) : 0 }; Log("key %s", a); }
    } else if (!strcmp(c, "hold")) {    // hold <dik> 0|1
        char *a = strtok(0, " \t\r\n"), *b = strtok(0, " \t\r\n");
        if (a) g_keys[ParseHex(a) & 0xFF] = (b && atoi(b)) ? 0x80 : 0;
    } else if (!strcmp(c, "mbtn")) {    // Tough 2026-11-24: mbtn <0 left|1 right|2 middle> [frames 6] [delay 0]
        char *a = strtok(0, " \t\r\n"), *b = strtok(0, " \t\r\n"), *d = strtok(0, " \t\r\n");
        if (a) { MouseClick(atoi(a), b ? atoi(b) : 6, d ? atoi(d) : 0); Log("mbtn %s", a); }
    } else if (!strcmp(c, "mhold")) {   // Tough 2026-11-24: mhold <0..2> 0|1
        char *a = strtok(0, " \t\r\n"), *b = strtok(0, " \t\r\n");
        if (a && atoi(a) >= 0 && atoi(a) < 3) g_mouseBtn[atoi(a)] = (b && atoi(b)) ? 1 : 0;
    } else if (!strcmp(c, "cam")) {     // cam px py pz tx ty tz [fov] | cam off
        char *a = strtok(0, " \t\r\n");
        if (a && !strcmp(a, "off")) { g_cam = false; Log("cam off"); return; }
        float v[7] = { 0 }; int n = 0;
        for (char *t = a; t && n < 7; t = strtok(0, " \t\r\n")) v[n++] = (float)atof(t);
        if (n >= 6) { memcpy(g_camPos, v, 12); memcpy(g_camTgt, v + 3, 12); g_camFov = n >= 7 ? v[6] : 0; g_cam = true;
            Log("cam (%.0f %.0f %.0f) -> (%.0f %.0f %.0f) fov %.1f", v[0], v[1], v[2], v[3], v[4], v[5], g_camFov); }
    } else if (!strcmp(c, "shot")) {    // shot <name>  (written as <dir>shots\<name>.bmp)
        char *a = strtok(0, " \t\r\n");
        char d[MAX_PATH]; _snprintf(d, MAX_PATH, "%sshots", g_dir); CreateDirectoryA(d, 0);
        _snprintf(g_shot, MAX_PATH, "%s\\%s.bmp", d, a ? a : "shot");
    } else if (!strcmp(c, "peek")) {    // peek <addr>|[ptr]+off [count dwords]
        char *a = strtok(0, " \t\r\n"), *b = strtok(0, " \t\r\n");
        if (!a) return;
        DWORD addr;
        if (*a == '[') { DWORD p = ParseHex(a + 1); char *plus = strchr(a, '+'); addr = Readable((void *)(UINT_PTR)p, 4) ? *(DWORD *)(UINT_PTR)p : 0; if (plus) addr += ParseHex(plus + 1); }
        else addr = ParseHex(a);
        int n = b ? atoi(b) : 1;
        for (int i = 0; i < n; i++) {
            DWORD *p = (DWORD *)(UINT_PTR)(addr + 4 * i);
            if (!Readable(p, 4)) { Log("peek %08X: unreadable", (unsigned)(UINT_PTR)p); break; }
            Log("peek %08X: %08X  %g", (unsigned)(UINT_PTR)p, *p, *(float *)p);
        }
    } else if (!strcmp(c, "poke")) {    // poke <addr> <u32|f:float|b:byte>
        char *a = strtok(0, " \t\r\n"), *b = strtok(0, " \t\r\n");
        if (!a || !b) return;
        DWORD addr = ParseHex(a); DWORD old;
        if (!VirtualProtect((void *)(UINT_PTR)addr, 4, PAGE_EXECUTE_READWRITE, &old)) { Log("poke %08X: bad address", addr); return; }
        if (b[0] == 'f' && b[1] == ':') *(float *)(UINT_PTR)addr = (float)atof(b + 2);
        else if (b[0] == 'b' && b[1] == ':') *(BYTE *)(UINT_PTR)addr = (BYTE)ParseHex(b + 2);
        else *(DWORD *)(UINT_PTR)addr = ParseHex(b);
        VirtualProtect((void *)(UINT_PTR)addr, 4, old, &old);
        Log("poke %08X <- %s", addr, b);
    } else if (!strcmp(c, "read")) {
        DWORD sw = *(DWORD *)LP1_STAGEWORD;
        Log("read frame %u stage %03X mission %X row %u cam %p", g_frame, (sw >> 8) & 0xFFF, (sw >> 20) & 0xF, (sw >> 24) & 0x3F, g_lastCam);
        if (g_lastCam) { float *f = (float *)g_lastCam;
            Log("  camera pos (%.1f %.1f %.1f) target (%.1f %.1f %.1f) fov %.2f near %.1f far %.0f", f[12], f[13], f[14], f[20], f[21], f[22], f[9], f[7], f[6]); }
    } else if (!strcmp(c, "flowadv")) {   // flowadv <n> <m>: campaign flow advance (1 1 = end the mission)
        char *a = strtok(0, " \t\r\n"), *b = strtok(0, " \t\r\n");
        g_callA = a ? atoi(a) : 1; g_callB = b ? atoi(b) : 1; g_callKind = 1;
    } else if (!strcmp(c, "jump")) {      // jump <stage hex> x y z yawDeg: area jump inside the mission
        char *a = strtok(0, " \t\r\n");
        g_callA = a ? (int)strtoul(a, 0, 16) : 0;
        for (int i = 0; i < 4; i++) { char *t = strtok(0, " \t\r\n"); g_jump[i] = t ? (float)atof(t) : 0; }
        g_callKind = 2;
    } else if (!strcmp(c, "wait")) {
        char *a = strtok(0, " \t\r\n"); g_waitFrames = a ? atoi(a) : 30;
    } else Log("unknown command %s", c);
}
static char g_pending[16384];      // commands not yet run (after a wait)
// Mirror 2026-11-06: the door queues lp1ref.cmd lines here too
void RefQueue(const char *lines)
{
    EnterCriticalSection(&g_cmdLock);
    size_t have = strlen(g_pending), n = strlen(lines);
    if (have + n + 2 < sizeof g_pending) { memcpy(g_pending + have, lines, n + 1); if (n && lines[n - 1] != 10) strcat(g_pending, "\x0A"); }
    LeaveCriticalSection(&g_cmdLock);
}
static void PollCommands()
{
    EnterCriticalSection(&g_cmdLock);
    char p[MAX_PATH]; _snprintf(p, MAX_PATH, "%slp1ref.cmd", g_dir);
    FILE *f = fopen(p, "rb");
    if (f) {
        size_t have = strlen(g_pending);
        size_t n = fread(g_pending + have, 1, sizeof g_pending - have - 2, f);
        g_pending[have + n] = 0;
        fclose(f); DeleteFileA(p);
        if (have + n && g_pending[have + n - 1] != '\n') strcat(g_pending, "\n");
    }
    while (g_pending[0] && g_waitFrames <= 0 && !g_shot[0]) {
        char *nl = strchr(g_pending, '\n');
        if (!nl) break;
        *nl = 0;
        char line[1024]; strncpy(line, g_pending, sizeof line - 1); line[sizeof line - 1] = 0;
        memmove(g_pending, nl + 1, strlen(nl + 1) + 1);
        Command(line);
    }
    LeaveCriticalSection(&g_cmdLock);
}
static void StepInput()
{
    for (int i = 0; i < g_npress; ) {
        KeyPress &k = g_press[i];
        if (k.delay > 0) { k.delay--; i++; continue; }
        if (k.frames > 0) { g_keys[k.dik & 0xFF] = 0x80; k.frames--; i++; continue; }
        g_keys[k.dik & 0xFF] = 0;
        g_press[i] = g_press[--g_npress];
    }
    for (int b = 0; b < 3; b++) {   // Tough 2026-11-24: timed mouse button presses
        if (g_btnDelay[b] > 0) g_btnDelay[b]--;
        else if (g_btnClick[b] > 0) g_btnClick[b]--;
    }
}

// ------------------------------------------------------------------ Present: per frame + shots
static void SaveBmp(const char *path, const BYTE *src, UINT pitch, UINT w, UINT h, bool bgra)
{
    FILE *f = fopen(path, "wb");
    if (!f) { Log("shot: cannot write %s", path); return; }
    BITMAPFILEHEADER fh = { 0x4D42 }; BITMAPINFOHEADER ih = { sizeof ih };
    ih.biWidth = w; ih.biHeight = -(LONG)h; ih.biPlanes = 1; ih.biBitCount = 24;
    UINT row = (w * 3 + 3) & ~3u;
    fh.bfOffBits = sizeof fh + sizeof ih; fh.bfSize = fh.bfOffBits + row * h;
    fwrite(&fh, sizeof fh, 1, f); fwrite(&ih, sizeof ih, 1, f);
    BYTE *line = (BYTE *)calloc(row, 1);
    for (UINT y = 0; y < h; y++) {
        const BYTE *s = src + y * pitch;
        for (UINT x = 0; x < w; x++) {
            BYTE r = s[4 * x + (bgra ? 2 : 0)], g = s[4 * x + 1], b = s[4 * x + (bgra ? 0 : 2)];
            line[3 * x] = b; line[3 * x + 1] = g; line[3 * x + 2] = r;
        }
        fwrite(line, row, 1, f);
    }
    free(line); fclose(f);
}
static void TakeShot(IDXGISwapChain *sc)
{
    ID3D10Texture2D *bb = 0; ID3D10Device *dev = 0;
    if (FAILED(sc->GetBuffer(0, __uuidof(ID3D10Texture2D), (void **)&bb)) || !bb) { Log("shot: no back buffer"); return; }
    bb->GetDevice(&dev);
    D3D10_TEXTURE2D_DESC d; bb->GetDesc(&d);
    D3D10_TEXTURE2D_DESC sd = d; sd.Usage = D3D10_USAGE_STAGING; sd.BindFlags = 0; sd.CPUAccessFlags = D3D10_CPU_ACCESS_READ; sd.MiscFlags = 0;
    sd.SampleDesc.Count = 1; sd.SampleDesc.Quality = 0; sd.MipLevels = 1; sd.ArraySize = 1;
    ID3D10Texture2D *st = 0, *rs = 0;
    if (SUCCEEDED(dev->CreateTexture2D(&sd, 0, &st))) {
        if (d.SampleDesc.Count > 1) {
            D3D10_TEXTURE2D_DESC rd = sd; rd.Usage = D3D10_USAGE_DEFAULT; rd.CPUAccessFlags = 0;
            if (SUCCEEDED(dev->CreateTexture2D(&rd, 0, &rs))) { dev->ResolveSubresource(rs, 0, bb, 0, d.Format); dev->CopyResource(st, rs); rs->Release(); }
        } else dev->CopyResource(st, bb);
        D3D10_MAPPED_TEXTURE2D m;
        if (SUCCEEDED(st->Map(0, D3D10_MAP_READ, 0, &m))) {
            bool bgra = d.Format == DXGI_FORMAT_B8G8R8A8_UNORM || d.Format == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
            SaveBmp(g_shot, (BYTE *)m.pData, m.RowPitch, d.Width, d.Height, bgra);
            st->Unmap(0);
            strncpy(g_lastShot, g_shot, MAX_PATH - 1); InterlockedIncrement((volatile long *)&g_shotSeq);   // Mirror 2026-11-06
            DWORD sw = *(DWORD *)LP1_STAGEWORD;
            Log("shot: %s %ux%u fmt %d stage %03X cam %s", g_shot, d.Width, d.Height, d.Format, (sw >> 8) & 0xFFF, g_cam ? "free" : "game");
        }
        st->Release();
    } else Log("shot: staging failed (fmt %d)", d.Format);
    dev->Release(); bb->Release();
}
typedef HRESULT(STDMETHODCALLTYPE *Present_t)(IDXGISwapChain *, UINT, UINT);
static Present_t oPresent;
static HRESULT STDMETHODCALLTYPE hkPresent(IDXGISwapChain *sc, UINT si, UINT fl)
{
    g_frame++;
    if (g_shot[0]) { TakeShot(sc); g_shot[0] = 0; }
    if (g_waitFrames > 0) g_waitFrames--;
    PollCommands();
    StepInput();
    DWORD app = *(DWORD *)LP1_APP;
    if (Readable((void *)(UINT_PTR)(app + 0x20), 1)) *(BYTE *)(UINT_PTR)(app + 0x20) = 1;
    return oPresent(sc, si, fl);
}
static DWORD WINAPI HookPresentThread(LPVOID)
{
    HMODULE d3d = 0;
    for (int i = 0; i < 600 && !(d3d = GetModuleHandleA("d3d10.dll")); i++) Sleep(50);
    if (!d3d) d3d = LoadLibraryA("d3d10.dll");
    typedef HRESULT(WINAPI *Create_t)(IDXGIAdapter *, D3D10_DRIVER_TYPE, HMODULE, UINT, UINT, DXGI_SWAP_CHAIN_DESC *, IDXGISwapChain **, ID3D10Device **);
    Create_t create = (Create_t)GetProcAddress(d3d, "D3D10CreateDeviceAndSwapChain");
    WNDCLASSA wc = { 0 }; wc.lpfnWndProc = DefWindowProcA; wc.hInstance = GetModuleHandleA(0); wc.lpszClassName = "lp1ref_dummy";
    RegisterClassA(&wc);
    HWND w = CreateWindowA("lp1ref_dummy", "", WS_POPUP, 0, 0, 64, 64, 0, 0, wc.hInstance, 0);
    DXGI_SWAP_CHAIN_DESC sd = { 0 };
    sd.BufferCount = 1; sd.BufferDesc.Width = 64; sd.BufferDesc.Height = 64; sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT; sd.OutputWindow = w; sd.SampleDesc.Count = 1; sd.Windowed = TRUE;
    IDXGISwapChain *sc = 0; ID3D10Device *dev = 0;
    HRESULT hr = create ? create(0, D3D10_DRIVER_TYPE_HARDWARE, 0, 0, D3D10_SDK_VERSION, &sd, &sc, &dev) : E_FAIL;
    if (SUCCEEDED(hr)) {
        void **vt = *(void ***)sc;
        MH_CreateHook(vt[8], (void *)hkPresent, (void **)&oPresent);
        MH_EnableHook(vt[8]);
        Log("Present hooked (%p)", vt[8]);
        sc->Release(); dev->Release();
    } else Log("Present hook failed (%08X)", hr);
    DestroyWindow(w);
    return 0;
}

// ------------------------------------------------------------------ diagnostics
static LONG WINAPI Veh(EXCEPTION_POINTERS *e)
{
    DWORD c = e->ExceptionRecord->ExceptionCode;
    if (c == 0xC0000005 || c == 0xC000001D || c == 0xC0000096 || c == 0xC00000FD || c == 0xC0000409) {
        static int n;
        if (n++ < 4) {
            Log("EXCEPTION %08X at %p (eax %08X ecx %08X esp %08X)", c, e->ExceptionRecord->ExceptionAddress,
                e->ContextRecord->Eax, e->ContextRecord->Ecx, e->ContextRecord->Esp);
            DWORD *sp = (DWORD *)(UINT_PTR)e->ContextRecord->Esp;
            for (int i = 0; i < 32; i++) if (Readable(sp + i, 4) && sp[i] > 0x401000 && sp[i] < 0x00B40000) Log("  [esp+%02X] %08X", i * 4, sp[i]);
        }
    }
    return EXCEPTION_CONTINUE_SEARCH;
}
typedef BOOL(WINAPI *PostMessageA_t)(HWND, UINT, WPARAM, LPARAM);
static PostMessageA_t oPostMessageA;
static BOOL WINAPI hkPostMessageA(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == WM_CLOSE || m == WM_QUIT || m == WM_SYSCOMMAND) Log("PostMessageA(%X, %X) from %p", m, (unsigned)w, _ReturnAddress());
    return oPostMessageA(h, m, w, l);
}
typedef void(WINAPI *ExitProcess_t)(UINT);
static ExitProcess_t oExitProcess;
static void WINAPI hkExitProcess(UINT c) { Log("ExitProcess(%u)", c); oExitProcess(c); }
typedef int(WINAPI *MessageBoxA_t)(HWND, LPCSTR, LPCSTR, UINT);
static MessageBoxA_t oMessageBoxA;
static int WINAPI hkMessageBoxA(HWND h, LPCSTR t, LPCSTR c, UINT f)
{
    Log("MessageBoxA '%s' / '%s' from %p", c ? c : "", t ? t : "", _ReturnAddress());
    return IDOK;
}

// LP1 polls the Steam client process every frame (FUN_009fa950 -> FUN_009fa730: Steam's ActiveProcess pid still
// running?) and shows "Steam closed" + quits when not; the rig runs without Steam
typedef int(__cdecl *SteamPoll_t)(void);
static SteamPoll_t oSteamPoll;
static int __cdecl hkSteamPoll(void) { return 0; }
typedef void(__fastcall *Fatal_t)(void *, void *, int);
static Fatal_t oFatal;
static void __fastcall hkFatal(void *self, void *edx, int why)
{
    static int last = -1;
    int st = *(int *)((BYTE *)self + 0x10F58);
    if (st != last) { Log("fatal-message state %d reason %d (DAT_00d44544 %u)", st, why, *(DWORD *)0x00D44544); last = st; }
    oFatal(self, edx, why);
}
// ------------------------------------------------------------------ safety: LP1 may never take the cursor, focus or z-order
static int g_cursorCount;   // what ShowCursor would have returned
static BOOL WINAPI hkClipCursor(const RECT *r) { static int n; if (r && n++ < 3) Log("ClipCursor blocked (logged 3x)"); return TRUE; }
static BOOL WINAPI hkSetCursorPos(int, int) { return TRUE; }
static HWND WINAPI hkSetCapture(HWND) { return NULL; }
static BOOL WINAPI hkReleaseCapture(void) { return TRUE; }
static int WINAPI hkShowCursor(BOOL show) { return show ? ++g_cursorCount : --g_cursorCount; }
static BOOL WINAPI hkSetForegroundWindow(HWND) { return TRUE; }
static HWND WINAPI hkSetActiveWindow(HWND) { return NULL; }
static HWND WINAPI hkSetFocus(HWND) { return NULL; }
static BOOL WINAPI hkBringWindowToTop(HWND) { return TRUE; }
typedef BOOL(WINAPI *RegisterRawInputDevices_t)(PCRAWINPUTDEVICE, UINT, UINT);
static RegisterRawInputDevices_t oRegisterRawInputDevices;
static BOOL WINAPI hkRegisterRawInputDevices(PCRAWINPUTDEVICE d, UINT n, UINT sz)
{
    RAWINPUTDEVICE v[16]; if (n > 16) n = 16;
    for (UINT i = 0; i < n; i++) { v[i] = d[i]; v[i].dwFlags &= ~(RIDEV_CAPTUREMOUSE | RIDEV_NOLEGACY | RIDEV_INPUTSINK | RIDEV_NOHOTKEYS | RIDEV_EXINPUTSINK); }
    Log("RegisterRawInputDevices: %u device(s), grab flags stripped", n);
    return oRegisterRawInputDevices(v, n, sz);
}
typedef BOOL(WINAPI *ShowWindow_t)(HWND, int);
static ShowWindow_t oShowWindow;
typedef BOOL(WINAPI *SetWindowPos_t)(HWND, HWND, int, int, int, int, UINT);
static SetWindowPos_t oSetWindowPos;
// lead 2026-11-24 (Chris: "make lp1 not focus my screen"): LP1's windows never take focus AND stay at the bottom of
// the z-order, so a new LP1 window never shows over Chris's (borderless) game even for a frame
static void PushBottom(HWND h)
{
    if (h && !GetParent(h) && oSetWindowPos)
        oSetWindowPos(h, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
}
static BOOL WINAPI hkShowWindow(HWND h, int c)
{
    if (c == SW_SHOW || c == SW_SHOWNORMAL || c == SW_SHOWDEFAULT || c == SW_RESTORE || c == SW_SHOWMAXIMIZED) c = SW_SHOWNOACTIVATE;
    if (c == SW_MINIMIZE) c = SW_SHOWMINNOACTIVE;
    if (c != SW_HIDE) PushBottom(h);           // lead 2026-11-24: go to the bottom before it becomes visible
    BOOL r = oShowWindow(h, c);
    if (c != SW_HIDE) PushBottom(h);           // lead 2026-11-24
    return r;
}
static BOOL WINAPI hkSetWindowPos(HWND h, HWND after, int x, int y, int cx, int cy, UINT f)
{
    if (!GetParent(h)) return oSetWindowPos(h, HWND_BOTTOM, x, y, cx, cy, (f | SWP_NOACTIVATE) & ~SWP_NOZORDER);   // lead 2026-11-24: top-level: always the bottom
    return oSetWindowPos(h, after, x, y, cx, cy, f | SWP_NOACTIVATE | SWP_NOZORDER);
}
typedef HWND(WINAPI *CreateWindowExA_t)(DWORD, LPCSTR, LPCSTR, DWORD, int, int, int, int, HWND, HMENU, HINSTANCE, LPVOID);
static CreateWindowExA_t oCreateWindowExA;
// Guard2 2026-11-24 (Chris's Alt+Tab kept landing on copies): top-level LP1 windows are tool windows too, so they are
// in neither Alt+Tab nor the taskbar (WS_EX_TOOLWINDOW, never WS_EX_APPWINDOW); lp1safe finds them by pid as before
static DWORD HideEx(DWORD ex, HWND p) { ex = (ex | WS_EX_NOACTIVATE) & ~WS_EX_TOPMOST; return p ? ex : (ex | WS_EX_TOOLWINDOW) & ~WS_EX_APPWINDOW; }
typedef LONG(WINAPI *SetWindowLongA_t)(HWND, int, LONG);
static SetWindowLongA_t oSetWindowLongA, oSetWindowLongW;
static LONG WINAPI hkSetWindowLongA(HWND h, int i, LONG v) { if (i == GWL_EXSTYLE && !GetParent(h)) v = (LONG)HideEx((DWORD)v, NULL); return oSetWindowLongA(h, i, v); }
static LONG WINAPI hkSetWindowLongW(HWND h, int i, LONG v) { if (i == GWL_EXSTYLE && !GetParent(h)) v = (LONG)HideEx((DWORD)v, NULL); return oSetWindowLongW(h, i, v); }
static HWND WINAPI hkCreateWindowExA(DWORD ex, LPCSTR c, LPCSTR t, DWORD st, int x, int y, int w, int h, HWND p, HMENU m, HINSTANCE i, LPVOID l)
{
    ex = HideEx(ex, (st & WS_CHILD) ? p : NULL);   // Guard2 2026-11-24 (was: | WS_EX_NOACTIVATE, & ~WS_EX_TOPMOST)
    bool vis = (st & WS_VISIBLE) != 0 && !p;   // lead 2026-11-24: create hidden, push to the bottom, then show without activating
    HWND r = oCreateWindowExA(ex, c, t, vis ? (st & ~WS_VISIBLE) : st, x, y, w, h, p, m, i, l);
    if (r && !p) { PushBottom(r); if (vis && oShowWindow) { oShowWindow(r, SW_SHOWNOACTIVATE); PushBottom(r); } }
    return r;
}
typedef HWND(WINAPI *CreateWindowExW_t)(DWORD, LPCWSTR, LPCWSTR, DWORD, int, int, int, int, HWND, HMENU, HINSTANCE, LPVOID);
static CreateWindowExW_t oCreateWindowExW;
static HWND WINAPI hkCreateWindowExW(DWORD ex, LPCWSTR c, LPCWSTR t, DWORD st, int x, int y, int w, int h, HWND p, HMENU m, HINSTANCE i, LPVOID l)
{
    ex = HideEx(ex, (st & WS_CHILD) ? p : NULL);   // lead 2026-11-24: the W variant was not hooked; Guard2: tool window
    bool vis = (st & WS_VISIBLE) != 0 && !p;
    HWND r = oCreateWindowExW(ex, c, t, vis ? (st & ~WS_VISIBLE) : st, x, y, w, h, p, m, i, l);
    if (r && !p) { PushBottom(r); if (vis && oShowWindow) { oShowWindow(r, SW_SHOWNOACTIVATE); PushBottom(r); } }
    return r;
}
static void *g_o[16];
static void HookSafety()
{
    MH_CreateHookApi(L"user32", "ClipCursor", (void *)hkClipCursor, &g_o[0]);
    MH_CreateHookApi(L"user32", "SetCursorPos", (void *)hkSetCursorPos, &g_o[1]);
    MH_CreateHookApi(L"user32", "SetCapture", (void *)hkSetCapture, &g_o[2]);
    MH_CreateHookApi(L"user32", "ReleaseCapture", (void *)hkReleaseCapture, &g_o[3]);
    MH_CreateHookApi(L"user32", "ShowCursor", (void *)hkShowCursor, &g_o[4]);
    MH_CreateHookApi(L"user32", "SetForegroundWindow", (void *)hkSetForegroundWindow, &g_o[5]);
    MH_CreateHookApi(L"user32", "SetActiveWindow", (void *)hkSetActiveWindow, &g_o[6]);
    MH_CreateHookApi(L"user32", "SetFocus", (void *)hkSetFocus, &g_o[7]);
    MH_CreateHookApi(L"user32", "BringWindowToTop", (void *)hkBringWindowToTop, &g_o[8]);
    MH_CreateHookApi(L"user32", "RegisterRawInputDevices", (void *)hkRegisterRawInputDevices, (void **)&oRegisterRawInputDevices);
    MH_CreateHookApi(L"user32", "ShowWindow", (void *)hkShowWindow, (void **)&oShowWindow);
    MH_CreateHookApi(L"user32", "SetWindowPos", (void *)hkSetWindowPos, (void **)&oSetWindowPos);
    MH_CreateHookApi(L"user32", "CreateWindowExA", (void *)hkCreateWindowExA, (void **)&oCreateWindowExA);
    MH_CreateHookApi(L"user32", "CreateWindowExW", (void *)hkCreateWindowExW, (void **)&oCreateWindowExW);   // lead 2026-11-24
    MH_CreateHookApi(L"user32", "SetWindowLongA", (void *)hkSetWindowLongA, (void **)&oSetWindowLongA);      // Guard2 2026-11-24
    MH_CreateHookApi(L"user32", "SetWindowLongW", (void *)hkSetWindowLongW, (void **)&oSetWindowLongW);      // Guard2 2026-11-24
}

// Mirror 2026-11-06: for the LP1 door
void RefLog(const char *f, ...)
{
    if (!g_log) return;
    char b[1024]; va_list a; va_start(a, f); _vsnprintf(b, sizeof b - 1, f, a); va_end(a); b[sizeof b - 1] = 0;
    Log("%s", b);
}
void RefRequestShot(const char *name)
{
    char q[300]; _snprintf(q, sizeof q, "shot %s\x0A", name); q[sizeof q - 1] = 0;
    RefQueue(q);
}
static void Install()
{
    GetModuleFileNameA(NULL, g_dir, MAX_PATH);
    char *s = strrchr(g_dir, '\\'); if (s) s[1] = 0;
    char p[MAX_PATH]; _snprintf(p, MAX_PATH, "%slp1ref.log", g_dir);
    g_log = fopen(p, "w");
    Log("lp1ref loaded");
    InitializeCriticalSection(&g_cmdLock);   // Mirror 2026-11-06
    { void InstanceInstall(const char *); InstanceInstall(g_dir); }   // Mirror 2026-11-07: per-copy mutex + save folder (lp1inst.cpp)
    AddVectoredExceptionHandler(1, Veh);
    MH_Initialize();
    HookSafety();
    MH_CreateHookApi(L"user32", "PeekMessageA", (void *)hkPeekMessageA, (void **)&oPeekMessageA);
    MH_CreateHookApi(L"user32", "MessageBoxA", (void *)hkMessageBoxA, (void **)&oMessageBoxA);
    MH_CreateHookApi(L"kernel32", "LoadLibraryA", (void *)hkLoadLibraryA, (void **)&oLoadLibraryA);
    MH_CreateHookApi(L"user32", "PostMessageA", (void *)hkPostMessageA, (void **)&oPostMessageA);
    MH_CreateHookApi(L"kernel32", "ExitProcess", (void *)hkExitProcess, (void **)&oExitProcess);
    MH_CreateHook((void *)0x009FA950, (void *)hkSteamPoll, (void **)&oSteamPoll);
    MH_CreateHook((void *)0x006808A0, (void *)hkFatal, (void **)&oFatal);
    MH_CreateHook((void *)(UINT_PTR)LP1_WNDPROC, (void *)hkWndProc, (void **)&oWndProc);
    MH_CreateHook((void *)(UINT_PTR)LP1_CAM_GETVIEW, (void *)hkGetView, (void **)&oGetView);
    { void RigInstall(); RigInstall(); }   // Rig 2026-11-24: LP1RIG_AUDIO / LP1RIG_TTD (lp1rig.cpp)
    DoorInstall();   // Mirror 2026-11-06: the LP1 door pipe (lp1door.cpp)
    MH_EnableHook(MH_ALL_HOOKS);
    HookXInput(GetModuleHandleA("xinput1_3.dll"));
    // without a Steam login LP1 shows "message 0x4B1" and quits ~25 s after start (FUN_006818e0 -> FUN_006808a0(3)
    // when the network flag is set and FUN_009fc800 (Steam logged on) != 1): that one call reads 1 here
    BYTE *c = (BYTE *)0x00681B2D; DWORD old;
    if (c[0] == 0xE8 && VirtualProtect(c, 5, PAGE_EXECUTE_READWRITE, &old)) {
        c[0] = 0xB8; c[1] = 1; c[2] = c[3] = c[4] = 0; VirtualProtect(c, 5, old, &old); Log("Steam log-on check patched"); }
    CreateThread(0, 0, HookPresentThread, 0, 0, 0);
}

BOOL WINAPI DllMain(HINSTANCE h, DWORD r, LPVOID)
{
    if (r == DLL_PROCESS_ATTACH) { DisableThreadLibraryCalls(h); Install(); }
    return TRUE;
}
