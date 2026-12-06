// Lumen15 2026-12-03: LP2's HDR scene target as R16G16B16A16_FLOAT instead of R11G11B10_FLOAT.
//
// Why: LP2 (config.ini HDR=FLOAT) renders the scene into R11G11B10_FLOAT targets (6-bit mantissa for R / G, 5-bit for
// B). Every alpha-blended sprite is a read-modify-write of that target, and the conversion back loses up to a step per
// blend (RenderDoc pixel history at s104 r03: 23 faint core00 haze puffs, alpha 0.001-0.08, took the sky from
// (0.297, 0.305, 0.320) to (0.248, 0.258, 0.250) where the puffs themselves (shader out ~(0.2, 0.21, 0.23)) can only
// account for ~-0.027 per channel; B, with the coarser mantissa, lost twice as much as R / G). That drift is the
// "weather haze darkens the sky and tints it green" of the LP1 look (s104, s1 / r03 / r05) and dims every thin haze
// over dark ground. LP1 (DX10) has no such loss. A 16-bit float target keeps the blends exact.
//
// How: ID3D11Device::CreateTexture2D: any non-CPU-access texture created as R11G11B10_FLOAT becomes
// R16G16B16A16_FLOAT (so copies between LP2's HDR textures keep matching formats); CreateRenderTargetView /
// CreateShaderResourceView / CreateUnorderedAccessView descs that still name R11G11B10 on such a texture get the new
// format. [Display] HdrFloat16=1 (default; 0 = LP2's own R11G11B10). Read at device creation (restart to change).
// Memory: the scene / bloom targets take 8 bytes a pixel instead of 4 (5120x1440: ~30 MB more per full-size target).
#include "lpc.h"
#include "d3d11hooks.h"
#include <d3d11.h>

// Lumen16 2026-12-03: the hooks are layers in d3d11hooks.cpp (one MinHook per device method, shared with
// dev\spikewatch.cpp's timing). These are REWRITE layers: they change the desc before the inner layers and D3D11 run.
namespace {
volatile LONG g_converted, g_views;
bool g_on;

constexpr DXGI_FORMAT kFrom = DXGI_FORMAT_R11G11B10_FLOAT;
constexpr DXGI_FORMAT kTo = DXGI_FORMAT_R16G16B16A16_FLOAT;

// the view names R11G11B10 but its texture is one we made 16-bit
bool Promoted(ID3D11Resource* r) {
    if (!r) return false;
    ID3D11Texture2D* t = nullptr;
    if (FAILED(r->QueryInterface(__uuidof(ID3D11Texture2D), (void**)&t)) || !t) return false;
    D3D11_TEXTURE2D_DESC d{};
    t->GetDesc(&d);
    t->Release();
    return d.Format == kTo;
}

HRESULT LayerTex(const D3dCreateTexture2D::Next& next, ID3D11Device* dev, const D3D11_TEXTURE2D_DESC* desc,
                 const D3D11_SUBRESOURCE_DATA* init, ID3D11Texture2D** out) {
    if (desc && desc->Format == kFrom && !desc->CPUAccessFlags && desc->Usage != D3D11_USAGE_STAGING && !init) {
        D3D11_TEXTURE2D_DESC d = *desc;
        d.Format = kTo;
        HRESULT hr = next(dev, &d, init, out);
        if (SUCCEEDED(hr)) {
            LONG n = InterlockedIncrement(&g_converted);
            if (n <= 16)
                Log("hdr16: %ux%u R11G11B10_FLOAT -> R16G16B16A16_FLOAT (bind 0x%X, #%ld)", d.Width, d.Height, d.BindFlags, n);
            return hr;
        }
        Log("hdr16: %ux%u as R16G16B16A16_FLOAT failed 0x%08lX: LP2's R11G11B10 kept", d.Width, d.Height, hr);
    }
    return next(dev, desc, init, out);
}

HRESULT LayerSrv(const D3dCreateSrv::Next& next, ID3D11Device* dev, ID3D11Resource* r,
                 const D3D11_SHADER_RESOURCE_VIEW_DESC* desc, ID3D11ShaderResourceView** out) {
    if (desc && desc->Format == kFrom && Promoted(r)) {
        D3D11_SHADER_RESOURCE_VIEW_DESC d = *desc;
        d.Format = kTo;
        InterlockedIncrement(&g_views);
        return next(dev, r, &d, out);
    }
    return next(dev, r, desc, out);
}

HRESULT LayerUav(const D3dCreateUav::Next& next, ID3D11Device* dev, ID3D11Resource* r,
                 const D3D11_UNORDERED_ACCESS_VIEW_DESC* desc, ID3D11UnorderedAccessView** out) {
    if (desc && desc->Format == kFrom && Promoted(r)) {
        D3D11_UNORDERED_ACCESS_VIEW_DESC d = *desc;
        d.Format = kTo;
        InterlockedIncrement(&g_views);
        return next(dev, r, &d, out);
    }
    return next(dev, r, desc, out);
}

HRESULT LayerRtv(const D3dCreateRtv::Next& next, ID3D11Device* dev, ID3D11Resource* r,
                 const D3D11_RENDER_TARGET_VIEW_DESC* desc, ID3D11RenderTargetView** out) {
    if (desc && desc->Format == kFrom && Promoted(r)) {
        D3D11_RENDER_TARGET_VIEW_DESC d = *desc;
        d.Format = kTo;
        InterlockedIncrement(&g_views);
        return next(dev, r, &d, out);
    }
    return next(dev, r, desc, out);
}
}  // namespace

// window.cpp calls this right after LP2's device exists (before LP2 creates its render targets). Order against
// SpikeAttachDevice doesn't matter: the layers are ordered by D3D_LAYER_* in d3d11hooks.
void Hdr16AttachDevice(IDXGISwapChain* sc) {
    static bool done = false;
    if (done || !sc) return;
    done = true;
    if (!GetPrivateProfileIntW(L"Display", L"HdrFloat16", 1, (g_gameDir + L"\\LPC.ini").c_str())) {
        Log("hdr16: off ([Display] HdrFloat16=0): LP2's R11G11B10_FLOAT scene targets");
        return;
    }
    bool ok = D3dCreateTexture2D::Add(D3D_LAYER_REWRITE, LayerTex, "hdr16");
    ok = D3dCreateSrv::Add(D3D_LAYER_REWRITE, LayerSrv, "hdr16") && ok;
    ok = D3dCreateUav::Add(D3D_LAYER_REWRITE, LayerUav, "hdr16") && ok;
    ok = D3dCreateRtv::Add(D3D_LAYER_REWRITE, LayerRtv, "hdr16") && ok;
    D3dHooksAttach(sc);
    g_on = ok;
    Log("hdr16: %s ([Display] HdrFloat16=1: R11G11B10_FLOAT scene targets become R16G16B16A16_FLOAT)",
        ok ? "on" : "WARNING: a d3d11 hooks layer could not be added");
}

// door / status: how many textures / views were changed so far
long Hdr16Converted() { return g_converted; }

// door fields hdr16.on / hdr16.textures / hdr16.views (fields.cpp)
bool Hdr16DoorGet(const char* name, double* v) {
    std::string n = name;
    if (n == "on") *v = g_on ? 1 : 0;
    else if (n == "textures") *v = g_converted;
    else if (n == "views") *v = g_views;
    else return false;
    return true;
}
