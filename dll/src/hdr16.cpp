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
#include "MinHook.h"
#include <d3d11.h>

namespace {
typedef HRESULT(STDMETHODCALLTYPE* CTex_t)(ID3D11Device*, const D3D11_TEXTURE2D_DESC*, const D3D11_SUBRESOURCE_DATA*,
                                           ID3D11Texture2D**);
typedef HRESULT(STDMETHODCALLTYPE* CSrv_t)(ID3D11Device*, ID3D11Resource*, const D3D11_SHADER_RESOURCE_VIEW_DESC*,
                                           ID3D11ShaderResourceView**);
typedef HRESULT(STDMETHODCALLTYPE* CUav_t)(ID3D11Device*, ID3D11Resource*, const D3D11_UNORDERED_ACCESS_VIEW_DESC*,
                                           ID3D11UnorderedAccessView**);
typedef HRESULT(STDMETHODCALLTYPE* CRtv_t)(ID3D11Device*, ID3D11Resource*, const D3D11_RENDER_TARGET_VIEW_DESC*,
                                           ID3D11RenderTargetView**);
CTex_t oCTex;
CSrv_t oCSrv;
CUav_t oCUav;
CRtv_t oCRtv;
volatile LONG g_converted, g_views;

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

HRESULT STDMETHODCALLTYPE hkCTex(ID3D11Device* dev, const D3D11_TEXTURE2D_DESC* desc, const D3D11_SUBRESOURCE_DATA* init,
                                 ID3D11Texture2D** out) {
    if (desc && desc->Format == kFrom && !desc->CPUAccessFlags && desc->Usage != D3D11_USAGE_STAGING && !init) {
        D3D11_TEXTURE2D_DESC d = *desc;
        d.Format = kTo;
        HRESULT hr = oCTex(dev, &d, init, out);
        if (SUCCEEDED(hr)) {
            LONG n = InterlockedIncrement(&g_converted);
            if (n <= 16)
                Log("hdr16: %ux%u R11G11B10_FLOAT -> R16G16B16A16_FLOAT (bind 0x%X, #%ld)", d.Width, d.Height, d.BindFlags, n);
            return hr;
        }
        Log("hdr16: %ux%u as R16G16B16A16_FLOAT failed 0x%08lX: LP2's R11G11B10 kept", d.Width, d.Height, hr);
    }
    return oCTex(dev, desc, init, out);
}

HRESULT STDMETHODCALLTYPE hkCSrv(ID3D11Device* dev, ID3D11Resource* r, const D3D11_SHADER_RESOURCE_VIEW_DESC* desc,
                                 ID3D11ShaderResourceView** out) {
    if (desc && desc->Format == kFrom && Promoted(r)) {
        D3D11_SHADER_RESOURCE_VIEW_DESC d = *desc;
        d.Format = kTo;
        InterlockedIncrement(&g_views);
        return oCSrv(dev, r, &d, out);
    }
    return oCSrv(dev, r, desc, out);
}

HRESULT STDMETHODCALLTYPE hkCUav(ID3D11Device* dev, ID3D11Resource* r, const D3D11_UNORDERED_ACCESS_VIEW_DESC* desc,
                                 ID3D11UnorderedAccessView** out) {
    if (desc && desc->Format == kFrom && Promoted(r)) {
        D3D11_UNORDERED_ACCESS_VIEW_DESC d = *desc;
        d.Format = kTo;
        InterlockedIncrement(&g_views);
        return oCUav(dev, r, &d, out);
    }
    return oCUav(dev, r, desc, out);
}

HRESULT STDMETHODCALLTYPE hkCRtv(ID3D11Device* dev, ID3D11Resource* r, const D3D11_RENDER_TARGET_VIEW_DESC* desc,
                                 ID3D11RenderTargetView** out) {
    if (desc && desc->Format == kFrom && Promoted(r)) {
        D3D11_RENDER_TARGET_VIEW_DESC d = *desc;
        d.Format = kTo;
        InterlockedIncrement(&g_views);
        return oCRtv(dev, r, &d, out);
    }
    return oCRtv(dev, r, desc, out);
}
}  // namespace

// window.cpp calls this right after LP2's device exists (before LP2 creates its render targets). Hooks the device's
// vtable entries before dev\spikewatch.cpp would (with [Dev] SpikeWatch=1 its CreateTexture2D / CreateShaderResourceView
// counters then stay off: one MinHook per target).
void Hdr16AttachDevice(IDXGISwapChain* sc) {
    static bool done = false;
    if (done || !sc) return;
    done = true;
    if (!GetPrivateProfileIntW(L"Display", L"HdrFloat16", 1, (g_gameDir + L"\\LPC.ini").c_str())) {
        Log("hdr16: off ([Display] HdrFloat16=0): LP2's R11G11B10_FLOAT scene targets");
        return;
    }
    ID3D11Device* dev = nullptr;
    if (FAILED(sc->GetDevice(__uuidof(ID3D11Device), (void**)&dev)) || !dev) {
        Log("hdr16: no device");
        return;
    }
    void** vt = *(void***)dev;
    bool ok = HookCode(vt[5], (void*)hkCTex, (void**)&oCTex, "ID3D11Device::CreateTexture2D (hdr16)");
    ok = HookCode(vt[7], (void*)hkCSrv, (void**)&oCSrv, "ID3D11Device::CreateShaderResourceView (hdr16)") && ok;
    ok = HookCode(vt[8], (void*)hkCUav, (void**)&oCUav, "ID3D11Device::CreateUnorderedAccessView (hdr16)") && ok;
    ok = HookCode(vt[9], (void*)hkCRtv, (void**)&oCRtv, "ID3D11Device::CreateRenderTargetView (hdr16)") && ok;
    dev->Release();
    Log("hdr16: %s ([Display] HdrFloat16=1: R11G11B10_FLOAT scene targets become R16G16B16A16_FLOAT)",
        ok ? "on" : "WARNING: a device hook failed");
}

// door / status: how many textures / views were changed so far
long Hdr16Converted() { return g_converted; }
