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
//   VolumeNoise (Cine10 2026-12-03; LP1 0x0058BFF0 / update 0x0058D020, PS 0x79e0): d22x01's grey-green haze, lerp to
//     mColor by fbm(view ray) x ease(depth) x alpha. The depth is LP2's scene depth target: LP2 unbinds it before
//     Present and it has no shader-resource bind, so OMSetRenderTargets is watched while a vn pass is wanted and the
//     last back-buffer-sized depth target is copied into a sampleable texture each Present (DepthSource).
// The accumulating / random parts (feedback history, noise offsets, shocks) advance once per demo frame (1/30 s, LP1's
// timeline rate), so the look doesn't depend on our frame rate; paused = frozen.
// A pass LP1 draws before its level correct (its priority below the demo's uLevelCorrectFilter: d22x06's HSV 20 < 32)
// is left out: ours all run after our grade (the area's colour correct), which made d22x06 bluish-grey -> grey.
//
// Data: nativePC\lpc\demo\<demo>\lp1_post.txt (work\lp1-port\lp1_demo_post.py; line formats there). No file = nothing.
// LPC.ini [LP1Test] DemoPost=1 (0 = off: LP2's own TV noise / radial blur draw as before), DemoPostTV / DemoPostHSV /
// DemoPostCS / DemoPostRB / DemoPostFB / DemoPostHZ / DemoPostVN = 1 (each pass alone; door: demopost tune <pass> 0|1;
// vn debug: demopost tune vndebug 1 draws the depth term, vnrev 1 reads LP2's depth as reversed Z).
// Door: demopost [status] | tune <cs|tv|hsv|rb|fb|on> <0|1> | reload
#include "../door/door_internal.h"
#include "../lpc.h"
#include "lp1_demo.h"
#include "lp1_glare.h"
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

enum Kind { kCS, kTV, kHSV, kRB, kFB, kLC, kHZ, kVN, kGL, kKinds };   // kLC: LP1's level correct (only demos with a pass before it)
const char* kKindName[kKinds] = {"cs", "tv", "hsv", "rb", "fb", "lcg", "hz", "vn", "gl"};   // gl: LP1 glare keys, drawn by lp1_glare.cpp before the grade (Room1 2026-12-23)
constexpr int kMaxV = 17;

struct Key { float f; int lerp; int on; float v[kMaxV]; };
struct Filter { Kind kind; int idx; int prio; std::vector<Key> keys; };
struct DemoPost { bool loaded = false, ownsGrade = false; int lcPrio = -1; std::vector<Filter> filters; };   // lcPrio: LP1 level correct (our grade)

// one pass to draw at the next Present (game thread fills, Present thread draws)
struct Pass {
    Kind kind; int idx; int prio;
    float v[kMaxV];
    float x[16];   // Cine10: per-pass extras (vn: noise offset xyz, camera right / up / back, near, far)
};

std::mutex g_m;
std::map<std::string, DemoPost> g_demos;
int g_on = 1;
int g_passOn[kKinds] = {1, 1, 1, 1, 1, 1, 1, 1, 1};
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

// Cine10 2026-12-03: LP1 uVolumeNoiseFilter (d22x01's green noise haze). Update uFilter::vfunc_06 0x0058D020: offset
// (+0x30) += (eye - last eye) x 0.00078125 x mMoveScale x dt + mDirection x mSpeed x dt, each component wrapped to
// -1..1 (> 1 -> -1, < -1 -> 1). Draw 0x0058BFF0 / PS 0x79e0: ray = ViewI (u, -v, -1) (uv 0..1 from the top left, not
// centred); fbm = 0.5 / 0.25 / 0.125 / 0.0625 x VolumeNoise(ray x mTexScale x 1 / 2 / 4 / 8 + offset); amount =
// max(fbm + mBias, 0) x ease(depth) x mColor.a; out = lerp(frame, mColor.rgb, amount). ease = Bezier(0, e.x, e.y, 1) at
// t = 0.5 + 0.5 x (depth below mDepthCenter: -(c - d) / c, above: (d - c) / (1 - c)), d = the hardware depth (LP1's
// noise fog PS 0xc010 reconstructs world positions from the same kind of texture through ViewProjI).
float g_vnOfs[3], g_vnEye[3];
bool g_vnEyeSet = false;
float g_vnCam[12];                 // right, up, back (world), near, far, (unused)
bool g_vnCamOk = false;
int g_vnDebug = 0;                 // door demopost tune vndebug 1: draw LP1's depth term (grey) instead
int g_vnRev = 0;                   // door demopost tune vnrev 1: LP2's depth read as reversed Z
unsigned g_vnDepthSrc = 0;         // 0 none (ease = 1), 1 LP2's depth (standard), 2 (reversed): Present thread
char g_vnDepthInfo[200] = "";      // what was bound at Present (door status; Present thread writes, a torn read is harmless)

constexpr uintptr_t kSCamera = 0x018D0CDC;   // g_sCamera; viewport camera = *(sCamera + 0x34)
bool ReadCamRaw(float* pos, float* up, float* tgt, float* nf) {   // no C++ objects (__try)
    __try {
        BYTE* s = *(BYTE**)kSCamera;
        if (!s) return false;
        BYTE* c = *(BYTE**)(s + 0x34);
        if (!c) return false;
        memcpy(pos, c + 0x40, 12); memcpy(up, c + 0x50, 12); memcpy(tgt, c + 0x60, 12);
        nf[0] = *(float*)(c + 0x28); nf[1] = *(float*)(c + 0x24);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
void Norm(float* v) { float l = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); if (l > 1e-6f) { v[0] /= l; v[1] /= l; v[2] /= l; } }
void Cross(const float* a, const float* b, float* o) {
    o[0] = a[1] * b[2] - a[2] * b[1]; o[1] = a[2] * b[0] - a[0] * b[2]; o[2] = a[0] * b[1] - a[1] * b[0];
}
// the viewport camera's axes (MT is right-handed: the camera looks down -back), eye for LP1's move term
bool VnCamera(float* eye) {
    float pos[3], up[3], tgt[3], nf[2];
    if (!ReadCamRaw(pos, up, tgt, nf)) return false;
    float back[3] = {pos[0] - tgt[0], pos[1] - tgt[1], pos[2] - tgt[2]}, right[3], up2[3];
    Norm(back); Cross(up, back, right); Norm(right); Cross(back, right, up2);
    if (!(fabsf(right[0]) + fabsf(right[1]) + fabsf(right[2]) > 0.5f)) return false;
    for (int i = 0; i < 3; i++) { g_vnCam[i] = right[i]; g_vnCam[3 + i] = up2[i]; g_vnCam[6 + i] = back[i]; eye[i] = pos[i]; }
    g_vnCam[9] = nf[0] > 0.f ? nf[0] : 16.f; g_vnCam[10] = nf[1] > nf[0] ? nf[1] : 4000000.f;
    return true;
}
void VnTick(const float* v) {   // v: r g b a texScale bias easeX easeY depthCenter dirx diry dirz speed moveScale
    float eye[3];
    bool cam = VnCamera(eye);
    for (int c = 0; c < 3; c++) {
        if (cam && g_vnEyeSet) g_vnOfs[c] += (eye[c] - g_vnEye[c]) * 0.00078125f * v[13];
        g_vnOfs[c] += v[9 + c] * v[12];
        if (g_vnOfs[c] > 1.f) g_vnOfs[c] = -1.f;
        if (g_vnOfs[c] < -1.f) g_vnOfs[c] = 1.f;
    }
    if (cam) { memcpy(g_vnEye, eye, sizeof eye); g_vnEyeSet = true; }
}

// LP1 uToneMapFilter's glare keys (line in lp1_demo_post.py) for lp1_glare.cpp; null = none now
void Glare(const float* v) {
    if (!v) { Lp1GlareSet(nullptr); return; }
    Lp1Glare s;
    s.star = v[0] != 0.f; s.starThreshold = v[1]; s.starOffset = v[2];
    s.starScale = v[6]; s.starInclination = v[7];
    s.bloom = v[8] != 0.f; s.bloomThreshold = v[9]; s.bloomOffset = v[10]; s.bloomScale = v[14];
    s.starSat = v[15];
    for (int c = 0; c < 3; c++) { s.starColor[c] = v[3 + c]; s.bloomColor[c] = v[11 + c]; }
    Lp1GlareSet(&s);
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
    if (!g_on || !playing) { Glare(nullptr); g_demo.clear(); g_frame = -1.f; g_tick = -1; return; }
    DemoPost& d = g_demos[name];
    if (!d.loaded) Load(name, d);
    bool glare = false;
    if (g_demo != name) { g_demo = name; g_tick = -1; memset(g_vnOfs, 0, sizeof g_vnOfs); g_vnEyeSet = false; }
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
        if (f.kind == kGL) {   // before the grade, on LP2's tone map (lp1_glare.cpp), not in the Present list
            if (g_passOn[kGL] && Eval(f.keys, fr, &k) && k.on) { Glare(k.v); glare = true; }
            continue;
        }
        // LP1 draws this one before its level correct (d22x06's HSV 20 < 32): ours would come after our grade, the
        // wrong order (measured: d22x06 f265 blue - red 14.6 -> 5.3, LP1 21.5), so it is left out
        if (!d.ownsGrade && d.lcPrio >= 0 && f.prio < d.lcPrio) continue;
        if (!g_passOn[f.kind] || !Eval(f.keys, fr, &k)) continue;
        if (f.kind == kVN && step) VnTick(k.v);   // Cine10: LP1's update runs while the filter moves, drawn or not
        if (!k.on) continue;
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
        Pass p{f.kind, f.idx, f.prio, {}, {}};
        memcpy(p.v, k.v, sizeof p.v);
        if (f.kind == kVN) {   // Cine10: this frame's camera (it moves every frame, the offset once a tick)
            float eye[3];
            g_vnCamOk = VnCamera(eye);
            if (!g_vnCamOk) continue;
            memcpy(p.x, g_vnOfs, sizeof g_vnOfs);
            memcpy(p.x + 3, g_vnCam, 11 * sizeof(float));
        }
        g_passes.push_back(p);
    }
    if (!glare) Glare(nullptr);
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
// Cine10: LP1 XfFilter 0x79e0 (uVolumeNoiseFilter). p0 = colour, p1 = (offset xyz, texScale), p2 = (bias, ease xy, depth
// centre), p3 / p4 / p5 = camera right / up / back (world) with w = near, far, depth mode (0 none: ease at depth 1;
// 1 LP2 depth standard, 2 reversed); tVol = VolumeNoise 32^3 (linear, wrap), tDepth = LP2's scene depth
Texture3D tVol : register(t2);
Texture2D tDepth : register(t3);
SamplerState sVol : register(s3);
float4 ps_vn(VO i) : SV_Target {
    float3 dir = i.uv.x * p3.xyz - i.uv.y * p4.xyz - p5.xyz;
    float3 d = dir * p1.w;
    float n = tVol.Sample(sVol, d + p1.xyz).x * 0.5 + tVol.Sample(sVol, d * 2 + p1.xyz).x * 0.25 +
              tVol.Sample(sVol, d * 4 + p1.xyz).x * 0.125 + tVol.Sample(sVol, d * 8 + p1.xyz).x * 0.0625;
    n = max(n + p2.x, 0);
    float dl = 1;   // LP1's hardware depth of this pixel (no depth: far)
    bool dbg = p5.w > 3.5;
    float mode = dbg ? p5.w - 4 : p5.w;
    if (mode > 0.5) {
        float zb = tDepth.Sample(sPoint, i.uv).x, nr = p3.w, fr = p4.w;
        float z = mode < 1.5 ? nr * fr / max(fr - zb * (fr - nr), 1e-3) : nr * fr / max(nr + zb * (fr - nr), 1e-3);
        dl = saturate((1 - nr / max(z, nr)) * fr / (fr - nr));
    }
    float c = p2.w;
    float s = dl < c ? clamp(-(c - dl) / max(c, 1e-4), -1, 0) : saturate((dl - c) / max(1 - c, 1e-4));
    float t = 0.5 * s + 0.5;
    float w = 3 * t * (1 - t) * (1 - t) * p2.y + 3 * t * t * (1 - t) * p2.z + t * t * t;
    float4 f = tScene.Sample(sPoint, i.uv);
    if (dbg) return float4(w, dl, saturate(log2(max(dl == 1 ? 1 : 1 / max(1 - dl, 1e-6), 1)) / 20), 1);   // r ease, g depth, b log
    return float4(lerp(f.rgb, p0.rgb, n * w * p0.a), f.a);
}
)";

struct Gpu {
    ID3D11Device* dev = nullptr;
    ID3D11DeviceContext* ctx = nullptr;
    ID3D11VertexShader* vs = nullptr;
    ID3D11PixelShader* ps[kKinds] = {};
    ID3D11Buffer* cb = nullptr;
    ID3D11SamplerState* smp[4] = {};
    ID3D11BlendState* blend = nullptr;
    ID3D11RasterizerState* rs = nullptr;
    ID3D11DepthStencilState* ds = nullptr;
    ID3D11Texture2D* noise = nullptr;
    ID3D11ShaderResourceView* noiseSrv = nullptr;
    ID3D11Texture3D* vol = nullptr;          // Cine10: VolumeNoise 32^3 (uVolumeNoiseFilter)
    ID3D11ShaderResourceView* volSrv = nullptr;
    ID3D11Resource* depthRes = nullptr;      // Cine10: LP2's depth target seen at Present (not owned: compared only)
    ID3D11ShaderResourceView* depthSrv = nullptr;
    ID3D11Texture2D* depthCopy = nullptr;    // Cine10: sampleable copy of LP2's depth (its texture has no SRV bind)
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
    Rel(g.depthSrv); Rel(g.depthCopy); g.depthRes = nullptr;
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
    const char* ps[kKinds] = {"ps_cs", "ps_tv", "ps_hsv", "ps_rb", "ps_fb", "ps_lc", "ps_hz", "ps_vn", nullptr};
    for (int i = 0; i < kKinds; i++) {
        if (!ps[i]) continue;   // gl: lp1_glare.cpp's own shaders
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
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;   // Cine10: VolumeNoise (LP1's VolumeSampler: linear, wrap)
    g.dev->CreateSamplerState(&sd, &g.smp[3]);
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
    // Cine10: LP1's system\filter\VolumeNoise stand-in: the haze pass's hashed 32^3 lattice (values 0..1, mean ~0.5)
    std::vector<unsigned char> vx(32 * 32 * 32);
    for (int z = 0; z < 32; z++) for (int y = 0; y < 32; y++) for (int x = 0; x < 32; x++)
        vx[(z * 32 + y) * 32 + x] = (unsigned char)(Lattice(x, y, z) * 255.f + 0.5f);
    D3D11_TEXTURE3D_DESC t3{};
    t3.Width = t3.Height = t3.Depth = 32; t3.MipLevels = 1; t3.Format = DXGI_FORMAT_R8_UNORM;
    t3.Usage = D3D11_USAGE_IMMUTABLE; t3.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA s3{vx.data(), 32, 32 * 32};
    if (FAILED(g.dev->CreateTexture3D(&t3, &s3, &g.vol)) || FAILED(g.dev->CreateShaderResourceView(g.vol, nullptr, &g.volSrv))) return false;
    if (!g.cb || !g.smp[0] || !g.smp[1] || !g.smp[2] || !g.smp[3] || !g.blend || !g.rs || !g.ds) return false;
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
    ID3D11ShaderResourceView* srv[4] = {}; ID3D11SamplerState* smp[4] = {}; ID3D11Buffer* cb = nullptr;
    ID3D11InputLayout* il = nullptr; D3D11_PRIMITIVE_TOPOLOGY topo = D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED;
    void Take(ID3D11DeviceContext* c) {
        c->OMGetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, rtv, &dsv);
        c->OMGetBlendState(&blend, bf, &mask);
        c->OMGetDepthStencilState(&ds, &sref);
        c->RSGetState(&rs);
        c->RSGetViewports(&nvp, vp);
        c->VSGetShader(&vs, vsi, &nvsi); c->PSGetShader(&ps, psi, &npsi); c->GSGetShader(&gs, gsi, &ngsi);
        c->HSGetShader(&hs, nullptr, nullptr); c->DSGetShader(&dsh, nullptr, nullptr);
        c->PSGetShaderResources(0, 4, srv); c->PSGetSamplers(0, 4, smp); c->PSGetConstantBuffers(0, 1, &cb);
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
        c->PSSetShaderResources(0, 4, srv); c->PSSetSamplers(0, 4, smp); c->PSSetConstantBuffers(0, 1, &cb);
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
    case kVN:   // Cine10: r g b a texScale bias easeX easeY depthCenter ...; x = offset xyz, right, up, back, near, far
        for (int k = 0; k < 4; k++) c[0][k] = v[k];
        c[1][0] = p.x[0]; c[1][1] = p.x[1]; c[1][2] = p.x[2]; c[1][3] = v[4];
        c[2][0] = v[5]; c[2][1] = v[6]; c[2][2] = v[7]; c[2][3] = v[8];
        for (int k = 0; k < 3; k++) { c[3][k] = p.x[3 + k]; c[4][k] = p.x[6 + k]; c[5][k] = p.x[9 + k]; }
        c[3][3] = p.x[12]; c[4][3] = p.x[13];
        c[5][3] = (float)(g_vnDepthSrc ? (g_vnRev ? 2 : 1) : 0) + (g_vnDebug ? 4.f : 0.f);
        break;
    default: break;
    }
}

// Cine10: LP2's scene depth at Present. The depth-stencil view still bound when Present comes (sv.dsv) is used if its
// texture is the back buffer's size, single-sampled and was created with a shader-resource bind flag (typeless
// formats get their depth view format). Its contents are LP2's last depth pass (door demopost: depth_info).
DXGI_FORMAT DepthSrvFormat(DXGI_FORMAT f) {
    switch (f) {
    case DXGI_FORMAT_R24G8_TYPELESS: case DXGI_FORMAT_D24_UNORM_S8_UINT: return DXGI_FORMAT_R24_UNORM_X8_TYPELESS;
    case DXGI_FORMAT_R32_TYPELESS: case DXGI_FORMAT_D32_FLOAT: return DXGI_FORMAT_R32_FLOAT;
    case DXGI_FORMAT_R32G8X24_TYPELESS: case DXGI_FORMAT_D32_FLOAT_S8X24_UINT: return DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS;
    case DXGI_FORMAT_R16_TYPELESS: case DXGI_FORMAT_D16_UNORM: return DXGI_FORMAT_R16_UNORM;
    default: return DXGI_FORMAT_UNKNOWN;
    }
}
// LP2 unbinds its scene depth before Present ("no DSV bound at Present" in d22x01), so OMSetRenderTargets is watched
// (hooked once the first vn pass draws): the last depth target LP2 binds whose texture is the back buffer's size and
// single-sampled is kept (one reference) for the next Present. LP2's is R24G8_TYPELESS with bind 0x40 only (not
// sampleable): DepthSource copies it into our own sampleable texture each Present.
using OMSet_t = void(STDMETHODCALLTYPE*)(ID3D11DeviceContext*, UINT, ID3D11RenderTargetView* const*, ID3D11DepthStencilView*);
OMSet_t oOMSet = nullptr;
SRWLOCK g_depthLock = SRWLOCK_INIT;
ID3D11Resource* g_depthSeen = nullptr;      // under g_depthLock, one reference
volatile LONG g_bbW = 0, g_bbH = 0;          // back buffer size (DrawList)
volatile LONG g_depthWatch = 0;              // 1 while a vn pass is wanted (the hook does nothing otherwise)
unsigned g_depthBinds = 0, g_dsvBinds = 0;
char g_dsvLast[160] = "";                    // the last depth target bound that did not qualify (door status)
void STDMETHODCALLTYPE hkOMSet(ID3D11DeviceContext* self, UINT n, ID3D11RenderTargetView* const* rtv, ID3D11DepthStencilView* dsv) {
    if (dsv && g_depthWatch) {
        ID3D11Resource* r = nullptr;
        dsv->GetResource(&r);
        ID3D11Texture2D* t = nullptr;
        if (r && SUCCEEDED(r->QueryInterface(__uuidof(ID3D11Texture2D), (void**)&t)) && t) {
            D3D11_TEXTURE2D_DESC d; t->GetDesc(&d);
            if (d.SampleDesc.Count == 1 && (LONG)d.Width == g_bbW &&
                (LONG)d.Height == g_bbH && DepthSrvFormat(d.Format) != DXGI_FORMAT_UNKNOWN) {
                AcquireSRWLockExclusive(&g_depthLock);
                if (g_depthSeen != r) { if (g_depthSeen) g_depthSeen->Release(); g_depthSeen = r; r->AddRef(); }
                g_depthBinds++;
                ReleaseSRWLockExclusive(&g_depthLock);
            } else if (d.Width * d.Height >= 256u * 256u) {
                _snprintf_s(g_dsvLast, _TRUNCATE, "%ux%u fmt %d bind 0x%X samples %u", d.Width, d.Height, (int)d.Format,
                            d.BindFlags, d.SampleDesc.Count);
            }
            g_dsvBinds++;
            t->Release();
        }
        if (r) r->Release();
    }
    oOMSet(self, n, rtv, dsv);
}
void HookOMSet() {
    static bool tried = false;
    if (tried || !g.ctx) return;
    tried = true;
    void* fn = (*(void***)g.ctx)[33];   // ID3D11DeviceContext::OMSetRenderTargets
    if (!HookCode(fn, (void*)hkOMSet, (void**)&oOMSet, "ID3D11DeviceContext::OMSetRenderTargets (LP1 demo vn depth)"))
        Log("lp1 demopost: OMSetRenderTargets hook failed (vn without depth)");
}

void DepthSource(ID3D11DepthStencilView* dsv, UINT w, UINT h) {
    ID3D11Resource* r = nullptr;
    InterlockedExchange(&g_bbW, (LONG)w); InterlockedExchange(&g_bbH, (LONG)h); InterlockedExchange(&g_depthWatch, 1);
    HookOMSet();
    AcquireSRWLockShared(&g_depthLock);
    if (g_depthSeen) { r = g_depthSeen; r->AddRef(); }
    ReleaseSRWLockShared(&g_depthLock);
    if (!r && dsv) dsv->GetResource(&r);
    if (!r) { g_vnDepthSrc = 0; strcpy_s(g_vnDepthInfo, "no depth target seen yet"); Rel(g.depthSrv); Rel(g.depthCopy); g.depthRes = nullptr; return; }
    if (r == g.depthRes && g.depthSrv) {
        // LP2's depth texture can't be sampled (bind 0x40 only): this frame's depth goes into our copy first
        if (g.depthCopy) g.ctx->CopyResource(g.depthCopy, r);
        g_vnDepthSrc = 1; r->Release(); return;
    }
    Rel(g.depthSrv); Rel(g.depthCopy); g.depthRes = r; g_vnDepthSrc = 0;
    ID3D11Texture2D* t = nullptr;
    char* b = g_vnDepthInfo;
    if (SUCCEEDED(r->QueryInterface(__uuidof(ID3D11Texture2D), (void**)&t)) && t) {
        D3D11_TEXTURE2D_DESC d; t->GetDesc(&d);
        _snprintf_s(b, sizeof g_vnDepthInfo, _TRUNCATE, "DSV %ux%u fmt %d bind 0x%X samples %u", d.Width, d.Height, (int)d.Format, d.BindFlags,
                    d.SampleDesc.Count);
        DXGI_FORMAT sf = DepthSrvFormat(d.Format);
        if (d.SampleDesc.Count == 1 && d.Width == w && d.Height == h && sf != DXGI_FORMAT_UNKNOWN) {
            D3D11_SHADER_RESOURCE_VIEW_DESC sd{};
            sd.Format = sf; sd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D; sd.Texture2D.MipLevels = 1;
            if (d.BindFlags & D3D11_BIND_SHADER_RESOURCE) {
                if (SUCCEEDED(g.dev->CreateShaderResourceView(t, &sd, &g.depthSrv))) { g_vnDepthSrc = 1; strcat_s(g_vnDepthInfo, " -> SRV"); }
            } else {
                D3D11_TEXTURE2D_DESC cd = d;   // a sampleable copy (same typeless family; CopyResource each Present)
                cd.MipLevels = 1; cd.ArraySize = 1; cd.Usage = D3D11_USAGE_DEFAULT; cd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
                cd.CPUAccessFlags = 0; cd.MiscFlags = 0;
                cd.Format = sf == DXGI_FORMAT_R24_UNORM_X8_TYPELESS ? DXGI_FORMAT_R24G8_TYPELESS :
                            sf == DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS ? DXGI_FORMAT_R32G8X24_TYPELESS :
                            sf == DXGI_FORMAT_R32_FLOAT ? DXGI_FORMAT_R32_TYPELESS : DXGI_FORMAT_R16_TYPELESS;
                if (SUCCEEDED(g.dev->CreateTexture2D(&cd, nullptr, &g.depthCopy)) &&
                    SUCCEEDED(g.dev->CreateShaderResourceView(g.depthCopy, &sd, &g.depthSrv))) {
                    g.ctx->CopyResource(g.depthCopy, r);
                    g_vnDepthSrc = 1; strcat_s(g_vnDepthInfo, " -> copy + SRV");
                } else { Rel(g.depthSrv); Rel(g.depthCopy); }
            }
        }
        t->Release();
    } else strcpy_s(g_vnDepthInfo, "DSV not a 2D texture");
    Log("lp1 demopost: vn depth: %s%s", g_vnDepthInfo, g_vnDepthSrc ? "" : " (no depth: LP1's ease at depth 1)");
    r->Release();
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
    bool vn = false;
    for (int pi = 0; pi < np; pi++) if (plist[pi].kind == kVN) { DepthSource(sv.dsv, bd.Width, bd.Height); vn = true; break; }
    if (!vn) InterlockedExchange(&g_depthWatch, 0);
    ID3D11ShaderResourceView* nullSrv[4] = {};
    c->PSSetShaderResources(0, 4, nullSrv);
    D3D11_VIEWPORT vp{0, 0, (float)bd.Width, (float)bd.Height, 0, 1};
    c->RSSetViewports(1, &vp);
    c->RSSetState(g.rs);
    c->OMSetBlendState(g.blend, nullptr, 0xFFFFFFFF);
    c->OMSetDepthStencilState(g.ds, 0);
    c->IASetInputLayout(nullptr);
    c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    c->VSSetShader(g.vs, nullptr, 0);
    c->GSSetShader(nullptr, nullptr, 0); c->HSSetShader(nullptr, nullptr, 0); c->DSSetShader(nullptr, nullptr, 0);
    c->PSSetSamplers(0, 4, g.smp);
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
        ID3D11ShaderResourceView* srv[4] = {g.tmpSrv, p.kind == kTV ? g.noiseSrv : fi >= 0 ? g.fbSrv[fi] : nullptr,
                                            p.kind == kVN ? g.volSrv : nullptr,
                                            p.kind == kVN && g_vnDepthSrc ? g.depthSrv : nullptr};
        c->OMSetRenderTargets(1, &rtv, nullptr);
        c->PSSetShaderResources(0, 4, srv);
        c->PSSetShader(g.ps[p.kind], nullptr, 0);
        c->Draw(3, 0);
        c->PSSetShaderResources(0, 4, nullSrv);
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
        if (!g_on || g_passes.empty()) { InterlockedExchange(&g_depthWatch, 0); return; }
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
                                   L"DemoPostHZ", L"DemoPostVN", L"DemoGlare"};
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
        if (n == "vndebug") { g_vnDebug = v; ok = true; }   // Cine10
        if (n == "vnrev") { g_vnRev = v; ok = true; }
        for (int i = 0; i < kKinds; i++) if (n == kKindName[i]) { g_passOn[i] = v; ok = true; }
        if (Lp1GlareTune(n, v)) ok = true;   // Room1: gl, star, bloom, gldebug (lp1_glare.cpp)
        if (!ok) { j["ok"] = false; j["error"] = "demopost tune <on|mblur|cs|tv|hsv|rb|fb|lcg|hz|vn|gl|star|bloom|gldebug> <0|1>"; return j; }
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
    j["vn_depth_binds"] = (double)g_depthBinds; j["vn_dsv_binds"] = (double)g_dsvBinds;
    j["vn_dsv_last_other"] = std::string(g_dsvLast); j["vn_debug"] = g_vnDebug;
    j["vn_depth"] = (double)g_vnDepthSrc; j["vn_depth_info"] = std::string(g_vnDepthInfo); j["vn_camera_ok"] = g_vnCamOk;   // Cine10
    Json vo = Json::Array(); for (float x : g_vnOfs) vo.push(Json(x)); j["vn_offset"] = vo;
    double gl[10];
    Lp1GlareStatus(gl);
    const char* gn[10] = {"gl_on", "gl_star", "gl_bloom", "gl_active", "gl_tm_shaders", "gl_add_shaders", "gl_tm_draws",
                          "gl_star_draws", "gl_bloom_draws", "gl_lp2_bloom_skipped"};
    for (int i = 0; i < 10; i++) j[gn[i]] = gl[i];
    j["size"] = std::to_string(g.w) + "x" + std::to_string(g.h);
    j["error"] = g_err;
    return j;
}

}  // namespace door
