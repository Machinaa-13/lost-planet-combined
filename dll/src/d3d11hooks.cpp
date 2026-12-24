// Lumen16 2026-12-03: one MinHook per ID3D11Device method, layers from any module (d3d11hooks.h has the why / how).
#include "lpc.h"
#include "d3d11hooks.h"
#include <string>

namespace {
SRWLOCK g_lock = SRWLOCK_INIT;
void** g_vt = nullptr;        // the device's vtable (set by the first D3dHooksAttach)
ID3D11DeviceContext* g_ctx = nullptr;  // the immediate context (its vtable is read when a hook goes in)
constexpr int kSlots = D3D_CONTEXT + 16;
struct Want { void* detour; void** original; bool wanted, hooked, failed; } g_want[kSlots];
volatile LONG g_hooked, g_failed;

const char* MethodName(int slot) {
    switch (slot) {
    case 3: return "CreateBuffer";
    case 4: return "CreateTexture1D";
    case 5: return "CreateTexture2D";
    case 6: return "CreateTexture3D";
    case 7: return "CreateShaderResourceView";
    case 8: return "CreateUnorderedAccessView";
    case 9: return "CreateRenderTargetView";
    case 10: return "CreateDepthStencilView";
    case 11: return "CreateInputLayout";
    case 12: return "CreateVertexShader";
    case 13: return "CreateGeometryShader";
    case 14: return "CreateGeometryShaderWithStreamOutput";
    case 15: return "CreatePixelShader";
    case D3D_CONTEXT + 13: return "Draw";
    default: return "?";
    }
}

// under g_lock
void HookSlot(int slot) {
    Want& w = g_want[slot];
    if (!g_vt || !w.wanted || w.hooked || w.failed) return;
    bool ctx = slot >= D3D_CONTEXT;
    if (ctx && !g_ctx) return;
    char what[96];
    _snprintf_s(what, _TRUNCATE, "ID3D11Device%s::%s (d3d11 hooks, slot %d)", ctx ? "Context" : "", MethodName(slot), slot & 15);
    if (HookCode(ctx ? (*(void***)g_ctx)[slot - D3D_CONTEXT] : g_vt[slot], w.detour, w.original, what)) {
        w.hooked = true;
        InterlockedIncrement(&g_hooked);
    } else {
        w.failed = true;  // HookCode logged the ERROR; the layers on this method stay idle
        InterlockedIncrement(&g_failed);
    }
}
}  // namespace

void D3dHooksLock() { AcquireSRWLockExclusive(&g_lock); }
void D3dHooksUnlock() { ReleaseSRWLockExclusive(&g_lock); }

void D3dHooksWant(int slot, void* detour, void** original) {
    if (slot < 0 || slot >= kSlots) return;
    D3dHooksLock();
    Want& w = g_want[slot];
    if (!w.wanted) { w.detour = detour; w.original = original; w.wanted = true; }
    HookSlot(slot);
    D3dHooksUnlock();
}

void D3dHooksAttach(IDXGISwapChain* sc) {
    if (!sc) return;
    D3dHooksLock();
    if (!g_vt) {
        ID3D11Device* dev = nullptr;
        if (SUCCEEDED(sc->GetDevice(__uuidof(ID3D11Device), (void**)&dev)) && dev) {
            g_vt = *(void***)dev;  // the vtable lives in d3d11.dll (or RenderDoc's layer) for the process's life
            dev->GetImmediateContext(&g_ctx);  // kept
            dev->Release();
        } else {
            Log("d3d11 hooks: no device on the swap chain");
        }
        for (int s = 0; s < kSlots; s++) HookSlot(s);
    }
    D3dHooksUnlock();
}

void D3dHooksLogChain(int slot, const char* const* who, int n) {
    std::string c;
    for (int k = 0; k < n; k++) { c += who[k]; c += " -> "; }
    Log("d3d11 hooks: %s: %sD3D11", MethodName(slot), c.c_str());
}

// door fields d3d.hooked / d3d.hookFailed / d3d.tex2dLayers / d3d.srvLayers
bool D3dHooksDoorGet(const char* name, double* v) {
    std::string n = name;
    if (n == "hooked") *v = g_hooked;
    else if (n == "hookFailed") *v = g_failed;
    else if (n == "tex2dLayers") *v = D3dCreateTexture2D::Layers();
    else if (n == "srvLayers") *v = D3dCreateSrv::Layers();
    else return false;
    return true;
}
