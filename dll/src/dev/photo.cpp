// Photo mode, first version (Chris, 2026-11-02: take the chapter pictures himself). F11 "Photo" section + [Dev]
// PhotoKey (default F8). Built on Lens's free camera (dev\freecam.*) and clean-shot switches (dev\shotcam.*):
//   free camera: mouse looks, W/S along the view, A/D strafe, Space up, Ctrl down, Shift x4, wheel = zoom (FOV);
//   your character gets no input meanwhile (overlay.cpp blanks the game's DirectInput while PhotoCapturing()).
//   hide HUD / weather / squad: the same switches as the door's shot.hideHud, fx.weather, shot.hideParty.
// F12 (shot.cpp) then saves the frame as usual. Needs [Dev] Enabled=1.
#include "photo.h"
#include "freecam.h"
#include "shotcam.h"
#include "../lpc.h"
#include "imgui.h"
#include <atomic>
#include <cmath>
#include <string>

namespace {

bool g_installed;
int g_key = VK_F8;
bool g_keyWas;
std::atomic<bool> g_fly;           // free camera driven by mouse / keys
std::atomic<long> g_dx, g_dy, g_dz;
std::atomic<int> g_weatherReq{-1};  // 0 hide, 1 show: applied on the game thread (PhotoGameFrame)
bool g_weatherOff;
LARGE_INTEGER g_freq, g_last;
float g_yaw, g_pitch, g_fov = 45.f;
bool g_seeded;

constexpr float kDeg = 3.14159265f / 180.f;

bool Focused() {
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    return pid == GetCurrentProcessId();
}
bool Down(int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; }

void StartFly() {
    if (!FreeCamOn()) {
        if (!FreeCamSeedFromGame()) { Log("photo: free camera needs gameplay"); return; }
        FreeCamSet(true);
    }
    FreeCamPose p = FreeCamGetPose();
    float d[3] = {p.target[0] - p.pos[0], p.target[1] - p.pos[1], p.target[2] - p.pos[2]};
    float len = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    if (len < 1.f) { d[0] = 0; d[1] = 0; d[2] = 1; len = 1; }
    g_yaw = atan2f(d[0], d[2]);
    g_pitch = asinf(fmaxf(-1.f, fminf(1.f, d[1] / len)));
    g_fov = p.fov > 0.f ? p.fov : (g_cfg.fov > 0.f ? g_cfg.fov : 45.f);
    g_dx = g_dy = g_dz = 0;
    g_seeded = true;
    g_fly = true;
    Log("photo: free camera on");
}

void StopFly() {
    g_fly = false;
    FreeCamSet(false);
    Log("photo: free camera off");
}

}  // namespace

void PhotoInstall() {
    if (!DevEnabled()) return;
    g_installed = true;
    g_key = GetPrivateProfileIntW(L"Dev", L"PhotoKey", VK_F8, (g_gameDir + L"\\LPC.ini").c_str());
    QueryPerformanceFrequency(&g_freq);
    Log("photo: ready (free camera key %#x, F11 Photo section)", g_key);
}
void PhotoSetKey(int vk) { g_key = vk; }  // Keys 2026-11-02: settings KEYBINDS page (live)

bool PhotoCapturing() { return g_fly && !OverlayOpen(); }

void PhotoMouse(long dx, long dy, long dz) { g_dx += dx; g_dy += dy; g_dz += dz; }

void PhotoPresent() {  // every frame from the overlay's Present hook
    if (!g_installed) return;
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    float dt = g_last.QuadPart ? (float)(now.QuadPart - g_last.QuadPart) / (float)g_freq.QuadPart : 0.f;
    g_last = now;
    if (dt > 0.1f) dt = 0.1f;
    bool focus = Focused();
    bool k = focus && g_key && Down(g_key);
    if (k && !g_keyWas) { if (g_fly) StopFly(); else StartFly(); }
    g_keyWas = k;
    if (!g_fly) return;
    if (!FreeCamOn()) { g_fly = false; return; }  // the game left gameplay, or the door switched it off
    long dx = g_dx.exchange(0), dy = g_dy.exchange(0), dz = g_dz.exchange(0);
    if (OverlayOpen() || !focus) return;           // keys and mouse belong to the overlay / another window
    const float sens = 0.12f * kDeg;               // per mouse count
    g_yaw -= dx * sens;                            // right = (-f.z, 0, f.x), see dev.cpp
    g_pitch -= dy * sens;
    g_pitch = fmaxf(-89.f * kDeg, fminf(89.f * kDeg, g_pitch));
    if (dz) g_fov = fmaxf(10.f, fminf(100.f, g_fov - dz / 120.f * 3.f));
    float f[3] = {sinf(g_yaw) * cosf(g_pitch), sinf(g_pitch), cosf(g_yaw) * cosf(g_pitch)};
    float r[3] = {-f[2], 0.f, f[0]};
    float rl = sqrtf(r[0] * r[0] + r[2] * r[2]);
    if (rl > 1e-4f) { r[0] /= rl; r[2] /= rl; }
    float fw = (Down('W') ? 1.f : 0.f) - (Down('S') ? 1.f : 0.f);
    float st = (Down('D') ? 1.f : 0.f) - (Down('A') ? 1.f : 0.f);
    float up = (Down(VK_SPACE) ? 1.f : 0.f) - (Down(VK_CONTROL) ? 1.f : 0.f);
    float speed = 600.f * (Down(VK_SHIFT) ? 4.f : 1.f) * dt;  // cm
    FreeCamPose p = FreeCamGetPose();
    for (int i = 0; i < 3; i++) p.pos[i] += (f[i] * fw + r[i] * st) * speed;
    p.pos[1] += up * speed;
    for (int i = 0; i < 3; i++) p.target[i] = p.pos[i] + f[i] * 1000.f;
    FreeCamSetPose(p.pos, p.target, g_fov);
}

void PhotoGameFrame() {  // game thread (camera update, via CheatsFrame)
    int w = g_weatherReq.exchange(-1);
    if (w >= 0) {
        std::string why;
        if (ShotHideClass("uPlanetEffectVFRWeather", w == 0, &why)) g_weatherOff = w == 0;
        else Log("photo: weather switch failed: %s", why.c_str());
    }
}

void PhotoPanel() {  // F11 overlay
    if (!g_installed) return;
    ImGui::SeparatorText("Photo");
    bool fly = g_fly;
    char label[64];
    sprintf_s(label, "Free camera (F%d)", g_key >= VK_F1 && g_key <= VK_F24 ? g_key - VK_F1 + 1 : 0);
    if (ImGui::Checkbox(label, &fly)) { if (fly) StartFly(); else StopFly(); }
    ImGui::SameLine();
    ImGui::TextDisabled("mouse look, WASD, Space/Ctrl, Shift x4, wheel zoom");
    bool hud = g_shotCam.hideHud != 0;
    if (ImGui::Checkbox("Hide HUD", &hud)) g_shotCam.hideHud = hud;
    ImGui::SameLine();
    bool weather = g_weatherOff;
    if (ImGui::Checkbox("Weather off", &weather)) g_weatherReq = weather ? 0 : 1;
    ImGui::SameLine();
    bool party = g_shotCam.hideParty != 0;
    if (ImGui::Checkbox("Hide squad", &party)) g_shotCam.hideParty = party;
    if (g_fly) ImGui::Text("FOV %.0f   (close F11 to fly, F12 = screenshot)", g_fov);
}
