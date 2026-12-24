// Look9 2026-12-23: LP1's own picture average for the exposure (parity s104-VI28, notes\lp1-rules\look.md section 4).
//
// Why: LP1's uToneMapFilter limits every PIXEL to mMinLimit..mMaxLimit (0.35..1) and then averages the logarithm (shaders
// 0x45e2c, 0x46a50, 0x473f4; s104's flags 0x1D pick that path). LP2's uToneMapControl averages the logarithm without
// limits, and limiting that average afterwards is not the same: a dark rock or a dark Akrid in view pulled our exposure up
// and burned the snow out, while an all-dark view stopped too early. Checked on real LP1 at 13 cameras with one factor for
// all of them (lp1_look.py LP1_EXPOSURE "meter"): within 2.2 %.
//
// How: ID3D11DeviceContext::Draw is watched (the outer layer of d3d11hooks.h D3dDraw; LP1's glare is the inner one and
// draws only later in the frame). LP2's own measuring pass (4 vertices, a quarter-size half-float picture in t0,
// a half as large R32_FLOAT target) says when the linear picture is ready; there a compute shader reads 128 x 72 points of
// it and adds up LP1's average. The result comes back over staging buffers without waiting (some frames late; the caller
// smooths it over time anyway). LP2's own measurement goes on untouched.
//
// Used by lp1_interior.cpp ExposureLum when the look has an "lp1meter" line. No compute shader 5.0 or no result: < 0, and
// the caller keeps its rule on LP2's average.
#include "../lpc.h"
#include "../d3d11hooks.h"
#include <atomic>
#include <cmath>
#include <d3d11.h>
#include <d3dcompiler.h>

namespace {
const char* kHlsl = R"(
Texture2D<float4> pic : register(t0);
RWStructuredBuffer<float> res : register(u0);
cbuffer P : register(b0) { float k, lo, hi; uint pad; uint w, h, p1, p2; };
groupshared float part[64];
[numthreads(64, 1, 1)] void main(uint i : SV_GroupIndex) {
    float s = 0;
    for (uint j = 0; j < 144; j++) {
        uint n = i * 144 + j;
        float2 uv = (float2(n % 128, n / 128) + 0.5) / float2(128, 72);
        float l = dot(pic.Load(int3(uv * float2(w, h), 0)).rgb, float3(0.2125, 0.7154, 0.0721));
        s += log(clamp(l > 0 ? l * k : 0, lo, hi) + 1e-5);
    }
    part[i] = s;
    GroupMemoryBarrierWithGroupSync();
    if (i == 0) {
        float t = 0;
        for (uint q = 0; q < 64; q++) t += part[q];
        res[0] = exp(t / 9216);
    }
}
)";
struct Params { float k, lo, hi; UINT pad; UINT w, h, p1, p2; };
ID3D11Device* g_dev;
ID3D11DeviceContext* g_ctx;
ID3D11ComputeShader* g_cs;
ID3D11Buffer *g_cb, *g_out;
ID3D11UnorderedAccessView* g_uav;
constexpr int kRing = 4;
ID3D11Buffer* g_back[kRing];
bool g_busy[kRing];
int g_head = 0;                       // render thread only
bool g_failed = false;
std::atomic<bool> g_active{false};
std::atomic<float> g_k{0.f}, g_lo{0.f}, g_hi{1.f}, g_mean{-1.f};
std::atomic<unsigned> g_count{0};

template <class T> void Rel(T*& p) { if (p) { p->Release(); p = nullptr; } }

bool Tex(ID3D11View* v, D3D11_TEXTURE2D_DESC* d) {
    if (!v) return false;
    ID3D11Resource* r = nullptr;
    v->GetResource(&r);
    ID3D11Texture2D* t = nullptr;
    bool ok = r && SUCCEEDED(r->QueryInterface(__uuidof(ID3D11Texture2D), (void**)&t)) && t;
    if (ok) { t->GetDesc(d); t->Release(); }
    if (r) r->Release();
    return ok;
}

// finished results, oldest first; never waits
void Collect(ID3D11DeviceContext* c) {
    for (int i = 0; i < kRing; i++) {
        int s = (g_head + i) % kRing;
        if (!g_busy[s]) continue;
        D3D11_MAPPED_SUBRESOURCE m;
        if (FAILED(c->Map(g_back[s], 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &m))) return;
        float v = *(float*)m.pData;
        c->Unmap(g_back[s], 0);
        g_busy[s] = false;
        if (std::isfinite(v) && v > 0.f) { g_mean = v; g_count++; }
    }
}

void Measure(ID3D11DeviceContext* c, ID3D11ShaderResourceView* v, const D3D11_TEXTURE2D_DESC& d) {
    Collect(c);
    if (g_busy[g_head]) return;       // the GPU is far behind: skip this frame
    D3D11_MAPPED_SUBRESOURCE m;
    if (FAILED(c->Map(g_cb, 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) return;
    Params p{g_k, g_lo, g_hi, 0, d.Width, d.Height, 0, 0};
    memcpy(m.pData, &p, sizeof p);
    c->Unmap(g_cb, 0);
    ID3D11ComputeShader* ocs = nullptr;
    ID3D11ClassInstance* ci[8] = {};
    UINT nci = 8;
    ID3D11Buffer* ocb = nullptr;
    ID3D11ShaderResourceView* osr = nullptr;
    ID3D11UnorderedAccessView* ou = nullptr;
    c->CSGetShader(&ocs, ci, &nci);
    c->CSGetConstantBuffers(0, 1, &ocb);
    c->CSGetShaderResources(0, 1, &osr);
    c->CSGetUnorderedAccessViews(0, 1, &ou);
    UINT keep = (UINT)-1;
    c->CSSetShader(g_cs, nullptr, 0);
    c->CSSetConstantBuffers(0, 1, &g_cb);
    c->CSSetShaderResources(0, 1, &v);
    c->CSSetUnorderedAccessViews(0, 1, &g_uav, &keep);
    c->Dispatch(1, 1, 1);
    c->CSSetUnorderedAccessViews(0, 1, &ou, &keep);
    c->CSSetShaderResources(0, 1, &osr);
    c->CSSetConstantBuffers(0, 1, &ocb);
    c->CSSetShader(ocs, ci, nci);
    Rel(ocs); Rel(ocb); Rel(osr); Rel(ou);
    for (UINT i = 0; i < nci && i < 8; i++) Rel(ci[i]);
    c->CopyResource(g_back[g_head], g_out);
    g_busy[g_head] = true;
    g_head = (g_head + 1) % kRing;
}

void LayerDraw(const D3dDraw::Next& next, ID3D11DeviceContext* c, UINT n, UINT start) {
    if (n == 4 && g_active && c == g_ctx) {
        ID3D11RenderTargetView* rt = nullptr;
        c->OMGetRenderTargets(1, &rt, nullptr);
        D3D11_TEXTURE2D_DESC a, b;
        if (Tex(rt, &a) && a.Format == DXGI_FORMAT_R32_FLOAT && a.Width > 64) {
            ID3D11ShaderResourceView* v = nullptr;
            c->PSGetShaderResources(0, 1, &v);
            if (Tex(v, &b) && b.Format == DXGI_FORMAT_R16G16B16A16_FLOAT && b.Width / 2 == a.Width && b.Height / 2 == a.Height)
                Measure(c, v, b);
            Rel(v);
        }
        Rel(rt);
    }
    next(c, n, start);
}

bool Make() {
    if (g_cs) return true;
    if (g_failed || !g_dev || !g_ctx) return false;
    g_failed = true;                  // one try; cleared at the end
    if (g_dev->GetFeatureLevel() < D3D_FEATURE_LEVEL_11_0) { Log("lp1 meter: no compute shader 5.0: LP2's average stays"); return false; }
    ID3DBlob *b = nullptr, *e = nullptr;
    HRESULT hr = D3DCompile(kHlsl, strlen(kHlsl), "lp1_meter", nullptr, nullptr, "main", "cs_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &b, &e);
    if (FAILED(hr)) { Log("lp1 meter: ERROR: shader: %s", e ? (const char*)e->GetBufferPointer() : "?"); Rel(e); return false; }
    Rel(e);
    ID3D11ComputeShader* cs = nullptr;
    hr = g_dev->CreateComputeShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &cs);
    b->Release();
    D3D11_BUFFER_DESC cd{sizeof(Params), D3D11_USAGE_DYNAMIC, D3D11_BIND_CONSTANT_BUFFER, D3D11_CPU_ACCESS_WRITE, 0, 0};
    D3D11_BUFFER_DESC od{4, D3D11_USAGE_DEFAULT, D3D11_BIND_UNORDERED_ACCESS, 0, D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, 4};
    D3D11_BUFFER_DESC sd{4, D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ, 0, 0};
    bool ok = SUCCEEDED(hr) && SUCCEEDED(g_dev->CreateBuffer(&cd, nullptr, &g_cb)) && SUCCEEDED(g_dev->CreateBuffer(&od, nullptr, &g_out)) &&
              SUCCEEDED(g_dev->CreateUnorderedAccessView(g_out, nullptr, &g_uav));
    for (int i = 0; ok && i < kRing; i++) ok = SUCCEEDED(g_dev->CreateBuffer(&sd, nullptr, &g_back[i]));
    if (!ok || !D3dDraw::Add(D3D_DRAW_METER, LayerDraw, "lp1 meter") || !D3dDraw::Hooked()) {
        Log("lp1 meter: ERROR: objects 0x%08X: LP2's average stays", (unsigned)hr);
        Rel(cs);
        return false;
    }
    g_cs = cs;
    g_failed = false;
    Log("lp1 meter: LP1's average (every pixel limited before averaging) measures the exposure");
    return true;
}
}  // namespace

// window.cpp, when LP2's device exists
void Lp1MeterAttachDevice(IDXGISwapChain* sc) {
    if (g_dev || !sc || FAILED(sc->GetDevice(__uuidof(ID3D11Device), (void**)&g_dev)) || !g_dev) return;
    g_dev->GetImmediateContext(&g_ctx);
    D3dHooksAttach(sc);
}

// Game thread, each frame: scale (picture -> LP1's units) and LP1's limits; returns LP1's average of a recent frame, < 0 =
// none yet. scale <= 0: off.
float Lp1Meter(float scale, float lo, float hi) {
    if (scale <= 0.f || !Make()) { g_active = false; g_mean = -1.f; return -1.f; }
    g_k = scale; g_lo = lo; g_hi = hi;
    g_active = true;
    return g_mean;
}
unsigned Lp1MeterCount() { return g_count; }
