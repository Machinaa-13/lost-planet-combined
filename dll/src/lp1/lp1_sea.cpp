// Look7 2026-12-22: LP1's water shading on our converted sea (parity s104-VI02 / VI09).
//
// Why: LP1's OceanWater pixel shader (shader10.arc XfWater) mixes the water's own colour with a reflection of the sky by
// view angle, per pixel: weight = 1 - sat((1 + N.V)^5 x F.x + F.y), N = the sum of three octaves of its wave map. Our sea
// is an unlit plane with ONE view baked into its base map, whitened with distance through the mip levels (Lumen14). Mips
// follow the screen resolution, not the view, so at 2560x720 the sea 120 m out was luma 197 where LP1 has 253, and worse
// the higher the resolution. This draws the same plane with LP1's formula instead.
//
// How: ID3D11DeviceContext::DrawIndexed is hooked once a stage with lpc\<stage>\env\sea.txt is loaded (stage_mod.py writes
// it and sea_waves.bin, LP1's 256 x 256 wave map). Our plane is the only draw with 768 indices and a 1024 x 1024 BC1 map in
// t0; for it only, LP2's pixel shader is swapped for ours around the call. The world position comes from SV_Position and
// LP2's own CBViewProjection (VS b0), so any camera works; LP2's fog (CBFog b5, tFogTable t1) and HDR encode (b0) stay.
//
// [LP1Look] SeaShader=1 (default; 0 = the baked map as before). Door: sea.on (live), sea.draws; sea.txt is read again when
// sea.on is written.
#include "../lpc.h"
#include <atomic>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <string>
#include <vector>

namespace {
constexpr int kWave = 256;
struct Params {              // = cbuffer Sea (b10), 16-byte rows
    float view[4];           // viewport x, y, 1 / width, 1 / height
    float plane[4];          // x0, z0, sea height, bump
    float tile[4];           // repeats per cm x / z, scroll u, v
    float fres[4];           // F.x, F.y, horizon band width, rim gain
    float deep[4], shallow[4], sky[4], low[4];
};
const char* kHlsl = R"(
cbuffer CBHDRFactor : register(b0) { float encode; };
cbuffer CBFog : register(b5) { float3 fogColor; float fogDensity; float fogHStart, fogHInv, fogStart, fogInv; };
cbuffer Sea : register(b10) { float4 view, plane_, tile, fres, deep, shallow, sky, low; };
cbuffer CBViewProjection : register(b11) { float4 M0, M1, M2, M3; };   // clip = x M0 + y M1 + z M2 + M3
Texture1D fogTable : register(t1);  SamplerState linClamp : register(s1);
Texture2D waves : register(t10);    SamplerState wrap : register(s10);
float3 oct(float2 uv) {
    float2 n = (waves.Sample(wrap, uv).xy - float2(0.517647, 0.509804)) * 2;
    return float3(n, sqrt(max(0, 1 - dot(n, n))));
}
float4 main(float4 pos : SV_Position) : SV_Target {
    float2 q = (pos.xy - view.xy) * view.zw * float2(2, -2) + float2(-1, 1);
    float y = plane_.z;
    // the plane point under this pixel: two linear equations in x, z
    float2 a = float2(M0.x - q.x * M0.w, M0.y - q.y * M0.w), c = float2(M2.x - q.x * M2.w, M2.y - q.y * M2.w);
    float2 b = -float2(y * (M1.x - q.x * M1.w) + M3.x - q.x * M3.w, y * (M1.y - q.y * M1.w) + M3.y - q.y * M3.w);
    float det = a.x * c.y - a.y * c.x;
    float2 xz = float2(b.x * c.y - b.y * c.x, a.x * b.y - a.y * b.x) / det;
    // the eye: clip x = y = w = 0
    float3 cx = float3(M0.x, M1.x, M2.x), cy = float3(M0.y, M1.y, M2.y), cw = float3(M0.w, M1.w, M2.w);
    float3 eye = -(M3.x * cross(cy, cw) + M3.y * cross(cw, cx) + M3.w * cross(cx, cy)) / dot(cx, cross(cy, cw));
    float2 uv = (xz - plane_.xy) * tile.xy;
    float3 s = oct(uv + tile.zw) + oct(uv * 2 + tile.zw * 4) + oct(uv * 4 + tile.zw * 8);
    float3 N = normalize(float3(s.x * plane_.w, s.z, s.y * plane_.w));
    float3 V = normalize(eye - float3(xz.x, y, xz.y));
    float nv = dot(N, V);
    float3 R = 2 * nv * N - V;
    float w = 1 - saturate(pow(1 + max(nv, -1), 5) * fres.x + fres.y);
    float up = R.y - low.w;   // low.w = the skyline: how high dark buildings stand around this water (0 = open sea)
    float t = smoothstep(-fres.z, fres.z, up);
    float rim = fres.w * exp(-pow((up - fres.z) / (2 * fres.z), 2));
    float3 refl = lerp(low.rgb, sky.rgb, t) * (1 + rim);
    float3 body = lerp(deep.rgb, shallow.rgb, saturate(1 - nv));
    float3 col = lerp(body, refl, w);
    float4 f = fogTable.SampleLevel(linClamp, (pos.w - fogStart) * fogInv, 0);
    col = col * (1 - f.w) + f.rgb * fogColor * f.w;
    return float4(col * encode, 1);
}
)";
using DrawIndexed_t = void(STDMETHODCALLTYPE*)(ID3D11DeviceContext*, UINT, UINT, INT);
DrawIndexed_t oDrawIndexed = nullptr;
ID3D11Device* g_dev;
ID3D11DeviceContext* g_ctx;
ID3D11PixelShader* g_ps;
ID3D11ShaderResourceView* g_srv;
ID3D11SamplerState* g_smp;
ID3D11Buffer* g_cb;
SRWLOCK g_lock = SRWLOCK_INIT;      // g_p
Params g_p;
float g_speed[2];
std::atomic<bool> g_ready{false};   // everything below is made and this stage has a sea
std::atomic<int> g_on{1};
std::atomic<unsigned> g_draws{0};
std::string g_stage;
bool g_reload;

template <class T> void Rel(T*& p) { if (p) { p->Release(); p = nullptr; } }

bool IsSea(ID3D11DeviceContext* c) {
    ID3D11ShaderResourceView* v = nullptr;
    c->PSGetShaderResources(0, 1, &v);
    if (!v) return false;
    ID3D11Resource* r = nullptr;
    v->GetResource(&r);
    v->Release();
    ID3D11Texture2D* t = nullptr;
    bool ok = false;
    if (r && SUCCEEDED(r->QueryInterface(__uuidof(ID3D11Texture2D), (void**)&t)) && t) {
        D3D11_TEXTURE2D_DESC d;
        t->GetDesc(&d);
        ok = d.Width == 1024 && d.Height == 1024 && d.Format == DXGI_FORMAT_BC1_UNORM;
        t->Release();
    }
    if (r) r->Release();
    return ok;
}

void STDMETHODCALLTYPE hkDrawIndexed(ID3D11DeviceContext* c, UINT n, UINT start, INT base) {
    if (n != 768 || !g_ready || !g_on || c != g_ctx) return oDrawIndexed(c, n, start, base);
    ID3D11PixelShader* ps = nullptr;
    ID3D11ClassInstance* ci[8] = {};
    UINT nci = 8;
    c->PSGetShader(&ps, ci, &nci);
    ID3D11Buffer* vp = nullptr;
    c->VSGetConstantBuffers(0, 1, &vp);
    UINT nv = 1;
    D3D11_VIEWPORT v{};
    c->RSGetViewports(&nv, &v);
    D3D11_MAPPED_SUBRESOURCE m;
    if (ps && vp && nv && v.Width > 0 && v.Height > 0 && IsSea(c) && SUCCEEDED(c->Map(g_cb, 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
        AcquireSRWLockShared(&g_lock);   // held over the draw: g_srv must not be replaced under it
        Params p = g_p;
        p.view[0] = v.TopLeftX; p.view[1] = v.TopLeftY; p.view[2] = 1.f / v.Width; p.view[3] = 1.f / v.Height;
        memcpy(m.pData, &p, sizeof p);
        c->Unmap(g_cb, 0);
        ID3D11Buffer *ob[2] = {}, *nb[2] = {g_cb, vp};
        ID3D11ShaderResourceView* os = nullptr;
        ID3D11SamplerState* osm = nullptr;
        c->PSGetConstantBuffers(10, 2, ob);
        c->PSGetShaderResources(10, 1, &os);
        c->PSGetSamplers(10, 1, &osm);
        c->PSSetConstantBuffers(10, 2, nb);
        c->PSSetShaderResources(10, 1, &g_srv);
        c->PSSetSamplers(10, 1, &g_smp);
        c->PSSetShader(g_ps, nullptr, 0);
        oDrawIndexed(c, n, start, base);
        ReleaseSRWLockShared(&g_lock);
        c->PSSetShader(ps, ci, nci);
        c->PSSetConstantBuffers(10, 2, ob);
        c->PSSetShaderResources(10, 1, &os);
        c->PSSetSamplers(10, 1, &osm);
        Rel(ob[0]); Rel(ob[1]); Rel(os); Rel(osm);
        g_draws++;
    } else {
        oDrawIndexed(c, n, start, base);
    }
    Rel(ps); Rel(vp);
    for (UINT i = 0; i < nci && i < 8; i++) Rel(ci[i]);
}

bool ReadParams(const std::wstring& dir, Params* p, float speed[2]) {
    FILE* f = _wfopen((dir + L"sea.txt").c_str(), L"rb");
    if (!f) return false;
    char line[256];
    int got = 0;
    while (fgets(line, sizeof line, f)) {
        char k[16];
        float v[4] = {};
        int n = sscanf_s(line, "%15s %f %f %f %f", k, (unsigned)sizeof k, &v[0], &v[1], &v[2], &v[3]) - 1;
        std::string s = k;
        if (s == "plane" && n == 4) { memcpy(p->plane, v, 16); got |= 1; }          // x0 z0 height bump
        else if (s == "tile" && n == 2) { p->tile[0] = v[0]; p->tile[1] = v[1]; got |= 2; }
        else if (s == "speed" && n == 2) { speed[0] = v[0]; speed[1] = v[1]; }
        else if (s == "fresnel" && n == 4 && v[2] > 0.f) { memcpy(p->fres, v, 16); got |= 4; }
        else if (s == "deep" && n == 3) { memcpy(p->deep, v, 12); got |= 8; }
        else if (s == "shallow" && n == 3) { memcpy(p->shallow, v, 12); got |= 16; }
        else if (s == "sky" && n == 3) { memcpy(p->sky, v, 12); got |= 32; }
        else if (s == "low" && (n == 3 || n == 4)) { memcpy(p->low, v, 16); got |= 64; }   // 4th: skyline (Look9 2026-12-24)
    }
    fclose(f);
    return got == 127;
}

// the wave map with a full mip chain (its two normal channels averaged: far water flattens, as LP1's own mips do)
bool MakeWaves(const std::wstring& dir) {
    Rel(g_srv);
    std::vector<BYTE> px(kWave * kWave * 2);
    FILE* f = _wfopen((dir + L"sea_waves.bin").c_str(), L"rb");
    if (!f) return false;
    size_t n = fread(px.data(), 1, px.size(), f);
    fclose(f);
    if (n != px.size()) return false;
    std::vector<std::vector<BYTE>> lv{px};
    for (int w = kWave; w > 1; w /= 2) {
        const auto& s = lv.back();
        int h = w / 2;
        std::vector<BYTE> d(h * h * 2);
        for (int y = 0; y < h; y++) for (int x = 0; x < h; x++) for (int c = 0; c < 2; c++) {
            const BYTE* a = &s[(2 * y * w + 2 * x) * 2 + c];
            d[(y * h + x) * 2 + c] = (BYTE)((a[0] + a[2] + a[2 * w] + a[2 * w + 2] + 2) / 4);
        }
        lv.push_back(std::move(d));
    }
    std::vector<D3D11_SUBRESOURCE_DATA> sd;
    for (size_t i = 0; i < lv.size(); i++) sd.push_back({lv[i].data(), (UINT)((kWave >> i) * 2), 0});
    D3D11_TEXTURE2D_DESC td{kWave, kWave, (UINT)lv.size(), 1, DXGI_FORMAT_R8G8_UNORM, {1, 0}, D3D11_USAGE_IMMUTABLE,
                            D3D11_BIND_SHADER_RESOURCE, 0, 0};
    ID3D11Texture2D* t = nullptr;
    if (FAILED(g_dev->CreateTexture2D(&td, sd.data(), &t)) || !t) return false;
    HRESULT hr = g_dev->CreateShaderResourceView(t, nullptr, &g_srv);
    t->Release();
    return SUCCEEDED(hr);
}

bool MakeShared() {
    if (g_ps) return true;
    ID3DBlob *b = nullptr, *e = nullptr;
    HRESULT hr = D3DCompile(kHlsl, strlen(kHlsl), "lp1_sea", nullptr, nullptr, "main", "ps_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &b, &e);
    if (FAILED(hr)) { Log("lp1 sea: ERROR: shader: %s", e ? (const char*)e->GetBufferPointer() : "?"); Rel(e); return false; }
    Rel(e);
    hr = g_dev->CreatePixelShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &g_ps);
    b->Release();
    D3D11_BUFFER_DESC bd{sizeof(Params), D3D11_USAGE_DYNAMIC, D3D11_BIND_CONSTANT_BUFFER, D3D11_CPU_ACCESS_WRITE, 0, 0};
    D3D11_SAMPLER_DESC sd{};
    sd.Filter = D3D11_FILTER_ANISOTROPIC; sd.MaxAnisotropy = 8; sd.MaxLOD = D3D11_FLOAT32_MAX;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_WRAP; sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
    if (FAILED(hr) || FAILED(g_dev->CreateBuffer(&bd, nullptr, &g_cb)) || FAILED(g_dev->CreateSamplerState(&sd, &g_smp)) ||
        !HookCode((*(void***)g_ctx)[12], (void*)hkDrawIndexed, (void**)&oDrawIndexed, "ID3D11DeviceContext::DrawIndexed (LP1 sea)")) {
        Log("lp1 sea: ERROR: shader objects 0x%08X: the baked sea stays", (unsigned)hr);
        Rel(g_ps);
        return false;
    }
    return true;
}
}  // namespace

// window.cpp, when LP2's device exists
void Lp1SeaAttachDevice(IDXGISwapChain* sc) {
    g_on = GetPrivateProfileIntW(L"LP1Look", L"SeaShader", 1, (g_gameDir + L"\\LPC.ini").c_str()) != 0;
    if (g_dev || !sc || FAILED(sc->GetDevice(__uuidof(ID3D11Device), (void**)&g_dev)) || !g_dev) return;
    g_dev->GetImmediateContext(&g_ctx);
}

// lp1_interior.cpp Ocean(), game thread, each frame: the loaded stage, whether its sea was found, LP1's water time
void Lp1SeaFrame(const std::string& stage, bool found, float seconds) {
    if (!g_dev || !g_ctx) return;
    if (!found) { g_ready = false; g_stage.clear(); return; }
    if (stage != g_stage || g_reload) {
        g_ready = false; g_reload = false; g_stage = stage;
        std::wstring dir = g_gameDir + L"\\nativePC\\lpc\\" + std::wstring(stage.begin(), stage.end()) + L"\\env\\";
        Params p{};
        float sp[2] = {};
        if (!ReadParams(dir, &p, sp)) { Log("lp1 sea: %s: no env\\sea.txt: the baked sea", stage.c_str()); return; }
        AcquireSRWLockExclusive(&g_lock);
        bool waves = MakeWaves(dir);
        ReleaseSRWLockExclusive(&g_lock);
        if (!waves || !MakeShared()) { Log("lp1 sea: %s: no wave map or shader: the baked sea", stage.c_str()); return; }
        AcquireSRWLockExclusive(&g_lock);
        g_p = p; g_speed[0] = sp[0]; g_speed[1] = sp[1];
        ReleaseSRWLockExclusive(&g_lock);
        g_ready = true;
        Log("lp1 sea: %s: LP1's water shader draws the sea ([LP1Look] SeaShader=%d)", stage.c_str(), g_on.load());
    }
    if (!g_ready) return;
    float T = fmodf(seconds, 100.f);   // LP1: frac(time x 0.01) x 100
    AcquireSRWLockExclusive(&g_lock);
    g_p.tile[2] = T * g_speed[0]; g_p.tile[3] = T * g_speed[1];
    ReleaseSRWLockExclusive(&g_lock);
}

bool Lp1SeaDoorGet(const char* name, double* v) {   // door fields sea.* (fields.cpp)
    std::string n = name;
    if (n == "on") *v = g_on && g_ready;
    else if (n == "draws") *v = g_draws;
    else return false;
    return true;
}
bool Lp1SeaDoorSet(double v) { g_on = v != 0; g_reload = true; return true; }
