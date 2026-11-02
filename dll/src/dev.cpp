// Developer tools (LPC.ini [Dev] Enabled=1). Hotkeys, only while the game window has focus:
//   F5  fly (noclip) on/off: W/S along the camera view, A/D strafe, Space up, Ctrl down, Shift = x4
//   F6  speed x1 / x2 / x4 / x8: fly speed, and on-foot movement when not flying
// Runs inside the camera update (0x008EA630, main thread) before the game's own camera code, so the camera
// follows the new position in the same frame. The player is uCtrlCamera::mpModel (+0x200); position is
// uCoord::mPos (+0x30). View direction comes from the driven uCamera (uCtrlCamera +0x50): mCameraPos +0x40,
// mTargetPos +0x60. Units are centimetres.
#include "lpc.h"
#include <cmath>

static bool g_enabled;
static bool g_fly;
static int g_speedLevel;              // 0..3 -> x1, x2, x4, x8
static float g_flyPos[3];
static float g_lastPos[3];
static void* g_lastModel;
static LARGE_INTEGER g_lastTick, g_freq;
static bool g_keyWas[256];

bool DevEnabled() { return g_enabled; }

// state for the overlay (overlay.cpp); fly requests are applied in DevFrame on the game thread
static volatile LONG g_flyRequest = -1;  // -1 none, 0 off, 1 on
static volatile bool g_havePos;
bool DevFly() { return g_fly; }
void DevSetFly(bool on) { InterlockedExchange(&g_flyRequest, on ? 1 : 0); }
int DevSpeedLevel() { return g_speedLevel; }
void DevSetSpeedLevel(int level) { g_speedLevel = level & 3; }
void DevTeleported(const float p[3]) {  // dev door teleport (game thread): fly continues from there, no speed jump
    for (int i = 0; i < 3; i++) g_flyPos[i] = g_lastPos[i] = p[i];
}
bool DevPosition(float out[3]) {
    if (!g_havePos) return false;
    if (g_lastPos[0] == 0.f && g_lastPos[1] == 0.f && g_lastPos[2] == 0.f) return false;  // cutscene: no player
    out[0] = g_lastPos[0]; out[1] = g_lastPos[1]; out[2] = g_lastPos[2];
    return true;
}

void DevInstall() {
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    g_enabled = GetPrivateProfileIntW(L"Dev", L"Enabled", 0, ini.c_str()) != 0;
    QueryPerformanceFrequency(&g_freq);
    if (g_enabled) Log("dev: enabled (F5 fly, F6 speed)");
}

static bool GameFocused() {
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    return pid == GetCurrentProcessId();
}

static bool Down(int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; }

static bool Pressed(int vk) {  // edge: went down since the last frame
    bool d = Down(vk), was = g_keyWas[vk];
    g_keyWas[vk] = d;
    return d && !was;
}

void DevFrame(void* ctrlCamera) {
    if (!g_enabled || !ctrlCamera) { g_havePos = false; return; }
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    float dt = g_lastTick.QuadPart ? float(now.QuadPart - g_lastTick.QuadPart) / float(g_freq.QuadPart) : 0.f;
    g_lastTick = now;
    if (dt > 0.1f) dt = 0.1f;
    bool focus = GameFocused() && !OverlayOpen();  // keys belong to the overlay while it is open
    __try {
        auto cam = (BYTE*)ctrlCamera;
        auto model = *(BYTE**)(cam + 0x200);
        auto view = *(BYTE**)(cam + 0x50);
        if (!model) return;
        float* pos = (float*)(model + 0x30);
        float mult = float(1 << g_speedLevel);
        LONG req = InterlockedExchange(&g_flyRequest, -1);
        bool toggle = (focus && Pressed(VK_F5)) || (req != -1 && (req == 1) != g_fly);
        if (toggle) {
            g_fly = !g_fly;
            if (g_fly) { g_flyPos[0] = pos[0]; g_flyPos[1] = pos[1]; g_flyPos[2] = pos[2]; }
            Log("dev: fly %s at (%.0f, %.0f, %.0f)", g_fly ? "on" : "off", pos[0], pos[1], pos[2]);
            MessageBeep(g_fly ? MB_ICONASTERISK : MB_OK);
        }
        if (focus && Pressed(VK_F6)) {
            g_speedLevel = (g_speedLevel + 1) & 3;
            mult = float(1 << g_speedLevel);
            Log("dev: speed x%.0f", mult);
            MessageBeep(g_speedLevel ? MB_ICONASTERISK : MB_OK);
        }
        if (g_fly) {
            float f[3] = {0, 0, 1};
            if (view) {
                float* cp = (float*)(view + 0x40);
                float* tp = (float*)(view + 0x60);
                f[0] = tp[0] - cp[0]; f[1] = tp[1] - cp[1]; f[2] = tp[2] - cp[2];
                float l = sqrtf(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]);
                if (l > 1e-3f) { f[0] /= l; f[1] /= l; f[2] /= l; }
            }
            float r[3] = {-f[2], 0, f[0]};  // horizontal right of the view (sign checked in game)
            float rl = sqrtf(r[0] * r[0] + r[2] * r[2]);
            if (rl > 1e-3f) { r[0] /= rl; r[2] /= rl; }
            float v[3] = {0, 0, 0};
            if (focus) {
                float fw = (Down('W') ? 1.f : 0.f) - (Down('S') ? 1.f : 0.f);
                float st = (Down('D') ? 1.f : 0.f) - (Down('A') ? 1.f : 0.f);
                float up = (Down(VK_SPACE) ? 1.f : 0.f) - (Down(VK_CONTROL) ? 1.f : 0.f);
                for (int i = 0; i < 3; i++) v[i] = f[i] * fw + r[i] * st;
                v[1] += up;
            }
            float speed = 1500.f * mult * (focus && Down(VK_SHIFT) ? 4.f : 1.f);  // cm per second
            for (int i = 0; i < 3; i++) g_flyPos[i] += v[i] * speed * dt;
            pos[0] = g_flyPos[0]; pos[1] = g_flyPos[1]; pos[2] = g_flyPos[2];
        } else if (g_speedLevel && model == g_lastModel) {
            // on foot: scale this frame's horizontal movement (skip teleports / respawns)
            float dx = pos[0] - g_lastPos[0], dz = pos[2] - g_lastPos[2];
            if (dx * dx + dz * dz < 200.f * 200.f) {
                pos[0] += dx * (mult - 1.f);
                pos[2] += dz * (mult - 1.f);
            }
        }
        g_lastModel = model;
        g_havePos = true;
        g_lastPos[0] = pos[0]; g_lastPos[1] = pos[1]; g_lastPos[2] = pos[2];
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_fly = false;
    }
}
