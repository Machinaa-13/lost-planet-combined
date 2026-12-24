// Active reload bar (Snap, 2026-11-02). Gears-style: press reload again during the reload; the marker runs over the
// reload motion; the bright orange sweet spot = perfect, the wider dim orange zone = fast, anywhere else = nothing
// (the marker dims and the normal reload finishes). The game side (timing, speed, damage bonus) is
// feel\reloadcancel.cpp; it fills feel::g_set.ar* every frame and this file only draws them.
// Drawn under the screen centre (the locked reticle), with or without [UI] NewHud. Rule: [Rules] ActiveReload=1.
#include "ui_internal.h"
#include "../feel/feel.h"
#include <cmath>
#include <cstdio>

namespace ui {
bool Lp1HudWanted();   // ui_hud.cpp

bool ReloadBarWanted() { return feel::g_set.activeReload && feel::g_set.arShow; }

void ReloadBarFrame(ImDrawList* dl, float W, float H, float dt) {
    static float alpha;
    const feel::Settings& s = feel::g_set;
    bool show = s.activeReload && s.arShow;
    alpha = Approach(alpha, show ? 1.f : 0.f, show ? 18.f : 8.f, dt);
    if (alpha < 0.01f) return;
    float u = H / 1080.f * HudGroupScale(HgReticle);   // HudScale2 2026-12-24: with the reticle's size
    TextScaleScope textScale(HudGroupScale(HgReticle));
    float w = floorf(150.f * u), h = floorf(7.f * u);
    if (h < 4.f) h = 4.f;
    float x0 = floorf(W * 0.5f - w * 0.5f), y0 = floorf(H * 0.5f + (Lp1HudWanted() ? 100.f : 58.f) * u);   // HudArt 2026-12-24: LP1's round counter is at 58
    auto X = [&](float t) { return floorf(x0 + w * (t < 0.f ? 0.f : t > 1.f ? 1.f : t)); };
    int res = s.arResult;
    float flash = res ? s.arFlash : 0.f;
    float pulse = res && flash < 0.35f ? 1.f - flash / 0.35f : 0.f;  // 0.35 s flash after the press
    // track: dark steel with a thin edge
    dl->AddRectFilled(ImVec2(x0 - 2.f, y0 - 2.f), ImVec2(x0 + w + 2.f, y0 + h + 2.f), Alpha(colHud::Steel, alpha * 0.9f));
    dl->AddRect(ImVec2(x0 - 2.f, y0 - 2.f), ImVec2(x0 + w + 2.f, y0 + h + 2.f), Alpha(colHud::SteelEdge, alpha));
    // zones: fast (dim orange), perfect (bright orange)
    dl->AddRectFilled(ImVec2(X(s.arGoodA), y0), ImVec2(X(s.arGoodB), y0 + h), Alpha(colHud::Orange, alpha * 0.35f));
    dl->AddRectFilled(ImVec2(X(s.arPerfA), y0), ImVec2(X(s.arPerfB), y0 + h), Alpha(colHud::Orange, alpha * 0.95f));
    // result flash over the whole bar: perfect = orange glow, fast = ice-white, miss = none
    if (pulse > 0.f && (res == 1 || res == 2)) {
        ImU32 c = res == 1 ? colHud::Orange : colHud::Ice;
        float g = (res == 1 ? 6.f : 3.f) * u * pulse;
        dl->AddRect(ImVec2(x0 - 2.f - g, y0 - 2.f - g), ImVec2(x0 + w + 2.f + g, y0 + h + 2.f + g),
                    Alpha(c, alpha * pulse), 0.f, 0, 2.f * u);
    }
    // marker: ice-white tick, dimmed after a miss
    float mx = X(s.arPos);
    float ma = res == 3 ? 0.35f : 1.f;
    dl->AddRectFilled(ImVec2(mx - floorf(1.f * u) - 1.f, y0 - floorf(4.f * u)), ImVec2(mx + floorf(1.f * u) + 1.f, y0 + h + floorf(4.f * u)),
                      Alpha(colHud::Ice, alpha * ma));
    if (res == 1 && s.arEnergyGain > 0.f) {  // Chris 2026-11-02: the perfect reload's T-ENG, right of the bar
        char t[32];
        sprintf_s(t, "+%.0f T-ENG", s.arEnergyGain);
        float th = FontSize(Font::Small);
        Text(dl, Font::Small, ImVec2(x0 + w + floorf(10.f * u), floorf(y0 + h * 0.5f - th * 0.5f)),
             Alpha(colHud::Orange, alpha * (0.7f + 0.3f * pulse)), t, 1.f);
    }
    if (res == 1 || res == 2) {  // a short label under the bar
        const char* t = res == 1 ? "PERFECT" : "FAST";
        float tw = TextWidth(Font::Small, t, 1.f);
        Text(dl, Font::Small, ImVec2(floorf(W * 0.5f - tw * 0.5f), y0 + h + 6.f * u), Alpha(res == 1 ? colHud::Orange : colHud::Ice,
             alpha * (0.6f + 0.4f * pulse)), t, 1.f);
    }
}

}  // namespace ui
