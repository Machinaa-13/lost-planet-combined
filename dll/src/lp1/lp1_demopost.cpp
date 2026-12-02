// LP1 cut-scene post filters LP2 can't draw (Cine9, 2026-12-02). Notes: notes\engine\rendering.md "LP1 cut-scene
// post filters (Cine9)", notes\lp1-rules\look.md section 1, parity m01-CS07 / CS10.
//
// LP1's six Mission 0/1 demos key uFilter records that LP2 either lacks (uColorSpaceFilter, uHSVFilter) or draws
// differently: LP2's uTVNoiseFilter draws no scanlines and renders the frame at half height while it is on (the
// archive footage looked sepia and soft instead of black-and-white with strong scanlines, d22x00 cuts 1 / 21 / 26 /
// 47), LP2's uFeedbackBlurFilter drew nothing (d22x01 cut 9's zoom trails, cuts 0-6's ghosting). So we run LP1's own
// pixel shaders (shader10.arc XfFilter, read with D3DDisassemble and ported below) on the finished frame at Present,
// before the shot / our overlay, in LP1's mPriority order:
//   ColorSpace (LP1 0x005820D0 / 0x005826C0, PS 0x3f640): out = M (rgb, 1), M = diag(mScale) x euler(mAngle) (LP1
//     0x00642640: row 0 (cy cz, cy sz, -sy), row 1 (sx sy cz - cx sz, sx sy sz + cx cz, sx cy), row 2 (cx sy cz + sx
//     sz, cx sy sz - sx cz, cx cy)). d22x00's (0.126, 0.317, 0) turns the sepia photos neutral.
//   TVNoise (LP1 0x00587630 / 0x00587AC0, PS 0x5d90): HSync shock (row offset from the noise texture, horizontal /
//     vertical wrap with the blank widths, blank colour outside), YCbCr noise (power, power x croma, noise texture at
//     pixel / 256 x mScaleY / mScaleCrCb + a random offset per tick), x (1 + shock detail), scanlines: rows of
//     mScanlineSize pixels alternate, the dark ones x (1 - mScanlineAlpha). Not ported: the blank scan band.
//   HSV (LP1 0x00581100, PS 0x3e39c): rgb -> hsv (saturated input), h += hue / 360 (wrap once), s, v += shift and
//     clamp, back. d22x00 -0.138, d22x06 -0.17, d22x01 -0.054..-0.068, d22x02 / d70000 -0.03..-0.09.
//   RadialBlur (LP1 0x0058E210, PS 0x1d404 / 0x1ed5c ...): mean of mSamples taps at centre + d (start + width i /
//     (n - 1)) minus the bright threshold, x colour (1), replacing the frame. Replaces LP2's own uRadialBlurFilter in
//     the demo (its draw is skipped while ours runs).
//   FeedbackBlur (LP1 0x00592900, PS 0x1e5a4): lerp(frame, mean of 16 taps of the LAST output at centre + d (start +
//     width), mAlpha). LP1 sets only gXfBlurStart = mBlurStart + mBlurWidth here (gXfBlurWidth keeps the radial
//     blur's last value, 0 after its key 0): one zoom step per tick. A filter not drawn the tick before starts from
//     the frame; mReset = alpha 0 for that tick.
// The accumulating / random parts (feedback history, noise offsets, shocks) advance once per demo frame (1/30 s, LP1's
// timeline rate), so the look doesn't depend on our frame rate; paused = frozen.
// A pass LP1 draws before its level correct (its priority below the demo's uLevelCorrectFilter: d22x06's HSV 20 < 32)
// is left out: ours all run after our grade (the area's colour correct), which made d22x06 bluish-grey -> grey.
//
// Data: nativePC\lpc\demo\<demo>\lp1_post.txt (work\lp1-port\lp1_demo_post.py; line formats there). No file = nothing.
// LPC.ini [LP1Test] DemoPost=1 (0 = off: LP2's own TV noise / radial blur draw as before), DemoPostTV / DemoPostHSV /
// DemoPostCS / DemoPostRB / DemoPostFB = 1 (each pass alone; door: demopost tune <pass> 0|1).
// Door: demopost [status] | tune <cs|tv|hsv|rb|fb|on> <0|1> | reload
#include "../door/door_internal.h"
#include "../lpc.h"
#include "lp1_demo.h"
#include <d3d11.h>
#include <d3dcompiler.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <vector>

using door::Json;

namespace {

enum Kind { kCS, kTV, kHSV, kRB, kFB, kLC, kHZ, kKinds };   // kLC: LP1's level correct (only demos with a pass before it)
const char* kKindName[kKinds] = {"cs", "tv", "hsv", "rb", "fb", "lcg", "hz"};
constexpr int kMaxV = 17;

struct Key { float f; int lerp; int on; float v[kMaxV]; };
struct Filter { Kind kind; int idx; int prio; std::vector<Key> keys; };
struct DemoPost { bool loaded = false, ownsGrade = false; int lcPrio = -1; std::vector<Filter> filters; };   // lcPrio: LP1 level correct (our grade)

// one pass to draw at the next Present (game thread fills, Present thread draws)
struct Pass {
    Kind kind; int idx; int prio;
    float v[kMaxV];
};

std::mutex g_m;
std::map<std::string, DemoPost> g_demos;
int g_on = 1;
int g_passOn[kKinds] = {1, 1, 1, 1, 1, 1, 1};
std::vector<Pass> g_passes;        // under g_m
std::string g_demo;                // under g_m
float g_frame = -1.f;
int g_tick = -1;                   // demo frame of the last random / feedback step
float g_noiseOfs[2], g_shock[4];   // TV: random noise offset, shock (hsync, vsync, detail, row v)
float g_blankPos = -1e9f;          // TV blank scan: band bottom, LP1 pixels from the bottom (720 high), -1e9 = not started
float g_hazeOfs[3], g_hazeShift[2];// haze: noise offset (LP1 +0x20, wraps in -1..1), this tick's uv shift
int g_shockLeft = 0;
float g_shockAmp[2], g_shockRow;
bool g_fbStep[4];                  // feedback: advance the history this Present (a new demo frame)
bool g_tvSkip = false, g_rbSkip = false;   // LP2's own uTVNoiseFilter / uRadialBlurFilter draws skipped now
unsigned g_draws = 0, g_presents = 0, g_lp2TvSkipped = 0, g_lp2RbSkipped = 0;
std::string g_err;
bool g_ownsGrade = false;         // this demo's level correct runs here (lp1_interior.cpp leaves only the pre curve)
bool g_demoNow = false;           // an LP1 demo plays (game thread, under g_m), whatever DemoPost says
int g_mblur = 1;                   // [LP1Test] DemoMotionBlur
unsigned g_mblurDraws = 0;

int IniInt(const wchar_t* key, int def) {
    return (int)GetPrivateProfileIntW(L"LP1Test", key, def, (g_gameDir + L"\\LPC.ini").c_str());
}

void Load(const std::string& demo, DemoPost& d) {
    d.loaded = true;
    std::wstring p = g_gameDir + L"\\nativePC\\lpc\\demo\\" + std::wstring(demo.begin(), demo.end()) + L"\\lp1_post.txt";
    FILE* f = nullptr;
    if (_wfopen_s(&f, p.c_str(), L"r") || !f) return;
    char line[1024];
    std::map<std::pair<int, int>, int> at;   // (kind, idx) -> filters index
    auto get = [&](int k, int idx) -> Filter& {
        auto it = at.find({k, idx});
        if (it != at.end()) return d.filters[it->second];
        at[{k, idx}] = (int)d.filters.size();
        d.filters.push_back({(Kind)k, idx, 0, {}});
        return d.filters.back();
    };
    while (fgets(line, sizeof line, f)) {
        char kind[8] = {};
        if (sscanf_s(line, "%7s", kind, (unsigned)sizeof kind) != 1 || kind[0] == '#') continue;
        int k = -1;
        for (int i = 0; i < kKinds; i++) if (!strcmp(kind, kKindName[i])) k = i;
        if (!strcmp(kind, "prio")) {
            char kn[8] = {}; int idx = 0, pr = 0;
            if (sscanf_s(line, "prio %7s %d %d", kn, (unsigned)sizeof kn, &idx, &pr) == 3) {
                if (!strcmp(kn, "lc")) { d.lcPrio = pr; get(kLC, 0).prio = pr; }
                for (int i = 0; i < kKinds; i++) if (!strcmp(kn, kKindName[i])) get(i, idx).prio = pr;
            }
            continue;
        }
        if (k < 0) continue;
        const char* s = line + strlen(kind);
        int idx = 0, used = 0;
        if (k == kRB || k == kFB) { if (sscanf_s(s, "%d%n", &idx, &used) != 1) continue; s += used; }
        Key key{};
        if (k == kLC) {   // lcg <frame> <lerp> 15 values (always on)
            key.on = 1;
            if (sscanf_s(s, "%f %d%n", &key.f, &key.lerp, &used) != 2) continue;
        } else if (sscanf_s(s, "%f %d %d%n", &key.f, &key.lerp, &key.on, &used) != 3) continue;
        s += used;
        int n = 0;
        while (n < kMaxV && sscanf_s(s, "%f%n", &key.v[n], &used) == 1) { s += used; n++; }
        Filter& fl = get(k, idx);
        if (fl.keys.empty() || key.f >= fl.keys.back().f) fl.keys.push_back(key);
    }
    fclose(f);
    d.filters.erase(std::remove_if(d.filters.begin(), d.filters.end(), [](const Filter& x) { return x.keys.empty(); }),
                    d.filters.end());
    for (auto& x : d.filters) if (x.kind == kLC) d.ownsGrade = true;
    std::stable_sort(d.filters.begin(), d.filters.end(), [](const Filter& a, const Filter& b) { return a.prio < b.prio; });
    Log("lp1 demopost: %s: %zu filters", demo.c_str(), d.filters.size());
}

bool Eval(const std::vector<Key>& ks, float fr, Key* out) {
    int i = -1;
    for (size_t j = 0; j < ks.size(); j++) if (ks[j].f <= fr) i = (int)j;
    if (i < 0) return false;
    *out = ks[i];
    if (ks[i].lerp && i + 1 < (int)ks.size() && ks[i + 1].f > ks[i].f) {
        float t = (std::min)(1.f, (fr - ks[i].f) / (ks[i + 1].f - ks[i].f));
        for (int c = 0; c < kMaxV; c++) out->v[c] += (ks[i + 1].v[c] - out->v[c]) * t;
    }
    return true;
}

// LP1's MT19937 draws in [0, 1); ours: any good generator will do (the pattern is random in LP1 too)
unsigned g_rng = 0x1234567u;
float Rand() { g_rng ^= g_rng << 13; g_rng ^= g_rng >> 17; g_rng ^= g_rng << 5; return (g_rng >> 8) * (1.f / 16777216.f); }

// The TV filter's per-tick state (LP1 uTVNoiseFilter::vfunc_06 0x00587630): random noise offset (mRandomUVOffset);
// a shock starts with chance mShockNoiseFreq per tick, lasts rand & 15 ticks, hsync = rand x (2 rand - 1) x
// mHSyncNoiseAmplitude, vsync = (1 + 0.1 rand) x (2 rand - 1) x mVSyncNoiseAmplitude, detail = (1 + 0.1 rand) x
// mShockDetailReduction; zero otherwise.
void TvTick(const float* v) {
    g_noiseOfs[0] = Rand(); g_noiseOfs[1] = Rand();
    if (g_shockLeft > 0) {
        g_shock[0] = Rand() * g_shockAmp[0];
        g_shock[1] = (Rand() * 0.1f + 1.f) * g_shockAmp[1];
        g_shock[2] = (1.f + 0.1f * Rand()) * v[9];
        g_shock[3] = g_shockRow;
        g_shockLeft--;
        return;
    }
    if (Rand() < v[8]) {
        g_shockLeft = (int)(Rand() * 16.f) & 15;
        g_shockAmp[0] = (Rand() * 2.f - 1.f) * v[6];
        g_shockAmp[1] = (Rand() * 2.f - 1.f) * v[7];
        g_shockRow = Rand();
    }
    g_shock[0] = g_shock[1] = g_shock[2] = 0.f;
    g_shock[3] = g_shockRow;
}

// LP1's system\filter\VolumeNoise: 32^3 texels in 0..1 (mean 0.4996), sampled linear / wrap. Ours: hashed lattice
// values in 0..1 with the same layout (the pattern is noise in LP1 too).
float Lattice(int x, int y, int z) {
    unsigned h = (unsigned)(x & 31) * 73856093u ^ (unsigned)(y & 31) * 19349663u ^ (unsigned)(z & 31) * 83492791u;
    h ^= h >> 13; h *= 0x5bd1e995u; h ^= h >> 15;
    return (h & 0xFFFFFF) / 16777216.f;
}
float VolNoise(float u, float v, float w) {   // texture coordinates (1 = 32 texels), trilinear, wrapping
    float x = u * 32.f - 0.5f, y = v * 32.f - 0.5f, z = w * 32.f - 0.5f;
    int x0 = (int)floorf(x), y0 = (int)floorf(y), z0 = (int)floorf(z);
    float fx = x - x0, fy = y - y0, fz = z - z0, r = 0.f;
    for (int k = 0; k < 8; k++) {
        int dx = k & 1, dy = (k >> 1) & 1, dz = k >> 2;
        r += Lattice(x0 + dx, y0 + dy, z0 + dz) * (dx ? fx : 1 - fx) * (dy ? fy : 1 - fy) * (dz ? fz : 1 - fz);
    }
    return r;
}
// LP1 uHazeFilter::update 0x0059B6E0: offset += mDirection x mSpeed x dt (dt 1 a 30 fps tick; the camera-move term x
// mMoveScale is 0 in d22x00), each component wrapped to -1..1. The shader (XfFilter 0x9938) offsets the frame by
// (fbm(view ray x texScale + offset), fbm(... + offset + 0.5)) x 2 - 1, x the haze mask (NullWhite: 1), x mHazeScale;
// fbm = 4 octaves 0.5 / 0.25 / 0.125 / 0.0625 at 1 / 2 / 4 / 8 x the ray. d22x00 keys mNoiseTexScale 0: every octave
// at the same point, one shift for the whole frame (the archive film's weave).
void HazeTick(const float* v) {
    for (int c = 0; c < 3; c++) {
        g_hazeOfs[c] += v[2 + c] * v[5];
        if (g_hazeOfs[c] > 1.f) g_hazeOfs[c] = -1.f;
        if (g_hazeOfs[c] < -1.f) g_hazeOfs[c] = 1.f;
    }
    float a = 0.9375f * VolNoise(g_hazeOfs[0], g_hazeOfs[1], g_hazeOfs[2]);
    float b = 0.9375f * VolNoise(g_hazeOfs[0] + 0.5f, g_hazeOfs[1] + 0.5f, g_hazeOfs[2] + 0.5f);
    g_hazeShift[0] = (a * 2.f - 1.f) * v[1];
    g_hazeShift[1] = (b * 2.f - 1.f) * v[1];
}

// game thread (Lp1DemoFrame): the passes for the frames drawn until the next call
void Compute() {
    char name[64] = {};
    float fr = -1.f;
    bool playing = Lp1DemoNow(name, sizeof name, &fr);
    std::lock_guard<std::mutex> l(g_m);
    g_demoNow = playing;
    g_passes.clear();
    g_tvSkip = g_rbSkip = false;
    g_ownsGrade = false;
    if (!g_on || !playing) { g_demo.clear(); g_frame = -1.f; g_tick = -1; return; }
    DemoPost& d = g_demos[name];
    if (!d.loaded) Load(name, d);
    if (g_demo != name) { g_demo = name; g_tick = -1; }
    g_ownsGrade = d.ownsGrade && g_passOn[kLC];
    g_frame = fr;
    int tick = (int)floorf(fr);
    bool step = tick != g_tick;
    if (step) g_tick = tick;
    for (int i = 0; i < 4; i++) g_fbStep[i] = step;
    for (auto& f : d.filters) {
        if (f.kind == kTV) g_tvSkip = g_passOn[kTV] != 0;      // LP2's TV draw goes for the whole demo (half height)
        if (f.kind == kRB) g_rbSkip = g_passOn[kRB] != 0;
        Key k;
        // LP1 draws this one before its level correct (d22x06's HSV 20 < 32): ours would come after our grade, the
        // wrong order (measured: d22x06 f265 blue - red 14.6 -> 5.3, LP1 21.5), so it is left out
        if (!d.ownsGrade && d.lcPrio >= 0 && f.prio < d.lcPrio) continue;
        if (!g_passOn[f.kind] || !Eval(f.keys, fr, &k) || !k.on) continue;
        if (f.kind == kTV && step) {
            TvTick(k.v);
            // blank scan (LP1 uTVNoiseFilter 0x00587630 / 0x00587AC0 second draw): a black band mBlankSize px high (LP1
            // pixels, 720 high), alpha ramping 0 -> mBlankAlpha -> 0, its bottom mBlankSpeed px lower each update
            // (LP1 copies run 120 updates a second: 4 per demo tick), back to the top below -mBlankSize
            if (k.v[12] != 0.f) {
                if (g_blankPos < -1e8f) g_blankPos = 720.f;
                g_blankPos -= 4.f * k.v[13];
                if (g_blankPos <= -k.v[15]) g_blankPos = 720.f;
            }
        }
        if (f.kind == kHZ && step) HazeTick(k.v);
        Pass p{f.kind, f.idx, f.prio, {}};
        memcpy(p.v, k.v, sizeof p.v);
        g_passes.push_back(p);
    }
}

// ---------------------------------------------------------------- D3D11 (Present thread)
const char* kHlsl = R"(
Texture2D tScene : register(t0);
Texture2D tAux : register(t1);
SamplerState sPoint : register(s0);
SamplerState sLinear : register(s1);
SamplerState sWrap : register(s2);
cbuffer P : register(b0) { float4 p0, p1, p2, p3, p4, p5; };
struct VO { float4 pos : SV_POSITION; float2 uv : TEXCOORD0; };
VO vs(uint id : SV_VertexID) {
    VO o; float2 t = float2((id << 1) & 2, id & 2);
    o.uv = t; o.pos = float4(t * float2(2, -2) + float2(-1, 1), 0, 1); return o;
}
// LP1 XfFilter 0x3f640: rows p0..p2 of the colour-space matrix
float4 ps_cs(VO i) : SV_Target {
    float4 c = tScene.Sample(sPoint, i.uv);
    float4 x = float4(c.rgb, 1);
    return float4(dot(x, p0), dot(x, p1), dot(x, p2), c.a);
}
// LP1 XfFilter 0x5d90 (FilterTV). p0 = (power Y, power C, noise scale Y, noise scale C), p1 = (noise offset xy,
// scanline size, scanline alpha), p2 = (hsync, vsync, shock detail, row v), p3 = (h blank width, v blank width,
// width / 256, height / 256), p4 = blank colour
float4 ps_tv(VO i) : SV_Target {
    float2 zw = i.uv * p3.zw;
    float n = tAux.Sample(sWrap, float2(p2.w, i.uv.y)).x - 0.5;
    float x = frac((n * 2 * p2.x + i.uv.x) / p3.x) * p3.x;
    float y = frac((i.uv.y + p2.y) / p3.y) * p3.y;
    float3 c = tScene.Sample(sPoint, float2(x, y)).rgb;
    if (!(x >= 0 && y >= 0 && x <= 1 && y <= 1)) c = p4.rgb;
    float ny = tAux.Sample(sWrap, zw * p0.z + p1.xy).x - 0.5;
    float2 nc = tAux.Sample(sWrap, zw * p0.w + p1.xy).yz - 0.5;
    float mask = fmod(floor(zw.y * 256.0 / max(p1.z, 1.0)), 2.0);   // TVMask: rows alternate 0 / 1, from 0
    float k = p2.z + 1;
    float Y = dot(c, float3(0.299, 0.587, 0.114)) + p0.x * ny * k;
    float Cb = dot(c, float3(-0.169, -0.331, 0.5)) + p0.y * nc.x * k;
    float Cr = dot(c, float3(0.5, -0.419, -0.081)) + p0.y * nc.y * k;
    float3 o = float3(Y + 1.402 * Cr, Y - 0.344 * Cb - 0.714 * Cr, Y + 1.772 * Cb);
    o *= 1 - (1 - mask) * p1.w;
    float yb = 1 - i.uv.y, half_ = max(p5.y, 1e-5);   // blank scan band (from the bottom)
    float g = saturate(1 - abs(yb - (p5.x + half_)) / half_);
    return float4(o * (1 - g * p5.z), 1);
}
// LP1 XfFilter 0x9938 (haze) with mNoiseTexScale 0 / a NullWhite mask: the frame shifted by p0.xy
float4 ps_hz(VO i) : SV_Target {
    return float4(tScene.Sample(sPoint, i.uv + p0.xy).rgb, 1);
}
// LP1 XfFilter 0x3e39c (HSV). p0.xyz = (hue / 360, saturation, value) shift
float4 ps_hsv(VO i) : SV_Target {
    float4 s = tScene.Sample(sPoint, i.uv);
    float3 c = saturate(s.rgb);
    float mx = max(c.r, max(c.g, c.b)), mn = min(c.r, min(c.g, c.b)), d = mx - mn;
    float sat = mx != 0 ? d / mx : 0, h = 0;
    if (sat != 0) {
        float3 t = (c.gbr - c.brg) / d;
        t.yz += float2(2, 4);
        float hh = c.r == mx ? t.x : (c.g == mx ? t.y : t.z);
        hh *= 0.166667;
        h = hh < 0 ? hh + 1 : hh;
    }
    float3 v3 = float3(saturate(h), saturate(sat), mx) + p0.xyz;
    if (v3.x >= 1) v3.x -= 1;
    v3.y = saturate(v3.y); v3.z = saturate(v3.z);
    float sec = floor(v3.x * 6), f = v3.x * 6 - sec;
    float p = v3.z * (1 - v3.y), q = v3.z * (1 - v3.y * f), t = v3.z * (1 - v3.y * (1 - f));
    float3 o = sec < 1 ? float3(v3.z, t, p) : sec < 2 ? float3(q, v3.z, p) : sec < 3 ? float3(p, v3.z, t) :
               sec < 4 ? float3(p, q, v3.z) : sec < 5 ? float3(t, p, v3.z) : float3(v3.z, p, q);
    return float4(o, s.a);
}
// LP1 XfFilter 0x1d404 / 0x1ed5c ...: p0 = (start, width, centre xy), p1 = (threshold, samples), p2 = colour
float4 ps_rb(VO i) : SV_Target {
    float2 d = i.uv - p0.zw;
    int n = (int)clamp(p1.y, 1, 16);
    float3 acc = 0;
    for (int k = 0; k < 16; k++) {
        if (k >= n) break;
        float s = p0.x + p0.y * (n > 1 ? k / (float)(n - 1) : 0);
        acc += max(tScene.Sample(sLinear, p0.zw + d * s).rgb - p1.x, 0);
    }
    return float4(acc / n * p2.rgb, 1);
}
// LP1 FilterColorCorrect (uLevelCorrectFilter 0x00582CF0): p0..p4 = inBlack, inWhite, gamma, outBlack, outWhite (0..1)
float4 ps_lc(VO i) : SV_Target {
    float4 c = tScene.Sample(sPoint, i.uv);
    float3 d = p1.rgb - p0.rgb;
    d = sign(d) * max(abs(d), 1e-6) + (d == 0) * 1e-6;
    float3 t = saturate((c.rgb - p0.rgb) / d * (p4.rgb - p3.rgb) + p3.rgb);
    float3 o = pow(max(t, 1e-6), 1 / max(p2.rgb, 1e-4));
    o = t > 0 ? o : 0;
    return float4(o, c.a);
}
// LP1 XfFilter 0x1e5a4: p0 = (start, width, centre xy), p1.x = alpha, p2 = colour; tAux = the last output
float4 ps_fb(VO i) : SV_Target {
    float2 d = i.uv - p0.zw;
    float3 acc = 0;
    for (int k = 0; k < 16; k++) acc += tAux.Sample(sLinear, p0.zw + d * (p0.x + p0.y * k * 0.066667)).rgb * p2.rgb;
    float4 c = tScene.Sample(sPoint, i.uv);
    return float4(lerp(c.rgb, acc * 0.0625, p1.x), c.a);
}
)";

struct Gpu {
    ID3D11Device* dev = nullptr;
    ID3D11DeviceContext* ctx = nullptr;
    ID3D11VertexShader* vs = nullptr;
    ID3D11PixelShader* ps[kKinds] = {};
    ID3D11Buffer* cb = nullptr;
    ID3D11SamplerState* smp[3] = {};
    ID3D11BlendState* blend = nullptr;
    ID3D11RasterizerState* rs = nullptr;
    ID3D11DepthStencilState* ds = nullptr;
    ID3D11Texture2D* noise = nullptr;
    ID3D11ShaderResourceView* noiseSrv = nullptr;
    ID3D11Texture2D* tmp = nullptr;          // copy of the back buffer (the pass input)
    ID3D11ShaderResourceView* tmpSrv = nullptr;
    ID3D11Texture2D* fb[4] = {};             // feedback history per feedback filter
    ID3D11ShaderResourceView* fbSrv[4] = {};
    unsigned fbDrawn[4] = {};                // g_presents of the last feedback draw (0 = never)
    UINT w = 0, h = 0;
    DXGI_FORMAT fmt = DXGI_FORMAT_UNKNOWN;
    bool failed = false;
} g;

template <class T> void Rel(T*& p) { if (p) { p->Release(); p = nullptr; } }

void FreeTargets() {
    Rel(g.tmpSrv); Rel(g.tmp);
    for (int i = 0; i < 4; i++) { Rel(g.fbSrv[i]); Rel(g.fb[i]); g.fbDrawn[i] = 0; }
    g.w = g.h = 0;
}

ID3DBlob* Compile(const char* entry, const char* target) {
    ID3DBlob* b = nullptr; ID3DBlob* err = nullptr;
    HRESULT hr = D3DCompile(kHlsl, strlen(kHlsl), "lp1_demopost", nullptr, nullptr, entry, target, D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &b, &err);
    if (FAILED(hr)) {
        g_err = std::string(entry) + ": " + (err ? (const char*)err->GetBufferPointer() : "compile failed");
        Log("lp1 demopost: shader %s", g_err.c_str());
    }
    if (err) err->Release();
    return SUCCEEDED(hr) ? b : nullptr;
}

bool Init(IDXGISwapChain* sc) {
    if (g.dev) return true;
    if (g.failed) return false;
    g.failed = true;   // until everything below exists
    if (FAILED(sc->GetDevice(__uuidof(ID3D11Device), (void**)&g.dev)) || !g.dev) return false;
    g.dev->GetImmediateContext(&g.ctx);
    ID3DBlob* b = Compile("vs", "vs_4_0");
    if (!b || FAILED(g.dev->CreateVertexShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &g.vs))) { if (b) b->Release(); return false; }
    b->Release();
    const char* ps[kKinds] = {"ps_cs", "ps_tv", "ps_hsv", "ps_rb", "ps_fb", "ps_lc", "ps_hz"};
    for (int i = 0; i < kKinds; i++) {
        b = Compile(ps[i], "ps_4_0");
        if (!b || FAILED(g.dev->CreatePixelShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &g.ps[i]))) { if (b) b->Release(); return false; }
        b->Release();
    }
    D3D11_BUFFER_DESC bd{};
    bd.ByteWidth = 6 * 16; bd.Usage = D3D11_USAGE_DYNAMIC; bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER; bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    if (FAILED(g.dev->CreateBuffer(&bd, nullptr, &g.cb))) return false;
    D3D11_SAMPLER_DESC sd{};
    sd.MaxLOD = D3D11_FLOAT32_MAX; sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT; sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    g.dev->CreateSamplerState(&sd, &g.smp[0]);
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    g.dev->CreateSamplerState(&sd, &g.smp[1]);
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT; sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
    g.dev->CreateSamplerState(&sd, &g.smp[2]);
    D3D11_BLEND_DESC bl{};
    bl.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    g.dev->CreateBlendState(&bl, &g.blend);
    D3D11_RASTERIZER_DESC rd{};
    rd.FillMode = D3D11_FILL_SOLID; rd.CullMode = D3D11_CULL_NONE; rd.DepthClipEnable = TRUE;
    g.dev->CreateRasterizerState(&rd, &g.rs);
    D3D11_DEPTH_STENCIL_DESC dd{};
    g.dev->CreateDepthStencilState(&dd, &g.ds);
    // TVNoise: LP1's system\filter\TVNoise is 256 x 256, each channel independent and ~90 % at 0 or 255
    std::vector<unsigned> px(256 * 256);
    for (auto& p : px) {
        unsigned v = 0;
        for (int c = 0; c < 3; c++) {
            float r = Rand();
            unsigned b8 = r < 0.45f ? 0u : r < 0.9f ? 255u : (unsigned)(Rand() * 255.f);
            v |= b8 << (8 * c);
        }
        p = v | 0xFF000000u;
    }
    D3D11_TEXTURE2D_DESC td{};
    td.Width = td.Height = 256; td.MipLevels = td.ArraySize = 1; td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1; td.Usage = D3D11_USAGE_IMMUTABLE; td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA sub{px.data(), 256 * 4, 0};
    if (FAILED(g.dev->CreateTexture2D(&td, &sub, &g.noise)) || FAILED(g.dev->CreateShaderResourceView(g.noise, nullptr, &g.noiseSrv))) return false;
    if (!g.cb || !g.smp[0] || !g.smp[1] || !g.smp[2] || !g.blend || !g.rs || !g.ds) return false;
    g.failed = false;
    Log("lp1 demopost: shaders ready");
    return true;
}

DXGI_FORMAT SrvFormat(DXGI_FORMAT f) {   // a typeless back buffer can't be sampled as is
    switch (f) {
    case DXGI_FORMAT_R8G8B8A8_TYPELESS: return DXGI_FORMAT_R8G8B8A8_UNORM;
    case DXGI_FORMAT_B8G8R8A8_TYPELESS: return DXGI_FORMAT_B8G8R8A8_UNORM;
    case DXGI_FORMAT_R10G10B10A2_TYPELESS: return DXGI_FORMAT_R10G10B10A2_UNORM;
    default: return f;
    }
}

bool MakeTex(UINT w, UINT h, DXGI_FORMAT f, ID3D11Texture2D** t, ID3D11ShaderResourceView** srv) {
    D3D11_TEXTURE2D_DESC td{};
    td.Width = w; td.Height = h; td.MipLevels = td.ArraySize = 1; td.Format = f; td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT; td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    if (FAILED(g.dev->CreateTexture2D(&td, nullptr, t))) return false;
    D3D11_SHADER_RESOURCE_VIEW_DESC sd{};
    sd.Format = SrvFormat(f); sd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D; sd.Texture2D.MipLevels = 1;
    return SUCCEEDED(g.dev->CreateShaderResourceView(*t, &sd, srv));
}

// the pipeline state we touch, put back after (LP2's renderer and ImGui's backend expect theirs)
struct Saved {
    ID3D11RenderTargetView* rtv[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT] = {};
    ID3D11DepthStencilView* dsv = nullptr;
    ID3D11BlendState* blend = nullptr; FLOAT bf[4] = {}; UINT mask = 0;
    ID3D11DepthStencilState* ds = nullptr; UINT sref = 0;
    ID3D11RasterizerState* rs = nullptr;
    UINT nvp = D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE; D3D11_VIEWPORT vp[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE];
    ID3D11VertexShader* vs = nullptr; ID3D11PixelShader* ps = nullptr; ID3D11GeometryShader* gs = nullptr;
    ID3D11HullShader* hs = nullptr; ID3D11DomainShader* dsh = nullptr;
    ID3D11ClassInstance* vsi[256]; UINT nvsi = 256; ID3D11ClassInstance* psi[256]; UINT npsi = 256;
    ID3D11ClassInstance* gsi[256]; UINT ngsi = 256;
    ID3D11ShaderResourceView* srv[2] = {}; ID3D11SamplerState* smp[3] = {}; ID3D11Buffer* cb = nullptr;
    ID3D11InputLayout* il = nullptr; D3D11_PRIMITIVE_TOPOLOGY topo = D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED;
    void Take(ID3D11DeviceContext* c) {
        c->OMGetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, rtv, &dsv);
        c->OMGetBlendState(&blend, bf, &mask);
        c->OMGetDepthStencilState(&ds, &sref);
        c->RSGetState(&rs);
        c->RSGetViewports(&nvp, vp);
        c->VSGetShader(&vs, vsi, &nvsi); c->PSGetShader(&ps, psi, &npsi); c->GSGetShader(&gs, gsi, &ngsi);
        c->HSGetShader(&hs, nullptr, nullptr); c->DSGetShader(&dsh, nullptr, nullptr);
        c->PSGetShaderResources(0, 2, srv); c->PSGetSamplers(0, 3, smp); c->PSGetConstantBuffers(0, 1, &cb);
        c->IAGetInputLayout(&il); c->IAGetPrimitiveTopology(&topo);
    }
    void Put(ID3D11DeviceContext* c) {
        c->OMSetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, rtv, dsv);
        c->OMSetBlendState(blend, bf, mask);
        c->OMSetDepthStencilState(ds, sref);
        c->RSSetState(rs);
        c->RSSetViewports(nvp, vp);
        c->VSSetShader(vs, vsi, nvsi); c->PSSetShader(ps, psi, npsi); c->GSSetShader(gs, gsi, ngsi);
        c->HSSetShader(hs, nullptr, 0); c->DSSetShader(dsh, nullptr, 0);
        c->PSSetShaderResources(0, 2, srv); c->PSSetSamplers(0, 3, smp); c->PSSetConstantBuffers(0, 1, &cb);
        c->IASetInputLayout(il); c->IASetPrimitiveTopology(topo);
        for (auto*& p : rtv) Rel(p);
        Rel(dsv); Rel(blend); Rel(ds); Rel(rs); Rel(vs); Rel(ps); Rel(gs); Rel(hs); Rel(dsh);
        for (UINT i = 0; i < nvsi && i < 256; i++) Rel(vsi[i]);
        for (UINT i = 0; i < npsi && i < 256; i++) Rel(psi[i]);
        for (UINT i = 0; i < ngsi && i < 256; i++) Rel(gsi[i]);
        for (auto*& p : srv) Rel(p);
        for (auto*& p : smp) Rel(p);
        Rel(cb); Rel(il);
    }
};

void Euler(const float* a, float m[3][3]) {   // LP1 0x00642640 (rows)
    float sx = sinf(a[0]), cx = cosf(a[0]), sy = sinf(a[1]), cy = cosf(a[1]), sz = sinf(a[2]), cz = cosf(a[2]);
    m[0][0] = cz * cy;              m[0][1] = sz * cy;              m[0][2] = -sy;
    m[1][0] = cz * sy * sx - sz * cx; m[1][1] = sz * sy * sx + cz * cx; m[1][2] = cy * sx;
    m[2][0] = cz * sy * cx + sz * sx; m[2][1] = sz * sy * cx - cz * sx; m[2][2] = cy * cx;
}

// the constant block of one pass
void Params(const Pass& p, float c[6][4], UINT w, UINT h) {
    memset(c, 0, sizeof(float) * 24);
    const float* v = p.v;
    switch (p.kind) {
    case kCS: {   // M = diag(mScale) x euler(mAngle): row r = scale[r] x euler row r
        float e[3][3];
        Euler(v, e);
        for (int r = 0; r < 3; r++) for (int k = 0; k < 3; k++) c[r][k] = v[3 + r] * e[r][k];
        break;
    }
    case kTV:
        c[0][0] = v[0]; c[0][1] = v[0] * v[1]; c[0][2] = v[2]; c[0][3] = v[3];
        c[1][0] = g_noiseOfs[0]; c[1][1] = g_noiseOfs[1]; c[1][2] = v[4] < 1.f ? 1.f : v[4]; c[1][3] = v[5];
        c[2][0] = g_shock[0]; c[2][1] = g_shock[1]; c[2][2] = g_shock[2]; c[2][3] = g_shock[3];
        c[3][0] = v[10] + 1.f; c[3][1] = v[11] + 1.f; c[3][2] = w / 256.f; c[3][3] = h / 256.f;
        // blank band: bottom and half height as screen fractions from the bottom (LP1 720-pixel units), alpha
        c[5][0] = v[12] != 0.f ? g_blankPos / 720.f : -10.f; c[5][1] = v[15] * 0.5f / 720.f; c[5][2] = v[14] / 255.f;
        break;
    case kHZ:
        c[0][0] = g_hazeShift[0]; c[0][1] = g_hazeShift[1];
        break;
    case kHSV:
        c[0][0] = v[0] / 360.f; c[0][1] = v[1]; c[0][2] = v[2];
        break;
    case kRB:   // samples start width cx cy threshold
        c[0][0] = v[1]; c[0][1] = v[2]; c[0][2] = v[3]; c[0][3] = v[4];
        c[1][0] = v[5]; c[1][1] = v[0] < 1.f ? 16.f : v[0];
        c[2][0] = c[2][1] = c[2][2] = c[2][3] = 1.f;
        break;
    case kFB:   // start width cx cy alpha reset: LP1 hands the shader start + width (and no width)
        c[0][0] = v[0] + v[1]; c[0][1] = 0.f; c[0][2] = v[2]; c[0][3] = v[3];
        c[1][0] = v[5] != 0.f ? 0.f : v[4];
        c[2][0] = c[2][1] = c[2][2] = c[2][3] = 1.f;
        break;
    case kLC:   // lcg: inBlack rgb, inWhite rgb, gamma rgb, outBlack rgb, outWhite rgb (LP1 units 0..255; gamma as is)
        for (int r = 0; r < 5; r++) for (int k = 0; k < 3; k++) c[r][k] = r == 2 ? v[r * 3 + k] : v[r * 3 + k] / 255.f;
        break;
    default: break;
    }
}

void DrawList(IDXGISwapChain* sc, const Pass* plist, int np, const bool* fbStep) {
    if (!Init(sc)) return;
    ID3D11Texture2D* back = nullptr;
    if (FAILED(sc->GetBuffer(0, __uuidof(ID3D11Texture2D), (void**)&back)) || !back) return;
    D3D11_TEXTURE2D_DESC bd;
    back->GetDesc(&bd);
    if (bd.SampleDesc.Count != 1) { back->Release(); return; }
    if (bd.Width != g.w || bd.Height != g.h || bd.Format != g.fmt) {
        FreeTargets();
        if (!MakeTex(bd.Width, bd.Height, bd.Format, &g.tmp, &g.tmpSrv)) { FreeTargets(); back->Release(); return; }
        g.w = bd.Width; g.h = bd.Height; g.fmt = bd.Format;
    }
    D3D11_RENDER_TARGET_VIEW_DESC rvd{};
    rvd.Format = SrvFormat(bd.Format); rvd.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
    ID3D11RenderTargetView* rtv = nullptr;
    if (FAILED(g.dev->CreateRenderTargetView(back, &rvd, &rtv)) || !rtv) { back->Release(); return; }
    ID3D11DeviceContext* c = g.ctx;
    Saved sv;
    sv.Take(c);
    ID3D11ShaderResourceView* nullSrv[2] = {};
    c->PSSetShaderResources(0, 2, nullSrv);
    D3D11_VIEWPORT vp{0, 0, (float)bd.Width, (float)bd.Height, 0, 1};
    c->RSSetViewports(1, &vp);
    c->RSSetState(g.rs);
    c->OMSetBlendState(g.blend, nullptr, 0xFFFFFFFF);
    c->OMSetDepthStencilState(g.ds, 0);
    c->IASetInputLayout(nullptr);
    c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    c->VSSetShader(g.vs, nullptr, 0);
    c->GSSetShader(nullptr, nullptr, 0); c->HSSetShader(nullptr, nullptr, 0); c->DSSetShader(nullptr, nullptr, 0);
    c->PSSetSamplers(0, 3, g.smp);
    c->PSSetConstantBuffers(0, 1, &g.cb);
    for (int pi = 0; pi < np; pi++) {
        const Pass& p = plist[pi];
        int fi = p.kind == kFB ? (p.idx & 3) : -1;
        if (fi >= 0 && !g.fb[fi] && !MakeTex(bd.Width, bd.Height, bd.Format, &g.fb[fi], &g.fbSrv[fi])) continue;
        c->OMSetRenderTargets(0, nullptr, nullptr);
        c->CopyResource(g.tmp, back);
        // a feedback filter not drawn the Present before starts from this frame (LP1: drawn the tick before or not)
        if (fi >= 0 && g.fbDrawn[fi] + 1 != g_presents) c->CopyResource(g.fb[fi], back);
        float cb[6][4];
        Params(p, cb, bd.Width, bd.Height);
        D3D11_MAPPED_SUBRESOURCE ms;
        if (FAILED(c->Map(g.cb, 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) continue;
        memcpy(ms.pData, cb, sizeof cb);
        c->Unmap(g.cb, 0);
        ID3D11ShaderResourceView* srv[2] = {g.tmpSrv, p.kind == kTV ? g.noiseSrv : fi >= 0 ? g.fbSrv[fi] : nullptr};
        c->OMSetRenderTargets(1, &rtv, nullptr);
        c->PSSetShaderResources(0, 2, srv);
        c->PSSetShader(g.ps[p.kind], nullptr, 0);
        c->Draw(3, 0);
        c->PSSetShaderResources(0, 2, nullSrv);
        if (fi >= 0) {
            c->OMSetRenderTargets(0, nullptr, nullptr);
            if (fbStep[fi]) c->CopyResource(g.fb[fi], back);   // the history steps once per demo frame (LP1's tick)
            g.fbDrawn[fi] = g_presents;
        }
        g_draws++;
    }
    sv.Put(c);
    rtv->Release();
    back->Release();
}

// LP2's own TV noise / radial blur draws (thiscall, one argument, RET 4), skipped while ours draw that demo's
using Draw_t = void(__fastcall*)(BYTE* self, void* edx, int ctx);
Draw_t oTv, oRb;
constexpr uintptr_t kTvDraw = 0x004677E0, kTvVtable = 0x016DF978;   // uTVNoiseFilter::vfunc_09 / vtable (not respawn's)
constexpr uintptr_t kRbDraw = 0x0046C5C0, kRbVtable = 0x016DFAFC;   // uRadialBlurFilter::vfunc_09 / vtable

void __fastcall hkTv(BYTE* self, void* edx, int ctx) {
    bool skip = false;
    { std::lock_guard<std::mutex> l(g_m); skip = g_tvSkip; }
    if (skip && *(uintptr_t*)self == kTvVtable) { g_lp2TvSkipped++; return; }
    oTv(self, edx, ctx);
}
void __fastcall hkRb(BYTE* self, void* edx, int ctx) {
    bool skip = false;
    { std::lock_guard<std::mutex> l(g_m); skip = g_rbSkip; }
    if (skip && *(uintptr_t*)self == kRbVtable) { g_lp2RbSkipped++; return; }
    oRb(self, edx, ctx);
}

}  // namespace

void Lp1DemoPostFrame() { Compute(); }   // game thread: Lp1DemoFrame (lp1_demo.cpp)

static void DrawGuarded(IDXGISwapChain* sc, const Pass* p, int n, const bool* fbStep) {   // no C++ objects here (__try)
    __try { DrawList(sc, p, n, fbStep); }
    __except (EXCEPTION_EXECUTE_HANDLER) { g_on = 0; Log("lp1 demopost: off after an exception in the Present pass"); }
}

void Lp1DemoPostPresent(IDXGISwapChain* sc) {   // overlay.cpp hkPresent, before the shot / our overlay
    std::vector<Pass> passes;
    bool fbStep[4];
    {
        std::lock_guard<std::mutex> l(g_m);
        g_presents++;
        if (!g_on || g_passes.empty()) return;
        passes = g_passes;
        memcpy(fbStep, g_fbStep, sizeof fbStep);
        for (auto& s : g_fbStep) s = false;
    }
    DrawGuarded(sc, passes.data(), (int)passes.size(), fbStep);
}

// Cine9 2026-12-02 (Chris: "Yes, like LP1"): LP1's demo motion blur (converted to uEventMotionBlurFilter by lp1_demo.py)
// draws in LP1 cut-scenes although [Feel] MotionBlur=0 skips every motion blur (feel\blur.cpp asks here). Gameplay
// (uInGameMotionBlurFilter) and LP2's own cut-scenes stay off. [LP1Test] DemoMotionBlur=0 = off in LP1 demos too.
constexpr uintptr_t kEventMotionBlurVtable = 0x01387BD4;   // uEventMotionBlurFilter (dti_classes.csv)
// lp1_interior.cpp: true while this demo's LP1 level correct is drawn here (the area's colour correct then carries only
// the "pre" curve: our raw picture -> LP1's picture before its grade)
bool Lp1DemoPostOwnsGrade() { std::lock_guard<std::mutex> l(g_m); return g_on && g_ownsGrade; }

bool Lp1DemoBlurAllowed(void* self) {
    if (!self || *(uintptr_t*)self != kEventMotionBlurVtable) return false;
    std::lock_guard<std::mutex> l(g_m);
    if (!g_mblur || !g_demoNow) return false;
    g_mblurDraws++;
    return true;
}

void Lp1DemoPostInstall() {
    g_on = IniInt(L"DemoPost", 1);
    g_mblur = IniInt(L"DemoMotionBlur", 1);
    const wchar_t* keys[kKinds] = {L"DemoPostCS", L"DemoPostTV", L"DemoPostHSV", L"DemoPostRB", L"DemoPostFB", L"DemoPostLC",
                                   L"DemoPostHZ"};
    for (int i = 0; i < kKinds; i++) g_passOn[i] = IniInt(keys[i], 1);
    HookCode((void*)kTvDraw, (void*)hkTv, (void**)&oTv, "uTVNoiseFilter::vfunc_09 0x004677E0 (LP1 demo post)");
    HookCode((void*)kRbDraw, (void*)hkRb, (void**)&oRb, "uRadialBlurFilter::vfunc_09 0x0046C5C0 (LP1 demo post)");
    Log("lp1 demopost: installed (DemoPost=%d; cs %d tv %d hsv %d rb %d fb %d)", g_on, g_passOn[0], g_passOn[1], g_passOn[2],
        g_passOn[3], g_passOn[4]);
}

namespace door {

Json DemoPostCommand(const std::vector<std::string>& args, const std::string& agent) {
    auto arg = [&](size_t i) { return i < args.size() ? args[i] : std::string(); };
    std::string sub = door::Lower(arg(0));
    Json j = Json::Object();
    std::lock_guard<std::mutex> l(g_m);
    if (sub == "tune") {
        std::string n = door::Lower(arg(1));
        int v = atoi(arg(2).c_str());
        bool ok = false;
        if (n == "on") { g_on = v; ok = true; }
        if (n == "mblur") { g_mblur = v; ok = true; }
        for (int i = 0; i < kKinds; i++) if (n == kKindName[i]) { g_passOn[i] = v; ok = true; }
        if (!ok) { j["ok"] = false; j["error"] = "demopost tune <on|cs|tv|hsv|rb|fb> <0|1>"; return j; }
        Log("lp1 demopost: %s %s = %d", agent.c_str(), n.c_str(), v);
    } else if (sub == "reload") {
        g_demos.clear();
    } else if (!sub.empty() && sub != "status") {
        j["ok"] = false; j["error"] = "demopost [status] | tune <on|cs|tv|hsv|rb|fb> <0|1> | reload";
        return j;
    }
    j["ok"] = true;
    j["on"] = g_on;
    Json po = Json::Object();
    for (int i = 0; i < kKinds; i++) po[kKindName[i]] = g_passOn[i];
    j["passes_on"] = po;
    j["demo"] = g_demo; j["frame"] = g_frame;
    Json ps = Json::Array();
    for (auto& p : g_passes) {
        Json e = Json::Object();
        e["kind"] = kKindName[p.kind]; e["index"] = p.idx; e["prio"] = p.prio;
        Json v = Json::Array();
        for (int i = 0; i < 8; i++) v.push(Json(p.v[i]));
        e["v"] = v;
        ps.push(e);
    }
    j["active"] = ps;
    j["lp2_tv_skip"] = g_tvSkip; j["lp2_rb_skip"] = g_rbSkip;
    j["lp2_tv_skipped"] = g_lp2TvSkipped; j["lp2_rb_skipped"] = g_lp2RbSkipped;
    j["draws"] = g_draws; j["presents"] = g_presents;
    j["owns_grade"] = g_ownsGrade;
    j["demo_now"] = g_demoNow; j["motion_blur"] = g_mblur; j["motion_blur_draws"] = g_mblurDraws;
    j["gpu_ready"] = g.dev != nullptr; j["gpu_failed"] = g.failed;
    j["size"] = std::to_string(g.w) + "x" + std::to_string(g.h);
    j["error"] = g_err;
    return j;
}

}  // namespace door
