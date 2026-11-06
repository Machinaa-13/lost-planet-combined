// Input for our menus: mouse from the game's own DirectInput reads (overlay.cpp hands them over), keys from
// GetAsyncKeyState (focus-checked), the
// controller from LP2's XInputGetState import (hooked here). While our menus are up the game gets empty input, so
// the hidden Flash screens underneath never react. Everything is gathered on the game thread into atomics and taken
// at the start of each UI frame (Present).
#include "ui_internal.h"
#include "ui_ingame.h"  // Atrium 2026-11-02: TabOwnsPadBack
#include "../dev/bgcopy.h"  // Gate 2026-11-06: background copies read no pad
#define DIRECTINPUT_VERSION 0x0800
#include <dinput.h>
#include <xinput.h>
#include <atomic>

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
        if (n && n != g_padHeld) g_lastPad = true;
        g_padHeld = n;
        if (TabOwnsPadBack()) s->Gamepad.wButtons &= ~XINPUT_GAMEPAD_BACK;  // Atrium 2026-11-02: hold Back = our Tab overlay
    }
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
    return n;
}
static unsigned g_vkPrev;

void InputBegin(float w, float h, float dt, InputFrame* out) {
    InputFrame f;
    static float xiWait;
    if (!g_xinputDone && (xiWait += dt) > 1.f) { xiWait = 0; TryHookXInput(); }
    g_kbPressed = 0;  // (DirectInput keys: not used for navigation, see VkNav)
    unsigned vk = VkNav();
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
    f.nav = pressed;
    f.held = held;

    long dx = g_dx.exchange(0), dy = g_dy.exchange(0), wh = g_wheel.exchange(0);
    unsigned clicks = g_mouseClicks.exchange(0);
    float speed = h / 1000.f;
    if (g_cx < 0) { g_cx = w * 0.5f; g_cy = h * 0.5f; }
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
    f.mouseX = g_cx; f.mouseY = g_cy;
    f.click = (clicks & 1) != 0;
    f.rclick = (clicks & 2) != 0;
    f.wheel = wh / 120.f;
    f.pad = g_lastPad;
    f.showCursor = g_idleCursor < 4.f && !f.pad;  // hide after 4 s without mouse use, or when a pad is used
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
