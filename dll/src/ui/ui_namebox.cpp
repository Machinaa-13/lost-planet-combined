// Forge9 2026-12-22: the name box (Chris: Construct layouts "several, each with its own name"). A centred steel panel
// like the confirm box: the title, the name field (a suggestion already in it, marked: typing replaces it), suggested
// names to pick, and our own on-screen keys for the controller and the mouse.
//   Keyboard: type (real keys through bgcopy's raw reads and ToUnicodeEx, as the bug note box), Backspace, Enter
//             done, Esc cancel. The menus' own key navigation is swallowed meanwhile (bgcopy), so W / A / S / D type.
//   Controller: D-pad over the keys, A presses one, LB deletes, RB a space, B cancels. The box opens on DONE, so a
//             controller player only confirms the suggestion.
//   Mouse: click a key, a suggestion, DONE or CANCEL.
// The name is only a name: Construct keeps it inside the layout file (file names never come from it; construct.cpp
// ConstructLayoutCleanName / UniqueName). Door: construct namebox type <text> | enter | esc | clear | status.
#include "ui_internal.h"
#include "../dev/bgcopy.h"
#include <atomic>
#include <cmath>
#include <mutex>
#include <string>
#include <vector>

namespace ui {
namespace {

int g_state;                       // 0 closed, 1 open, 2 closing (keys swallowed until Enter / Esc are up)
int g_result;                      // 1 done, 2 cancel (returned once the keys are up)
std::mutex g_mx;
std::wstring g_text;
bool g_fresh, g_shift;
std::string g_title, g_note;
std::vector<std::string> g_sugg, g_taken;
size_t g_max = 40;
int g_row, g_col;                  // the on-screen key under the controller's cursor
float g_t, g_blink, g_closing, g_backHeld, g_backRep;
bool g_prev[256];
std::string g_injText;
int g_injAction;                   // 1 enter, 2 esc, 3 clear

const char* kRows[4] = {"1234567890", "QWERTYUIOP", "ASDFGHJKL-", "ZXCVBNM_.'"};
const char* kWide[5] = {"SHIFT", "SPACE", "DELETE", "CLEAR", "DONE"};
enum { kWideRow = 5 };             // row 0 suggestions, 1..4 keys, 5 wide keys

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
bool In(const InputFrame& in, ImVec2 a, ImVec2 b) { return in.mouseX >= a.x && in.mouseX < b.x && in.mouseY >= a.y && in.mouseY < b.y; }
std::wstring Lower(std::wstring s) { for (auto& c : s) c = (wchar_t)towlower(c); return s; }

// g_mx held
void Put(wchar_t c) {
    if (g_fresh) { g_text.clear(); g_fresh = false; }
    if (c < 0x20 || c == 0x7F || g_text.size() >= g_max) return;
    if (c == L' ' && (g_text.empty() || g_text.back() == L' ')) return;
    g_text.push_back(c);
}
void Del() { if (g_fresh) g_text.clear(); else if (!g_text.empty()) g_text.pop_back(); g_fresh = false; }
bool AutoCap() { return g_fresh || g_text.empty() || g_text.back() == L' '; }

void Finish(int r) {
    g_result = r;
    g_state = 2;
    g_closing = 0.f;
    std::lock_guard<std::mutex> l(g_mx);
    Log("ui: name box %s: \"%s\"", r == 1 ? "done" : "cancelled", Utf8(g_text).c_str());
}

void PollKeys(float dt) {
    BYTE ks[256] = {};
    bool shift = Down(VK_SHIFT), ctrl = Down(VK_CONTROL), alt = Down(VK_MENU);
    if (shift) ks[VK_SHIFT] = ks[VK_LSHIFT] = 0x80;
    if (ctrl) ks[VK_CONTROL] = ks[VK_LCONTROL] = 0x80;
    if (alt) ks[VK_MENU] = ks[VK_RMENU] = 0x80;
    if (BgCopyKeyStateRaw(VK_CAPITAL) & 1) ks[VK_CAPITAL] = 0x01;
    HWND fg = GetForegroundWindow();
    DWORD pid = 0, tid = fg ? GetWindowThreadProcessId(fg, &pid) : 0;
    HKL hkl = GetKeyboardLayout(pid == GetCurrentProcessId() ? tid : 0);
    for (int vk = 8; vk < 255; vk++) {
        bool d = Down(vk), edge = d && !g_prev[vk];
        g_prev[vk] = d;
        if (!edge) continue;
        if (vk == VK_RETURN) { Finish(1); return; }
        if (vk == VK_ESCAPE) { Finish(2); return; }
        std::lock_guard<std::mutex> l(g_mx);
        if (vk == VK_BACK) { Del(); g_backHeld = 0.f; continue; }
        if (ctrl && !alt) continue;
        if ((vk >= VK_SHIFT && vk <= VK_CAPITAL) || (vk >= VK_LSHIFT && vk <= VK_RMENU) || vk == VK_NUMLOCK || vk == VK_SCROLL ||
            (vk >= VK_F1 && vk <= VK_F24) || vk == VK_LWIN || vk == VK_RWIN || vk == VK_APPS || vk == VK_TAB)
            continue;
        wchar_t buf[8] = {};
        UINT sc = MapVirtualKeyExW(vk, MAPVK_VK_TO_VSC, hkl);
        int n = ToUnicodeEx(vk, sc, ks, buf, 8, 0x4, hkl);
        for (int i = 0; i < n; i++) Put(buf[i]);
    }
    if (g_prev[VK_BACK]) {
        g_backHeld += dt;
        if (g_backHeld > 0.45f && (g_backRep += dt) > 0.04f) { g_backRep = 0.f; std::lock_guard<std::mutex> l(g_mx); Del(); }
    }
}

int RowLen(int r) { return r == 0 ? (int)g_sugg.size() : r == kWideRow ? 5 : 10; }
void MoveRow(int d) {
    int from = g_row, n0 = RowLen(from);
    for (int k = 0; k < 6; k++) {
        g_row = (g_row + d + 6) % 6;
        if (RowLen(g_row) > 0) break;
    }
    int n1 = RowLen(g_row);
    g_col = n0 > 0 ? (int)((g_col + 0.5f) * n1 / n0) : 0;
    if (g_col >= n1) g_col = n1 - 1;
}
void Press(int r, int c) {   // a key of the grid (controller A / mouse click)
    std::lock_guard<std::mutex> l(g_mx);
    if (r == 0) { g_text = Utf16(g_sugg[c]); g_fresh = false; return; }
    if (r == kWideRow) {
        switch (c) {
            case 0: g_shift = !g_shift; break;
            case 1: Put(L' '); break;
            case 2: Del(); break;
            case 3: g_text.clear(); g_fresh = false; break;
            case 4: break;   // DONE: the caller
        }
        return;
    }
    wchar_t ch = (wchar_t)kRows[r - 1][c];
    if (ch >= L'A' && ch <= L'Z' && !(g_shift ^ AutoCap())) ch = (wchar_t)towlower(ch);
    Put(ch);
}

}  // namespace

void NameBoxOpen(const std::string& title, const std::string& initial, const std::vector<std::string>& suggestions,
                 const std::vector<std::string>& taken, size_t maxLen) {
    std::lock_guard<std::mutex> l(g_mx);
    g_title = title;
    g_text = Utf16(initial);
    g_fresh = !g_text.empty();
    g_shift = false;
    g_sugg.clear();
    for (auto& s : suggestions) if (g_sugg.size() < 4 && !s.empty()) g_sugg.push_back(s);
    g_taken = taken;
    g_max = maxLen;
    g_row = kWideRow;
    g_col = 4;   // DONE: a controller player confirms the suggestion with A
    g_t = g_blink = 0.f;
    g_injText.clear();
    g_injAction = 0;
    for (int vk = 0; vk < 256; vk++) g_prev[vk] = Down(vk);   // the key that opened it types nothing
    BgCopySwallowKeys(true);
    g_state = 1;
    g_result = 0;
    Log("ui: name box open: %s (\"%s\")", title.c_str(), initial.c_str());
}
bool NameBoxIsOpen() { return g_state != 0; }
std::string NameBoxText() { std::lock_guard<std::mutex> l(g_mx); return Utf8(g_text); }
bool NameBoxInject(const char* text, int action) {
    if (g_state != 1) return false;
    std::lock_guard<std::mutex> l(g_mx);
    if (text && *text) g_injText += text;
    if (action) g_injAction = action;
    return true;
}

int NameBoxFrame(ImDrawList* dl, float W, float H, float dt, const InputFrame& in, std::string* out) {
    if (g_state == 0) return 0;
    if (g_state == 2) {   // swallow until Enter / Esc / Space / Backspace are up (or 1.5 s), then answer once
        g_closing += dt;
        if ((!Down(VK_RETURN) && !Down(VK_ESCAPE) && !Down(VK_SPACE) && !Down(VK_BACK)) || g_closing > 1.5f) {
            BgCopySwallowKeys(false);
            g_state = 0;
            InputReset();
            if (g_result == 1 && out) *out = NameBoxText();
            return g_result;
        }
        return 0;
    }
    g_t += dt;
    g_blink += dt;
    {   // door input (background copies type here)
        int act = 0;
        {
            std::lock_guard<std::mutex> l(g_mx);
            if (!g_injText.empty()) { for (wchar_t c : Utf16(g_injText)) Put(c); g_injText.clear(); }
            act = g_injAction;
            g_injAction = 0;
            if (act == 3) { g_text.clear(); g_fresh = false; act = 0; }
        }
        if (act) { Finish(act == 1 ? 1 : 2); return 0; }
    }
    PollKeys(dt);
    if (g_state != 1) return 0;
    unsigned nav = g_t < 0.2f ? 0u : in.nav;   // the press that opened it is not an answer
    if (in.rclick) nav |= NavBack;
    if (g_row == 0 && g_sugg.empty()) g_row = kWideRow;
    if (nav & NavUp) MoveRow(-1);
    if (nav & NavDown) MoveRow(1);
    if (nav & NavLeft) g_col = (g_col + RowLen(g_row) - 1) % RowLen(g_row);
    if (nav & NavRight) g_col = (g_col + 1) % RowLen(g_row);
    if (nav & NavPrev) { std::lock_guard<std::mutex> l(g_mx); Del(); }
    if (nav & NavNext) { std::lock_guard<std::mutex> l(g_mx); Put(L' '); }
    bool done = false;
    if (nav & NavAccept) { if (g_row == kWideRow && g_col == 4) done = true; else Press(g_row, g_col); }
    if (nav & NavBack) { Finish(2); return 0; }

    float a = fminf(1.f, g_t * 6.f);
    dl->AddRectFilled(ImVec2(0, 0), ImVec2(W, H), WithA(col::Veil, (int)(160 * a)));
    SkinUnderlay(dl);
    float pw = fminf(H * 1.02f, W * 0.92f), pad = H * 0.03f, fs = FontSize(Font::Body), sm = FontSize(Font::Small);
    float keyH = H * 0.052f, gap = H * 0.008f;
    float ph = pad + sm * 1.6f + fs * 1.9f + sm * 2.2f + (g_sugg.empty() ? 0.f : keyH * 1.55f + gap * 3.f) + 5 * (keyH + gap) + sm * 2.2f + pad;
    float x0 = (W - pw) * 0.5f, y0 = (H - ph) * 0.5f, x1 = x0 + pw;
    dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x1, y0 + ph), WithA(col::Veil, (int)(235 * a)));   // the menu behind must not show through (Halo theme's panels are see-through)
    PanelFocus(dl, ImVec2(x0, y0), ImVec2(x1, y0 + ph), a, true);
    float y = y0 + pad, ix = x0 + pad, iw = pw - pad * 2.f;
    Text(dl, Font::Small, ImVec2(ix, y), Alpha(col::OrangeText, a), g_title.c_str(), sm * 0.12f);
    y += sm * 1.6f;
    std::wstring text;
    bool fresh;
    { std::lock_guard<std::mutex> l(g_mx); text = g_text; fresh = g_fresh; }
    std::string t8 = Utf8(text);
    ImVec2 fa(ix, y), fb(ix + iw, y + fs * 1.6f);
    dl->AddRectFilled(fa, fb, Alpha(WithA(col::Orange, 34), a), H * 0.003f);
    dl->AddRect(fa, fb, Alpha(col::Orange, a), H * 0.003f, 0, fmaxf(1.f, H * 0.0014f));
    float tx = fa.x + fs * 0.4f, ty = fa.y + fs * 0.3f;
    float tw = t8.empty() ? 0.f : TextWidth(Font::Body, t8.c_str());
    if (fresh && !t8.empty()) dl->AddRectFilled(ImVec2(tx - fs * 0.1f, ty - fs * 0.05f), ImVec2(tx + tw + fs * 0.1f, ty + fs * 1.05f), Alpha(WithA(col::Orange, 90), a));
    if (t8.empty()) Text(dl, Font::Body, ImVec2(tx, ty), Alpha(col::Muted, a * 0.8f), "type a name");
    else Text(dl, Font::Body, ImVec2(tx, ty), Alpha(fresh ? col::SelText : col::Ice, a), t8.c_str());
    if (!fresh && fmodf(g_blink, 1.f) < 0.6f) dl->AddRectFilled(ImVec2(tx + tw + fs * 0.06f, ty), ImVec2(tx + tw + fs * 0.12f, ty + fs), Alpha(col::Orange, a));
    char cnt[16];
    sprintf_s(cnt, "%d / %d", (int)text.size(), (int)g_max);
    Text(dl, Font::Small, ImVec2(fb.x - TextWidth(Font::Small, cnt) - fs * 0.3f, fa.y + (fb.y - fa.y - sm) * 0.5f), Alpha(col::Muted, a), cnt);
    y = fb.y + sm * 0.5f;
    {   // the check under the field
        std::wstring trimmed = text;
        while (!trimmed.empty() && trimmed.back() == L' ') trimmed.pop_back();
        bool taken = false;
        for (auto& n : g_taken) if (Lower(Utf16(n)) == Lower(trimmed)) taken = true;
        const char* note = trimmed.empty() ? "An empty name gets the suggestion." : taken ? "A layout of this map has that name: a number will be added." : fresh ? "Typing replaces the suggestion." : "";
        Text(dl, Font::Small, ImVec2(ix, y), Alpha(taken ? col::OrangeText : col::Muted, a), note);
    }
    y += sm * 1.7f;
    int hovR = -1, hovC = -1;
    auto key = [&](int r, int c, ImVec2 k0, ImVec2 k1, const char* label) {
        bool sel = r == g_row && c == g_col;
        bool hov = In(in, k0, k1);
        if (hov) { hovR = r; hovC = c; }
        SkinButton(dl, k0, k1, sel ? WithA(col::Orange, 80) : hov ? WithA(col::Orange, 36) : WithA(col::RowFillDark, 210), sel ? col::Orange : col::SteelEdge, a, sel, 0.f);
        std::string s = label;
        float lw = TextWidth(Font::Body, s.c_str());
        while (lw > k1.x - k0.x - fs * 0.4f && s.size() > 2) { s.pop_back(); lw = TextWidth(Font::Body, (s + "..").c_str()); if (lw <= k1.x - k0.x - fs * 0.4f) { s += ".."; break; } }
        Text(dl, Font::Body, ImVec2((k0.x + k1.x - lw) * 0.5f, (k0.y + k1.y - fs) * 0.5f), Alpha(sel ? col::SelText : col::Ice, a), s.c_str());
    };
    if (!g_sugg.empty()) {
        y += keyH * 0.3f;   // air under the note line (Lead 12-23: it touched the row)
        Text(dl, Font::Small, ImVec2(ix, y + (keyH - sm) * 0.5f), Alpha(col::IceDim, a), "SUGGESTED");
        float lx = ix + TextWidth(Font::Small, "SUGGESTED") + sm, cw = (ix + iw - lx - gap * (g_sugg.size() - 1)) / g_sugg.size();
        for (int c = 0; c < (int)g_sugg.size(); c++) key(0, c, ImVec2(lx + c * (cw + gap), y), ImVec2(lx + c * (cw + gap) + cw, y + keyH), g_sugg[c].c_str());
        y += keyH * 1.25f + gap * 3.f;
    }
    bool upper = g_shift ^ AutoCap();
    for (int r = 1; r <= 4; r++) {
        float kw = (iw - gap * 9.f) / 10.f;
        for (int c = 0; c < 10; c++) {
            char lab[2] = {kRows[r - 1][c], 0};
            if (!upper && lab[0] >= 'A' && lab[0] <= 'Z') lab[0] = (char)tolower(lab[0]);
            key(r, c, ImVec2(ix + c * (kw + gap), y), ImVec2(ix + c * (kw + gap) + kw, y + keyH), lab);
        }
        y += keyH + gap;
    }
    {
        float kw = (iw - gap * 4.f) / 5.f;
        for (int c = 0; c < 5; c++) {
            key(kWideRow, c, ImVec2(ix + c * (kw + gap), y), ImVec2(ix + c * (kw + gap) + kw, y + keyH), kWide[c]);
            if (c == 0 && g_shift) dl->AddRectFilled(ImVec2(ix + kw * 0.3f, y + keyH - H * 0.006f), ImVec2(ix + kw * 0.7f, y + keyH - H * 0.003f), Alpha(col::Orange, a));
        }
        y += keyH + gap;
    }
    if (hovR >= 0 && in.mouseMoved) { g_row = hovR; g_col = hovC; }
    if (hovR >= 0 && in.click) {
        g_row = hovR; g_col = hovC;
        if (hovR == kWideRow && hovC == 4) done = true; else Press(hovR, hovC);
    }
    const char* hint = in.pad ? "A  press key     LB  delete     RB  space     B  cancel     DONE  save the name"
                              : "Type the name     ENTER  done     ESC  cancel     or click the keys";
    Text(dl, Font::Small, ImVec2(ix, y + sm * 0.5f), Alpha(col::IceDim, a), hint);
    if (in.showCursor) {
        float s = H * 0.022f, mx = in.mouseX, my = in.mouseY;
        ImVec2 p[3] = {ImVec2(mx, my), ImVec2(mx, my + s), ImVec2(mx + s * 0.68f, my + s * 0.68f)};
        dl->AddTriangleFilled(p[0], p[1], p[2], col::Ice);
    }
    if (done) Finish(1);
    return 0;
}

}  // namespace ui
