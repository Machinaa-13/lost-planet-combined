// Title video backdrop with the fill rule (menu-direction.md, Chris: "if it doesn't fit then we blur"):
// a screen with the video's aspect shows it as is; a wider screen shows it centered at 16:9 with blurred,
// stretched copies of itself filling the sides. No crop of the sharp picture, no stretch.
//
// How: LP2 draws the title video (uMovie) into the back buffer itself. Each frame we copy the video's rectangle
// into our own texture with a full mip chain, let the GPU build the mips, and draw:
//   1. the blurred cover: a low mip (about 40 px tall) zoomed to fill the screen width, sampled 9 times with small
//      offsets and averaged (blend-factor blending, so the back buffer's alpha channel doesn't matter),
//   2. a dark veil over it, 3. the sharp copy (mip 0) back in the center, 4. soft shadows over the seams.
// [UI] VideoRect = Center (default: LP2 draws the video at 16:9 in the middle of the screen) or Full (the whole
// back buffer is the video, e.g. a 16:9 screen).
#include "ui_internal.h"
#include <d3d11.h>
#include <dxgi.h>
#include <cmath>

namespace ui {

static ID3D11Device* g_dev;
static ID3D11DeviceContext* g_ctx;
static ID3D11Texture2D* g_tex;
static ID3D11ShaderResourceView *g_sharp, *g_blur, *g_all;  // g_all: every mip, for GenerateMips
static ID3D11BlendState* g_bsFactor;
static ID3D11SamplerState* g_clamp;
static UINT g_w, g_h, g_mip, g_mipW, g_mipH;
static DXGI_FORMAT g_fmt;
static bool g_ready, g_failed, g_logged;

static void Release() {
    if (g_sharp) g_sharp->Release(), g_sharp = nullptr;
    if (g_blur) g_blur->Release(), g_blur = nullptr;
    if (g_all) g_all->Release(), g_all = nullptr;
    if (g_tex) g_tex->Release(), g_tex = nullptr;
    g_ready = false;
}

static bool Create(UINT w, UINT h, DXGI_FORMAT fmt) {
    Release();
    UINT support = 0;
    if (FAILED(g_dev->CheckFormatSupport(fmt, &support)) || !(support & D3D11_FORMAT_SUPPORT_MIP_AUTOGEN)) {
        Log("ui: back buffer format %u has no mip generation; video blur off", (unsigned)fmt);
        return false;
    }
    D3D11_TEXTURE2D_DESC d{};
    d.Width = w; d.Height = h; d.MipLevels = 0; d.ArraySize = 1; d.Format = fmt;
    d.SampleDesc.Count = 1; d.Usage = D3D11_USAGE_DEFAULT;
    d.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    d.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;
    if (FAILED(g_dev->CreateTexture2D(&d, nullptr, &g_tex))) return false;
    g_tex->GetDesc(&d);
    // blur source: the mip that is about 40 px tall
    g_mip = 0;
    while ((h >> (g_mip + 1)) >= 36 && g_mip + 1 < d.MipLevels) g_mip++;
    g_mipW = w >> g_mip; g_mipH = h >> g_mip;
    D3D11_SHADER_RESOURCE_VIEW_DESC v{};
    v.Format = fmt;
    v.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    v.Texture2D.MostDetailedMip = 0; v.Texture2D.MipLevels = 1;
    if (FAILED(g_dev->CreateShaderResourceView(g_tex, &v, &g_sharp))) return false;
    v.Texture2D.MostDetailedMip = g_mip;
    if (FAILED(g_dev->CreateShaderResourceView(g_tex, &v, &g_blur))) return false;
    v.Texture2D.MostDetailedMip = 0; v.Texture2D.MipLevels = (UINT)-1;
    if (FAILED(g_dev->CreateShaderResourceView(g_tex, &v, &g_all))) return false;
    g_w = w; g_h = h; g_fmt = fmt;
    Log("ui: video backdrop %ux%u, blur from mip %u (%ux%u)", w, h, g_mip, g_mipW, g_mipH);
    return true;
}

static void CreateStates() {
    D3D11_BLEND_DESC b{};
    auto& rt = b.RenderTarget[0];
    rt.BlendEnable = TRUE;
    rt.SrcBlend = D3D11_BLEND_BLEND_FACTOR; rt.DestBlend = D3D11_BLEND_INV_BLEND_FACTOR; rt.BlendOp = D3D11_BLEND_OP_ADD;
    rt.SrcBlendAlpha = D3D11_BLEND_ONE; rt.DestBlendAlpha = D3D11_BLEND_ZERO; rt.BlendOpAlpha = D3D11_BLEND_OP_ADD;
    rt.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    g_dev->CreateBlendState(&b, &g_bsFactor);
    D3D11_SAMPLER_DESC s{};
    s.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    s.AddressU = s.AddressV = s.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    s.ComparisonFunc = D3D11_COMPARISON_ALWAYS;
    s.MaxLOD = D3D11_FLOAT32_MAX;
    g_dev->CreateSamplerState(&s, &g_clamp);
}

static bool g_full;  // [UI] VideoRect=Full

void BackdropCapture(IDXGISwapChain* sc, bool update) {
    if (g_failed) return;
    if (!g_dev) {
        if (FAILED(sc->GetDevice(__uuidof(ID3D11Device), (void**)&g_dev)) || !g_dev) { g_failed = true; return; }
        g_dev->GetImmediateContext(&g_ctx);
        CreateStates();
        g_full = _stricmp(IniStr(L"UI", L"VideoRect", "Center").c_str(), "Full") == 0;
    }
    if (!update && g_ready) return;
    ID3D11Texture2D* back = nullptr;
    if (FAILED(sc->GetBuffer(0, __uuidof(ID3D11Texture2D), (void**)&back)) || !back) return;
    D3D11_TEXTURE2D_DESC d;
    back->GetDesc(&d);
    if (d.SampleDesc.Count > 1) {
        if (!g_logged) { Log("ui: multisampled back buffer; video blur off"); g_logged = true; }
        back->Release();
        g_failed = true;
        return;
    }
    UINT vw = d.Width, x0 = 0;
    UINT cw = (UINT)(d.Height * 16.0 / 9.0 + 0.5);
    if (!g_full && cw < d.Width) { vw = cw; x0 = (d.Width - cw) / 2; }
    if (!g_ready || g_w != vw || g_h != d.Height || g_fmt != d.Format) {
        if (!Create(vw, d.Height, d.Format)) { Release(); back->Release(); g_failed = true; return; }
    }
    D3D11_BOX box{x0, 0, 0, x0 + vw, d.Height, 1};
    g_ctx->CopySubresourceRegion(g_tex, 0, 0, 0, 0, back, 0, &box);
    g_ctx->GenerateMips(g_all);
    back->Release();
    g_ready = true;
}

bool BackdropReady() { return g_ready; }

static void CbFactor(const ImDrawList*, const ImDrawCmd* cmd) {
    float w = *(const float*)cmd->UserCallbackData;
    float f[4] = {w, w, w, w};
    g_ctx->OMSetBlendState(g_bsFactor, f, 0xFFFFFFFF);
    g_ctx->PSSetSamplers(0, 1, &g_clamp);
}

static void Factor(ImDrawList* dl, float w) { dl->AddCallback(CbFactor, &w, sizeof(w)); }

void BackdropDraw(ImDrawList* dl, float W, float H, float dim) {
    if (!g_ready) {
        dl->AddRectFilled(ImVec2(0, 0), ImVec2(W, H), IM_COL32(6, 9, 13, 255));
        return;
    }
    float aspect = (float)g_w / (float)g_h;
    float cw = H * aspect;  // the sharp video's width on screen
    bool sides = W > cw + 2.f;
    if (sides) {
        // 1. blurred cover: zoom to the screen width, crop top and bottom evenly
        float scale = W / cw;
        float v0 = 0.5f - 0.5f / scale, v1 = 0.5f + 0.5f / scale;
        float du = 1.5f / g_mipW, dv = 1.5f / g_mipH;
        int n = 0;
        for (int y = -1; y <= 1; y++)
            for (int x = -1; x <= 1; x++) {
                Factor(dl, 1.f / (float)(++n));  // running average of the 9 taps
                dl->AddImage((ImTextureID)g_blur, ImVec2(0, 0), ImVec2(W, H), ImVec2(x * du, v0 + y * dv),
                             ImVec2(1.f + x * du, v1 + y * dv));
            }
        dl->AddCallback(ImDrawCallback_ResetRenderState, nullptr);
        // 2. veil
        dl->AddRectFilled(ImVec2(0, 0), ImVec2(W, H), IM_COL32(4, 7, 11, 80));
    }
    // 3. sharp video in the middle
    float x0 = (W - cw) * 0.5f;
    Factor(dl, 1.f);
    dl->AddImage((ImTextureID)g_sharp, ImVec2(x0, 0), ImVec2(x0 + cw, H));
    dl->AddCallback(ImDrawCallback_ResetRenderState, nullptr);
    if (sides) {  // 4. soft shadow over both seams
        float s = H * 0.06f;
        ImU32 dark = IM_COL32(4, 7, 11, 130), clear = IM_COL32(4, 7, 11, 0);
        dl->AddRectFilledMultiColor(ImVec2(x0 - s, 0), ImVec2(x0, H), clear, dark, dark, clear);
        dl->AddRectFilledMultiColor(ImVec2(x0, 0), ImVec2(x0 + s, H), dark, clear, clear, dark);
        dl->AddRectFilledMultiColor(ImVec2(x0 + cw - s, 0), ImVec2(x0 + cw, H), clear, dark, dark, clear);
        dl->AddRectFilledMultiColor(ImVec2(x0 + cw, 0), ImVec2(x0 + cw + s, H), dark, clear, clear, dark);
    }
    if (dim > 0.f) dl->AddRectFilled(ImVec2(0, 0), ImVec2(W, H), IM_COL32(4, 7, 11, (int)(255 * dim)));
}

}  // namespace ui
