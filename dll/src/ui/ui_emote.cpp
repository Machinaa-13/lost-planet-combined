// Emote wheel (Tailor, 2026-11-02). Notes: notes\customization.md "Emote wheel".
// In gameplay: tap the emote key (default F1) = play the emote you picked last time; hold it = a radial wheel with
// your 8 emote slots (LOADOUT > EMOTES), the last pick pre-selected; move the mouse (or the left stick) towards one and
// release to play it (release without moving = the last pick again).
// The emote itself is LP2's own: the player's appeal action, mode 2 step {0x0F,0x10,0x11,0x12,0x22,0x23,0x24,0x25}
// for slots 1..8 (uHuman::vfunc_94 mode-2 switch -> uHuman::vfunc_573..580 -> vfunc_507 plays the slot's motion from
// the reaction table 0x015234D0), requested through uCharacter::vfunc_58 (vtable +0xE8, (mode, step)), the same way
// LP2's brain requests it for its own emote keys (ACT_APL1..8).
// Switches: LPC.ini [UI] EmoteWheel=1 (default 0), [Controls] EmoteWheelKey=F1 (a key name or a VK code),
// [Controls] EmoteWheelPad=0 (off; LP2 already has controller emotes on Start + d-pad / bumpers / triggers),
// [Controls] LastEmote=0..7 (remembered here, not in Capcom's save).
#include "ui_internal.h"
#include "ui_custom.h"
#include "../rebuild/rebuild.h"
#include <atomic>
#include <cmath>
#include <cstdio>
#include <xinput.h>

namespace ui {
bool g_emoteOn = false;   // [UI] EmoteWheel
int g_emoteKey = VK_F1;   // [Controls] EmoteWheelKey (VK)
namespace {

int g_padButton = 0;
int g_last = 0;
std::atomic<int> g_playReq{-1};   // slot to play (game thread)
bool g_down, g_wheel;
float g_downT;
float g_ax, g_ay;                 // mouse offset since the wheel opened
float g_lastMx = -1, g_lastMy = -1;
int g_sel = -1;
std::string g_names[8];
float g_namesT = 99.f;

const uint8_t kStep[8] = {0x0F, 0x10, 0x11, 0x12, 0x22, 0x23, 0x24, 0x25};

int ParseKey(const std::string& s, int def) {
    if (s.empty()) return def;
    if ((s[0] == 'F' || s[0] == 'f') && s.size() > 1 && isdigit((unsigned char)s[1])) {
        int n = atoi(s.c_str() + 1);
        if (n >= 1 && n <= 24) return VK_F1 + n - 1;
    }
    if (s.size() == 1 && isalnum((unsigned char)s[0])) return toupper((unsigned char)s[0]);
    if (s == "Mouse4" || s == "XButton1") return VK_XBUTTON1;
    if (s == "Mouse5" || s == "XButton2") return VK_XBUTTON2;
    char* e = nullptr;
    long v = strtol(s.c_str(), &e, 0);
    return (e && *e == 0 && v > 0 && v < 256) ? (int)v : def;
}

bool KeyHeld() {
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    if (pid != GetCurrentProcessId()) return false;
    return g_emoteKey && (GetAsyncKeyState(g_emoteKey) & 0x8000) != 0;
}

// the player's human unit in gameplay (null otherwise)
BYTE* PlayerHuman() {
    BYTE* cam = (BYTE*)rb::CameraIfFresh();
    if (!cam) return nullptr;
    __try {
        BYTE* u = *(BYTE**)(cam + 0x200);
        if (!u || u[0x1F] != 0x01) return nullptr;  // category 01 = human (not in a VS)
        return u;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return nullptr; }
}

bool IsAppealStep(BYTE step) { for (BYTE s : kStep) if (s == step) return true; return false; }

// 0 = refused (busy with something else), 1 = requested, 2 = ours is playing
int RawRequestAppeal(BYTE* u, int slot) {
    __try {
        BYTE mode = u[0xB78], step = u[0xB79];
        if (mode == 2 && step == kStep[slot]) return 2;
        // from mode 0 (standing / walking / running), or over an emote that is already playing (LP2's own emote key,
        // or our previous pick): the request replaces it. Not mid-roll, mid-swap, in a VS.
        if (mode != 0 && !(mode == 2 && IsAppealStep(step))) return 0;
        void** vt = *(void***)u;
        ((void(__thiscall*)(void*, BYTE, BYTE))vt[0xE8 / 4])(u, 2, kStep[slot]);
        return 1;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
}

void Play(int slot) {
    if (slot < 0 || slot > 7) return;
    g_last = slot;
    char b[8];
    sprintf_s(b, "%d", slot);
    IniWrite(L"Controls", L"LastEmote", b);
    g_playReq = slot;
}

}  // namespace

void EmoteInit() {
    g_emoteOn = IniInt(L"UI", L"EmoteWheel", 0) != 0;
    if (IniStr(L"Controls", L"EmoteWheelKey", "").empty()) IniWrite(L"Controls", L"EmoteWheelKey", "F1");
    g_emoteKey = ParseKey(IniStr(L"Controls", L"EmoteWheelKey", "F1"), VK_F1);
    g_padButton = IniInt(L"Controls", L"EmoteWheelPad", 0);
    g_last = IniInt(L"Controls", L"LastEmote", 0) & 7;
    Log("emote wheel: %s, key VK 0x%02X (hidden from the game: DIK 0x%02X), pad 0x%04X, last emote slot %d", g_emoteOn ? "on" : "off ([UI] EmoteWheel)",
        g_emoteKey, EmoteGameKey(), g_padButton, g_last + 1);
}

bool EmoteWheelVisible() { return g_emoteOn && g_wheel; }
bool EmoteEnabled() { return g_emoteOn; }
bool g_force;  // door custom.wheel: hold the key without a key (screenshots)
bool EmoteDoorWheel(bool on) { g_force = on; return g_emoteOn; }
bool EmoteDoorPlay(int slot) { if (slot < 0 || slot > 7) return false; g_playReq = slot; return true; }  // door custom.emote (tests)

// game thread (CustomGameThread): the requested emote
// A pick stays pending until LP2 runs it: requested again each frame (an emote already playing is replaced; if LP2
// keeps its own running, ours follows as soon as it ends), for up to 4 s.
void EmoteGameThread() {
    static int pending = -1, frames = 0;
    static bool logged;
    int s = g_playReq.exchange(-1);
    if (s >= 0) { pending = s; frames = 0; logged = false; }
    if (pending < 0) return;
    BYTE* u = PlayerHuman();
    int r = u ? RawRequestAppeal(u, pending) : 0;
    if (r == 2) {
        Log("emote wheel: slot %d playing (action mode 2 step 0x%02X) after %d frame(s)", pending + 1, kStep[pending], frames);
        pending = -1;
        return;
    }
    if (r == 1 && !logged) { Log("emote wheel: slot %d requested (action mode 2 step 0x%02X)", pending + 1, kStep[pending]); logged = true; }
    if (++frames > 480) {
        Log("emote wheel: slot %d not possible now (not on foot, or busy)", pending + 1);
        pending = -1;
    }
}

// UI thread, every frame in gameplay (ui_main.cpp)
void EmoteFrame(ImDrawList* dl, float W, float H, float dt, const InputFrame& in) {
    if (!g_emoteOn) return;
    bool hadInput = g_wheel;  // ui_main called InputBegin for this frame only if the wheel was already up
    bool gameplay = rb::CameraIfFresh() != nullptr && !InTitle();
    bool held = gameplay && (KeyHeld() || g_force);
    if (held && !g_down) { g_down = true; g_downT = 0.f; g_ax = g_ay = 0.f; g_lastMx = -1; g_sel = g_last; }
    if (g_down && held) {
        g_downT += dt;
        if (!g_wheel && g_downT > 0.22f) { g_wheel = true; g_namesT = 99.f; }
    }
    if (g_down && !held) {  // released
        g_down = false;
        if (!gameplay) { g_wheel = false; return; }
        if (!g_wheel) Play(g_last);  // a tap: the last emote again
        else Play(g_sel >= 0 ? g_sel : g_last);
        g_wheel = false;
        return;
    }
    if (!g_wheel) return;
    // names of the 8 slots (refreshed twice a second: the loadout may have changed them)
    g_namesT += dt;
    if (g_namesT > 0.5f) { g_namesT = 0.f; CustomEmoteNames(g_names); }
    // selection: mouse offset since opening (raw deltas through our cursor), else keep the last pick
    if (hadInput) {
        if (g_lastMx >= 0) { g_ax += in.mouseX - g_lastMx; g_ay += in.mouseY - g_lastMy; }
        g_lastMx = in.mouseX; g_lastMy = in.mouseY;
    }
    float r = H * 0.20f;
    float len = sqrtf(g_ax * g_ax + g_ay * g_ay);
    if (len > r * 0.6f) { g_ax *= r * 0.6f / len; g_ay *= r * 0.6f / len; len = r * 0.6f; }
    if (len > r * 0.18f) {
        float ang = atan2f(g_ax, -g_ay);  // 0 = up, clockwise
        int s = (int)floorf((ang + 3.14159265f / 8.f) / (3.14159265f / 4.f));
        g_sel = ((s % 8) + 8) % 8;
    }
    // draw
    float cx = W * 0.5f, cy = H * 0.5f;
    dl->AddCircleFilled(ImVec2(cx, cy), r * 1.25f, IM_COL32(6, 10, 15, 150), 64);
    dl->AddCircle(ImVec2(cx, cy), r * 1.25f, col::SteelEdge, 64, H * 0.002f);
    for (int i = 0; i < 8; i++) {
        float a0 = -3.14159265f / 2.f + i * 3.14159265f / 4.f;
        float sx = cx + cosf(a0) * r, sy = cy + sinf(a0) * r;
        bool sel = i == g_sel;
        if (sel) {
            dl->PathArcTo(ImVec2(cx, cy), r * 1.22f, a0 - 0.36f, a0 + 0.36f, 16);
            dl->PathStroke(col::Orange, 0, H * 0.008f);
        }
        std::string t = g_names[i].empty() ? std::string("-") : g_names[i];
        float tw = TextWidth(Font::Body, t.c_str());
        float maxW = r * 0.95f;
        if (tw > maxW) { while (t.size() > 2 && TextWidth(Font::Body, (t + "...").c_str()) > maxW) t.pop_back(); t += "..."; tw = TextWidth(Font::Body, t.c_str()); }
        Text(dl, Font::Body, ImVec2(sx - tw * 0.5f, sy - FontSize(Font::Body) * 0.5f), sel ? col::OrangeText : col::Ice, t.c_str());
        char n[4]; sprintf_s(n, "%d", i + 1);
        Text(dl, Font::Small, ImVec2(cx + cosf(a0) * r * 0.62f - TextWidth(Font::Small, n) * 0.5f, cy + sinf(a0) * r * 0.62f - FontSize(Font::Small) * 0.5f), col::Muted, n);
    }
    dl->AddCircleFilled(ImVec2(cx + g_ax, cy + g_ay), H * 0.008f, col::Orange, 16);
    const char* hint = "Release to play";
    Text(dl, Font::Small, ImVec2(cx - TextWidth(Font::Small, hint) * 0.5f, cy + r * 1.32f), col::IceDim, hint);
}

}  // namespace ui

// overlay.cpp's DirectInput hooks (Lead / Chris 2026-11-02: LP2 binds F1 to one of its own emote keys ACT_APL1..8 and
// started that emote first): while the wheel is on, the game never sees the wheel key. DIK = the key's scan code.
int EmoteGameKey() {
    using namespace ui;
    if (!g_emoteOn || !g_emoteKey || g_emoteKey == VK_XBUTTON1 || g_emoteKey == VK_XBUTTON2) return 0;
    UINT sc = MapVirtualKeyW((UINT)g_emoteKey, MAPVK_VK_TO_VSC);
    return sc > 0 && sc < 256 ? (int)sc : 0;
}
int EmoteGameMouseButton() {  // DirectInput mouse button index for Mouse4 / Mouse5 (-1 = none)
    using namespace ui;
    if (!g_emoteOn) return -1;
    return g_emoteKey == VK_XBUTTON1 ? 3 : g_emoteKey == VK_XBUTTON2 ? 4 : -1;
}
