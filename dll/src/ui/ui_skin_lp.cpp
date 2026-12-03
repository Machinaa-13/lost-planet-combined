// The "Lost Planet" menu skin (MenuTheme2 2026-12-03; design notes\menu-theme-lp.md section 4).
#include "ui_internal.h"
#include <cmath>

namespace ui {

void LpRowSel(ImDrawList* dl, ImVec2 p0, ImVec2 p1, float bx0, float bx1, float a, bool focus) {
    (void)bx0; (void)bx1;
    float k = focus ? 1.f : 0.5f;
    dl->AddRectFilled(p0, p1, Alpha(WithA(col::Orange, 50), a * k));
    float t = fmaxf(1.f, (p1.y - p0.y) * 0.04f);
    dl->AddRectFilled(p0, ImVec2(p1.x, p0.y + t), Alpha(col::Orange, a * k));
    dl->AddRectFilled(ImVec2(p0.x, p1.y - t), p1, Alpha(col::Orange, a * k));
}

void LpRowHover(ImDrawList* dl, ImVec2 p0, ImVec2 p1, float a) {
    dl->AddRectFilled(p0, p1, Alpha(WithA(col::Orange, 26), a));
}

void LpKeycap(ImDrawList* dl, ImVec2 k0, ImVec2 k1, bool hov, float a, float H) {
    dl->AddRect(k0, k1, Alpha(hov ? col::Orange : col::IceDim, a * 0.8f), H * 0.003f);
}

}  // namespace ui
