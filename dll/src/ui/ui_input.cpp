// Input for our menus: mouse from the game's own DirectInput reads (overlay.cpp hands them over), keys from
// GetAsyncKeyState (focus-checked), the
// controller from LP2's XInputGetState import (hooked here). While our menus are up the game gets empty input, so
// the hidden Flash screens underneath never react. Everything is gathered on the game thread into atomics and taken
// at the start of each UI frame (Present).
#include "ui_internal.h"
#include "ui_ingame.h"  // Atrium 2026-11-02: TabOwnsPadBack
#include "../dev/bgcopy.h"  // Gate 2026-11-06: background copies read no pad
#include "../dev/construct.h"  // Forge4 2026-12-09: Construct reads the pad in edit mode
#define DIRECTINPUT_VERSION 0x0800
#include <dinput.h>
#include <xinput.h>
#include <atomic>
#include <cmath>
#include <cstring>

namespace ui {

static std::atomic<bool> g_capture;
static std::atomic<unsigned> g_kbHeld, g_kbPressed;     // Nav bits
static std::atomic<long> g_dx, g_dy, g_wheel;
static std::atomic<unsigned> g_mouseDown, g_mouseClicks;  // bit 0 left, bit 1 right
static std::atomic<unsigned> g_padHeld;                   // Nav bits from the controller (level)
static std::atomic<bool> g_lastPad;
static BYTE g_prevKeys[256];

static unsigned KeysToNav(const BYTE* k) {
    auto d = [&](int i) { return (k[i] & 0x80) != 0; };
    unsigned n = 0;
    if (d(DIK_UP) || d(DIK_W) || d(DIK_NUMPAD8)) n |= NavUp;
    if (d(DIK_DOWN) || d(DIK_S) || d(DIK_NUMPAD2)) n |= NavDown;
    if (d(DIK_LEFT) || d(DIK_A) || d(DIK_NUMPAD4)) n |= NavLeft;
    if (d(DIK_RIGHT) || d(DIK_D) || d(DIK_NUMPAD6)) n |= NavRight;
    if (d(DIK_RETURN) || d(DIK_NUMPADENTER) || d(DIK_SPACE)) n |= NavAccept;
    if (d(DIK_ESCAPE) || d(DIK_BACK)) n |= NavBack;
    if (d(DIK_TAB)) n |= NavTab;
    if (d(DIK_F)) n |= NavPeek;   // HudScale2: full-screen HUD preview (held)
    return n;
}

void SetCapture(bool on) { g_capture = on; }

// ---------------------------------------------------------------- XInput
using XInputGetState_t = DWORD(WINAPI*)(DWORD, XINPUT_STATE*);
static XInputGetState_t oXInputGetState;

static DWORD WINAPI hkXInputGetState(DWORD idx, XINPUT_STATE* s) {
    DWORD r = oXInputGetState(idx, s);
    if (r != ERROR_SUCCESS || !s) return r;
    BgCopyPadState(idx, &s->dwPacketNumber, &s->Gamepad, sizeof(s->Gamepad));  // Gate 2026-11-06: zeroed in a background copy (before our menus see it)
    if (idx == 0) {
        const XINPUT_GAMEPAD& g = s->Gamepad;
        unsigned n = 0;
        if ((g.wButtons & XINPUT_GAMEPAD_DPAD_UP) || g.sThumbLY > 16000) n |= NavUp;
        if ((g.wButtons & XINPUT_GAMEPAD_DPAD_DOWN) || g.sThumbLY < -16000) n |= NavDown;
        if ((g.wButtons & XINPUT_GAMEPAD_DPAD_LEFT) || g.sThumbLX < -16000) n |= NavLeft;
        if ((g.wButtons & XINPUT_GAMEPAD_DPAD_RIGHT) || g.sThumbLX > 16000) n |= NavRight;
        if (g.wButtons & (XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_START)) n |= NavAccept;
        if (g.wButtons & XINPUT_GAMEPAD_B) n |= NavBack;
        if (g.wButtons & XINPUT_GAMEPAD_BACK) n |= NavTab;
        if (g.wButtons & XINPUT_GAMEPAD_LEFT_SHOULDER) n |= NavPrev;   // Tailor 2026-11-02: LB / RB = tabs
        if (g.wButtons & XINPUT_GAMEPAD_RIGHT_SHOULDER) n |= NavNext;
        if (g.wButtons & XINPUT_GAMEPAD_Y) n |= NavPeek | NavY;   // HudScale2: full-screen HUD preview (held); layout: reset all
        if (g.wButtons & XINPUT_GAMEPAD_X) n |= NavX;             // HudScale2: layout: reset piece
        if (g.bLeftTrigger > 100) n |= NavTrigL;                  // HudScale2: layout: size
        if (g.bRightTrigger > 100) n |= NavTrigR;
        if (n && n != g_padHeld) g_lastPad = true;
        g_padHeld = n;
        if (TabOwnsPadBack()) s->Gamepad.wButtons &= ~XINPUT_GAMEPAD_BACK;  // Atrium 2026-11-02: hold Back = our Tab overlay
    }
    if (idx == 0 && ConstructPadState(&s->Gamepad)) memset(&s->Gamepad, 0, sizeof(s->Gamepad));   // Forge4: edit mode owns the pad
    if (g_capture && !OverlayOpen()) memset(&s->Gamepad, 0, sizeof(s->Gamepad));
    return r;
}

// LP2 imports XInputGetState by ordinal (HookIat skips those), and xinput1_3.dll is not loaded yet when our DLL
// starts, so the function itself is hooked as soon as the module is there (tried from the UI frame, once a second).
static bool g_xinputDone;
static void TryHookXInput() {
    if (g_xinputDone) return;
    HMODULE x = GetModuleHandleW(L"xinput1_3.dll");
    void* f = x ? (void*)GetProcAddress(x, "XInputGetState") : nullptr;
    if (!f) return;
    g_xinputDone = true;
    HookCode(f, (void*)hkXInputGetState, (void**)&oXInputGetState, "xinput1_3!XInputGetState (ui)");
}

void InputInstall() { TryHookXInput(); }
bool PadBackHeld() { return (g_padHeld & NavTab) != 0; }  // Atrium 2026-11-02: the Tab overlay (ui_tab.cpp)

// ---------------------------------------------------------------- per frame
static float g_cx = -1, g_cy = -1;
static unsigned g_heldPrev;
static float g_holdTime, g_repeatTime;
static float g_idleCursor = 99.f;

void InputReset() {
    g_kbPressed = 0;
    g_mouseClicks = 0;
    g_holdTime = 0;
}

// Keyboard for navigation: GetAsyncKeyState while the game has the focus, sampled once per UI frame. (The
// DirectInput hand-off sees the same keys; it is kept for blanking the game's keyboard while we capture. One
// source for navigation avoids double presses when the two arrive in different frames.)
static unsigned VkNav() {
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    if (pid != GetCurrentProcessId()) return 0;
    auto d = [](int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; };
    unsigned n = 0;
    if (d(VK_UP) || d('W') || d(VK_NUMPAD8)) n |= NavUp;
    if (d(VK_DOWN) || d('S') || d(VK_NUMPAD2)) n |= NavDown;
    if (d(VK_LEFT) || d('A') || d(VK_NUMPAD4)) n |= NavLeft;
    if (d(VK_RIGHT) || d('D') || d(VK_NUMPAD6)) n |= NavRight;
    if (d(VK_RETURN) || d(VK_SPACE)) n |= NavAccept;
    if (d(VK_ESCAPE) || d(VK_BACK)) n |= NavBack;
    if (d(VK_TAB)) n |= NavTab;
    if (d('Q') || d(VK_PRIOR)) n |= NavPrev;  // Tailor 2026-11-02: tab strip of the loadout screen
    if (d('E') || d(VK_NEXT)) n |= NavNext;
    if (d('F')) n |= NavPeek;   // HudScale2
    if (d('R')) n |= NavX;      // HudScale2: layout: reset piece
    if (d(VK_DELETE)) n |= NavY;   // HudScale2: layout: reset all
    return n;
}
static unsigned g_vkPrev;

// ---------------------------------------------------------------- Menus 2026-11-28: click-to-edit value rows
static unsigned g_frameNo, g_editMark = ~0u;
static std::atomic<long> g_changes;
int WheelSteps(float wheel) {
    if (wheel == 0.f) return 0;
    int s = (int)roundf(wheel);
    return s != 0 ? s : wheel > 0.f ? 1 : -1;
}
void ValueEditMark() { g_editMark = g_frameNo; }
bool ValueEditingNow() { return g_editMark == g_frameNo; }
void ValueChanged() { g_changes++; }

// door menu.hit*: the rows the lists drew (this frame -> g_hitLast at the next InputBegin)
struct RowHitRec { int list, row; float x0, y0, x1, y1, vx0, vx1, lx, rx; };
static RowHitRec g_hitCur[96], g_hitLast[96];
static int g_hitCurN, g_hitLastN;
static SRWLOCK g_hitLock = SRWLOCK_INIT;
static int g_hitList = HitModifiers, g_hitRow;
void HitRow(int list, int row, float x0, float y0, float x1, float y1, float vx0, float vx1, float lx, float rx) {
    if (g_hitCurN < 96) g_hitCur[g_hitCurN++] = {list, row, x0, y0, x1, y1, vx0, vx1, lx, rx};
}

// door menu.* test input (never real input): absolute cursor, clicks, wheel notches, nav presses; taken by the next
// InputBegin as if it came from the mouse / keyboard / controller
static std::atomic<bool> g_injPos;
static std::atomic<long> g_injX, g_injY, g_injWheel;  // wheel in 1/120 notches
static std::atomic<unsigned> g_injClicks, g_injNav;
static std::atomic<int> g_injPad{-1};

bool InputDoorGet(const char* w, double* v) {
    if (!strcmp(w, "mx")) { *v = g_cx; return true; }
    if (!strcmp(w, "my")) { *v = g_cy; return true; }
    if (!strcmp(w, "changes")) { *v = (double)g_changes.load(); return true; }
    if (!strcmp(w, "editing")) { *v = g_editMark + 1 >= g_frameNo && g_editMark != ~0u ? 1 : 0; return true; }
    if (!strcmp(w, "hitList")) { *v = g_hitList; return true; }
    if (!strcmp(w, "hitRow")) { *v = g_hitRow; return true; }
    if (!strncmp(w, "hit", 3)) {  // hitY / hitX / hitVX / hitLX / hitRX / hitShown of (hitList, hitRow), -1 = not drawn
        AcquireSRWLockShared(&g_hitLock);
        const RowHitRec* r = nullptr;
        for (int i = 0; i < g_hitLastN; i++) if (g_hitLast[i].list == g_hitList && g_hitLast[i].row == g_hitRow) r = &g_hitLast[i];
        double out = -1;
        if (r) {
            if (!strcmp(w, "hitShown")) out = 1;
            else if (!strcmp(w, "hitY")) out = (r->y0 + r->y1) * 0.5;
            else if (!strcmp(w, "hitX")) out = r->x0 + (r->x1 - r->x0) * 0.2;  // on the label
            else if (!strcmp(w, "hitVX")) out = r->vx1 > r->vx0 ? (r->vx0 + r->vx1) * 0.5 : -1;
            else if (!strcmp(w, "hitLX")) out = r->lx;
            else if (!strcmp(w, "hitRX")) out = r->rx;
        } else if (!strcmp(w, "hitShown")) out = 0;
        ReleaseSRWLockShared(&g_hitLock);
        *v = out;
        return true;
    }
    return false;
}
bool InputDoorSet(const char* w, double v) {
    if (!strcmp(w, "mx")) { g_injX = (long)v; g_injY = (long)g_cy; g_injPos = true; return true; }
    if (!strcmp(w, "my")) { g_injY = (long)v; if (!g_injPos) g_injX = (long)g_cx; g_injPos = true; return true; }
    if (!strcmp(w, "click")) { g_injClicks |= 1; return true; }
    if (!strcmp(w, "rclick")) { g_injClicks |= 2; return true; }
    if (!strcmp(w, "wheel")) { g_injWheel += (long)(v * 120.0); return true; }
    if (!strcmp(w, "nav")) { g_injNav |= (unsigned)v; g_injPad = 0; return true; }       // keyboard-style press
    if (!strcmp(w, "padNav")) { g_injNav |= (unsigned)v; g_injPad = 1; return true; }    // controller-style press
    if (!strcmp(w, "hitList")) { g_hitList = (int)v; return true; }
    if (!strcmp(w, "hitRow")) { g_hitRow = (int)v; return true; }
    return false;
}

void InputBegin(float w, float h, float dt, InputFrame* out) {
    InputFrame f;
    static float xiWait;
    if (!g_xinputDone && (xiWait += dt) > 1.f) { xiWait = 0; TryHookXInput(); }
    g_frameNo++;
    AcquireSRWLockExclusive(&g_hitLock);
    memcpy(g_hitLast, g_hitCur, sizeof(RowHitRec) * g_hitCurN);
    g_hitLastN = g_hitCurN;
    g_hitCurN = 0;
    ReleaseSRWLockExclusive(&g_hitLock);
    g_kbPressed = 0;  // (DirectInput keys: not used for navigation, see VkNav)
    unsigned vk = VkNav();
    unsigned injNav = g_injNav.exchange(0);
    int injPad = g_injPad.exchange(-1);
    unsigned pressed = vk & ~g_vkPrev;
    g_vkPrev = vk;
    g_kbHeld = vk;
    unsigned held = g_kbHeld | g_padHeld;
    unsigned padEdge = g_padHeld & ~g_heldPrev & ~g_kbHeld;  // controller presses (level -> edge here)
    pressed |= padEdge;
    // key repeat for the four directions
    unsigned dirs = held & (NavUp | NavDown | NavLeft | NavRight);
    if (dirs && dirs == (g_heldPrev & (NavUp | NavDown | NavLeft | NavRight))) {
        g_holdTime += dt;
        if (g_holdTime > 0.38f) {
            g_repeatTime += dt;
            if (g_repeatTime > 0.075f) { pressed |= dirs; g_repeatTime = 0; }
        }
    } else {
        g_holdTime = g_repeatTime = 0;
    }
    g_heldPrev = held;
    f.nav = pressed | injNav;  // Menus 2026-11-28: + door test presses
    f.held = held;

    long dx = g_dx.exchange(0), dy = g_dy.exchange(0), wh = g_wheel.exchange(0) + g_injWheel.exchange(0);
    unsigned clicks = g_mouseClicks.exchange(0) | g_injClicks.exchange(0);
    float speed = h / 1000.f;
    if (g_cx < 0) { g_cx = w * 0.5f; g_cy = h * 0.5f; }
    if (g_injPos.exchange(false)) {  // door menu.mx / my: the cursor jumps there (counts as a mouse move)
        g_cx = (float)g_injX.load(); g_cy = (float)g_injY.load();
        g_cx = g_cx < 0 ? 0 : g_cx > w - 1 ? w - 1 : g_cx;
        g_cy = g_cy < 0 ? 0 : g_cy > h - 1 ? h - 1 : g_cy;
        f.mouseMoved = true;
        g_idleCursor = 0;
        g_lastPad = false;
    }
    if (wh) g_idleCursor = 0;  // a wheel turn is mouse use (the cursor shows, so the wheel finds the list under it)
    if (dx || dy) {
        g_cx += dx * speed; g_cy += dy * speed;
        g_cx = g_cx < 0 ? 0 : g_cx > w - 1 ? w - 1 : g_cx;
        g_cy = g_cy < 0 ? 0 : g_cy > h - 1 ? h - 1 : g_cy;
        f.mouseMoved = true;
        g_idleCursor = 0;
        g_lastPad = false;
    } else {
        g_idleCursor += dt;
    }
    if (clicks) { g_idleCursor = 0; g_lastPad = false; }
    if (pressed && !padEdge) g_lastPad = false;
    if (injNav) g_lastPad = injPad == 1;
    f.mouseX = g_cx; f.mouseY = g_cy;
    f.click = (clicks & 1) != 0;
    f.mouseDown = (g_mouseDown.load() & 1) != 0 || f.click;
    f.rclick = (clicks & 2) != 0;
    f.wheel = wh / 120.f;
    f.pad = g_lastPad;
    f.showCursor = g_idleCursor < 4.f && !f.pad;  // hide after 4 s without mouse use, or when a pad is used
    if (BugNoteVisible()) { f.nav = f.held = 0; f.click = f.rclick = f.mouseMoved = false; f.wheel = 0.f; }  // Report 2026-11-29: the note box owns the input
    SkinNoteInput(f);  // MenuTheme2 2026-12-03: the skin's press flash / cursor clocks, menu sounds
    *out = f;
}

}  // namespace ui

using namespace ui;

bool UiCapturing() { return g_enabled && g_capture; }

bool UiKeyboardState(BYTE* keys, DWORD size) {
    if (!g_enabled || !keys || size < 256) return false;
    GameKeyboardPoll();
    unsigned now = KeysToNav(keys), before = KeysToNav(g_prevKeys);
    memcpy(g_prevKeys, keys, 256);
    g_kbHeld = now;
    if (g_capture) g_kbPressed |= now & ~before;
    return g_capture;
}

// Chris 2026-11-02: "the main menu still has control of my desktop if I move out of the screen": DirectInput keeps
// delivering mouse movement and clicks while another window is in front, so our menu reacted to desktop use. Only
// take the mouse while the game window is in front (VkNav already does this for the keyboard).
static bool GameInFront() {
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    return pid == GetCurrentProcessId();
}

bool UiMouseState(void* state, DWORD size) {
    if (!g_enabled || !state || !g_capture) return false;
    if (size != sizeof(DIMOUSESTATE) && size != sizeof(DIMOUSESTATE2)) return true;
    if (!GameInFront()) { g_mouseDown = 0; return true; }
    auto* m = (DIMOUSESTATE*)state;
    g_dx += m->lX; g_dy += m->lY; g_wheel += m->lZ;
    unsigned down = (m->rgbButtons[0] & 0x80 ? 1u : 0u) | (m->rgbButtons[1] & 0x80 ? 2u : 0u);
    g_mouseClicks |= down & ~g_mouseDown.load();
    g_mouseDown = down;
    return true;
}

void UiKeyEvent(DWORD dik, bool down) {  // buffered keyboard (GetDeviceData)
    static BYTE keys[256];
    static int logged;
    if (logged++ == 0) Log("ui: keyboard events come buffered (GetDeviceData)");
    if (dik > 255) return;
    unsigned before = KeysToNav(keys);
    keys[dik] = down ? 0x80 : 0;
    unsigned now = KeysToNav(keys);
    g_kbHeld = now;
    if (g_capture) g_kbPressed |= now & ~before;
}

void UiMouseEvent(DWORD ofs, DWORD data) {
    if (!GameInFront()) { g_mouseDown = 0; return; }
    switch (ofs) {
        case DIMOFS_X: g_dx += (LONG)data; break;
        case DIMOFS_Y: g_dy += (LONG)data; break;
        case DIMOFS_Z: g_wheel += (LONG)data; break;
        case DIMOFS_BUTTON0:
            if ((data & 0x80) && !(g_mouseDown & 1)) g_mouseClicks |= 1;
            g_mouseDown = (g_mouseDown & ~1u) | ((data & 0x80) ? 1u : 0u);
            break;
        case DIMOFS_BUTTON1:
            if ((data & 0x80) && !(g_mouseDown & 2)) g_mouseClicks |= 2;
            g_mouseDown = (g_mouseDown & ~2u) | ((data & 0x80) ? 2u : 0u);
            break;
    }
}
