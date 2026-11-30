// The bug report's one-line note box (Report, 2026-11-29; dev\bugreport.cpp takes the report). A steel panel in the
// upper middle of the centre 16:9: "BUG REPORT", the line Chris types, ENTER save / ESC skip. The game keeps running
// (no pause) but gets no input while the box is up: our UI captures DirectInput / the pad (ui_main.cpp UiVisible),
// the other menus get an empty frame (ui_input.cpp InputBegin) and every GetAsyncKeyState / GetKeyState /
// GetKeyboardState reader in the process sees all keys up (dev\bgcopy.cpp), so typing "c" or Shift neither crouches
// nor sprints, Enter / Esc skip no cut-scene. After Enter / Esc the swallowing lasts until the key is released (else
// LP2 or our pause menu would see the Esc). The box closes by itself (line kept) after 90 s without a key.
// Text: the real keys through bgcopy's raw reads, turned into characters with ToUnicodeEx and the game window's
// keyboard layout; Backspace repeats while held. Background copies read no real keys: the door types instead
// (`report type <text>`, `report enter|esc`).
#include "ui_internal.h"
#include "../dev/bgcopy.h"
#include "../dev/bugreport.h"
#include <atomic>
#include <cmath>
#include <mutex>

namespace {

std::atomic<int> g_state{0};      // 0 closed, 1 open, 2 closing (swallowing until the keys are up)
std::mutex g_mx;
std::wstring g_text;              // what is typed (UTF-16 while editing)
std::string g_injText;            // door "report type"
int g_injAction;                  // door: 1 Enter, 2 Esc
bool g_prev[256];
float g_idle, g_blink, g_appear, g_closing, g_backHeld, g_backRepeat;
constexpr size_t kMax = 240;

std::string Utf8(const std::wstring& w) {
    if (w.empty()) return "";
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &s[0], n, nullptr, nullptr);
    return s;
}
std::wstring Utf16(const std::string& s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], n);
    return w;
}
bool Down(int vk) { return (BgCopyKeyRaw(vk) & 0x8000) != 0; }

void Close(bool saved) {
    std::string t;
    {
        std::lock_guard<std::mutex> l(g_mx);
        while (!g_text.empty() && g_text.back() == L' ') g_text.pop_back();
        t = Utf8(g_text);
    }
    g_state = 2;
    g_closing = 0.f;
    Log("bugreport: note box %s%s%s", saved ? "saved" : "skipped", t.empty() ? "" : ": ", t.c_str());
    BugReportNoteDone(t, saved);
}

// real keys -> text (Present thread, every frame while open)
void PollKeys(float dt) {
    BYTE ks[256] = {};
    bool shift = Down(VK_SHIFT) || Down(VK_LSHIFT) || Down(VK_RSHIFT);
    bool ctrl = Down(VK_CONTROL) || Down(VK_LCONTROL) || Down(VK_RCONTROL);
    bool alt = Down(VK_MENU) || Down(VK_LMENU) || Down(VK_RMENU);
    if (shift) ks[VK_SHIFT] = ks[VK_LSHIFT] = 0x80;
    if (ctrl) ks[VK_CONTROL] = ks[VK_LCONTROL] = 0x80;
    if (alt) ks[VK_MENU] = ks[VK_RMENU] = 0x80;
    if (BgCopyKeyStateRaw(VK_CAPITAL) & 1) ks[VK_CAPITAL] = 0x01;
    if (BgCopyKeyStateRaw(VK_NUMLOCK) & 1) ks[VK_NUMLOCK] = 0x01;
    HWND fg = GetForegroundWindow();  // the layout of the window being typed into (the game's, when it is in front)
    DWORD pid = 0, tid = fg ? GetWindowThreadProcessId(fg, &pid) : 0;
    HKL hkl = GetKeyboardLayout(pid == GetCurrentProcessId() ? tid : 0);
    bool any = false;
    for (int vk = 8; vk < 255; vk++) {
        bool d = Down(vk);
        bool edge = d && !g_prev[vk];
        g_prev[vk] = d;
        if (!edge) continue;
        any = true;
        if (vk == VK_RETURN) { Close(true); return; }
        if (vk == VK_ESCAPE) { Close(false); return; }
        if (vk == VK_BACK) {
            std::lock_guard<std::mutex> l(g_mx);
            if (!g_text.empty()) g_text.pop_back();
            g_backHeld = 0.f;
            continue;
        }
        if (ctrl && !alt) continue;  // shortcuts, no text
        if ((vk >= VK_SHIFT && vk <= VK_CAPITAL) || (vk >= VK_LSHIFT && vk <= VK_RMENU) || vk == VK_NUMLOCK || vk == VK_SCROLL ||
            (vk >= VK_F1 && vk <= VK_F24) || vk == VK_LWIN || vk == VK_RWIN || vk == VK_APPS)
            continue;
        wchar_t buf[8] = {};
        UINT sc = MapVirtualKeyExW(vk, MAPVK_VK_TO_VSC, hkl);
        int n = ToUnicodeEx(vk, sc, ks, buf, 8, 0x4 /* don't change the keyboard state (Windows 10 1607+) */, hkl);
        if (n <= 0) continue;  // dead key / nothing
        std::lock_guard<std::mutex> l(g_mx);
        for (int i = 0; i < n; i++)
            if (buf[i] >= 0x20 && buf[i] != 0x7F && g_text.size() < kMax) g_text.push_back(buf[i]);
    }
    if (g_prev[VK_BACK]) {  // Backspace held: repeat
        g_backHeld += dt;
        if (g_backHeld > 0.45f && (g_backRepeat += dt) > 0.04f) {
            g_backRepeat = 0.f;
            std::lock_guard<std::mutex> l(g_mx);
            if (!g_text.empty()) g_text.pop_back();
        }
        any = true;
    }
    if (any) g_idle = 0.f;
}

}  // namespace

bool BugNoteShow() {
    if (!UiEnabled()) return false;
    if (OverlayOpen()) return false;  // the F11 overlay owns the input then
    {
        std::lock_guard<std::mutex> l(g_mx);
        g_text.clear();
        g_injText.clear();
        g_injAction = 0;
    }
    for (int vk = 0; vk < 256; vk++) g_prev[vk] = Down(vk);  // the report key (and whatever else is held) types nothing
    g_idle = g_blink = g_appear = g_backHeld = g_backRepeat = 0.f;
    BgCopySwallowKeys(true);
    g_state = 1;
    Log("bugreport: note box open");
    return true;
}

bool BugNoteVisible() { return g_state != 0; }
int BugNoteState() { return g_state; }
std::string BugNoteText() {
    std::lock_guard<std::mutex> l(g_mx);
    return Utf8(g_text);
}
bool BugNoteInject(const char* text, int action) {
    if (g_state != 1) return false;
    std::lock_guard<std::mutex> l(g_mx);
    if (text && *text) {
        if (!g_injText.empty()) g_injText += " ";
        g_injText += text;
    }
    if (action) g_injAction = action;
    return true;
}

void BugNoteDraw() {
    using namespace ui;
    int st = g_state;
    if (st == 0) return;
    static LARGE_INTEGER freq, last;
    if (!freq.QuadPart) QueryPerformanceFrequency(&freq);
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    float dt = last.QuadPart ? (float)(now.QuadPart - last.QuadPart) / (float)freq.QuadPart : 1.f / 60.f;
    last = now;
    if (dt <= 0.f || dt > 0.25f) dt = 1.f / 60.f;
    if (st == 2) {  // swallow until Enter / Esc / Space / Backspace are up (or 1.5 s)
        g_closing += dt;
        if ((!Down(VK_RETURN) && !Down(VK_ESCAPE) && !Down(VK_SPACE) && !Down(VK_BACK)) || g_closing > 1.5f) {
            BgCopySwallowKeys(false);
            g_state = 0;
            ui::InputReset();
        }
        return;
    }
    // door input first (background copies), then the real keys
    int act = 0;
    {
        std::lock_guard<std::mutex> l(g_mx);
        if (!g_injText.empty()) {
            std::wstring w = Utf16(g_injText);
            for (wchar_t c : w) if (c >= 0x20 && g_text.size() < kMax) g_text.push_back(c);
            g_injText.clear();
            g_idle = 0.f;
        }
        act = g_injAction;
        g_injAction = 0;
    }
    if (act) { Close(act == 1); return; }
    PollKeys(dt);
    if (g_state != 1) return;
    g_idle += dt;
    if (g_idle > 90.f) { Close(true); return; }  // walked away: keep what is typed
    g_blink += dt;
    g_appear = Approach(g_appear, 1.f, 10.f, dt);

    ImGuiIO& io = ImGui::GetIO();
    float W = io.DisplaySize.x, H = io.DisplaySize.y;
    if (W <= 0.f || H <= 0.f) return;
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    float a = g_appear;
    float cw = fminf(W, H * 16.f / 9.f);         // the centre 16:9
    float pw = cw * 0.46f, fs = FontSize(Font::Body), sm = FontSize(Font::Small), pad = H * 0.022f;
    float x0 = (W - pw) * 0.5f, x1 = x0 + pw, y0 = H * 0.20f;
    float y1 = y0 + pad * 2.f + sm * 1.3f + fs * 2.1f + sm * 1.9f;
    Panel(dl, ImVec2(x0, y0), ImVec2(x1, y1), a);
    float y = y0 + pad;
    Text(dl, Font::Small, ImVec2(x0 + pad, y), Alpha(col::OrangeText, a), "BUG REPORT", sm * 0.12f);
    Text(dl, Font::Small, ImVec2(x0 + pad + TextWidth(Font::Small, "BUG REPORT", sm * 0.12f) + sm, y), Alpha(col::IceDim, a),
         "Screenshots and game state captured. Add a note (optional):");
    y += sm * 1.3f + fs * 0.25f;
    // the field
    ImVec2 fa(x0 + pad, y), fb(x1 - pad, y + fs * 1.6f);
    dl->AddRectFilled(fa, fb, Alpha(IM_COL32(255, 122, 26, 34), a), H * 0.003f);
    dl->AddRect(fa, fb, Alpha(col::Orange, a), H * 0.003f, 0, fmaxf(1.f, H * 0.0014f));
    std::string t = BugNoteText();
    float maxW = (fb.x - fa.x) - fs;
    const char* shown = t.c_str();
    while (*shown && TextWidth(Font::Body, shown) > maxW) {  // keep the end in view
        shown++;
        while ((*shown & 0xC0) == 0x80) shown++;
    }
    float tx = fa.x + fs * 0.4f, ty = fa.y + fs * 0.3f;
    float w = t.empty() ? 0.f : Text(dl, Font::Body, ImVec2(tx, ty), Alpha(col::Ice, a), shown);
    if (t.empty()) Text(dl, Font::Body, ImVec2(tx, ty), Alpha(col::Muted, a * 0.8f), "e.g. \"audio loops here\"");
    if (fmodf(g_blink, 1.0f) < 0.6f)
        dl->AddRectFilled(ImVec2(tx + w + fs * 0.06f, ty), ImVec2(tx + w + fs * 0.12f, ty + fs), Alpha(col::Orange, a));
    y = fb.y + sm * 0.5f;
    float hx = x0 + pad;
    hx += Text(dl, Font::Small, ImVec2(hx, y), Alpha(col::OrangeText, a), "ENTER") + sm * 0.4f;
    hx += Text(dl, Font::Small, ImVec2(hx, y), Alpha(col::IceDim, a), "save") + sm * 1.6f;
    hx += Text(dl, Font::Small, ImVec2(hx, y), Alpha(col::OrangeText, a), "ESC") + sm * 0.4f;
    hx += Text(dl, Font::Small, ImVec2(hx, y), Alpha(col::IceDim, a), "skip the note");
    const char* run = "the game keeps running";
    Text(dl, Font::Small, ImVec2(x1 - pad - TextWidth(Font::Small, run), y), Alpha(col::Muted, a), run);
}
