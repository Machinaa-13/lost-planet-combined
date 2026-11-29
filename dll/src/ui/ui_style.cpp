// Style: colours (ui_internal.h), fonts, panels, text helpers, easing.
// Font: Bahnschrift (a DIN-style face that ships with Windows 10/11), loaded from the Windows fonts folder at run
// time, so nothing is copied into our files; Segoe UI, then ImGui's built-in font, are the fallbacks.
#include "ui_internal.h"
#include <cmath>

namespace ui {

static ImFont* g_fonts[4];
static float g_sizes[4];

ImU32 Alpha(ImU32 c, float a) {
    if (a >= 1.f) return c;
    if (a < 0.f) a = 0.f;
    ImU32 al = (ImU32)(((c >> IM_COL32_A_SHIFT) & 0xFF) * a);
    return (c & ~IM_COL32_A_MASK) | (al << IM_COL32_A_SHIFT);
}

ImFont* GetFont(Font f) { return g_fonts[(int)f] ? g_fonts[(int)f] : ImGui::GetFont(); }
float FontSize(Font f) { return g_sizes[(int)f] > 0.f ? g_sizes[(int)f] : ImGui::GetFontSize(); }

float TextWidth(Font f, const char* s, float tracking) {
    ImFont* font = GetFont(f);
    float size = FontSize(f);
    if (tracking == 0.f) return font->CalcTextSizeA(size, FLT_MAX, 0.f, s).x;
    float w = 0.f;
    for (const char* p = s; *p; p++) w += font->CalcTextSizeA(size, FLT_MAX, 0.f, p, p + 1).x + tracking;
    return w > 0.f ? w - tracking : 0.f;
}

float Text(ImDrawList* dl, Font f, ImVec2 pos, ImU32 c, const char* s, float tracking) {
    ImFont* font = GetFont(f);
    float size = FontSize(f);
    pos.x = floorf(pos.x);
    pos.y = floorf(pos.y);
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

void Panel(ImDrawList* dl, ImVec2 a, ImVec2 b, float alpha) {
    dl->AddRectFilled(a, b, Alpha(col::Steel, alpha));
    dl->AddRect(a, b, Alpha(col::SteelEdge, alpha));
    // a thin orange tick on the top-left corner: the "floating panel" mark
    float t = FontSize(Font::Small) * 0.12f;
    dl->AddRectFilled(a, ImVec2(a.x + FontSize(Font::Small) * 2.2f, a.y + t), Alpha(col::Orange, alpha));
}

void AccentLine(ImDrawList* dl, ImVec2 a, float w, float alpha) {
    float t = FontSize(Font::Small) * 0.16f;
    dl->AddRectFilled(a, ImVec2(a.x + w, a.y + t), Alpha(col::Orange, alpha * 0.92f));
}

// Menus 2026-11-28: the value box of a "< value >" row. Editing: lit (orange fill, orange frame) and bright arrows;
// selected but not editing: no box, the arrows dimmer (they still step once on a click).
ImU32 ValueBox(ImDrawList* dl, ImVec2 a, ImVec2 b, float alpha, bool editing, float H) {
    if (!editing) return Alpha(col::Orange, alpha * 0.55f);
    float r = H * 0.003f;
    dl->AddRectFilled(a, b, Alpha(IM_COL32(255, 122, 26, 70), alpha), r);
    dl->AddRect(a, b, Alpha(col::Orange, alpha), r, 0, fmaxf(1.f, H * 0.0014f));
    return Alpha(IM_COL32(255, 214, 170, 255), alpha);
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
    const float rel[4] = {0.040f, 0.031f, 0.0215f, 0.0175f};  // of the screen height (mockup proportions)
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
    Log("ui: fonts %s at %.0f / %.0f / %.0f / %.0f px", face.empty() ? "(built-in)" : face.c_str(), g_sizes[0],
        g_sizes[1], g_sizes[2], g_sizes[3]);
}
