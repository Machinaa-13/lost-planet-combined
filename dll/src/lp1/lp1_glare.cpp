// LP1's own glare (star filter and soft bloom) for its cut-scenes (Room1, 2026-12-23). Notes: notes\engine\rendering.md
// "LP1's star filter and soft bloom", parity m01-CS31.
//
// LP1's uToneMapFilter is the DirectX SDK's HDRLighting glare. LP2 has no star filter at all, and its bloom has a hard
// knee, so neither can be keyed on LP2's own filters. This runs LP1's passes with LP1's numbers:
//   bright pass (LP1 0x00595800, PS 0x488c8): b = h' / (h' + offset), h' = max(h - threshold, 0) of the unclipped HDR
//     picture (LP1 HDR=HIGH keeps it in a 16-bit float target); w = 1 / max(1, max(b)); rgb = b w colour, a = w.  288 x 288
//     with mEnableStarHSV (technique 8, PS 0x48ffc; d70000): the HSV saturation of b w += mStarHSV.y, at most 1. A grey has
//     hue 0, so it turns slightly red, as in LP1.
//   star (0x00596A90, PS 0x4f668): 256 x 256; per line `passes` rounds of 8 taps along the line, 1 screen pixel apart, x 8
//     per round; weight = colour[passes - 1 - p][i] x attenuation^(k 8^p i) x (p + 1) / 2, k = (atan(pi / 8) + 0.1) x
//     280 / (w + h) x 1.2; a tap 0.9 of the screen away or more counts 0; the lines are averaged.
//     Star type 1 "Cross": 4 lines, 3 passes, length 1, attenuation 0.85 (LP1 table 0x00CD1698)
//   bloom (0x00595D00): 2 x 2 mean (each / its a) to 160 x 160, to 128 x 128, then 15 taps across and 15 down, weight
//     exp(-i^2 / 18) x 0.13298075 x 2 (it sums to 1.98 a direction, not 1).  LP1's 5 x 5 "Gauss" steps get multiplier 0:
//     they blur nothing.
//   composite (PS 0x52960): picture + BloomScale x bloom + StarScale x star, BEFORE the level correct (priority 1 < 5).
// All targets are 8-bit, as in LP1 (the clamping is part of the look).
//
// Where: ID3D11DeviceContext::Draw is watched only while a demo keys it (a layer of d3d11hooks.h D3dDraw, which LP1's
// exposure meter shares: the meter reads the picture first, as LP1 does). The draw with LP2's tone-map pixel shader
// (known by its bytecode's own hash) has the unclipped scene in t0 and the exposure in b0: the glare is made there. It is
// added to the picture right before LP2's colour correct reads it, so the grade comes after, as in LP1. (Not at the tone
// map: LP2's depth of field follows and pastes a blurred copy taken before it, so the glare was lost wherever the picture
// is out of focus.) Where a demo keys the bloom part, LP2's own bloom add is left out.
// Data: lp1_post.txt "gl" lines (work\lp1-port\lp1_demo_post.py), read by lp1_demopost.cpp, which calls Lp1GlareSet.
// LPC.ini [LP1Test] DemoGlare=1 (0 = off: as before), DemoGlareStar / DemoGlareBloom = 1 (each part alone).
// Door: demopost tune star|bloom|gl <0|1>; demopost tune gldebug 1 = the glare alone, 2 = the scene's HDR value / 16.
#include "../lpc.h"
#include "../d3d11hooks.h"
#include "lp1_glare.h"
#include <d3d11.h>
#include <d3dcompiler.h>
#include <cmath>
#include <cstring>

namespace {

SRWLOCK g_lock = SRWLOCK_INIT;
Lp1Glare g_now;                    // under g_lock (game thread writes, render thread copies)
volatile LONG g_active = 0;        // g_now has something to draw
int g_on = 1, g_star = 1, g_bloom = 1, g_debug = 0;
volatile LONG g_starDraws = 0, g_bloomDraws = 0, g_lp2BloomSkipped = 0, g_tmSeen = 0;

// LP2's pixel shaders, by the hash inside their DXBC header (bytes 4..19)
const unsigned char kToneMap[16] = {0x74, 0xD3, 0x07, 0x2B, 0x33, 0x83, 0xAF, 0x3F, 0x0E, 0x33, 0x62, 0xC2, 0xCC, 0xF6, 0xD9, 0xC4};
const unsigned char kBloomAdd[16] = {0x67, 0x46, 0x6A, 0xA1, 0x02, 0xE7, 0x73, 0xAA, 0x72, 0x2C, 0x37, 0x13, 0xCC, 0xCC, 0x4A, 0x7A};
const unsigned char kGrade[16] = {0x00, 0xF9, 0x31, 0x18, 0xA9, 0x22, 0x35, 0x64, 0x9E, 0x6D, 0x55, 0xB5, 0x59, 0x31, 0xB3, 0x89};
constexpr int kMaxPs = 8;
ID3D11PixelShader* volatile g_tm[kMaxPs];     // one reference each, so a pointer is never reused
ID3D11PixelShader* volatile g_add[kMaxPs];
ID3D11PixelShader* volatile g_cc[kMaxPs];
volatile LONG g_tmN = 0, g_addN = 0, g_ccN = 0;

const char* kHlsl = R"(
Texture2D t0 : register(t0);
Texture2D t1 : register(t1);
Texture2D t2 : register(t2);
Texture2D t3 : register(t3);
SamplerState sPoint : register(s0);
SamplerState sLinear : register(s1);
cbuffer P : register(b0) { float4 a, b; float4 ofs[16]; float4 wgt[16]; };
cbuffer H : register(b1) { float compressEncode, compressDecode, relativeEncode, relativeDecode; };   // LP2 CBHDRFactor
struct VO { float4 pos : SV_POSITION; float2 uv : TEXCOORD0; };
VO vs(uint id : SV_VertexID) {
    VO o; float2 t = float2((id << 1) & 2, id & 2);
    o.uv = t; o.pos = float4(t * float2(2, -2) + float2(-1, 1), 0, 1); return o;
}
float3 Hdr(float2 uv) { return max(t0.SampleLevel(sPoint, uv, 0).rgb * compressDecode * relativeEncode, 0); }
// a = (threshold, offset), b = (colour, saturation shift)
float4 ps_bright(VO i) : SV_Target {
    float3 h = max(Hdr(i.uv) - a.x, 0);
    h /= h + a.y;
    float w = 1 / max(max(h.r, max(h.g, h.b)), 1);
    h *= w;
    float v = max(h.r, max(h.g, h.b)), c = v - min(h.r, min(h.g, h.b));
    if (b.w != 0 && v > 0) {
        float s = min(c / v + b.w, 1);
        h = c > 0 ? v - (v - h) * (s * v / c) : float3(v, v * (1 - s), v * (1 - s));
    }
    return float4(h * b.rgb, w);
}
float4 ps_mean(VO i) : SV_Target {   // 2 x 2 taps, each over its own a; a.xy = step
    float3 c = 0;
    [unroll] for (int k = 0; k < 4; k++) {
        float4 s = t0.SampleLevel(sPoint, i.uv + a.xy * float2(k & 1, k >> 1), 0);
        c += s.rgb / max(s.a, 0.003922);
    }
    c *= 0.25;
    float w = 1 / max(max(c.r, max(c.g, c.b)), 1);
    return float4(c * w, w);
}
float4 ps_copy(VO i) : SV_Target { return t0.SampleLevel(sPoint, i.uv, 0); }
float4 ps_line(VO i) : SV_Target {   // a.x = taps
    float4 c = 0;
    for (int k = 0; k < (int)a.x; k++) c += t0.SampleLevel(sPoint, i.uv + ofs[k].xy, 0) * wgt[k];
    return c;
}
float4 ps_merge(VO i) : SV_Target {
    return (t0.SampleLevel(sLinear, i.uv, 0) + t1.SampleLevel(sLinear, i.uv, 0) + t2.SampleLevel(sLinear, i.uv, 0) +
            t3.SampleLevel(sLinear, i.uv, 0)) * 0.25;
}
float4 ps_add(VO i) : SV_Target { return float4(t0.SampleLevel(sLinear, i.uv, 0).rgb * a.x, 1); }
float4 ps_hdr(VO i) : SV_Target { return float4(Hdr(i.uv) / 16, 1); }
)";

struct Params { float a[4], b[4], ofs[16][4], wgt[16][4]; };

enum Ps { kBright, kMean, kCopy, kLine, kMerge, kAdd, kHdr, kPsN };
struct Target { ID3D11Texture2D* t = nullptr; ID3D11ShaderResourceView* srv = nullptr; ID3D11RenderTargetView* rtv = nullptr; UINT n = 0; };
enum Tg { kBr, kSrc, kBl0, kBl1, kSs, kT1, kT2, kL0, kL1, kL2, kL3, kStar, kTgN };
const UINT kSize[kTgN] = {288, 160, 128, 128, 256, 256, 256, 256, 256, 256, 256, 256};   // LP1 uToneMapFilter ctor

ID3D11Device* g_dev = nullptr;
ID3D11DeviceContext* g_ctx = nullptr;
ID3D11VertexShader* g_vs = nullptr;
ID3D11PixelShader* g_ps[kPsN] = {};
ID3D11Buffer* g_cb = nullptr;
ID3D11SamplerState* g_smp[2] = {};
ID3D11BlendState *g_opaque = nullptr, *g_addBlend = nullptr;
ID3D11RasterizerState* g_rs = nullptr;
ID3D11DepthStencilState* g_ds = nullptr;
Target g_tg[kTgN];
int g_gpu = 0;                      // 0 not made, 1 ready, -1 failed

template <class T> void Rel(T*& p) { if (p) { p->Release(); p = nullptr; } }

ID3DBlob* Compile(const char* entry, const char* target) {
    ID3DBlob *b = nullptr, *e = nullptr;
    HRESULT hr = D3DCompile(kHlsl, strlen(kHlsl), "lp1_glare", nullptr, nullptr, entry, target, D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &b, &e);
    if (FAILED(hr)) { Log("lp1 glare: ERROR: shader %s: %s", entry, e ? (const char*)e->GetBufferPointer() : "?"); Rel(b); }
    Rel(e);
    return b;
}

bool MakeGpu() {
    if (g_gpu) return g_gpu > 0;
    g_gpu = -1;
    ID3DBlob* b = Compile("vs", "vs_4_0");
    if (!b) return false;
    HRESULT hr = g_dev->CreateVertexShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &g_vs);
    b->Release();
    const char* names[kPsN] = {"ps_bright", "ps_mean", "ps_copy", "ps_line", "ps_merge", "ps_add", "ps_hdr"};
    for (int i = 0; i < kPsN && SUCCEEDED(hr); i++) {
        if (!(b = Compile(names[i], "ps_4_0"))) return false;
        hr = g_dev->CreatePixelShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &g_ps[i]);
        b->Release();
    }
    D3D11_BUFFER_DESC bd{sizeof(Params), D3D11_USAGE_DYNAMIC, D3D11_BIND_CONSTANT_BUFFER, D3D11_CPU_ACCESS_WRITE, 0, 0};
    if (SUCCEEDED(hr)) hr = g_dev->CreateBuffer(&bd, nullptr, &g_cb);
    D3D11_SAMPLER_DESC sd{};
    sd.MaxLOD = D3D11_FLOAT32_MAX; sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    for (int i = 0; i < 2 && SUCCEEDED(hr); i++) {
        sd.Filter = i ? D3D11_FILTER_MIN_MAG_MIP_LINEAR : D3D11_FILTER_MIN_MAG_MIP_POINT;
        hr = g_dev->CreateSamplerState(&sd, &g_smp[i]);
    }
    D3D11_BLEND_DESC bl{};
    bl.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    if (SUCCEEDED(hr)) hr = g_dev->CreateBlendState(&bl, &g_opaque);
    bl.RenderTarget[0].BlendEnable = TRUE;
    bl.RenderTarget[0].SrcBlend = bl.RenderTarget[0].DestBlend = D3D11_BLEND_ONE;
    bl.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ZERO; bl.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ONE;
    bl.RenderTarget[0].BlendOp = bl.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
    if (SUCCEEDED(hr)) hr = g_dev->CreateBlendState(&bl, &g_addBlend);
    D3D11_RASTERIZER_DESC rd{};
    rd.FillMode = D3D11_FILL_SOLID; rd.CullMode = D3D11_CULL_NONE; rd.DepthClipEnable = TRUE;
    if (SUCCEEDED(hr)) hr = g_dev->CreateRasterizerState(&rd, &g_rs);
    D3D11_DEPTH_STENCIL_DESC dd{};
    if (SUCCEEDED(hr)) hr = g_dev->CreateDepthStencilState(&dd, &g_ds);
    for (int i = 0; i < kTgN && SUCCEEDED(hr); i++) {
        D3D11_TEXTURE2D_DESC td{kSize[i], kSize[i], 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, {1, 0}, D3D11_USAGE_DEFAULT,
                                D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE, 0, 0};
        hr = g_dev->CreateTexture2D(&td, nullptr, &g_tg[i].t);
        if (SUCCEEDED(hr)) hr = g_dev->CreateShaderResourceView(g_tg[i].t, nullptr, &g_tg[i].srv);
        if (SUCCEEDED(hr)) hr = g_dev->CreateRenderTargetView(g_tg[i].t, nullptr, &g_tg[i].rtv);
    }
    if (FAILED(hr)) { Log("lp1 glare: ERROR: D3D11 objects 0x%08X: off", (unsigned)hr); return false; }
    g_gpu = 1;
    Log("lp1 glare: ready");
    return true;
}

// what we change of the pipeline, put back afterwards (LP2 keeps its own idea of what is bound)
struct Saved {
    ID3D11RenderTargetView* rtv[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT] = {}; ID3D11DepthStencilView* dsv = nullptr;
    ID3D11BlendState* blend = nullptr; FLOAT bf[4]; UINT mask = 0;
    ID3D11DepthStencilState* ds = nullptr; UINT sref = 0; ID3D11RasterizerState* rs = nullptr;
    UINT nvp = D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE; D3D11_VIEWPORT vp[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE];
    ID3D11VertexShader* vs = nullptr; ID3D11PixelShader* ps = nullptr; ID3D11GeometryShader* gs = nullptr;
    ID3D11HullShader* hs = nullptr; ID3D11DomainShader* dsh = nullptr;
    ID3D11ShaderResourceView* srv[4] = {}; ID3D11SamplerState* smp[2] = {}; ID3D11Buffer* cb[2] = {};
    ID3D11InputLayout* il = nullptr; D3D11_PRIMITIVE_TOPOLOGY topo = D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED;
    void Take(ID3D11DeviceContext* c) {
        c->OMGetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, rtv, &dsv);
        c->OMGetBlendState(&blend, bf, &mask); c->OMGetDepthStencilState(&ds, &sref);
        c->RSGetState(&rs); c->RSGetViewports(&nvp, vp);
        c->VSGetShader(&vs, nullptr, nullptr); c->PSGetShader(&ps, nullptr, nullptr); c->GSGetShader(&gs, nullptr, nullptr);
        c->HSGetShader(&hs, nullptr, nullptr); c->DSGetShader(&dsh, nullptr, nullptr);
        c->PSGetShaderResources(0, 4, srv); c->PSGetSamplers(0, 2, smp); c->PSGetConstantBuffers(0, 2, cb);
        c->IAGetInputLayout(&il); c->IAGetPrimitiveTopology(&topo);
    }
    void Put(ID3D11DeviceContext* c) {
        ID3D11ShaderResourceView* none[4] = {};
        c->PSSetShaderResources(0, 4, none);
        c->OMSetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, rtv, dsv);
        c->OMSetBlendState(blend, bf, mask); c->OMSetDepthStencilState(ds, sref);
        c->RSSetState(rs); c->RSSetViewports(nvp, vp);
        c->VSSetShader(vs, nullptr, 0); c->PSSetShader(ps, nullptr, 0); c->GSSetShader(gs, nullptr, 0);
        c->HSSetShader(hs, nullptr, 0); c->DSSetShader(dsh, nullptr, 0);
        c->PSSetShaderResources(0, 4, srv); c->PSSetSamplers(0, 2, smp); c->PSSetConstantBuffers(0, 2, cb);
        c->IASetInputLayout(il); c->IASetPrimitiveTopology(topo);
        for (auto*& p : rtv) Rel(p);
        for (auto*& p : srv) Rel(p);
        for (auto*& p : smp) Rel(p);
        for (auto*& p : cb) Rel(p);
        Rel(dsv); Rel(blend); Rel(ds); Rel(rs); Rel(vs); Rel(ps); Rel(gs); Rel(hs); Rel(dsh); Rel(il);
    }
};

void Pass(Ps ps, const Params& p, ID3D11RenderTargetView* to, UINT n, ID3D11ShaderResourceView* const* from, int nFrom) {
    ID3D11DeviceContext* c = g_ctx;
    ID3D11ShaderResourceView* srv[4] = {};
    c->PSSetShaderResources(0, 4, srv);   // a target must not be bound as a source any more
    c->OMSetRenderTargets(1, &to, nullptr);
    if (n) { D3D11_VIEWPORT vp{0, 0, (float)n, (float)n, 0, 1}; c->RSSetViewports(1, &vp); }
    D3D11_MAPPED_SUBRESOURCE ms;
    if (FAILED(c->Map(g_cb, 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) return;
    memcpy(ms.pData, &p, sizeof p);
    c->Unmap(g_cb, 0);
    for (int i = 0; i < nFrom; i++) srv[i] = from[i];
    c->PSSetShaderResources(0, 4, srv);
    c->PSSetShader(g_ps[ps], nullptr, 0);
    D3dDraw::Direct(c, 3, 0);
}
void Pass(Ps ps, const Params& p, Tg to, Tg from) { Pass(ps, p, g_tg[to].rtv, kSize[to], &g_tg[from].srv, 1); }

void Bright(ID3D11ShaderResourceView* scene, float thr, float ofs, const float* col, float sat = 0.f) {
    Params p{};
    p.a[0] = thr; p.a[1] = ofs > 1e-4f ? ofs : 1e-4f;
    for (int i = 0; i < 3; i++) p.b[i] = col[i];
    p.b[3] = sat;
    Pass(kBright, p, g_tg[kBr].rtv, kSize[kBr], &scene, 1);
}

// LP1's 8 tap colours along a line (0x0059ABF0), faded to 0.63 grey by (row + 1) / 3 and by ChromaticAberration 0.5
const float kChroma[8][3] = {{.5f, .5f, .5f}, {.8f, .3f, .3f}, {1.f, .2f, .2f}, {.5f, .2f, .6f},
                             {.2f, .2f, 1.f}, {.2f, .3f, .7f}, {.2f, .6f, .2f}, {.3f, .5f, .3f}};

void Star(ID3D11ShaderResourceView* scene, const Lp1Glare& s, float w, float h) {
    Bright(scene, s.starThreshold, s.starOffset, s.starColor, s.starSat);
    Params none{};
    Pass(kCopy, none, kSs, kBr);
    // the fade along a line depends on the picture's size in LP1; a wider picture than 16:9 counts as 16:9 of its height
    float k = (atanf(3.14159265f / 8.f) + 0.1f) * 280.f / (fminf(w, h * 16.f / 9.f) + h) * 1.2f;
    constexpr int kLines = 4, kPasses = 3;
    constexpr float kAtt = 0.85f;
    for (int l = 0; l < kLines; l++) {
        float rad = l * (360.f / kLines) * 0.017453292f + s.starInclination;
        float sx = sinf(rad) / w, sy = cosf(rad) / h, kp = k;
        Tg from = kSs;
        for (int ps = 0; ps < kPasses; ps++) {
            Params p{};
            p.a[0] = 8.f;
            float fade = (kPasses - ps) / 3.f;   // row kPasses - 1 - ps
            for (int i = 0; i < 8; i++) {
                float ox = i * sx, oy = i * sy;
                if (fabsf(ox) >= 0.9f || fabsf(oy) >= 0.9f) continue;
                float lum = powf(kAtt, kp * i) * (ps + 1.f) * 0.5f;
                p.ofs[i][0] = ox; p.ofs[i][1] = oy;
                for (int c = 0; c < 3; c++) {
                    float col = kChroma[i][c] + (0.63f - kChroma[i][c]) * fade;
                    p.wgt[i][c] = (0.63f + (col - 0.63f) * 0.5f) * lum;
                }
            }
            Tg to = ps == kPasses - 1 ? (Tg)(kL0 + l) : ps & 1 ? kT2 : kT1;
            Pass(kLine, p, to, from);
            from = to; sx *= 8.f; sy *= 8.f; kp *= 8.f;
        }
    }
    ID3D11ShaderResourceView* four[4] = {g_tg[kL0].srv, g_tg[kL1].srv, g_tg[kL2].srv, g_tg[kL3].srv};
    Pass(kMerge, none, g_tg[kStar].rtv, kSize[kStar], four, 4);
}

void Bloom(ID3D11ShaderResourceView* scene, const Lp1Glare& s) {   // the result is in kBl0
    Bright(scene, s.bloomThreshold, s.bloomOffset, s.bloomColor);
    Params p{};
    p.a[0] = p.a[1] = 1.f / 128.f;
    Pass(kMean, p, kSrc, kBr);
    Params none{};
    Pass(kCopy, none, kBl0, kSrc);
    for (int dir = 0; dir < 2; dir++) {
        Params q{};
        q.a[0] = 15.f;
        for (int i = -7; i <= 7; i++) {
            q.ofs[i + 7][dir] = i / 128.f;
            for (int c = 0; c < 4; c++) q.wgt[i + 7][c] = expf(-i * i / 18.f) * 0.13298075f * 2.f;
        }
        Pass(kLine, q, dir ? kBl0 : kBl1, dir ? kBl1 : kBl0);
    }
}

struct Ready { int n = 0; bool hdr = false; Tg out[2]; float scale[2]; } g_ready;   // made at this frame's tone map (render thread)

void Setup(ID3D11DeviceContext* c, const Saved& sv) {
    ID3D11Buffer* cbs[2] = {g_cb, sv.cb[0]};
    c->IASetInputLayout(nullptr); c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    c->VSSetShader(g_vs, nullptr, 0);
    c->GSSetShader(nullptr, nullptr, 0); c->HSSetShader(nullptr, nullptr, 0); c->DSSetShader(nullptr, nullptr, 0);
    c->RSSetState(g_rs); c->OMSetDepthStencilState(g_ds, 0); c->OMSetBlendState(g_opaque, nullptr, 0xFFFFFFFF);
    c->PSSetSamplers(0, 2, g_smp); c->PSSetConstantBuffers(0, 2, cbs);
}

void AtToneMap(const Lp1Glare& s) {   // the tone map's own bindings are still there
    g_ready.n = 0;
    if (!MakeGpu()) return;
    ID3D11DeviceContext* c = g_ctx;
    Saved sv;
    sv.Take(c);
    if (sv.srv[0] && sv.cb[0] && sv.nvp && sv.vp[0].Width > 1.f && sv.vp[0].Height > 1.f) {
        Setup(c, sv);
        Ready r;
        if (s.bloom && g_bloom) { Bloom(sv.srv[0], s); r.out[r.n] = kBl0; r.scale[r.n++] = s.bloomScale; InterlockedIncrement(&g_bloomDraws); }
        if (s.star && g_star) { Star(sv.srv[0], s, sv.vp[0].Width, sv.vp[0].Height); r.out[r.n] = kStar; r.scale[r.n++] = s.starScale; InterlockedIncrement(&g_starDraws); }
        g_ready = r;
        if (g_debug == 2 && sv.rtv[0]) {   // only right where the picture is in focus
            Params p{};
            c->RSSetViewports(sv.nvp, sv.vp);
            Pass(kHdr, p, sv.rtv[0], 0, &sv.srv[0], 1);
            g_ready.n = 0;
        }
    }
    sv.Put(c);
}

void BeforeGrade() {   // the picture is in t0 of the colour correct
    Ready r = g_ready;
    g_ready.n = 0;
    if (!r.n || g_gpu <= 0) return;
    ID3D11DeviceContext* c = g_ctx;
    Saved sv;
    sv.Take(c);
    ID3D11Resource* pic = nullptr;
    ID3D11RenderTargetView* to = nullptr;
    if (sv.srv[0]) sv.srv[0]->GetResource(&pic);
    if (pic && sv.nvp && SUCCEEDED(g_dev->CreateRenderTargetView(pic, nullptr, &to))) {
        Setup(c, sv);
        for (int i = 0; i < r.n; i++) {
            Params p{};
            p.a[0] = r.scale[i];
            c->OMSetBlendState(g_debug == 1 && i == 0 ? g_opaque : g_addBlend, nullptr, 0xFFFFFFFF);
            c->RSSetViewports(sv.nvp, sv.vp);
            Pass(kAdd, p, to, 0, &g_tg[r.out[i]].srv, 1);
        }
        ID3D11RenderTargetView* none = nullptr;
        c->OMSetRenderTargets(1, &none, nullptr);
    } else {
        static bool said = false;
        if (!said) { said = true; Log("lp1 glare: ERROR: can't draw on the colour correct's input"); }
    }
    Rel(to); Rel(pic);
    sv.Put(c);
}

bool Is(ID3D11PixelShader* ps, ID3D11PixelShader* volatile* list, LONG n) {
    for (LONG i = 0; i < n && i < kMaxPs; i++) if (list[i] == ps) return true;
    return false;
}

void LayerDraw(const D3dDraw::Next& oDraw, ID3D11DeviceContext* c, UINT n, UINT start) {
    if (!g_active || c != g_ctx || n != 4) { oDraw(c, n, start); return; }
    ID3D11PixelShader* ps = nullptr;
    c->PSGetShader(&ps, nullptr, nullptr);
    bool tm = ps && Is(ps, g_tm, g_tmN), add = ps && !tm && Is(ps, g_add, g_addN), cc = ps && !tm && !add && Is(ps, g_cc, g_ccN);
    if (ps) ps->Release();
    if (cc) { BeforeGrade(); oDraw(c, n, start); return; }
    if (!tm && !add) { oDraw(c, n, start); return; }
    AcquireSRWLockShared(&g_lock);
    Lp1Glare s = g_now;
    ReleaseSRWLockShared(&g_lock);
    if (add) {
        if (s.bloom && g_bloom && g_gpu > 0) { InterlockedIncrement(&g_lp2BloomSkipped); return; }
        oDraw(c, n, start);
        return;
    }
    oDraw(c, n, start);
    InterlockedIncrement(&g_tmSeen);
    AtToneMap(s);
}

HRESULT LayerPs(const D3dCreatePixelShader::Next& next, ID3D11Device* dev, const void* code, SIZE_T size, ID3D11ClassLinkage* cl,
                ID3D11PixelShader** out) {
    HRESULT hr = next(dev, code, size, cl, out);
    if (FAILED(hr) || !out || !*out || !code || size < 32) return hr;
    const unsigned char* h = (const unsigned char*)code + 4;
    bool tm = !memcmp(h, kToneMap, 16), add = !tm && !memcmp(h, kBloomAdd, 16), cc = !tm && !add && !memcmp(h, kGrade, 16);
    if (!tm && !add && !cc) return hr;
    volatile LONG* cnt = tm ? &g_tmN : add ? &g_addN : &g_ccN;
    static SRWLOCK lk = SRWLOCK_INIT;
    AcquireSRWLockExclusive(&lk);
    if (*cnt < kMaxPs) {
        (*out)->AddRef();
        (tm ? g_tm : add ? g_add : g_cc)[*cnt] = *out;
        InterlockedIncrement(cnt);
    }
    ReleaseSRWLockExclusive(&lk);
    return hr;
}

}  // namespace

void Lp1GlareSet(const Lp1Glare* s) {   // lp1_demopost.cpp, game thread, each frame; null = nothing to draw
    bool on = s && g_on && ((s->star && g_star) || (s->bloom && g_bloom));
    if (on) {
        AcquireSRWLockExclusive(&g_lock);
        g_now = *s;
        ReleaseSRWLockExclusive(&g_lock);
    }
    if (on && g_ctx) {   // hooked the first time a demo wants it
        static bool tried = false;
        if (!tried) {
            tried = true;
            if (!D3dDraw::Add(D3D_DRAW_GLARE, LayerDraw, "lp1 glare") || !D3dDraw::Hooked())
                Log("lp1 glare: ERROR: Draw hook failed: off");
        }
    }
    InterlockedExchange(&g_active, on && D3dDraw::Hooked() ? 1 : 0);
}

bool Lp1GlareTune(const std::string& name, int v) {
    if (name == "gl") g_on = v;
    else if (name == "star") g_star = v;
    else if (name == "bloom") g_bloom = v;
    else if (name == "gldebug") g_debug = v;
    else return false;
    return true;
}

void Lp1GlareStatus(double out[10]) {
    const double v[10] = {(double)g_on, (double)g_star, (double)g_bloom, (double)g_active, (double)g_tmN, (double)g_addN,
                          (double)g_tmSeen, (double)g_starDraws, (double)g_bloomDraws, (double)g_lp2BloomSkipped};
    memcpy(out, v, sizeof v);
}

// window.cpp, right after LP2's device exists (before LP2 makes its shaders)
void Lp1GlareAttachDevice(IDXGISwapChain* sc) {
    if (g_dev || !sc) return;
    auto ini = [](const wchar_t* k, int d) { return (int)GetPrivateProfileIntW(L"LP1Test", k, d, (g_gameDir + L"\\LPC.ini").c_str()); };
    g_on = ini(L"DemoGlare", 1); g_star = ini(L"DemoGlareStar", 1); g_bloom = ini(L"DemoGlareBloom", 1);
    if (FAILED(sc->GetDevice(__uuidof(ID3D11Device), (void**)&g_dev)) || !g_dev) return;
    g_dev->GetImmediateContext(&g_ctx);
    bool ok = D3dCreatePixelShader::Add(D3D_LAYER_REWRITE, LayerPs, "lp1 glare");
    D3dHooksAttach(sc);
    Log("lp1 glare: %s ([LP1Test] DemoGlare=%d star %d bloom %d)", ok ? "installed" : "WARNING: no pixel shader layer", g_on, g_star, g_bloom);
}
