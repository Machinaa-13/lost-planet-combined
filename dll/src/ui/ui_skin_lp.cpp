// The "Lost Planet" menu skin (MenuTheme2 2026-12-03; design notes\menu-theme-lp.md section 4, mock
// ui-assets\theme-mock\mock.html): LP1's thermal hardware riding LP2's orbit. Our own drawing only, no Capcom art.
// Glow: a procedural 64x64 gaussian sprite made once at start (no file), drawn with additive blending through an ImGui
// draw callback; 9-sliced around rectangles and lines. Idle motion runs on the theme's shared clock (ThemeTime), so it
// is frame-rate independent; [UI] ReduceMotion holds every pulse at a steady 85 %.
#include "ui_internal.h"
#include "imgui_internal.h"  // ImDrawListSharedData (the white pixel for our own vertices)
#include <d3d11.h>
#include <cmath>
#include <cstdint>

namespace ui {

namespace {

const float kPi = 3.14159265f;
ID3D11Device* g_dev;
ID3D11DeviceContext* g_ctx;
ID3D11ShaderResourceView* g_gauss;   // white, alpha = gaussian (sigma = 0.22 of the size), 0 at the rim
ID3D11BlendState* g_add;             // src alpha, one (additive)
bool g_failed;

// per frame
bool g_arcNow, g_arcLast;            // a list rode the orbit arc (this / last frame): draw the arc under the next frame
int g_kindNow, g_kindLast;           // what kind of screen drew (SkinMark)
float g_pressAge = 99.f;             // seconds since the last accept / click in a menu
float g_moveAge = 99.f;
float g_H = 1080.f, g_W = 1920.f;
float g_mx = -1.f, g_my = -1.f;      // our cursor (InputBegin), for the sounds' 'click on a row'
void NoteMouse(ImVec2 p0, ImVec2 p1) { if (g_mx >= p0.x && g_mx < p1.x && g_my >= p0.y && g_my < p1.y) SkinSoundMouseOnRow(); }

void CbAdd(const ImDrawList*, const ImDrawCmd*) {
    if (g_ctx && g_add) {
        float f[4] = {0, 0, 0, 0};
        g_ctx->OMSetBlendState(g_add, f, 0xFFFFFFFF);
    }
}

bool Ready() { return g_gauss && g_add; }

struct Additive {  // a scope of additive drawing
    ImDrawList* dl;
    bool on;
    explicit Additive(ImDrawList* d) : dl(d), on(Ready()) { if (on) dl->AddCallback(CbAdd, nullptr); }
    ~Additive() { if (on) dl->AddCallback(ImDrawCallback_ResetRenderState, nullptr); }
};

ImTextureID Tex() { return (ImTextureID)(uintptr_t)g_gauss; }

float Clamp01(float v) { return v < 0.f ? 0.f : v > 1.f ? 1.f : v; }
float Mix(float a, float b, float t) { return a + (b - a) * t; }

// idle pulses: sine 0..1 / LP1's triangle wave; reduce motion = steady
float Sine(float period) {
    if (ReduceMotion() || period <= 0.f) return 0.85f;
    return 0.5f + 0.5f * sinf(ThemeTime() * 2.f * kPi / period);
}
float Triangle(float period, float lo, float hi) {
    if (ReduceMotion() || period <= 0.f) return 0.85f;
    float p = fmodf(ThemeTime(), period) / period;  // 0..1
    float v = p < 0.5f ? 1.f - p * 2.f : (p - 0.5f) * 2.f;  // 1 -> 0 -> 1
    return lo + (hi - lo) * v;
}
float PressK() {
    float d = TN(NumPress);
    return g_pressAge < d ? 1.f - g_pressAge / d : 0.f;
}

// soft blob centred on c (radii rx, ry)
void Blob(ImDrawList* dl, ImVec2 c, float rx, float ry, ImU32 col) {
    if (!Ready()) return;
    dl->AddImage(Tex(), ImVec2(c.x - rx, c.y - ry), ImVec2(c.x + rx, c.y + ry), ImVec2(0, 0), ImVec2(1, 1), col);
}
// soft glow around the rectangle a..b, reaching r outside it (9-slice of the sprite; the inside is at full strength)
void GlowRect(ImDrawList* dl, ImVec2 a, ImVec2 b, float r, ImU32 col) {
    if (!Ready() || r <= 0.f) return;
    ImTextureID t = Tex();
    float xs[4] = {a.x - r, a.x, b.x, b.x + r}, ys[4] = {a.y - r, a.y, b.y, b.y + r};
    float us[4] = {0.f, 0.5f, 0.5f, 1.f};
    for (int j = 0; j < 3; j++)
        for (int i = 0; i < 3; i++) {
            if (xs[i + 1] - xs[i] <= 0.f || ys[j + 1] - ys[j] <= 0.f) continue;
            dl->AddImage(t, ImVec2(xs[i], ys[j]), ImVec2(xs[i + 1], ys[j + 1]), ImVec2(us[i], us[j]), ImVec2(us[i + 1], us[j + 1]), col);
        }
}
void GlowLine(ImDrawList* dl, float x0, float x1, float y, float r, ImU32 col) {
    GlowRect(dl, ImVec2(x0, y), ImVec2(x1, y), r, col);
}

// a horizontal band x0..x1, y0..y1 whose alpha follows stops along x (a[i] at x[i], 0..1 of the width)
void HBand(ImDrawList* dl, float x0, float x1, float y0, float y1, ImU32 c, const float* xs, const float* as, int n,
           float k) {
    for (int i = 0; i + 1 < n; i++) {
        float xa = Mix(x0, x1, xs[i]), xb = Mix(x0, x1, xs[i + 1]);
        if (xb <= xa) continue;
        ImU32 ca = Alpha(c, as[i] * k), cb = Alpha(c, as[i + 1] * k);
        dl->AddRectFilledMultiColor(ImVec2(xa, y0), ImVec2(xb, y1), ca, cb, cb, ca);
    }
}
// a vertical band: alpha stops along y
void VBand(ImDrawList* dl, float x0, float x1, float y0, float y1, ImU32 c, const float* ys, const float* as, int n,
           float k) {
    for (int i = 0; i + 1 < n; i++) {
        float ya = Mix(y0, y1, ys[i]), yb = Mix(y0, y1, ys[i + 1]);
        if (yb <= ya) continue;
        ImU32 ca = Alpha(c, as[i] * k), cb = Alpha(c, as[i + 1] * k);
        dl->AddRectFilledMultiColor(ImVec2(x0, ya), ImVec2(x1, yb), ca, ca, cb, cb);
    }
}

// a convex polygon with a vertical gradient (top colour at y0, bottom at y1)
void PolyGrad(ImDrawList* dl, const ImVec2* p, int n, ImU32 top, ImU32 bot, float y0, float y1) {
    if (n < 3) return;
    ImVec2 uv = dl->_Data->TexUvWhitePixel;
    dl->PrimReserve((n - 2) * 3, n);
    unsigned base = dl->_VtxCurrentIdx;
    ImVec4 a = ImGui::ColorConvertU32ToFloat4(top), b = ImGui::ColorConvertU32ToFloat4(bot);
    for (int i = 0; i < n; i++) {
        float t = y1 > y0 ? Clamp01((p[i].y - y0) / (y1 - y0)) : 0.f;
        ImVec4 c(Mix(a.x, b.x, t), Mix(a.y, b.y, t), Mix(a.z, b.z, t), Mix(a.w, b.w, t));
        dl->PrimWriteVtx(p[i], uv, ImGui::ColorConvertFloat4ToU32(c));
    }
    for (int i = 1; i + 1 < n; i++) {
        dl->PrimWriteIdx((ImDrawIdx)base);
        dl->PrimWriteIdx((ImDrawIdx)(base + i));
        dl->PrimWriteIdx((ImDrawIdx)(base + i + 1));
    }
}

// the chamfered outline: 45 degree cuts top-right and bottom-left
int Chamfer(ImVec2 a, ImVec2 b, float c, ImVec2* p) {
    c = fminf(c, fminf(b.x - a.x, b.y - a.y) * 0.45f);
    p[0] = a; p[1] = ImVec2(b.x - c, a.y); p[2] = ImVec2(b.x, a.y + c); p[3] = b;
    p[4] = ImVec2(a.x + c, b.y); p[5] = ImVec2(a.x, b.y - c);
    return 6;
}

// the orbit arc: centre and radius in pixels (x from the screen's left edge)
float ArcCx() { return TN(NumOrbitX) * g_H; }
float ArcCy() { return TN(NumOrbitY) * g_H; }
float ArcR() { return TN(NumOrbitR) * g_H; }
float ArcX(float y) {
    float dy = y - ArcCy(), r = ArcR();
    return ArcCx() + sqrtf(fmaxf(0.f, r * r - dy * dy));
}

// the thermal ring cursor (ours: outer ring with 6 ticks, 3 inner arcs, core dot)
void Ring(ImDrawList* dl, ImVec2 c, float R, float a, bool focus) {
    float pk = PressK();
    R *= 1.f + 0.28f * pk * pk;
    float k = focus ? 1.f : 0.45f;
    float th = fmaxf(1.f, R * 0.08f);
    {
        Additive add(dl);
        Blob(dl, c, R * 2.1f, R * 2.1f, Alpha(WithA(col::Orange, 150), a * k * (0.6f + 0.4f * Sine(TN(NumBreathe)))));
        if (!ReduceMotion() && TN(NumRipple) > 0.f) {  // a ripple ring expanding every 1.6 s
            float p = fmodf(ThemeTime(), TN(NumRipple)) / TN(NumRipple);
            dl->AddCircle(c, R * (1.f + 0.7f * p), Alpha(col::Orange, a * k * (1.f - p) * 0.7f), 48, th * 0.6f);
        }
    }
    dl->AddCircle(c, R, Alpha(col::Orange, a * k), 48, th);
    for (int i = 0; i < 6; i++) {  // ticks
        float ang = i * kPi / 3.f + kPi / 6.f;
        ImVec2 d(cosf(ang), sinf(ang));
        dl->AddLine(ImVec2(c.x + d.x * R * 1.1f, c.y + d.y * R * 1.1f), ImVec2(c.x + d.x * R * 1.3f, c.y + d.y * R * 1.3f),
                    Alpha(col::OrangeText, a * k), th * 0.8f);
    }
    float spin = ReduceMotion() || TN(NumRingSpin) <= 0.f ? 0.f : ThemeTime() * 2.f * kPi / TN(NumRingSpin);
    for (int i = 0; i < 3; i++) {  // inner arcs
        float a0 = spin + i * 2.f * kPi / 3.f;
        dl->PathArcTo(c, R * 0.62f, a0, a0 + kPi * 0.42f, 12);
        dl->PathStroke(Alpha(col::ThermalCore, a * k), 0, th * 1.4f);
    }
    float core = 0.7f + 0.3f * Sine(TN(NumBreathe));
    dl->AddCircleFilled(c, R * 0.2f, Alpha(col::ThermalCore, a * k * core), 20);
}

// the selection layers of a row (p0..p1): edge lines + glow bleeding inward, the streak fading at both ends, the
// spill behind the label, the shimmer, the press flash
void RowLayers(ImDrawList* dl, ImVec2 p0, ImVec2 p1, float a, float k, bool selected) {
    float w = p1.x - p0.x, h = p1.y - p0.y, H = g_H;
    if (w <= 0.f || h <= 0.f) return;
    ImU32 o = col::Orange;
    float pk = selected ? PressK() : 0.f;
    // the ends fade (the mock's mask: 0 .. 7 % .. 86 % .. 100 %)
    static const float mx[] = {0.f, 0.07f, 0.86f, 1.f};
    static const float ma[] = {0.f, 1.f, 1.f, 0.f};
    Additive add(dl);
    if (selected) GlowRect(dl, ImVec2(p0.x + w * 0.05f, p0.y), ImVec2(p1.x - w * 0.1f, p1.y), H * 0.022f, Alpha(WithA(o, 40), a * k));
    // glow bleeding inward from the edges (top and bottom), masked at the ends
    {
        static const float ys[] = {0.f, 0.26f, 0.46f, 0.54f, 0.74f, 1.f};
        static const float as[] = {0.55f, 0.18f, 0.f, 0.f, 0.18f, 0.55f};
        for (int j = 0; j < 5; j++) {
            float ya = Mix(p0.y, p1.y, ys[j]), yb = Mix(p0.y, p1.y, ys[j + 1]);
            if (as[j] == 0.f && as[j + 1] == 0.f) continue;
            for (int i = 0; i < 3; i++) {
                float xa = Mix(p0.x, p1.x, mx[i]), xb = Mix(p0.x, p1.x, mx[i + 1]);
                ImU32 c00 = Alpha(o, a * k * as[j] * ma[i]), c10 = Alpha(o, a * k * as[j] * ma[i + 1]);
                ImU32 c01 = Alpha(o, a * k * as[j + 1] * ma[i]), c11 = Alpha(o, a * k * as[j + 1] * ma[i + 1]);
                dl->AddRectFilledMultiColor(ImVec2(xa, ya), ImVec2(xb, yb), c00, c10, c11, c01);
            }
        }
    }
    // the horizontal streak
    {
        static const float xs[] = {0.f, 0.07f, 0.18f, 0.5f, 0.82f, 0.86f, 1.f};
        static const float as[] = {0.f, 0.12f, 0.20f, 0.24f, 0.12f, 0.10f, 0.f};
        HBand(dl, p0.x, p1.x, p0.y, p1.y, o, xs, as, 7, a * k * (selected ? 1.f : 0.8f));
    }
    if (selected) {
        // thermal edge lines (0.16 % H), with their own thin glow
        float t = fmaxf(1.f, H * 0.0016f);
        HBand(dl, p0.x, p1.x, p0.y, p0.y + t, o, mx, ma, 4, a * k);
        HBand(dl, p0.x, p1.x, p1.y - t, p1.y, o, mx, ma, 4, a * k);
        // the spill behind the label, breathing
        float br = 0.55f + 0.45f * Sine(TN(NumBreathe));
        Blob(dl, ImVec2(p0.x + w * 0.22f, (p0.y + p1.y) * 0.5f), fminf(w * 0.32f, H * 0.2f), h * 0.95f,
             Alpha(WithA(o, 90), a * k * br));
        // the shimmer: a light band sweeping right to left every Shimmer s (1.3 s travel)
        float per = TN(NumShimmer);
        if (!ReduceMotion() && per > 0.f && k > 0.9f) {
            float ph = fmodf(ThemeTime(), per) / fminf(1.3f, per);
            if (ph < 1.f) {
                float cx = Mix(p1.x + w * 0.1f, p0.x - w * 0.1f, ph), bw = w * 0.09f;
                float m = Clamp01((cx - p0.x) / (w * 0.07f)) * Clamp01((p1.x - cx) / (w * 0.14f));
                ImU32 s = Alpha(col::ThermalCore, a * 0.30f * m), z = Alpha(col::ThermalCore, 0.f);
                dl->AddRectFilledMultiColor(ImVec2(cx - bw, p0.y), ImVec2(cx, p1.y), z, s, s, z);
                dl->AddRectFilledMultiColor(ImVec2(cx, p0.y), ImVec2(cx + bw, p1.y), s, z, z, s);
            }
        }
        // the press flash
        if (pk > 0.f) {
            static const float as2[] = {0.f, 1.f, 1.f, 0.f};
            HBand(dl, p0.x, p1.x, p0.y, p1.y, col::ThermalCore, mx, as2, 4, a * 0.75f * pk);
        }
    }
}

}  // namespace

// ---------------------------------------------------------------- device, frame
void SkinSetDevice(ID3D11Device* dev) {
    if (g_dev || g_failed || !dev) return;
    g_dev = dev;
    ThemeFontsSetDevice(dev);
    g_dev->GetImmediateContext(&g_ctx);
    const int N = 64;
    static uint32_t px[N * N];
    for (int y = 0; y < N; y++)
        for (int x = 0; x < N; x++) {
            float dx = (x + 0.5f) / N - 0.5f, dy = (y + 0.5f) / N - 0.5f;
            float r2 = (dx * dx + dy * dy) / (0.22f * 0.22f);
            float v = expf(-0.5f * r2 * 2.f);
            float edge = Clamp01((0.5f - sqrtf(dx * dx + dy * dy)) / 0.06f);  // exactly 0 at the rim
            uint32_t al = (uint32_t)(v * edge * 255.f + 0.5f);
            px[y * N + x] = (al << 24) | 0x00FFFFFF;
        }
    D3D11_TEXTURE2D_DESC d{};
    d.Width = d.Height = N; d.MipLevels = 1; d.ArraySize = 1; d.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    d.SampleDesc.Count = 1; d.Usage = D3D11_USAGE_IMMUTABLE; d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA s{px, N * 4, 0};
    ID3D11Texture2D* t = nullptr;
    if (SUCCEEDED(g_dev->CreateTexture2D(&d, &s, &t)) && t) {
        g_dev->CreateShaderResourceView(t, nullptr, &g_gauss);
        t->Release();
    }
    D3D11_BLEND_DESC b{};
    auto& rt = b.RenderTarget[0];
    rt.BlendEnable = TRUE;
    rt.SrcBlend = D3D11_BLEND_SRC_ALPHA; rt.DestBlend = D3D11_BLEND_ONE; rt.BlendOp = D3D11_BLEND_OP_ADD;
    rt.SrcBlendAlpha = D3D11_BLEND_ZERO; rt.DestBlendAlpha = D3D11_BLEND_ONE; rt.BlendOpAlpha = D3D11_BLEND_OP_ADD;
    rt.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    g_dev->CreateBlendState(&b, &g_add);
    if (!Ready()) { g_failed = true; Log("ui: theme glow sprite not made (glow off)"); }
    else Log("ui: theme glow sprite %dx%d, additive blend", N, N);
}

void SkinNoteInput(const InputFrame& in) {
    if (in.nav & NavAccept || in.click) g_pressAge = 0.f;
    if (in.nav & (NavUp | NavDown | NavLeft | NavRight)) g_moveAge = 0.f;
    g_mx = in.showCursor ? in.mouseX : -1.f;
    g_my = in.mouseY;
    SkinSoundInput(in);
}

void SkinMark(int kind) { g_kindNow |= kind; }
void SkinUnmark() { g_kindNow = 0; }   // HudScale2: the full-screen HUD preview (no menu look over the HUD)
bool SkinMenuFrame() { return g_kindNow != 0; }

void SkinFrameBegin(ImDrawList* dl, float W, float H, float dt) {
    g_W = W; g_H = H;
    g_pressAge += dt;
    g_moveAge += dt;
    g_arcLast = g_arcNow; g_arcNow = false;
    g_kindLast = g_kindNow; g_kindNow = 0;
    (void)dl;
}

void SkinUnderlay(ImDrawList* dl) {
    if (!ThemeLp()) return;
    float W = g_W, H = g_H;
    // under everything: the blueprint grid (pause, dialogs, loadout, report)
    if ((g_kindNow | g_kindLast) & SkinGrid) {
        float cell = TN(NumGridCell) * H, ga = TN(NumGridAlpha);
        if (cell > 2.f && ga > 0.f) {
            ImU32 g = Alpha(col::Acc2, ga);
            for (float x = fmodf(W * 0.5f, cell); x < W; x += cell) dl->AddLine(ImVec2(x, 0), ImVec2(x, H), g);
            for (float y = fmodf(H * 0.5f, cell); y < H; y += cell) dl->AddLine(ImVec2(0, y), ImVec2(W, y), g);
        }
    }
    // the orbit arc, under a list that rode it last frame
    if (g_arcLast && TN(NumOrbitR) > 0.f) {
        float cx = ArcCx(), cy = ArcCy(), r = ArcR();
        float y0 = H * 0.04f, y1 = H * 0.96f;
        float a0 = asinf(Clamp01((cy - y0) / r)), a1 = asinf(Clamp01((y1 - cy) / r));
        dl->PathArcTo(ImVec2(cx, cy), r, -a0, a1, 96);
        dl->PathStroke(IM_COL32(214, 224, 232, 72), 0, fmaxf(1.f, H * 0.0016f));
        float r2 = r + H * 0.032f;  // the dashed outer orbit in the second accent
        float b0 = asinf(Clamp01((cy - H * 0.10f) / r2)), b1 = asinf(Clamp01((H * 0.92f - cy) / r2));
        int dashes = 60;
        for (int i = 0; i < dashes; i++) {
            float u0 = Mix(-b0, b1, (float)i / dashes), u1 = Mix(-b0, b1, (i + 0.3f) / dashes);
            dl->PathArcTo(ImVec2(cx, cy), r2, u0, u1, 3);
            dl->PathStroke(Alpha(col::Acc2, 0.55f), 0, fmaxf(1.f, H * 0.0009f));
        }
        const char* lab[3] = {"T-ENG 1000", MenuGameNow() == 1 ? "NEVEC 1.0" : "E.D.N. III", "SEC 4417"};
        const float ly[3] = {0.26f, 0.70f, 0.80f};
        for (int i = 0; i < 3; i++) {
            float y = H * ly[i], x = ArcX(y);
            dl->AddCircleFilled(ImVec2(x, y), H * 0.0035f, IM_COL32(214, 224, 232, 140), 10);
            ImFont* lf = LpLabelFont();  // LP2's own cipher face for these labels when the player has it
            if (!lf) lf = GetFont(Font::Small);
            float fs = lf == GetFont(Font::Small) ? FontSize(Font::Small) * 0.62f : lf->FontSize, tx = x + H * 0.008f;
            float tw = lf->CalcTextSizeA(fs, FLT_MAX, 0.f, lab[i]).x;
            if (tx + tw < H * 0.088f)
            {
                bool own = lf->ContainerAtlas != ImGui::GetIO().Fonts;  // our own glyph texture
                if (own) dl->PushTextureID(lf->ContainerAtlas->TexID);
                dl->AddText(lf, fs, ImVec2(floorf(tx), floorf(y - fs * 0.5f)), IM_COL32(200, 215, 225, 110), lab[i]);
                if (own) dl->PopTextureID();
            }
        }
    }
}

void SkinFrameEnd(ImDrawList* dl, float W, float H) {
    if (!ThemeLp() || !(g_kindNow & SkinFull)) return;
    // vignette
    float v = TN(NumVignette);
    if (v > 0.f) {
        ImU32 d = IM_COL32(0, 0, 0, (int)(255 * v)), z = IM_COL32(0, 0, 0, 0);
        float e = H * 0.22f;
        dl->AddRectFilledMultiColor(ImVec2(0, 0), ImVec2(e, H), d, z, z, d);
        dl->AddRectFilledMultiColor(ImVec2(W - e, 0), ImVec2(W, H), z, d, d, z);
        dl->AddRectFilledMultiColor(ImVec2(0, 0), ImVec2(W, e * 0.7f), Alpha(d, 0.6f), Alpha(d, 0.6f), z, z);
        dl->AddRectFilledMultiColor(ImVec2(0, H - e * 0.7f), ImVec2(W, H), z, z, Alpha(d, 0.6f), Alpha(d, 0.6f));
    }
    // scanlines: one 1 px line every ScanGap px
    float gap = TN(NumScanGap), sa = TN(NumScanAlpha);
    if (gap >= 2.f && sa > 0.f) {
        ImU32 s = IM_COL32(255, 255, 255, (int)(255 * sa + 0.5f));
        for (float y = 0.f; y < H; y += gap) dl->AddRectFilled(ImVec2(0, y), ImVec2(W, y + 1.f), s);
    }
    // thermal letterbox bands, top and bottom, the full width (also at 32:9)
    float bh = TN(NumBands) * H;
    if (bh > 1.f) {
        static const float ys[] = {0.f, 0.45f, 1.f};
        float as[] = {1.f, 1.f, 0.f};
        ImU32 deep = col::ThermalDeep, emb = col::Ember;
        dl->AddRectFilledMultiColor(ImVec2(0, 0), ImVec2(W, bh * 0.45f), deep, deep, emb, emb);
        dl->AddRectFilledMultiColor(ImVec2(0, bh * 0.45f), ImVec2(W, bh), emb, emb, WithA(emb, 0), WithA(emb, 0));
        dl->AddRectFilled(ImVec2(0, 0), ImVec2(W, fmaxf(1.f, H * 0.0025f)), IM_COL32(255, 179, 71, 90));
        dl->AddRectFilledMultiColor(ImVec2(0, H - bh * 0.45f), ImVec2(W, H), emb, emb, deep, deep);
        dl->AddRectFilledMultiColor(ImVec2(0, H - bh), ImVec2(W, H - bh * 0.45f), WithA(emb, 0), WithA(emb, 0), emb, emb);
        (void)ys; (void)as;
    }
}

// ---------------------------------------------------------------- widgets
void LpRowSel(ImDrawList* dl, ImVec2 p0, ImVec2 p1, float bx0, float bx1, float a, bool focus, bool big) {
    (void)bx0;
    float k = focus ? 1.f : 0.45f;
    NoteMouse(p0, p1);
    RowLayers(dl, p0, p1, a, k, true);
    // the thermal ring: on the orbit arc when the list sits near it, else just left of the row
    float yc = (p0.y + p1.y) * 0.5f, h = p1.y - p0.y, H = g_H;
    float R = (big ? TN(NumRingBig) : TN(NumRingSmall)) * H * 0.5f;
    (void)h;
    float ax = ArcX(yc);
    bool onArc = TN(NumOrbitR) > 0.f && p0.x < ax + H * 0.12f && p0.x > ax - H * 0.05f;
    if (onArc) g_arcNow = true;
    float rx = onArc ? ax : fminf(bx1 > bx0 ? bx0 : p0.x, p0.x) - R * 1.45f;
    rx = fmaxf(rx, R * 1.35f);  // near the screen's edge the ring stays whole
    if (R > 0.f) Ring(dl, ImVec2(rx, yc), R, a, focus);
}

// scoreboard rows: a faint steel row with a hairline under it; your row gets the selection layers (no ring)
void LpTableRow(ImDrawList* dl, ImVec2 p0, ImVec2 p1, float a, bool you) {
    if (you) { RowLayers(dl, p0, p1, a, 0.8f, true); return; }
    dl->AddRectFilled(p0, p1, Alpha(WithA(col::RowFill, 110), a));
    static const float xs[] = {0.f, 0.7f, 0.712f, 1.f};
    static const float as[] = {0.32f, 0.32f, 0.14f, 0.14f};
    HBand(dl, p0.x, p1.x, p1.y - 1.f, p1.y, IM_COL32(214, 224, 232, 255), xs, as, 4, a);
}

void LpRowHover(ImDrawList* dl, ImVec2 p0, ImVec2 p1, float a) {
    NoteMouse(p0, p1);
    RowLayers(dl, p0, p1, a, 0.45f, false);
}

void LpKeycap(ImDrawList* dl, ImVec2 k0, ImVec2 k1, bool hov, float a, float H) {
    ImVec2 p[6];
    int n = Chamfer(k0, k1, H * 0.006f, p);
    if (hov) {
        PolyGrad(dl, p, n, Alpha(WithA(col::Orange, 90), a), Alpha(WithA(col::Orange, 40), a), k0.y, k1.y);
        Additive add(dl);
        GlowRect(dl, k0, k1, H * 0.008f, Alpha(WithA(col::Orange, 60), a));
    }
    dl->AddPolyline(p, n, Alpha(hov ? col::Orange : col::IceDim, a * 0.85f), ImDrawFlags_Closed, fmaxf(1.f, H * 0.001f));
}

// chamfered steel panel: vertical steel gradient, 1 px top highlight, edge, two corner brackets (lit on focus)
void LpPanel(ImDrawList* dl, ImVec2 a, ImVec2 b, float alpha, bool focus) {
    float H = g_H, c = TN(NumChamfer) * H;
    ImVec2 p[6];
    int n = Chamfer(a, b, c, p);
    PolyGrad(dl, p, n, Alpha(col::SteelTop, alpha), Alpha(col::SteelBot, alpha), a.y, b.y);
    dl->AddPolyline(p, n, Alpha(col::SteelEdge, alpha * 0.9f), ImDrawFlags_Closed, 1.f);
    dl->AddLine(ImVec2(p[0].x + 1.f, a.y + 1.f), ImVec2(p[1].x, a.y + 1.f), Alpha(col::EdgeHi, alpha * 0.55f));
    if (TN(NumBrackets) > 0.f) {
        float L = H * 0.02f, in = H * 0.005f, t = fmaxf(1.f, H * 0.0018f);
        ImU32 bc = focus ? Alpha(col::OrangeText, alpha) : Alpha(col::EdgeHi, alpha * 0.7f);
        ImVec2 tl(a.x + in, a.y + in), br(b.x - in, b.y - in);
        if (focus) {
            Additive add(dl);
            GlowRect(dl, tl, ImVec2(tl.x + L, tl.y + t), H * 0.006f, Alpha(WithA(col::Orange, 120), alpha));
            GlowRect(dl, tl, ImVec2(tl.x + t, tl.y + L), H * 0.006f, Alpha(WithA(col::Orange, 120), alpha));
            GlowRect(dl, ImVec2(br.x - L, br.y - t), br, H * 0.006f, Alpha(WithA(col::Orange, 120), alpha));
            GlowRect(dl, ImVec2(br.x - t, br.y - L), br, H * 0.006f, Alpha(WithA(col::Orange, 120), alpha));
        }
        dl->AddRectFilled(tl, ImVec2(tl.x + L, tl.y + t), bc);
        dl->AddRectFilled(tl, ImVec2(tl.x + t, tl.y + L), bc);
        dl->AddRectFilled(ImVec2(br.x - L, br.y - t), br, bc);
        dl->AddRectFilled(ImVec2(br.x - t, br.y - L), br, bc);
    }
}

// the thermal rule under headings: hot at the start, fading right, with glow
void LpAccentLine(ImDrawList* dl, ImVec2 a, float w, float alpha, float t) {
    float H = g_H;
    static const float xs[] = {0.f, 0.4f, 1.f};
    static const float as[] = {1.f, 0.85f, 0.f};
    {
        Additive add(dl);
        GlowRect(dl, a, ImVec2(a.x + w * 0.6f, a.y + t), H * 0.01f, Alpha(WithA(col::Orange, 70), alpha));
    }
    HBand(dl, a.x, a.x + w * 1.4f, a.y, a.y + t, col::Orange, xs, as, 3, alpha);
    static const float hx[] = {0.f, 1.f};
    static const float ha[] = {0.9f, 0.f};
    HBand(dl, a.x, a.x + w * 0.35f, a.y, a.y + t, col::OrangeText, hx, ha, 2, alpha);
}

// the value box: idle = arrows breathing (LP1's 3.15 s triangle, 48-100 %); editing = tinted box, hot brackets
ImU32 LpValueBox(ImDrawList* dl, ImVec2 a, ImVec2 b, float alpha, bool editing, float H) {
    if (!editing) {
        float pk = PressK();
        float v = pk > 0.5f ? 1.f : Triangle(TN(NumArrows), 0.48f, 1.f);
        return Alpha(col::Orange, alpha * v);
    }
    dl->AddRectFilled(a, b, Alpha(WithA(col::Orange, 40), alpha));
    float L = H * 0.012f, t = fmaxf(1.f, H * 0.002f);
    ImU32 c = Alpha(col::OrangeText, alpha);
    {
        Additive add(dl);
        GlowRect(dl, a, ImVec2(a.x + L, a.y + t), H * 0.005f, Alpha(WithA(col::Orange, 140), alpha));
        GlowRect(dl, ImVec2(b.x - L, b.y - t), b, H * 0.005f, Alpha(WithA(col::Orange, 140), alpha));
    }
    dl->AddRectFilled(a, ImVec2(a.x + L, a.y + t), c);
    dl->AddRectFilled(a, ImVec2(a.x + t, a.y + L), c);
    dl->AddRectFilled(ImVec2(b.x - L, b.y - t), b, c);
    dl->AddRectFilled(ImVec2(b.x - t, b.y - L), b, c);
    return Alpha(col::ThermalCore, alpha);
}

// buttons (dialogs, Action Report, MISSION FAILED): parallelogram plates with the row's highlight layers
void LpButton(ImDrawList* dl, ImVec2 b0, ImVec2 b1, float a, bool sel) {
    NoteMouse(b0, b1);
    float H = g_H, s = (b1.y - b0.y) * 0.28f;
    ImVec2 p[4] = {ImVec2(b0.x + s, b0.y), ImVec2(b1.x, b0.y), ImVec2(b1.x - s, b1.y), ImVec2(b0.x, b1.y)};
    PolyGrad(dl, p, 4, Alpha(col::SteelTop, a), Alpha(col::SteelBot, a), b0.y, b1.y);
    if (sel) {
        Additive add(dl);
        GlowRect(dl, ImVec2(b0.x + s, b0.y), ImVec2(b1.x - s, b1.y), H * 0.016f, Alpha(WithA(col::Orange, 50), a));
        float pk = PressK();
        PolyGrad(dl, p, 4, Alpha(WithA(col::Orange, 120), a * (0.8f + 0.2f * Sine(TN(NumBreathe)))),
                 Alpha(WithA(col::Orange, 50), a), b0.y, b1.y);
        if (pk > 0.f) PolyGrad(dl, p, 4, Alpha(col::ThermalCore, a * 0.75f * pk), Alpha(col::ThermalCore, a * 0.5f * pk), b0.y, b1.y);
    }
    dl->AddPolyline(p, 4, Alpha(sel ? col::Orange : col::SteelEdge, a), ImDrawFlags_Closed, fmaxf(1.f, H * (sel ? 0.0018f : 0.001f)));
}

// a hairline through a disabled / LATER label
void LpStrike(ImDrawList* dl, ImVec2 pos, float w, float fontSize, float a) {
    float y = floorf(pos.y + fontSize * 0.55f);
    dl->AddRectFilled(ImVec2(pos.x, y), ImVec2(pos.x + w, y + 1.f), Alpha(IM_COL32(120, 136, 154, 160), a));
}

}  // namespace ui
