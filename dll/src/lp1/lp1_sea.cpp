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
// Look9 2026-12-24 (Mission 2: s102 s105 s106): LP1 mirrors a cube it renders live, so the town stands in the water. Ours traces the
// reflected ray through a top view of the scenery, env\\sea_map.bin (lp1_ocean_tex.sea_map: lowest and highest geometry and wall colour per cell).
// No file = open sea (s104): sky above, `low` below.
//
// [LP1Look] SeaShader=1 (default; 0 = the baked map as before). Door: sea.on (live), sea.draws; sea.txt is read again when
// sea.on is written.
#include "../lpc.h"
#include <algorithm>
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
    float map[4];            // scenery map: x0, z0, 1 / width, 1 / depth (0 = none)
    float far_[4];           // highest point above the water, then LP1's fog on what is mirrored: start, 1 / length, amount
};
const char* kHlsl = R"(
cbuffer CBHDRFactor : register(b0) { float encode; };
cbuffer CBFog : register(b5) { float3 fogColor; float fogDensity; float fogHStart, fogHInv, fogStart, fogInv; };
cbuffer Sea : register(b10) { float4 view, plane_, tile, fres, deep, shallow, sky, low, map, far_; };
cbuffer CBViewProjection : register(b11) { float4 M0, M1, M2, M3; };   // clip = x M0 + y M1 + z M2 + M3
Texture1D fogTable : register(t1);  SamplerState linClamp : register(s1);
Texture2D waves : register(t10);    SamplerState wrap : register(s10);
Texture2D<float2> scenery : register(t11);  Texture2D<float4> walls : register(t12);
// what the ray from the water meets: its colour, distance (cm) in w, -1 = the sky. Steps grow with the distance (35 cm first, 110 cm at
// 30 m, 710 m after 160; with 48 coarse ones thin things showed as dashes)
float4 hit(float2 xz, float3 R) {
    uint w, h; scenery.GetDimensions(w, h);
    float d = 0, y = 0, st = 35;
    bool roof = true;   // water seen under a deck or a ground: what covers this spot is not in the ray's way
    [loop] for (int i = 0; i < 160; i++) {
        float d1 = d + st, y1 = R.y * d1;
        float2 c = (xz + R.xz * (d + 0.5 * st) - map.xy) * map.zw;
        if (y > far_.x || any(c != saturate(c))) break;
        float2 g = scenery.Load(int3(c * float2(w, h), 0));
        bool in_ = y1 >= g.x && y <= g.y;
        roof = roof && in_;
        if (in_ && !roof) { float3 k = walls.SampleLevel(linClamp, c, 0).rgb; return float4(k * k, d + 0.5 * st); }
        d = d1; y = y1; st = st * 1.025;
    }
    return float4(0, 0, 0, -1);
}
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
    float t = smoothstep(-fres.z, fres.z, R.y);
    float rim = fres.w * exp(-pow((R.y - fres.z) / (2 * fres.z), 2));
    float3 refl = lerp(low.rgb, sky.rgb, t) * (1 + rim);
    [branch] if (map.z > 0) {
        float4 h = R.y > 0 ? hit(xz, R) : float4(0, 0, 0, 0);
        if (h.w >= 0) refl = lerp(low.rgb + h.rgb * low.w, sky.rgb, saturate((h.w - far_.y) * far_.z) * far_.w);   // low.w = the walls' gain
    }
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
ID3D11ShaderResourceView *g_map, *g_walls;    // null = no scenery map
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
// what the water costs on the graphics card (door sea.gpuMs, read = start measuring, then the median of the last 64 draws)
std::atomic<bool> g_time{false};
ID3D11Query* g_q[3];                // disjoint, before, after (render thread)
bool g_pending;
std::atomic<float> g_ms[64];
std::atomic<unsigned> g_msN{0};

template <class T> void Rel(T*& p) { if (p) { p->Release(); p = nullptr; } }

bool TimeBegin(ID3D11DeviceContext* c) {
    if (!g_time) return false;
    if (!g_q[0]) {
        D3D11_QUERY_DESC a{D3D11_QUERY_TIMESTAMP_DISJOINT, 0}, b{D3D11_QUERY_TIMESTAMP, 0};
        if (FAILED(g_dev->CreateQuery(&a, &g_q[0])) || FAILED(g_dev->CreateQuery(&b, &g_q[1])) || FAILED(g_dev->CreateQuery(&b, &g_q[2]))) {
            for (auto*& q : g_q) Rel(q);
            g_time = false;
            return false;
        }
    }
    if (g_pending) {
        D3D11_QUERY_DATA_TIMESTAMP_DISJOINT d;
        UINT64 t0, t1;
        if (c->GetData(g_q[0], &d, sizeof d, D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK || c->GetData(g_q[1], &t0, 8, D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK ||
            c->GetData(g_q[2], &t1, 8, D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK) return false;
        g_pending = false;
        if (!d.Disjoint && d.Frequency && t1 >= t0) g_ms[g_msN++ % 64] = (float)((t1 - t0) * 1000.0 / d.Frequency);
    }
    c->Begin(g_q[0]);
    c->End(g_q[1]);
    return true;
}

void TimeEnd(ID3D11DeviceContext* c) {
    c->End(g_q[2]);
    c->End(g_q[0]);
    g_pending = true;
}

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
        ID3D11ShaderResourceView *os[3] = {}, *ns[3] = {g_srv, g_map, g_walls};
        ID3D11SamplerState* osm = nullptr;
        c->PSGetConstantBuffers(10, 2, ob);
        c->PSGetShaderResources(10, 3, os);
        c->PSGetSamplers(10, 1, &osm);
        c->PSSetConstantBuffers(10, 2, nb);
        c->PSSetShaderResources(10, 3, ns);
        c->PSSetSamplers(10, 1, &g_smp);
        c->PSSetShader(g_ps, nullptr, 0);
        bool timed = TimeBegin(c);
        oDrawIndexed(c, n, start, base);
        if (timed) TimeEnd(c);
        ReleaseSRWLockShared(&g_lock);
        c->PSSetShader(ps, ci, nci);
        c->PSSetConstantBuffers(10, 2, ob);
        c->PSSetShaderResources(10, 3, os);
        c->PSSetSamplers(10, 1, &osm);
        Rel(ob[0]); Rel(ob[1]); Rel(os[0]); Rel(os[1]); Rel(os[2]); Rel(osm);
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
        else if (s == "low" && n == 3) { memcpy(p->low, v, 12); got |= 64; }
        else if (s == "wall" && n == 1) p->low[3] = v[0];
        else if (s == "haze" && n == 3 && v[1] > v[0]) { p->far_[1] = v[0]; p->far_[2] = 1 / (v[1] - v[0]); p->far_[3] = v[2]; }
    }
    fclose(f);
    return got == 127;
}

// env\sea_map.bin (lp1_ocean_tex.sea_map); no file or a broken one = no map
void MakeMap(const std::wstring& dir, Params* p) {
    Rel(g_map); Rel(g_walls);
    memset(p->map, 0, sizeof p->map);
    FILE* f = _wfopen((dir + L"sea_map.bin").c_str(), L"rb");
    if (!f) return;
    struct { char magic[4]; UINT size; float x0, z0, iw, id, top; } h{};
    std::vector<BYTE> px;
    bool ok = fread(&h, sizeof h, 1, f) == 1 && !memcmp(h.magic, "SEA2", 4) && h.size >= 16 && h.size <= 4096 && h.iw > 0 && h.id > 0;
    if (ok) { px.resize((size_t)h.size * h.size * 8); ok = fread(px.data(), 1, px.size(), f) == px.size(); }
    fclose(f);
    if (ok) {
        for (int i = 0; i < 2 && ok; i++) {     // heights, then colours
            D3D11_SUBRESOURCE_DATA sd{px.data() + (size_t)i * h.size * h.size * 4, h.size * 4, 0};
            D3D11_TEXTURE2D_DESC td{h.size, h.size, 1, 1, i ? DXGI_FORMAT_R8G8B8A8_UNORM : DXGI_FORMAT_R16G16_FLOAT, {1, 0},
                                    D3D11_USAGE_IMMUTABLE, D3D11_BIND_SHADER_RESOURCE, 0, 0};
            ID3D11Texture2D* t = nullptr;
            ok = SUCCEEDED(g_dev->CreateTexture2D(&td, &sd, &t)) && t &&
                 SUCCEEDED(g_dev->CreateShaderResourceView(t, nullptr, i ? &g_walls : &g_map));
            Rel(t);
        }
    }
    if (!ok) { Rel(g_map); Rel(g_walls); Log("lp1 sea: ERROR: env\\sea_map.bin not usable: no scenery in the water"); return; }
    p->map[0] = h.x0; p->map[1] = h.z0; p->map[2] = h.iw; p->map[3] = h.id; p->far_[0] = h.top;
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
        MakeMap(dir, &p);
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
    else if (n == "gpuMs") {
        unsigned k = min(g_msN.load(), 64u);
        std::vector<float> m;
        for (unsigned i = 0; i < k; i++) m.push_back(g_ms[i]);
        std::sort(m.begin(), m.end());
        *v = k ? m[k / 2] : -1;
        g_time = true;
    }
    else return false;
    return true;
}
bool Lp1SeaDoorSet(double v) { g_on = v != 0; g_reload = true; return true; }
