// Style: colours (ui_internal.h), fonts, panels, text helpers, easing.
// Font: Bahnschrift (a DIN-style face that ships with Windows 10/11), loaded from the Windows fonts folder at run
// time, so nothing is copied into our files; Segoe UI, then ImGui's built-in font, are the fallbacks.
#include "ui_internal.h"
#include <cmath>

namespace ui {

static ImFont* g_fonts[4];
static float g_sizes[4];
// HudScale2 2026-12-24: extra Bahnschrift sizes for scaled HUD text (built with the others, at start) and the factor
static ImFont* g_big[3];
static float g_bigSize[3];
static ImFont* g_tiny[3];   // HudScale2: small sizes for the HUD preview and HUD sizes under 100 % (0.45 / 0.6 / 0.8 x the small font)
static float g_tinySize[3];
static float g_textScale = 1.f;
void SetTextScale(float k) { g_textScale = k > 0.f ? k : 1.f; }
float TextScale() { return g_textScale; }
// the built font for drawing f at the current text scale: the smallest one at least that size (drawn smaller: sharp),
// else the biggest; 1 = f's own font, untouched
static ImFont* Scaled(Font f, ImFont* own) {
    if (g_textScale == 1.f || !g_fonts[(int)f]) return own;
    float want = g_sizes[(int)f] * g_textScale - 0.5f;
    ImFont* best = nullptr; float bestSize = 0.f;
    ImFont* biggest = nullptr; float bigSize = 0.f;
    auto see = [&](ImFont* fo, float sz) {
        if (!fo) return;
        if (sz >= want && (!best || sz < bestSize)) best = fo, bestSize = sz;
        if (sz > bigSize) biggest = fo, bigSize = sz;
    };
    for (int i = 0; i < 4; i++) see(g_fonts[i], g_sizes[i]);
    for (int i = 0; i < 3; i++) see(g_big[i], g_bigSize[i]);
    for (int i = 0; i < 3; i++) see(g_tiny[i], g_tinySize[i]);
    return best ? best : biggest ? biggest : own;
}

ImU32 Alpha(ImU32 c, float a) {
    if (a >= 1.f) return c;
    if (a < 0.f) a = 0.f;
    ImU32 al = (ImU32)(((c >> IM_COL32_A_SHIFT) & 0xFF) * a);
    return (c & ~IM_COL32_A_MASK) | (al << IM_COL32_A_SHIFT);
}

ImFont* GetFont(Font f) { return Scaled(f, g_fonts[(int)f] ? g_fonts[(int)f] : ImGui::GetFont()); }
// MenuTheme2: Text / TextWidth draw titles and big items in the Lost Planet theme's display faces (menus only, never
// the HUD). Those glyphs live in their own texture: Text pushes it around the draw. Direct AddText users keep Bahnschrift.
static bool g_hudText;   // HudScale2: the HUD draws (also its preview inside a menu): never the menu display faces
void SetHudText(bool on) { g_hudText = on; }
static ImFont* DrawFont(Font f) {
    if (ThemeLp() && !g_hudText)
        if (ImFont* d = LpDisplayFont(f)) return d;
    return GetFont(f);
}
float FontSize(Font f) { return (g_sizes[(int)f] > 0.f ? g_sizes[(int)f] : ImGui::GetFontSize()) * g_textScale; }

float TextWidth(Font f, const char* s, float tracking) {
    ImFont* font = DrawFont(f);
    float size = FontSize(f);
    if (tracking == 0.f) return font->CalcTextSizeA(size, FLT_MAX, 0.f, s).x;
    float w = 0.f;
    for (const char* p = s; *p; p++) w += font->CalcTextSizeA(size, FLT_MAX, 0.f, p, p + 1).x + tracking;
    return w > 0.f ? w - tracking : 0.f;
}

float Text(ImDrawList* dl, Font f, ImVec2 pos, ImU32 c, const char* s, float tracking) {
    ImFont* font = DrawFont(f);
    float size = FontSize(f);
    pos.x = floorf(pos.x);
    pos.y = floorf(pos.y);
    struct OwnTex {  // the theme's own glyph texture around this text
        ImDrawList* dl; bool on;
        OwnTex(ImDrawList* d, ImFont* fo) : dl(d), on(fo->ContainerAtlas && fo->ContainerAtlas != ImGui::GetIO().Fonts) {
            if (on) dl->PushTextureID(fo->ContainerAtlas->TexID);
        }
        ~OwnTex() { if (on) dl->PopTextureID(); }
    } own(dl, font);
    if (tracking == 0.f) {
        dl->AddText(font, size, pos, c, s);
        return font->CalcTextSizeA(size, FLT_MAX, 0.f, s).x;
    }
    float x0 = pos.x;
    for (const char* p = s; *p; p++) {  // letter-spaced headings
        dl->AddText(font, size, ImVec2(floorf(pos.x), pos.y), c, p, p + 1);
        pos.x += font->CalcTextSizeA(size, FLT_MAX, 0.f, p, p + 1).x + tracking;
    }
    return pos.x - x0 - tracking;
}

void PanelFocus(ImDrawList* dl, ImVec2 a, ImVec2 b, float alpha, bool focus) {
    if (ThemeLp()) { LpPanel(dl, a, b, alpha, focus); return; }
    Panel(dl, a, b, alpha);
}

void Panel(ImDrawList* dl, ImVec2 a, ImVec2 b, float alpha) {
    if (ThemeLp()) { LpPanel(dl, a, b, alpha, false); return; }
    dl->AddRectFilled(a, b, Alpha(col::Steel, alpha));
    dl->AddRect(a, b, Alpha(col::SteelEdge, alpha));
    // a thin orange tick on the top-left corner: the "floating panel" mark
    float t = FontSize(Font::Small) * TN(NumPanelTickH);
    dl->AddRectFilled(a, ImVec2(a.x + FontSize(Font::Small) * TN(NumPanelTickW), a.y + t), Alpha(col::Orange, alpha));
}

void AccentLine(ImDrawList* dl, ImVec2 a, float w, float alpha) {
    float t = FontSize(Font::Small) * TN(NumAccentH);
    if (ThemeLp()) { LpAccentLine(dl, a, w, alpha, t); return; }
    dl->AddRectFilled(a, ImVec2(a.x + w, a.y + t), Alpha(col::Orange, alpha * 0.92f));
}

// Menus 2026-11-28: the value box of a "< value >" row. Editing: lit (orange fill, orange frame) and bright arrows;
// selected but not editing: no box, the arrows dimmer (they still step once on a click).
ImU32 ValueBox(ImDrawList* dl, ImVec2 a, ImVec2 b, float alpha, bool editing, float H) {
    if (ThemeLp()) return LpValueBox(dl, a, b, alpha, editing, H);
    if (!editing) return Alpha(col::Orange, alpha * 0.55f);
    float r = H * 0.003f;
    dl->AddRectFilled(a, b, Alpha(WithA(col::Orange, 70), alpha), r);
    dl->AddRect(a, b, Alpha(col::Orange, alpha), r, 0, fmaxf(1.f, H * 0.0014f));
    return Alpha(col::OrangeLit, alpha);
}

// ---------------------------------------------------------------- skin (MenuTheme2 2026-12-03)
// Halo: the code the screens had (moved, not changed). Lost Planet: ui_skin_lp.cpp (LpRowSel ...).
void SkinRowSel(ImDrawList* dl, ImVec2 p0, ImVec2 p1, float bx0, float bx1, ImU32 fill, float a, bool focus) {
    if (ThemeLp()) { LpRowSel(dl, p0, p1, bx0, bx1, a, focus); return; }
    dl->AddRectFilled(p0, p1, Alpha(fill, a));
    if (bx1 > bx0) dl->AddRectFilled(ImVec2(bx0, p0.y), ImVec2(bx1, p1.y), Alpha(col::Orange, a));
}

void SkinRowHover(ImDrawList* dl, ImVec2 p0, ImVec2 p1, float a) {
    if (ThemeLp()) { LpRowHover(dl, p0, p1, a); return; }
    dl->AddRectFilled(p0, p1, Alpha(WithA(col::Orange, 22), a));
}

void SkinListBar(ImDrawList* dl, float x, float y0, float w, float h, float H, float a) {
    if (ThemeLp()) { LpRowSel(dl, ImVec2(x - H * 0.014f, y0), ImVec2(x + w, y0 + h), x - H * 0.02f, x - H * 0.014f, a, true, true); return; }
    dl->AddRectFilled(ImVec2(x - H * 0.014f, y0), ImVec2(x + w, y0 + h), Alpha(WithA(col::Orange, 60), a));
    dl->AddRectFilledMultiColor(ImVec2(x + w * 0.55f, y0), ImVec2(x + w, y0 + h), Alpha(WithA(col::Orange, 0), a),
                                Alpha(WithA(col::Orange, 40), a), Alpha(WithA(col::Orange, 40), a),
                                Alpha(WithA(col::Orange, 0), a));
    dl->AddRectFilled(ImVec2(x - H * 0.02f, y0), ImVec2(x - H * 0.014f, y0 + h), Alpha(col::Orange, a));
}

void SkinButton(ImDrawList* dl, ImVec2 b0, ImVec2 b1, ImU32 fill, ImU32 edge, float a, bool sel, float barW) {
    if (ThemeLp()) { LpButton(dl, b0, b1, a, sel); return; }
    dl->AddRectFilled(b0, b1, Alpha(fill, a));
    dl->AddRect(b0, b1, Alpha(edge, a));
    if (sel && barW > 0.f) dl->AddRectFilled(ImVec2(b0.x - barW, b0.y), ImVec2(b0.x, b1.y), Alpha(col::Orange, a));
}

void SkinTableRow(ImDrawList* dl, ImVec2 p0, ImVec2 p1, ImU32 fill, float a, bool you, float barW) {
    if (ThemeLp()) { LpTableRow(dl, p0, p1, a, you); return; }
    dl->AddRectFilled(p0, p1, Alpha(fill, a));
    if (you) dl->AddRectFilled(ImVec2(p0.x - barW, p0.y), ImVec2(p0.x, p1.y), Alpha(col::Orange, a));
}

void SkinStrike(ImDrawList* dl, ImVec2 pos, float w, Font f, float a) {
    if (ThemeLp()) LpStrike(dl, pos, w, FontSize(f), a);
}

void SkinKeycap(ImDrawList* dl, ImVec2 k0, ImVec2 k1, bool hov, float a, float H) {
    if (ThemeLp()) { LpKeycap(dl, k0, k1, hov, a, H); return; }
    dl->AddRect(k0, k1, Alpha(hov ? col::Orange : col::IceDim, a * 0.8f), H * 0.003f);
}

float Approach(float cur, float target, float speed, float dt) {
    float k = 1.f - expf(-speed * dt);
    float v = cur + (target - cur) * k;
    return fabsf(v - target) < 0.0005f ? target : v;
}

}  // namespace ui

void UiAddFonts(float screenH) {
    using namespace ui;
    if (!g_enabled) return;
    ImGuiIO& io = ImGui::GetIO();
    wchar_t win[MAX_PATH];
    GetWindowsDirectoryW(win, MAX_PATH);
    char dir[MAX_PATH];
    WideCharToMultiByte(CP_UTF8, 0, win, -1, dir, MAX_PATH, nullptr, nullptr);
    std::string fonts = std::string(dir) + "\\Fonts\\";
    const char* faces[] = {"bahnschrift.ttf", "seguisb.ttf", "segoeui.ttf"};
    std::string face;
    for (const char* f : faces)
        if (GetFileAttributesA((fonts + f).c_str()) != INVALID_FILE_ATTRIBUTES) { face = fonts + f; break; }
    ThemeEnsureLoaded();  // MenuTheme2 2026-12-03: the sizes are theme numbers (fonts are built once, at start)
    const float rel[4] = {TN(NumFontTitle), TN(NumFontItem), TN(NumFontBody), TN(NumFontSmall)};  // of the screen height
    for (int i = 0; i < 4; i++) {
        g_sizes[i] = floorf(screenH * rel[i]);
        ImFontConfig fc;
        fc.OversampleH = 2;
        fc.PixelSnapH = true;
        if (!face.empty()) g_fonts[i] = io.Fonts->AddFontFromFileTTF(face.c_str(), g_sizes[i], &fc, io.Fonts->GetGlyphRangesDefault());
        if (!g_fonts[i]) {
            fc.SizePixels = g_sizes[i];
            g_fonts[i] = io.Fonts->AddFontDefault(&fc);
        }
    }
    // HudScale2 2026-12-24: three bigger sizes for scaled HUD text (HUD size up to 2.5 x 2 per group): 1.5 / 2.2 / 3.2 x
    // the title, at most 160 px, no oversampling (the atlas stays small)
    if (!face.empty()) {
        const float k[3] = {1.5f, 2.2f, 3.2f};
        for (int i = 0; i < 3; i++) {
            g_bigSize[i] = floorf(fminf(160.f, g_sizes[0] * k[i]));
            if (i && g_bigSize[i] <= g_bigSize[i - 1]) { g_bigSize[i] = 0.f; continue; }
            ImFontConfig fc;
            fc.OversampleH = 1;
            fc.PixelSnapH = true;
            g_big[i] = io.Fonts->AddFontFromFileTTF(face.c_str(), g_bigSize[i], &fc, io.Fonts->GetGlyphRangesDefault());
        }
        const float t[3] = {0.45f, 0.6f, 0.8f};
        for (int i = 0; i < 3; i++) {
            g_tinySize[i] = floorf(g_sizes[3] * t[i]);
            if (g_tinySize[i] < 6.f || (i && g_tinySize[i] <= g_tinySize[i - 1])) { g_tinySize[i] = 0.f; continue; }
            ImFontConfig fc;
            fc.OversampleH = 2;
            fc.PixelSnapH = true;
            g_tiny[i] = io.Fonts->AddFontFromFileTTF(face.c_str(), g_tinySize[i], &fc, io.Fonts->GetGlyphRangesDefault());
        }
    }
    Log("ui: fonts %s at %.0f / %.0f / %.0f / %.0f px (HUD sizes %.0f / %.0f / %.0f, small %.0f / %.0f / %.0f)", face.empty() ? "(built-in)" : face.c_str(),
        g_sizes[0], g_sizes[1], g_sizes[2], g_sizes[3], g_bigSize[0], g_bigSize[1], g_bigSize[2], g_tinySize[0], g_tinySize[1], g_tinySize[2]);
}
