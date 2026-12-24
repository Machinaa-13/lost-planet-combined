// LP1 cut-scenes: the cast shadow on people, VSs and Akrids as LP1 (Cine9, 2026-12-23). Notes: notes\engine\rendering.md
// "LP1's cast shadows in the cut-scenes".
//
// LP1 draws a shadow receiver a second time and darkens the FINISHED surface by the shadow's alpha (shader10
// XfMaterialShadowReceiver). LP2 writes the shadow into a mask picture (tLightMaskMap) and each material multiplies its lights by
// (1 - mask x that light's own strength): per-pixel lights, reflection, vertex light, but never the soft light (spherical harmonics,
// fSHCoef). LP1's scenes light people almost only with soft lights (mAttr 2), so ours stood fully lit in their own shadow (d11x00
// f272, f2369: Wayne's fur white, LP1's dark; f1483: Luka's face burnt out).
// Every material shader of the player's own LP2 that reads the mask and has soft light can get a twin, made in memory: the ones
// the scenes are known to draw at load (lp1_demoshadow_known.inc), any other at its first draw. Used only there: each fSHCoef term x (1 - mask x fEnvMapMask). fEnvMapMask is the
// strength the scene's uAmbientLight sets from LP1's alpha, so the sum of all lights is LP1's formula. Shaders are recognised by
// their own names and instructions, not by a hash; one that doesn't fit keeps LP2's (counted, door; 0 of the 27,751 in LP2's packages).
// LPC.ini [LP1Test] DemoShadowSoft=1 (0 = no twins are made at all); door lp1.demoShadowSoft (live, only with 1 in the ini),
// lp1.demoShadowTwins (read only).
#include <windows.h>
#include <d3d11.h>
#include <cmath>
#include <cstring>
#include <vector>
#include "../../third_party/minhook/include/MinHook.h"
#include "../d3d11hooks.h"
#include "../lpc.h"
#include "lp1_demo.h"

namespace {

// private data on LP2's shaders
const GUID kSoft = {0x6e0b6c52, 0x6c0c, 0x4c2e, {0x9d, 0x3b, 0x1b, 0x0e, 0x5c, 0x1d, 0x22, 0xa1}};   // the twin
const GUID kCode = {0x6e0b6c52, 0x6c0c, 0x4c2e, {0x9d, 0x3b, 0x1b, 0x0e, 0x5c, 0x1d, 0x22, 0xa2}};   // the shader's code

int g_want = 1;                       // [LP1Test] DemoShadowSoft
bool g_live = false;                  // the PSSetShader hook is enabled (Present thread)
void* g_target = nullptr;             // ID3D11DeviceContext::PSSetShader
ID3D11DeviceContext* g_ctx = nullptr; // the game's immediate context (kept for the process)
volatile LONG g_kept = 0, g_late = 0, g_twins = 0, g_failed = 0, g_swaps = 0;
volatile LONG64 g_ticks = 0;          // time spent making twins
thread_local bool g_making = false;    // our own CreatePixelShader call: a twin keeps no code

typedef void(STDMETHODCALLTYPE* PsSet)(ID3D11DeviceContext*, ID3D11PixelShader*, ID3D11ClassInstance* const*, UINT);
PsSet oPsSet = nullptr;

// ---- the container's digest: MD5 rounds with D3D's own last block
UINT Rol(UINT x, int s) { return (x << s) | (x >> (32 - s)); }

void Md5Block(UINT st[4], const BYTE* p) {
    static const int kS[16] = {7, 12, 17, 22, 5, 9, 14, 20, 4, 11, 16, 23, 6, 10, 15, 21};
    static UINT k[64];
    static bool ready = false;
    if (!ready) {
        for (int i = 0; i < 64; i++) { double v = fabs(sin((double)(i + 1))); k[i] = (UINT)(unsigned long long)(v * 4294967296.0); }
        ready = true;
    }
    UINT w[16];
    memcpy(w, p, 64);
    UINT a = st[0], b = st[1], c = st[2], d = st[3];
    for (int i = 0; i < 64; i++) {
        UINT f;
        int g;
        if (i < 16) { f = (b & c) | (~b & d); g = i; }
        else if (i < 32) { f = (d & b) | (~d & c); g = (5 * i + 1) & 15; }
        else if (i < 48) { f = b ^ c ^ d; g = (3 * i + 5) & 15; }
        else { f = c ^ (b | ~d); g = (7 * i) & 15; }
        UINT t = d;
        d = c; c = b;
        b = b + Rol(a + f + k[i] + w[g], kS[(i / 16) * 4 + (i & 3)]);
        a = t;
    }
    st[0] += a; st[1] += b; st[2] += c; st[3] += d;
}

void Digest(const BYTE* d, size_t size, UINT st[4]) {
    st[0] = 0x67452301; st[1] = 0xefcdab89; st[2] = 0x98badcfe; st[3] = 0x10325476;
    d += 20; size -= 20;
    UINT bits = (UINT)size * 8, last = (bits >> 2) | 1;
    size_t i = 0;
    for (; i + 64 <= size; i += 64) Md5Block(st, d + i);
    size_t left = size - i;
    BYTE b[64] = {};
    if (left >= 56) {
        memcpy(b, d + i, left);
        b[left] = 0x80;
        Md5Block(st, b);
        memset(b, 0, 64);
        memcpy(b, &bits, 4);
    } else {
        memcpy(b, &bits, 4);
        memcpy(b + 4, d + i, left);
        b[4 + left] = 0x80;
    }
    memcpy(b + 60, &last, 4);
    Md5Block(st, b);
}

bool Has(const BYTE* d, size_t n, const char* s) {
    size_t m = strlen(s);
    for (size_t i = 0; i + m <= n; i++) if (d[i] == (BYTE)s[0] && !memcmp(d + i, s, m)) return true;
    return false;
}

// ---- the soft twin
struct Names { int maskTex = -1, cb = -1, sh = -1, strength = -1; };   // slots, byte offsets

bool ReadNames(const BYTE* b, size_t n, Names* out) {   // the shader's own name table (RDEF)
    UINT chunks = *(UINT*)(b + 28);
    for (UINT c = 0; c < chunks && 32 + 4 * c + 4 <= n; c++) {
        UINT o = *(UINT*)(b + 32 + 4 * c);
        if (o + 36 > n || memcmp(b + o, "RDEF", 4)) continue;
        const BYTE* q = b + o + 8;
        size_t m = *(UINT*)(b + o + 4);
        if (o + 8 + m > n) return false;
        auto u = [&](size_t at) { return at + 4 <= m ? *(UINT*)(q + at) : 0u; };
        auto is = [&](UINT at, const char* s) { size_t l = strlen(s) + 1; return at + l <= m && !memcmp(q + at, s, l); };
        UINT ncb = u(0), ocb = u(4), nb = u(8), ob = u(12), vs = !memcmp(q + 28, "RD11", 4) ? 40 : 24;
        if (ncb > 64 || nb > 256) return false;
        for (UINT i = 0; i < nb; i++) if (u(ob + 32 * i + 4) == 2 && is(u(ob + 32 * i), "tLightMaskMap")) out->maskTex = u(ob + 32 * i + 20);
        for (UINT i = 0; i < ncb; i++) {
            UINT nm = u(ocb + 24 * i), nv = u(ocb + 24 * i + 4), ov = u(ocb + 24 * i + 8);
            int sh = -1, st = -1;
            for (UINT k = 0; k < nv && k < 256; k++) {
                if (is(u(ov + vs * k), "fSHCoef")) sh = u(ov + vs * k + 4);
                if (is(u(ov + vs * k), "fEnvMapMask")) st = u(ov + vs * k + 4);
            }
            if (sh < 0) continue;
            out->sh = sh;
            out->strength = st;
            for (UINT r = 0; r < nb; r++)
                if (u(ob + 32 * r + 4) == 0 && nm < m && is(u(ob + 32 * r), (const char*)q + nm)) out->cb = u(ob + 32 * r + 20);
        }
        return true;
    }
    return false;
}

struct Op { UINT at, tok, type, dim, idx[3]; };

// operands of the instruction w[k..k+len); -1 = something this reader doesn't know (relative indexing)
int Operands(const std::vector<UINT>& w, UINT k, UINT len, Op* out, int cap) {
    UINT p = k + 1, end = k + len, t = w[k];
    while ((t >> 31) && p < end) t = w[p++];
    int n = 0;
    while (p < end) {
        if (n == cap) return -1;
        Op& o = out[n++];
        o.at = p; o.tok = w[p++]; o.type = (o.tok >> 12) & 255; o.dim = (o.tok >> 20) & 3;
        for (UINT e = o.tok; (e >> 31) && p < end;) e = w[p++];
        if (o.type == 4) p += (o.tok & 3) == 2 ? 4 : 1;
        for (UINT d = 0; d < o.dim; d++) {
            if (((o.tok >> (22 + 3 * d)) & 7) || p >= end) return -1;
            o.idx[d] = w[p++];
        }
    }
    return p == end ? n : -1;
}

struct Ins { UINT op, at, len; int na; Op a[10]; };   // na -1: a declaration

bool Dcl(UINT op) { return op == 0x35 || (op >= 0x58 && op <= 0x6a) || (op >= 0x8f && op <= 0xa2); }

// The twin's instruction words. At the very start it reads the mask itself, with copies of the shader's own three instructions
// (screen position, sample, max with fLightMask) in two registers of its own, and makes factor = 1 - mask x fEnvMapMask; then
// every fSHCoef term is multiplied by it. 1 = done, 0 = no soft light, -1 = not built as we know it.
int SoftWords(const std::vector<UINT>& w, const Names& nm, std::vector<UINT>* out) {
    std::vector<Ins> I;
    UINT R = 0, so = nm.sh / 16, st = nm.strength;
    size_t first = 0;
    bool code = false, any = false;
    auto light = [&](const Ins& x) {
        for (int j = 0; j < x.na; j++)
            if (x.a[j].type == 8 && x.a[j].dim == 2 && x.a[j].idx[0] == (UINT)nm.cb && x.a[j].idx[1] >= so && x.a[j].idx[1] < so + 7) return j;
        return -1;
    };
    for (UINT k = 2; k < w.size();) {
        Ins x = {w[k] & 0x7ff, k, 0, -1};
        x.len = x.op == 0x35 ? (k + 1 < w.size() ? w[k + 1] : 0) : (w[k] >> 24) & 0x7f;
        if (!x.len || k + x.len > w.size()) return -1;
        if (x.op == 0x68) R = w[k + 1];
        if (!Dcl(x.op)) {
            if (!code) { code = true; first = I.size(); }
            if ((x.na = Operands(w, k, x.len, x.a, 10)) < 0) return -1;
            any |= light(x) >= 0;
        }
        I.push_back(x);
        k += x.len;
    }
    if (!any) return 0;
    int s = -1;
    for (size_t i = first; i < I.size(); i++)
        for (int j = 0; j < I[i].na; j++)
            if (I[i].op >= 0x45 && I[i].op <= 0x8b && I[i].a[j].type == 7 && I[i].a[j].dim && I[i].a[j].idx[0] == (UINT)nm.maskTex) {
                if (s >= 0) return -1;
                s = (int)i;
            }
    if (s < 0 || !R || I[s].na < 3 || I[s].a[0].type || I[s].a[1].type) return -1;
    UINT rm = I[s].a[0].idx[0], rc = I[s].a[1].idx[0];
    const Ins *pos = nullptr, *mx = nullptr;
    for (int i = s - 1; i >= (int)first && !pos; i--) if (I[i].na > 0 && !I[i].a[0].type && I[i].a[0].dim == 1 && I[i].a[0].idx[0] == rc) pos = &I[i];
    if (!pos || pos->op != 0x38 || pos->na != 3) return -1;
    for (int j = 1; j < 3; j++) if (pos->a[j].type != 1 && pos->a[j].type != 8) return -1;   // screen position x 1 / size
    for (size_t i = s + 1; i < I.size() && i < (size_t)s + 12 && !mx; i++)
        if (I[i].op == 0x34 && I[i].na == 3 && !I[i].a[0].type)
            for (int j = 1; j < 3; j++) if (!I[i].a[j].type && I[i].a[j].idx[0] == rm && I[i].a[3 - j].type == 8) mx = &I[i];
    if (!mx) return -1;
    std::vector<UINT> pre;
    auto copy = [&](const Ins& x, UINT dst, UINT src) {   // with its temps renamed
        size_t base = pre.size();
        pre.insert(pre.end(), w.begin() + x.at, w.begin() + x.at + x.len);
        for (int j = 0; j < x.na; j++) if (!x.a[j].type) pre[base + x.a[j].at - x.at + 1 + (x.a[j].tok >> 31)] = j ? src : dst;
    };
    copy(*pos, R + 1, R + 1);
    copy(I[s], R, R + 1);
    copy(*mx, R, R);
    UINT c[4], nc = 0;
    for (UINT q = 0; q < 4; q++) if ((mx->a[0].tok >> 4) & (1u << q)) c[nc++] = q;
    if (nc == 2) {   // two shadow pictures: the darker one, as the shader does
        const UINT f[] = {0x07000034, 0x00100012, R, 0x0010000a | c[0] << 4, R, 0x0010000a | c[1] << 4, R};
        pre.insert(pre.end(), f, f + 7);
        c[0] = 0;
    } else if (nc != 1) return -1;
    const UINT fac[] = {0x0b000032, 0x00100012, R, 0x8010000a | c[0] << 4, 0x41, R, 0x0020800a | (st % 16 / 4) << 4, (UINT)nm.cb, st / 16, 0x4001, 0x3f800000};
    pre.insert(pre.end(), fac, fac + 11);
    out->assign(w.begin(), w.begin() + 2);
    UINT hits = 0;
    for (size_t i = 0; i < I.size(); i++) {
        const Ins& x = I[i];
        if (i == first) out->insert(out->end(), pre.begin(), pre.end());
        int j = light(x);
        UINT q = j >= 0 ? x.a[j].idx[1] - so : 0;
        size_t base = out->size();
        if (j < 0) {
            out->insert(out->end(), w.begin() + x.at, w.begin() + x.at + x.len);
            if (x.op == 0x68) out->back() = R + 2;
        } else if (x.op == 0x11 && q < 6 && !x.a[0].type) {   // dp4 r, SH[q], normal: r x factor
            const UINT f[] = {0x07000038, 0x00100002 | (x.a[0].tok & 0xf0), x.a[0].idx[0], 0x00100e46, x.a[0].idx[0], 0x00100006, R};
            out->insert(out->end(), w.begin() + x.at, w.begin() + x.at + x.len);
            out->insert(out->end(), f, f + 7);
        } else if (x.op == 0x32 && q == 6 && (j == 1 || j == 2) && !x.a[3 - j].type && !(x.a[3 - j].tok >> 31)) {   // mad r, SH[6], s, rest: s x factor
            const Op& a = x.a[3 - j];
            const UINT f[] = {0x07000038, 0x001000f2, R + 1, 0x00100e46, a.idx[0], 0x00100006, R};
            out->insert(out->end(), f, f + 7);
            out->insert(out->end(), w.begin() + x.at, w.begin() + x.at + x.len);
            (*out)[base + 7 + a.at - x.at + 1] = R + 1;
        } else return -1;
        if (j >= 0) hits |= 1u << q;
    }
    if (hits != 0x7f) return -1;
    (*out)[1] = (UINT)out->size();
    return 1;
}

// The same shader with the twin's words and its own digest; same results as SoftWords
int PatchSoft(std::vector<BYTE>* v) {
    BYTE* b = v->data();
    size_t n = v->size();
    if (n < 32 || memcmp(b, "DXBC", 4) || !Has(b, n, "tLightMaskMap") || !Has(b, n, "fSHCoef")) return 0;
    Names nm;
    if (!ReadNames(b, n, &nm) || nm.maskTex < 0 || nm.sh < 0) return 0;
    if (nm.cb < 0 || nm.strength < 0) return -1;
    UINT chunks = *(UINT*)(b + 28);
    for (UINT c = 0; c < chunks && 32 + 4 * c + 4 <= n; c++) {
        UINT o = *(UINT*)(b + 32 + 4 * c);
        if (o + 8 > n || (memcmp(b + o, "SHEX", 4) && memcmp(b + o, "SHDR", 4))) continue;
        UINT size = *(UINT*)(b + o + 4), st[4];
        if (o + 8 + (size_t)size > n || size < 8) return -1;
        std::vector<UINT> x;
        int res = SoftWords(std::vector<UINT>((UINT*)(b + o + 8), (UINT*)(b + o + 8) + size / 4), nm, &x);
        if (res != 1) return res;
        Digest(b, n, st);
        if (memcmp(st, b + 4, 16)) return -1;   // our digest must give the original's first
        UINT now = (UINT)x.size() * 4, more = now - size;
        std::vector<BYTE> r(b, b + o + 4);
        r.insert(r.end(), (BYTE*)&now, (BYTE*)&now + 4);
        r.insert(r.end(), (BYTE*)x.data(), (BYTE*)x.data() + now);
        r.insert(r.end(), b + o + 8 + size, b + n);
        for (UINT i = 0; i < chunks; i++) { UINT* q = (UINT*)(r.data() + 32 + 4 * i); if (*q > o) *q += more; }
        *(UINT*)(r.data() + 24) = (UINT)r.size();
        Digest(r.data(), r.size(), st);
        memcpy(r.data() + 4, st, 16);
        v->swap(r);
        return 1;
    }
    return -1;
}

// The materials LP1's six Mission 0 / 1 scenes draw with, by the first 4 bytes of the shader's own checksum (logged below when one
// is missing). Their twins are made while LP2 loads, where the driver compiles in the background; made at the first draw one costs
// about 15 ms, a stutter at a cut. A checksum that isn't here is made at the first draw all the same.
const UINT kKnown[] = {
#include "lp1_demoshadow_known.inc"
};

bool Known(const BYTE* code) {
    for (UINT k : kKnown) if (k && k == *(const UINT*)(code + 4)) return true;
    return false;
}

// the twin of ps from its code, attached to it; null = none. The caller owns the reference.
ID3D11PixelShader* MakeTwin(ID3D11PixelShader* ps, std::vector<BYTE> v) {
    LARGE_INTEGER t0, t1;
    QueryPerformanceCounter(&t0);
    ID3D11PixelShader* twin = nullptr;
    HRESULT hr = S_OK;
    UINT size = (UINT)v.size();
    int p = PatchSoft(&v);
    if (p > 0) {
        ID3D11Device* dev = nullptr;
        ps->GetDevice(&dev);
        g_making = true;
        hr = dev->CreatePixelShader(v.data(), v.size(), nullptr, &twin);
        g_making = false;
        dev->Release();
        if (SUCCEEDED(hr) && twin && FAILED(hr = ps->SetPrivateDataInterface(kSoft, twin))) { twin->Release(); twin = nullptr; }
    }
    if (twin) InterlockedIncrement(&g_twins);
    else if (p && InterlockedIncrement(&g_failed) <= 3) Log("lp1 demoshadow: WARNING: a material shader got no twin (%u bytes, 0x%08lX)", size, hr);
    QueryPerformanceCounter(&t1);
    InterlockedExchangeAdd64(&g_ticks, t1.QuadPart - t0.QuadPart);
    return twin;
}

// A material that isn't known keeps its code (private data, freed when its twin is made or can't be). All 2,400 twins at once took 1 s
// of the start and 300 MB of the game's 4 GB address space; a scene needs about 20.
HRESULT LayerPs(const D3dCreatePixelShader::Next& next, ID3D11Device* dev, const void* code, SIZE_T size, ID3D11ClassLinkage* link,
                ID3D11PixelShader** out) {
    HRESULT hr = next(dev, code, size, link, out);
    const BYTE* b = (const BYTE*)code;
    if (FAILED(hr) || !out || !*out || !code || size < 32 || size > 0x20000 || link || g_making || !Has(b, size, "tLightMaskMap") || !Has(b, size, "fSHCoef")) return hr;
    if (Known(b)) {
        if (ID3D11PixelShader* t = MakeTwin(*out, std::vector<BYTE>(b, b + size))) t->Release();
    } else (*out)->SetPrivateData(kCode, (UINT)size, code);
    InterlockedIncrement(&g_kept);
    return hr;
}

// a material's first use in an LP1 cut-scene that kKnown doesn't have
ID3D11PixelShader* LateTwin(ID3D11PixelShader* ps) {
    UINT size = 0;
    if (FAILED(ps->GetPrivateData(kCode, &size, nullptr)) || size < 32) return nullptr;
    std::vector<BYTE> v(size);
    if (FAILED(ps->GetPrivateData(kCode, &size, v.data()))) return nullptr;
    UINT sum = *(UINT*)(v.data() + 4);
    ps->SetPrivateData(kCode, 0, nullptr);
    ID3D11PixelShader* twin = MakeTwin(ps, std::move(v));
    if (twin && InterlockedIncrement(&g_late) <= 200) Log("lp1 demoshadow: late twin 0x%08X", sum);
    return twin;
}

void STDMETHODCALLTYPE hkPsSet(ID3D11DeviceContext* c, ID3D11PixelShader* ps, ID3D11ClassInstance* const* inst, UINT n) {
    if (ps && g_want) {
        ID3D11PixelShader* twin = nullptr;
        UINT size = sizeof(twin);
        if (FAILED(ps->GetPrivateData(kSoft, &size, &twin)) || !twin) twin = LateTwin(ps);
        if (twin) {
            InterlockedIncrement(&g_swaps);
            oPsSet(c, twin, inst, n);
            twin->Release();
            return;
        }
    }
    oPsSet(c, ps, inst, n);
}

}  // namespace

// window.cpp, right after LP2's device exists (before it loads shaders)
// Cut-out parts (hair, fur) lost their shadow in single frames. LP2's render workers keep the state of the job they did before.
// When a worker draws a shadow right after a material job, the material's functions are still chosen; the cut-out shaders of the
// two shadow passes exist only for the default ones, sShader2::findShader (0x00670A40) finds none and LP2 drops the draw. So both
// passes start from LP2's defaults: ShadowCast 0x00557920, ShadowRecv 0x005584C0 (cDraw in esi).
// 1 = the material functions a cut-out reads; 0 = LP2's own behaviour.
static volatile LONG g_shadowClean = 1, g_shadowCleaned = 0;
int Lp1ShadowClean() { return g_shadowClean; }
void Lp1SetShadowClean(int v) { g_shadowClean = v; }
int Lp1ShadowCleaned() { return g_shadowCleaned; }
static void *oShadowCast, *oShadowRecv;
static void __stdcall ShadowClean(uint8_t* draw) {
    static const int kFirst = 996;                                       // FMaterialAlbedo
    static const int kMore[] = {1005, 1017, 1018, 1019, 1020, 1087, 1172};  // fresnel, four lights, parallax, legacy lighting
    if (!g_shadowClean) return;
    const uint64_t* def = *(const uint64_t**)(draw + 0x10);
    uint64_t* now = (uint64_t*)(draw + 0x1A4);
    bool hit = false;
    auto reset = [&](int i) { if (now[i] != def[i]) { now[i] = def[i]; hit = true; } };
    if (g_shadowClean & 1) reset(kFirst);
    if (g_shadowClean & 2) for (int i : kMore) reset(i);
    if (hit) { *(uint32_t*)(draw + 0x124) |= 3; InterlockedIncrement(&g_shadowCleaned); }
}
static __declspec(naked) void hkShadowCast() { __asm { pushad
    push esi
    call ShadowClean
    popad
    jmp oShadowCast } }
static __declspec(naked) void hkShadowRecv() { __asm { pushad
    push esi
    call ShadowClean
    popad
    jmp oShadowRecv } }
void Lp1DemoShadowAttachDevice(IDXGISwapChain* sc) {
    static bool done = false;
    if (done || !sc) return;
    done = true;
    g_shadowClean = GetPrivateProfileIntW(L"LP1Test", L"ShadowClean", 1, (g_gameDir + L"\\LPC.ini").c_str());
    HookCode((void*)0x00557920, (void*)hkShadowCast, &oShadowCast, "ShadowCast starts from the default state");
    HookCode((void*)0x005584C0, (void*)hkShadowRecv, &oShadowRecv, "ShadowRecv starts from the default state");
    g_want = GetPrivateProfileIntW(L"LP1Test", L"DemoShadowSoft", 1, (g_gameDir + L"\\LPC.ini").c_str());
    if (!g_want) { Log("lp1 demoshadow: off (DemoShadowSoft=0): no twins, LP2's own materials"); return; }
    ID3D11Device* dev = nullptr;
    if (FAILED(sc->GetDevice(__uuidof(ID3D11Device), (void**)&dev)) || !dev) return;
    dev->GetImmediateContext(&g_ctx);
    dev->Release();
    bool ok = D3dCreatePixelShader::Add(D3D_LAYER_REWRITE, LayerPs, "lp1 demoshadow");
    D3dHooksAttach(sc);
    Log("lp1 demoshadow: %s (DemoShadowSoft=%d)", ok ? "ready" : "WARNING: no CreatePixelShader layer", g_want);
}

// overlay.cpp hkPresent, every frame of any scene: the hook lives from a cut-scene's start to its end
void Lp1DemoShadowPresent() {
    bool on = g_want && g_kept > 0 && g_ctx && Lp1DemoPlaying();
    if (on == g_live) return;
    if (on && !g_target) {
        void* t = (*(void***)g_ctx)[9];
        MH_STATUS s = MH_CreateHook(t, (void*)hkPsSet, (void**)&oPsSet);
        if (s != MH_OK) { Log("ERROR: lp1 demoshadow: PSSetShader hook: %s", MH_StatusToString(s)); g_want = 0; return; }
        g_target = t;
    }
    MH_STATUS s = on ? MH_EnableHook(g_target) : MH_DisableHook(g_target);
    if (s != MH_OK) { Log("ERROR: lp1 demoshadow: %s: %s", on ? "enable" : "disable", MH_StatusToString(s)); g_want = 0; return; }
    g_live = on;
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    Log("lp1 demoshadow: %s (%ld twins, %ld of them late, of %ld materials; %ld failed, %.1f ms, %ld draws so far)", on ? "on" : "off", g_twins, g_late, g_kept, g_failed,
        1000.0 * g_ticks / f.QuadPart, g_swaps);
}

// door lp1.demoShadowSoft (0 / 1), lp1.demoShadowTwins (read only)
int Lp1DemoShadowSoft() { return g_want; }
void Lp1DemoSetShadowSoft(int v) { g_want = v ? 1 : 0; }
int Lp1DemoShadowTwins() { return g_failed ? -(int)g_failed : (int)g_twins; }
