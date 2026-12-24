// Lumen16 2026-12-03: ONE MinHook per ID3D11Device method, shared by every module that needs to see a Create* call.
//
// Why: MinHook allows one hook per function. hdr16.cpp (format rewrite) and dev\spikewatch.cpp (timing) both hooked
// CreateTexture2D / CreateShaderResourceView: the second MH_CreateHook failed, so one of them never ran (train
// 20261203-160956 dropped team/lumen15 for it). Now both add a LAYER here; the one detour runs every layer in order.
//
// A layer has the method's own arguments plus `next`, and calls `next(dev, args...)` to run the inner layers and, last,
// D3D11 itself (it may call it with changed arguments, more than once, or not at all):
//     HRESULT MyTex(const D3dCreateTexture2D::Next& next, ID3D11Device* d, const D3D11_TEXTURE2D_DESC* desc,
//                   const D3D11_SUBRESOURCE_DATA* init, ID3D11Texture2D** out) { ...; return next(d, desc, init, out); }
//     D3dCreateTexture2D::Add(D3D_LAYER_REWRITE, MyTex, "my module");
//     D3dHooksAttach(swapChain);   // any time; idempotent (window.cpp's device creation path calls it via the modules)
// Order is by the layer's order number, outer (low) to inner (high), so registration / install order never matters:
// argument rewrites (D3D_LAYER_REWRITE) run first, measurements (D3D_LAYER_MEASURE) sit next to D3D11 and time only
// the real call. The hook on a method goes in only once a layer wants it (no layers = no hook, as before).
// Look9 2026-12-24: the same for the immediate context's Draw (D3dDraw): LP1's exposure meter and LP1's glare both watch it
// and a second MinHook on it failed (train 32). Its order numbers are D3D_DRAW_*: the meter reads the linear picture first,
// the glare (which may leave a draw out, or add its own around it) comes after. A layer's own passes call
// D3dDraw::Direct(ctx, n, start), so no layer sees them.
// Door: read d3d.* (fields.cpp); LPC.log "d3d11 hooks: <method>: <layer> -> <layer> -> D3D11".
#pragma once
#include <windows.h>
#include <d3d11.h>

enum { D3D_LAYER_REWRITE = 100, D3D_LAYER_MEASURE = 900 };
enum { D3D_DRAW_METER = 100, D3D_DRAW_GLARE = 200 };  // D3dDraw's layers, outer first
enum { D3D_CONTEXT = 16 };                            // slot number = D3D_CONTEXT + vtable slot of ID3D11DeviceContext

void D3dHooksAttach(IDXGISwapChain* sc);  // the device's vtable; hooks every method a layer is waiting for
// internal (used by the template below)
void D3dHooksWant(int slot, void* detour, void** original);  // hook now if the device is known, else at attach
void D3dHooksLogChain(int slot, const char* const* who, int n);
void D3dHooksLock();
void D3dHooksUnlock();
bool D3dHooksDoorGet(const char* name, double* v);  // door fields d3d.*

template <int Slot, class I, class R, class... A>
class D3dMethod {
public:
    static constexpr int kMax = 6;
    typedef R(STDMETHODCALLTYPE* Orig)(I*, A...);
    struct Next;
    typedef R (*Layer)(const Next& next, I* dev, A... a);
    struct Entry { int order; Layer fn; const char* who; };
    struct Snap { int n; Entry e[kMax]; };

    static inline Orig s_orig = nullptr;
    static inline Snap* volatile s_cur = nullptr;  // immutable once published (readers never lock)
    static inline Snap s_pool[kMax + 1] = {};
    static inline int s_used = 0;

    struct Next {
        const Snap* s;
        int i;
        R operator()(I* dev, A... a) const {
            if (s && i < s->n) return s->e[i].fn(Next{s, i + 1}, dev, a...);
            return s_orig(dev, a...);
        }
    };

    // Adds a layer (stable among equal orders). False = table full or the same layer twice.
    static bool Add(int order, Layer fn, const char* who) {
        D3dHooksLock();
        const Snap* cur = s_cur;
        bool ok = s_used < kMax + 1 && (!cur || cur->n < kMax);
        for (int k = 0; ok && cur && k < cur->n; k++) ok = cur->e[k].fn != fn;
        if (ok) {
            Snap* s = &s_pool[s_used++];
            int n = 0;
            bool put = false;
            for (int k = 0; cur && k < cur->n; k++) {
                if (!put && order < cur->e[k].order) { s->e[n++] = Entry{order, fn, who}; put = true; }
                s->e[n++] = cur->e[k];
            }
            if (!put) s->e[n++] = Entry{order, fn, who};
            s->n = n;
            InterlockedExchangePointer((void* volatile*)&s_cur, s);
            const char* names[kMax];
            for (int k = 0; k < n; k++) names[k] = s->e[k].who;
            D3dHooksLogChain(Slot, names, n);
        }
        D3dHooksUnlock();
        if (ok) D3dHooksWant(Slot, (void*)&Detour, (void**)&s_orig);
        return ok;
    }
    static bool Hooked() { return s_orig != nullptr; }
    static R Direct(I* dev, A... a) { return s_orig(dev, a...); }  // past every layer; only once Hooked()
    static int Layers() { const Snap* s = s_cur; return s ? s->n : 0; }

private:
    static R STDMETHODCALLTYPE Detour(I* dev, A... a) {
        const Next n{(const Snap*)s_cur, 0};
        return n(dev, a...);
    }
};

template <int Slot, class... A>
using D3dDeviceMethod = D3dMethod<Slot, ID3D11Device, HRESULT, A...>;

// ID3D11Device vtable slots (d3d11.h order)
typedef D3dDeviceMethod<3, const D3D11_BUFFER_DESC*, const D3D11_SUBRESOURCE_DATA*, ID3D11Buffer**> D3dCreateBuffer;
typedef D3dDeviceMethod<5, const D3D11_TEXTURE2D_DESC*, const D3D11_SUBRESOURCE_DATA*, ID3D11Texture2D**> D3dCreateTexture2D;
typedef D3dDeviceMethod<7, ID3D11Resource*, const D3D11_SHADER_RESOURCE_VIEW_DESC*, ID3D11ShaderResourceView**> D3dCreateSrv;
typedef D3dDeviceMethod<8, ID3D11Resource*, const D3D11_UNORDERED_ACCESS_VIEW_DESC*, ID3D11UnorderedAccessView**> D3dCreateUav;
typedef D3dDeviceMethod<9, ID3D11Resource*, const D3D11_RENDER_TARGET_VIEW_DESC*, ID3D11RenderTargetView**> D3dCreateRtv;
typedef D3dDeviceMethod<11, const D3D11_INPUT_ELEMENT_DESC*, UINT, const void*, SIZE_T, ID3D11InputLayout**> D3dCreateInputLayout;
typedef D3dDeviceMethod<12, const void*, SIZE_T, ID3D11ClassLinkage*, ID3D11VertexShader**> D3dCreateVertexShader;
typedef D3dDeviceMethod<13, const void*, SIZE_T, ID3D11ClassLinkage*, ID3D11GeometryShader**> D3dCreateGeometryShader;
typedef D3dDeviceMethod<15, const void*, SIZE_T, ID3D11ClassLinkage*, ID3D11PixelShader**> D3dCreatePixelShader;
// ID3D11DeviceContext
typedef D3dMethod<D3D_CONTEXT + 13, ID3D11DeviceContext, void, UINT, UINT> D3dDraw;
