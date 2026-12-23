// LP1 filter inside interiors (Lumen3, 2026-11-06). notes\lp1-look.md "Interiors: LP1's filter inside (Lumen3)".
//
// Chris (2026-11-06): "also I think for interiors, filters are fine". Outdoors keep the 2026-11-05 look (no LP1 filter,
// fixed comfortable exposure). Inside (s104's warehouse / open hall, all of s111's hive cave, all of s223's NEVEC base)
// LP1's colour filter (env_mod LP1_LOOK_TUNE tone curves) is blended into the area's uPlanetColorCorrectFilter tone
// curves (+0x370 / +0x3B0 / +0x3F0, MtHermiteCurve x[8] y[8]; uColorCorrectFilter::vfunc_09 0x00479800 redraws its
// tone-map LUT from them every frame unless all three are identity). Exposure (uToneMapControl) is not touched.
//
// Data (work\lp1-port\lp1_interior.py), nativePC\lpc\<stage>\env\:
//   interior.bin          'LPCI' grid (2 m cells, per cell: (y_from, weight) entries by camera height); weight from
//                         LP1's own geometry: a roof straight above + how closed the view around is. Stages without a
//                         sky model are inside everywhere (outside weight 250).
//   interior_filter.txt   "curve R|G|B x0..x7 y0..y7": the inside tone curves.
// Each frame (game thread, dev\warp.cpp hkAreaMove): camera position -> target weight (bilinear over 4 cells) ->
// ramped by game time (sMain mDeltaTime, so `time pause` freezes it) over InteriorFilterBlend seconds, eased ->
// curves = lerp(scheduler's curve, inside curve, weight x strength). Weight 0 writes the scheduler's curves back.
//
// LPC.ini [LP1Look]: InteriorFilter=1 (0 = off everywhere), InteriorFilterStrength=1.0 (0..1.5),
//   InteriorFilterBlend=0.75 (s), per stage InteriorFilter_s104 / InteriorFilterStrength_s104 override. Read every 10 s.
// Door: interior [status] | interior force <0..1|off> (fixed target for shots / tests) | interior reload
//
// LP1's look everywhere (Lumen3 2026-11-07, Chris: "bring back the filters as long as you can make it look like LP1"):
//   nativePC\lpc\<stage>\env\lp1_look.txt (work\lp1-port\lp1_look.py, fitted on matched views of real LP1):
//     lum <L>                      fixed exposure: uToneMapControl mMinLuminance +0xC0 = mMaxLuminance +0xC4 = L
//     out R|G|B x0..x7 y0..y7      tone curves outside; in R|G|B ... inside (same x points; no "in" = "out")
//     adapt <k> <Mref> <Mlo> <Mhi> <tau>  (Lumen8 2026-11-29) LP1's per-view exposure around lum (see Look::adK);
//                                  [LP1Look] Adapt=1 (0 = fixed lum); door: interior adapt <k> <Mref> <Mlo> <Mhi> <tau> | on | off
//   [LP1Look] LP1Filter=1 (default; 0 = the 2026-11-06 look above), LP1FilterStrength=1.0 (0..1.5, toward the
//   scheduler's own curves), per stage LP1Filter_s104 / LP1FilterStrength_s104. The inside / outside weight and its
//   blend are the ones above. Switches (Lumen3 2026-11-07): LP1Filter=0 = no LP1 look at all (the 11-06 inside-only
//   filter, if InteriorFilter=1); InteriorFilter=0 = no inside part in either mode (with LP1Filter=1 the outside
//   curves then apply everywhere); InteriorFilterStrength scales the inside part in both modes.
//   [LP1Look] FilterGamma=0.75 (Chris 2026-11-07 picked look A: Brightness 1.0, gamma 0.75) / FilterSaturation=0.5 (Chris 2026-11-07: "reduce the gamma and saturation of the filter
//   by half"): the share of LP1's tone shift and colour change, for both modes; 1.0 = full LP1 (ShapeCurves).
#include "../door/door_internal.h"
#include "../lpc.h"
#include "../liveunit.h"
#include "lp1_demo.h"   // Cine2 2026-11-07: Lp1DemoLookName (an LP1 cut-scene's own grade while it plays)
#include "../lp2_locks.h"   // Hang 2026-11-25: Lp2LockSnap / Lp2LockFault
#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>
bool Lp1DemoPostOwnsGrade();   // Cine9 2026-12-02: lp1_demopost.cpp (its level correct pass owns the demo grade)

void Lp1LightsFind(const char* cls, std::vector<std::pair<uint8_t*, int>>& out);  // lp1_lights.cpp (Lumen2)

// Lumen10 2026-12-02: LP1 shadow lights (lp1_shadowlights.cpp) dim the character lights by the player's position
void Lp1ShadowLightsStage(const std::string& stage);
bool Lp1ShadowLightsActive();
void Lp1ShadowLightsUpdate();
float Lp1ShadowLightsScale(uint32_t g);
bool Lp1ShadowLightsPerUnit(uint32_t attr);   // Doors1 2026-12-22
uint32_t Lp1ShadowLightsGroup(const uint8_t* light, int kind, uint32_t g);   // Doors1 2026-12-23

namespace {

constexpr int kCurveR = 0x370;       // uColorCorrectFilter mToneCurveR / G +0x3B0 / B +0x3F0 (class_fields.csv)
constexpr int kCurveBytes = 3 * 64;

struct Data {
    bool have = false;
    float cell = 200.f, x0 = 0.f, z0 = 0.f;
    int nx = 0, nz = 0;
    int outside = 0;                     // weight off the grid / below a cell's first entry
    std::vector<uint32_t> first;         // nx * nz + 1
    std::vector<float> ey;               // entry y_from
    std::vector<uint8_t> ew;             // entry weight 0..250
    bool haveCurve = false;
    float cx[3][8], cy[3][8];            // inside curves
    float sx[3][8], sy[3][8];            // Lumen3 2026-11-07: the same with FilterGamma / FilterSaturation (ShapeCurves)
};

struct Look {                            // Lumen3 2026-11-07: lp1_look.txt
    bool have = false, haveIn = false;
    float lum = 0.f;                     // fixed exposure (0 = leave the scheduler's)
    // Lumen8 2026-11-29: "adapt <k> <Mref> <Mlo> <Mhi> <tau>" = LP1's per-view exposure (its uToneMapFilter: picture x
    // mMiddleGray / clamp(adapted scene luminance, mMinLimit, mMaxLimit)). LP2 measures the inverse of the scene
    // luminance (uToneMapControl mAvgLuminance[0] +0x44 = M: dark view big); the exposure written as min = max is
    // lum x (clamp(M_smoothed, Mlo, Mhi) / Mref)^k, M smoothed over tau seconds of game time. k = 0: fixed (as before).
    float adK = 0.f, adRef = 1.f, adLo = 0.f, adHi = 1e9f, adTau = 0.5f;
    // Look8 2026-12-22: "lp1exp <unit> <gray> <lo> <hi> <mc>" = LP1's own exposure outside (its uToneMapFilter with
    // EnableMaxLuminance; W = 1 / max^2 = 1 makes it linear: picture x mMiddleGray / La, La = the whole picture's average
    // luminance clamped to mMinLimit..mMaxLimit): exposure = unit x gray / clamp(mc / M, lo, hi). LP2 weights the middle
    // of the picture (mCenterRegion / mCenterWeight +0x114 / +0x118); weight 0 = the whole picture, as LP1. The same
    // inside (Look9 2026-12-23: LP1 has one rule for the stage; "lp1meter" = LP1's own average). "shadow <r> <g> <b> <a>" = LP1's uShadow mShadowColor:
    // LP2's scenery shader does LM = lerp(LM, min(LM, ambient), mask x atten) in cast shadow, so ambient = rgb and both
    // attens = a (uAmbientLight mColor +0x40, mLightMapAtten +0x1A0, mEnvMapAtten +0x1A4) is LP1's rule exactly.
    bool haveExp = false, haveShadow = false;
    float ex[5] = {}, shadow[4] = {};
    float meter[3] = {};     // Look9 2026-12-23: "lp1meter <lo> <hi> <white>" (white 0 = no line)
    // Lumen8 2026-11-29: "ocean <u> <v>" = LP1's OceanWater mBumpSpeed_X / _Z (repeats per second): the converted sea
    // (stage_mod's unlit plane, base map ...lpc_ocean_BM) scrolls its texture like LP1's first wave octave
    bool ocean = false;
    float oceanSpeed[2] = {0.f, 0.f};
    float x[3][8], out[3][8], in[3][8];
    float sx[3][8], sOut[3][8], sIn[3][8];   // with FilterGamma / FilterSaturation
    bool haveW = false;
    float wOut[8], wIn[8];               // "w out|in": the zone's pixel mass at the x points (brightness pin)
    // Lumen3 2026-11-08 (Eye's visual review): "charlight <rig> <stage>" scales the dynamic lights that light
    // characters (LP2's human rig groups 0x10000 / 0x200000, LP1's converted group 0x2000 lights); "bloom <threshold>
    // <r> <g> <b>" = LP1's bloom (uBloomFilter mBloomThrethold +0x50, mBloomColor +0x60; the Filter data has it off)
    float charRig = 1.f, charStage = 1.f;
    float bloomThr = 0.f, bloomCol[3] = {1.f, 1.f, 1.f};
    // Cine8 2026-11-26: a cut-scene's own LP1 grade, exactly ("grade lp1"): LP1's uLevelCorrectFilter keys per frame
    // ("lc <frame> <lerp> inBlack rgb, inWhite rgb, gamma rgb, outBlack rgb, outWhite rgb", LP1 units 0..255) turned
    // into the tone curves (LcCurves), no FilterGamma / FilterSaturation shaping; "pre R|G|B x0..x7 y0..y7" = our
    // picture -> LP1's picture before its grade (default identity).
    bool lp1Grade = false, havePre = false;
    struct LcKey { float f; int lerp; float v[15]; };
    std::vector<LcKey> lc;
    float preX[3][8], preY[3][8];
};
Look g_look;
int g_lp1 = 1;                           // [LP1Look] LP1Filter
float g_lp1Strength = 1.f;
float g_fGamma = 0.75f, g_fSat = 0.5f;    // [LP1Look] FilterGamma / FilterSaturation (Chris 2026-11-07: half)
volatile bool g_reshape;                 // a Settings row changed them
bool g_ours;                             // the colour unit holds our values (not the scheduler's)
LiveRef g_tm;                            // uToneMapControl whose exposure we fixed (LiveUnit 2026-11-30: LiveRef)
int g_tmLine = -1;
float g_tmOrig[2];                       // its own mMinLuminance / mMaxLuminance
bool g_tmOurs;
float g_tmCenter = 0.f;                  // Look8 2026-12-22: its own mCenterWeight, while g_tmCenterOurs
bool g_tmCenterOurs = false;
int g_lp1Exp = 1, g_lp1Shadow = 1;       // [LP1Look] LP1Exposure / LP1Shadow (both on)
float g_inShare = 0.f;                   // this frame's eased inside share (0 = outside)
int g_adapt = 1;                         // Lumen8 2026-11-29: [LP1Look] Adapt (0 = the look's fixed lum)
int g_adaptDoor = -1;                    // door "interior adapt on|off" (-1 = the ini's; the ini re-read every 10 s keeps it)
bool g_expDoorOff = false;               // Look8 2026-12-22: door "interior adapt <k> .." pins the exposure (test) until reload
float g_meterLa = -1.f;                   // Look9 2026-12-23: LP1's average (lp1_meter.cpp), smoothed
float g_adM = -1.f, g_adLum = 0.f;       // smoothed mAvgLuminance[0], the exposure last written
// Lumen8 2026-11-29: the scrolling sea (Look::ocean)
int g_oceanOn = 1;                       // [LP1Test] OceanWaves (0 = static, as before)
float g_oceanSpeedK = 1.f;               // [LP1Test] OceanWaveSpeed (x LP1's mBumpSpeed)
uint8_t* g_oceanUnit;                    // the uScr holding the sea
int g_oceanLine = -1;
uint8_t* g_oceanMat;                     // its cLP2Material (+0xD0 UVOffset0)
float g_oceanT;                          // game seconds (paused = still)
unsigned g_oceanWrites;

Data g_d;
std::string g_table, g_stage;
std::string g_why = "not loaded";
unsigned g_tick;
int g_enabled = 1;
float g_strength = 1.f, g_blend = 0.75f;
volatile float g_force = -1.f;           // door "interior force": fixed target (< 0 = by position)
volatile bool g_reload;

float g_target = 0.f, g_w = 0.f, g_applied = 0.f;
float g_cam[3];
bool g_camOk;

LiveUnit g_unit;                         // the uPlanetColorCorrectFilter we write (LiveUnit 2026-11-30, see InteriorAreaExit)
int g_line = -1;
uint8_t g_base[kCurveBytes];             // the scheduler's curves (what weight 0 shows)
uint8_t g_written[kCurveBytes];          // what we last wrote (a difference = the scheduler wrote: new base)
bool g_wrote;
unsigned g_writes, g_rebases;

std::string StageOf(const std::string& tables) {   // as lp1_weather.cpp (Horizon)
    std::string t = tables;
    for (auto& c : t) c = (char)tolower((unsigned char)c);
    size_t p = t.find("redirect_env_full_s");
    if (p != std::string::npos && p + 22 <= t.size()) return t.substr(p + 18, 4);
    if (t.find("redirect_env_full.txt") != std::string::npos) return "s112";
    return "";
}

std::wstring Ini() { return g_gameDir + L"\\LPC.ini"; }

float IniF(const wchar_t* key, float def) {
    wchar_t b[32];
    GetPrivateProfileStringW(L"LP1Look", key, L"", b, 32, Ini().c_str());
    if (!b[0]) return def;
    return (float)_wtof(b);
}

void ReadIni() {
    std::wstring st(g_stage.begin(), g_stage.end());
    float en = IniF(L"InteriorFilter", 1.f);
    float s = IniF(L"InteriorFilterStrength", 1.f);
    if (!st.empty()) {
        en = IniF((L"InteriorFilter_" + st).c_str(), en);
        s = IniF((L"InteriorFilterStrength_" + st).c_str(), s);
    }
    g_enabled = en != 0.f;
    g_strength = (s >= 0.f && s <= 1.5f) ? s : 1.f;
    float b = IniF(L"InteriorFilterBlend", 0.75f);
    g_blend = (b >= 0.f && b <= 5.f) ? b : 0.75f;
    float l = IniF(L"LP1Filter", 1.f), ls = IniF(L"LP1FilterStrength", 1.f);   // Lumen3 2026-11-07
    if (!st.empty()) {
        l = IniF((L"LP1Filter_" + st).c_str(), l);
        ls = IniF((L"LP1FilterStrength_" + st).c_str(), ls);
    }
    g_lp1 = l != 0.f;
    g_lp1Strength = (ls >= 0.f && ls <= 1.5f) ? ls : 1.f;
    // Lumen3 2026-11-07 (Chris: "reduce the gamma and saturation of the filter by half"): share of LP1's tone (gamma)
    // shift and of its colour (saturation / tint) change; 1.0 = full LP1, 0.5 = half (default)
    float fg = IniF(L"FilterGamma", 0.75f), fs = IniF(L"FilterSaturation", 0.5f);
    g_fGamma = (fg >= 0.f && fg <= 1.5f) ? fg : 0.5f;
    g_fSat = (fs >= 0.f && fs <= 1.5f) ? fs : 0.5f;
    g_adapt = IniF(L"Adapt", 1.f) != 0.f;   // Lumen8 2026-11-29
    {   // Look8 2026-12-22: LP1Exposure=1 = lp1_look_exp.txt where a stage has one (LP1's own exposure and curve; on since
        // Look9 2026-12-23) / 0 = the fitted lp1_look.txt / LP1Shadow=0 = LP2's own shaded ground
        int e = IniF(L"LP1Exposure", 1.f) != 0.f;
        if (e != g_lp1Exp) { g_lp1Exp = e; g_reload = true; }
        g_lp1Shadow = IniF(L"LP1Shadow", 1.f) != 0.f;
    }
    {   // Lumen8 2026-11-29: the sea's waves ([LP1Test], live within 10 s)
        wchar_t b[32];
        GetPrivateProfileStringW(L"LP1Test", L"OceanWaves", L"1", b, 32, Ini().c_str());
        g_oceanOn = _wtoi(b) != 0;
        GetPrivateProfileStringW(L"LP1Test", L"OceanWaveSpeed", L"1", b, 32, Ini().c_str());
        float k = (float)_wtof(b);
        g_oceanSpeedK = (k >= 0.f && k <= 10.f) ? k : 1.f;
    }
}

// Lumen3 2026-11-07: the filter curves with FilterGamma / FilterSaturation applied. Per x point: luma curve
// m = 0.2126 R + 0.7152 G + 0.0722 B; tone: m' = x * (m / x)^gamma (half the gamma deviation in log space), raised so
// the middle point keeps the full filter's output (brightness stays); colour: c' = m' * (c / m)^saturation (half the
// per-channel tint / saturation change). gamma = saturation = 1 gives the curves back unchanged.
// w: the zone's pixel mass at the x points (lp1_look.txt "w"): the scale keeps the mean output luma; null = uniform.
// Same maths as work\lp1-port\lp1_lookimg.py shape().
void ShapeCurves(const float xs[3][8], const float ys[3][8], float out[3][8], const float* w = nullptr) {
    float y[3][8];
    for (int k = 0; k < 3; k++)            // every channel at channel 0's x points
        for (int i = 0; i < 8; i++) {
            float x = xs[0][i], v = ys[k][7];
            for (int j = 0; j < 7; j++)
                if (x <= xs[k][j + 1]) {
                    float d = xs[k][j + 1] - xs[k][j];
                    v = d > 1e-6f ? ys[k][j] + (ys[k][j + 1] - ys[k][j]) * (x - xs[k][j]) / d : ys[k][j + 1];
                    break;
                }
            y[k][i] = x <= xs[k][0] ? ys[k][0] : v;
        }
    float m[8], mh[8];
    for (int i = 0; i < 8; i++) {
        float x = xs[0][i];
        m[i] = 0.2126f * y[0][i] + 0.7152f * y[1][i] + 0.0722f * y[2][i];
        mh[i] = (x > 1e-4f && m[i] > 1e-5f) ? x * powf(m[i] / x, g_fGamma) : m[i] * g_fGamma;
    }
    static const float kUniform[8] = {0.125f, 0.125f, 0.125f, 0.125f, 0.125f, 0.125f, 0.125f, 0.125f};
    if (!w) w = kUniform;
    // brightness: a power p on m' (0 and 1 stay, so nothing new clips) with the zone's mean output luma = the full
    // filter's; bisection (the mean falls as p grows)
    float target = 0.f;
    for (int i = 0; i < 8; i++) { target += w[i] * m[i]; mh[i] = (std::min)(1.f, (std::max)(0.f, mh[i])); }
    float lo = 0.2f, hi = 5.f;
    for (int it = 0; it < 30; it++) {
        float p = (lo + hi) * 0.5f, got = 0.f;
        for (int i = 0; i < 8; i++) got += w[i] * (mh[i] > 0.f ? powf(mh[i], p) : 0.f);
        if (got > target) lo = p; else hi = p;
    }
    float p = (lo + hi) * 0.5f;
    for (int i = 0; i < 8; i++) {
        float t = mh[i] > 0.f ? powf(mh[i], p) : 0.f;
        if (i && t < mh[i - 1]) t = mh[i - 1];   // monotone
        mh[i] = t;
    }
    for (int c = 0; c < 3; c++)
        for (int i = 0; i < 8; i++) {
            float r = m[i] > 1e-5f ? y[c][i] / m[i] : 1.f;
            float v = m[i] > 1e-5f ? mh[i] * powf((std::max)(r, 1e-4f), g_fSat) : y[c][i] * g_fSat;
            v = (std::min)(1.f, (std::max)(0.f, v));
            if (i && v < out[c][i - 1]) v = out[c][i - 1];
            out[c][i] = v;
        }
}

void Reshape() {   // Lumen3 2026-11-07: after a load or an ini read
    if (g_d.haveCurve) {
        // the inside zone's pixel mass (lp1_look.txt "w in", at lp1_look's x points) moved onto this curve's x points
        float w[8] = {}, *pw = nullptr;
        if (g_look.haveW) {
            for (int j = 0; j < 8; j++) {
                float x = g_look.x[0][j];
                for (int i = 0; i < 7; i++)
                    if (x <= g_d.cx[0][i + 1] || i == 6) {
                        float d = g_d.cx[0][i + 1] - g_d.cx[0][i];
                        float t = d > 1e-6f ? (std::min)(1.f, (std::max)(0.f, (x - g_d.cx[0][i]) / d)) : 1.f;
                        w[i] += g_look.wIn[j] * (1.f - t); w[i + 1] += g_look.wIn[j] * t;
                        break;
                    }
            }
            pw = w;
        }
        ShapeCurves(g_d.cx, g_d.cy, g_d.sy, pw);
        for (int k = 0; k < 3; k++) for (int i = 0; i < 8; i++) g_d.sx[k][i] = g_d.cx[0][i];
    }
    if (g_look.have) {
        ShapeCurves(g_look.x, g_look.out, g_look.sOut, g_look.haveW ? g_look.wOut : nullptr);
        ShapeCurves(g_look.x, g_look.in, g_look.sIn, g_look.haveW ? g_look.wIn : nullptr);
        for (int k = 0; k < 3; k++) for (int i = 0; i < 8; i++) g_look.sx[k][i] = g_look.x[0][i];
    }
}

void LoadLook(const std::wstring& dir, const std::string& stage) {   // Lumen3 2026-11-07
    g_look = Look();
    FILE* c = g_lp1Exp ? _wfopen((dir + L"lp1_look_exp.txt").c_str(), L"rb") : nullptr;   // Look8 2026-12-22
    if (!c) c = _wfopen((dir + L"lp1_look.txt").c_str(), L"rb");
    if (!c) { Log("lp1 look: %s: no env\\lp1_look.txt (LP1Filter has nothing to apply)", stage.c_str()); return; }
    char line[1024];
    int got = 0, gotIn = 0, gotPre = 0;
    bool gotWin = false;
    while (fgets(line, sizeof(line), c)) {
        char kind[8] = {}, ch = 0;
        float v[16];
        if (sscanf_s(line, "lum %f", &v[0]) == 1) { if (v[0] > 0.f && v[0] < 50.f) g_look.lum = v[0]; continue; }
        if (sscanf_s(line, "ocean %f %f", &v[0], &v[1]) == 2) {   // Lumen8 2026-11-29
            if (fabsf(v[0]) < 10.f && fabsf(v[1]) < 10.f) { g_look.ocean = true; g_look.oceanSpeed[0] = v[0]; g_look.oceanSpeed[1] = v[1]; }
            continue;
        }
        if (sscanf_s(line, "adapt %f %f %f %f %f", &v[0], &v[1], &v[2], &v[3], &v[4]) == 5) {   // Lumen8 2026-11-29
            if (v[0] >= 0.f && v[0] <= 2.f && v[1] > 0.f && v[2] >= 0.f && v[3] > v[2] && v[4] >= 0.f && v[4] < 30.f) {
                g_look.adK = v[0]; g_look.adRef = v[1]; g_look.adLo = v[2]; g_look.adHi = v[3]; g_look.adTau = v[4];
            }
            continue;
        }
        if (sscanf_s(line, "lp1exp %f %f %f %f %f", &v[0], &v[1], &v[2], &v[3], &v[4]) == 5) {   // Look8 2026-12-22
            if (v[0] > 0.f && v[1] > 0.f && v[2] > 0.f && v[3] >= v[2] && v[4] > 0.f) {
                memcpy(g_look.ex, v, sizeof(g_look.ex)); g_look.haveExp = true;
            }
            continue;
        }
        // Look9 2026-12-23: LP1's average itself (lp1_meter.cpp): every pixel of picture / white limited to lo..hi first
        if (sscanf_s(line, "lp1meter %f %f %f", &v[0], &v[1], &v[2]) == 3) {
            if (v[0] > 0.f && v[1] > v[0] && v[2] > 0.f) memcpy(g_look.meter, v, sizeof(g_look.meter));
            continue;
        }
        if (sscanf_s(line, "shadow %f %f %f %f", &v[0], &v[1], &v[2], &v[3]) == 4) {   // Look8 2026-12-22
            if (v[3] >= 0.f && v[3] <= 1.f) { memcpy(g_look.shadow, v, sizeof(g_look.shadow)); g_look.haveShadow = true; }
            continue;
        }
        if (sscanf_s(line, "charlight %f %f", &v[0], &v[1]) == 2) {   // Lumen3 2026-11-08
            if (v[0] >= 0.f && v[0] <= 4.f) g_look.charRig = v[0];
            if (v[1] >= 0.f && v[1] <= 4.f) g_look.charStage = v[1];
            continue;
        }
        if (sscanf_s(line, "bloom %f %f %f %f", &v[0], &v[1], &v[2], &v[3]) == 4) {   // Lumen3 2026-11-08
            if (v[0] > 0.f && v[0] < 1000.f) { g_look.bloomThr = v[0]; for (int i = 0; i < 3; i++) g_look.bloomCol[i] = v[1 + i]; }
            continue;
        }
        if (!strncmp(line, "grade lp1", 9)) { g_look.lp1Grade = true; continue; }   // Cine8 2026-11-26
        {
            Look::LcKey k{};
            float lf = 0.f;
            if (sscanf_s(line, "lc %f %f %f %f %f %f %f %f %f %f %f %f %f %f %f %f %f", &k.f, &lf, &k.v[0], &k.v[1],
                         &k.v[2], &k.v[3], &k.v[4], &k.v[5], &k.v[6], &k.v[7], &k.v[8], &k.v[9], &k.v[10], &k.v[11],
                         &k.v[12], &k.v[13], &k.v[14]) == 17) {
                k.lerp = lf != 0.f;
                if (g_look.lc.empty() || k.f >= g_look.lc.back().f) g_look.lc.push_back(k);
                continue;
            }
        }
        char wz[4] = {};
        if (sscanf_s(line, "w %3s %f %f %f %f %f %f %f %f", wz, 4, &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6], &v[7]) == 9) {
            memcpy(!strcmp(wz, "in") ? g_look.wIn : g_look.wOut, v, 8 * sizeof(float));
            if (strcmp(wz, "in")) { g_look.haveW = true; if (!gotWin) memcpy(g_look.wIn, v, 8 * sizeof(float)); }
            else gotWin = true;
            continue;
        }
        if (sscanf_s(line, "%7s %c %f %f %f %f %f %f %f %f %f %f %f %f %f %f %f %f", kind, 8, &ch, 1, &v[0], &v[1], &v[2],
                     &v[3], &v[4], &v[5], &v[6], &v[7], &v[8], &v[9], &v[10], &v[11], &v[12], &v[13], &v[14], &v[15]) != 18) continue;
        const char* p = ch ? strchr("RGB", ch) : nullptr;
        if (!p) continue;
        int k = (int)(p - "RGB");
        if (!strcmp(kind, "pre")) {   // Cine8 2026-11-26
            for (int i = 0; i < 8; i++) { g_look.preX[k][i] = v[i]; g_look.preY[k][i] = v[8 + i]; }
            gotPre |= 1 << k;
            continue;
        }
        bool in = !strcmp(kind, "in");
        if (!in && strcmp(kind, "out")) continue;
        for (int i = 0; i < 8; i++) { g_look.x[k][i] = v[i]; (in ? g_look.in : g_look.out)[k][i] = v[8 + i]; }
        (in ? gotIn : got) |= 1 << k;
    }
    fclose(c);
    g_look.havePre = gotPre == 7;   // Cine8 2026-11-26
    if (g_look.lp1Grade && g_look.lc.empty()) g_look.lp1Grade = false;
    if (g_look.lp1Grade && got != 7) {   // the exact grade needs no fitted curves: identity as the fallback
        for (int k = 0; k < 3; k++) for (int i = 0; i < 8; i++) g_look.x[k][i] = g_look.out[k][i] = i / 7.f;
        got = 7;
    }
    if (got != 7) { Log("lp1 look: %s: lp1_look.txt without out R/G/B curves", stage.c_str()); g_look = Look(); return; }
    g_look.haveIn = gotIn == 7;
    if (!g_look.haveIn) memcpy(g_look.in, g_look.out, sizeof(g_look.in));
    g_look.have = true;
    Log("lp1 look: %s: curves out%s, exposure %s %.2f; [LP1Look] LP1Filter=%d strength %.2f%s", stage.c_str(),
        g_look.haveIn ? " + in" : "", g_look.lum > 0.f ? "fixed" : "kept", g_look.lum, g_lp1, g_lp1Strength,
        g_look.lp1Grade ? (", LP1 grade: " + std::to_string(g_look.lc.size()) + " level-correct keys" +
                           (g_look.havePre ? " + pre curves" : "")).c_str() : "");
}

void Load(const std::string& stage) {
    g_d = Data();
    g_why = "no stage";
    if (stage.empty()) return;
    std::wstring dir = g_gameDir + L"\\nativePC\\lpc\\" + std::wstring(stage.begin(), stage.end()) + L"\\env\\";
    LoadLook(dir, stage);   // Lumen3 2026-11-07
    FILE* f = _wfopen((dir + L"interior.bin").c_str(), L"rb");
    if (!f) {
        g_why = "no env\\interior.bin";
        Log("lp1 interior: %s: no env\\interior.bin (no inside zones)", stage.c_str());
        if (g_look.have) { g_d.have = true; g_why = "look only (everything outside)"; }   // Lumen3 2026-11-07
        return;
    }
    char magic[4];
    uint32_t h[8];
    bool ok = fread(magic, 1, 4, f) == 4 && !memcmp(magic, "LPCI", 4) && fread(h, 4, 8, f) == 8 && h[0] == 1;
    if (ok) {
        memcpy(&g_d.cell, &h[1], 4); memcpy(&g_d.x0, &h[2], 4); memcpy(&g_d.z0, &h[3], 4);
        g_d.nx = (int)h[4]; g_d.nz = (int)h[5];
        uint32_t ne = h[6];
        g_d.outside = (int)h[7];
        ok = g_d.nx >= 0 && g_d.nz >= 0 && g_d.nx <= 4096 && g_d.nz <= 4096 && ne < 50000000 && g_d.cell > 1.f;
        if (ok) {
            g_d.first.resize((size_t)g_d.nx * g_d.nz + 1);
            ok = fread(g_d.first.data(), 4, g_d.first.size(), f) == g_d.first.size() && g_d.first.back() == ne;
        }
        if (ok) {
            std::vector<uint8_t> raw((size_t)ne * 8);
            ok = fread(raw.data(), 1, raw.size(), f) == raw.size();
            g_d.ey.resize(ne); g_d.ew.resize(ne);
            for (uint32_t i = 0; ok && i < ne; i++) { memcpy(&g_d.ey[i], &raw[i * 8], 4); g_d.ew[i] = raw[i * 8 + 4]; }
        }
    }
    fclose(f);
    if (!ok) {
        g_why = "bad interior.bin"; Log("lp1 interior: %s: bad interior.bin", stage.c_str()); g_d = Data();
        if (g_look.have) g_d.have = true;   // Lumen3 2026-11-07: the look still applies (outside curves)
        return;
    }
    FILE* c = _wfopen((dir + L"interior_filter.txt").c_str(), L"rb");
    int got = 0;
    if (c) {
        char line[1024];
        while (fgets(line, sizeof(line), c)) {
            char ch;
            float v[16];
            if (sscanf_s(line, "curve %c %f %f %f %f %f %f %f %f %f %f %f %f %f %f %f %f", &ch, 1, &v[0], &v[1], &v[2], &v[3],
                         &v[4], &v[5], &v[6], &v[7], &v[8], &v[9], &v[10], &v[11], &v[12], &v[13], &v[14], &v[15]) == 17) {
                const char* p = strchr("RGB", ch);
                if (!p || !ch) continue;
                int k = (int)(p - "RGB");
                for (int i = 0; i < 8; i++) { g_d.cx[k][i] = v[i]; g_d.cy[k][i] = v[8 + i]; }
                got |= 1 << k;
            }
        }
        fclose(c);
    }
    g_d.have = true;   // Lumen3 2026-11-07: the grid alone serves the LP1 look
    if (got != 7) { g_why = "no env\\interior_filter.txt"; Log("lp1 interior: %s: no interior_filter.txt curves", stage.c_str()); return; }
    g_d.haveCurve = true;
    g_why = "ok";
    Log("lp1 interior: %s: grid %dx%d (%.0f cm), %zu entries, outside weight %d; [LP1Look] InteriorFilter=%d strength %.2f blend %.2f s",
        stage.c_str(), g_d.nx, g_d.nz, g_d.cell, g_d.ey.size(), g_d.outside, g_enabled, g_strength, g_blend);
}

// weight 0..1 of one cell at height y; < 0 = no entry covers it
float CellWeight(int i, int j, float y) {
    if (i < 0 || j < 0 || i >= g_d.nx || j >= g_d.nz) return -1.f;
    uint32_t a = g_d.first[(size_t)j * g_d.nx + i], b = g_d.first[(size_t)j * g_d.nx + i + 1];
    int w = -1;
    for (uint32_t k = a; k < b; k++) {
        if (g_d.ey[k] <= y) w = g_d.ew[k];
        else break;
    }
    return w < 0 ? -1.f : w / 250.f;
}

float TargetAt(const float p[3]) {
    if (!g_d.nx) return g_d.outside / 250.f;
    float fx = (p[0] - g_d.x0) / g_d.cell - 0.5f, fz = (p[2] - g_d.z0) / g_d.cell - 0.5f;
    int i = (int)floorf(fx), j = (int)floorf(fz);
    float tx = fx - i, tz = fz - j;
    float sum = 0.f, wsum = 0.f;
    for (int dj = 0; dj < 2; dj++)
        for (int di = 0; di < 2; di++) {
            float v = CellWeight(i + di, j + dj, p[1]);
            if (v < 0.f) continue;
            float k = (di ? tx : 1.f - tx) * (dj ? tz : 1.f - tz) + 1e-4f;
            sum += v * k;
            wsum += k;
        }
    if (wsum > 0.f) return sum / wsum;
    // no floor here (inside a wall, a camera over a cliff edge, off the walkable area): the nearest ring of cells
    // with data within 3 cells (6 m), else the stage's outside weight (0: open sky)
    int ci = (int)floorf(fx + 0.5f), cj = (int)floorf(fz + 0.5f);
    for (int r = 1; r <= 3; r++) {
        for (int dj = -r; dj <= r; dj++)
            for (int di = -r; di <= r; di++) {
                if ((std::max)(abs(di), abs(dj)) != r) continue;
                float v = CellWeight(ci + di, cj + dj, p[1]);
                if (v >= 0.f) { sum += v; wsum += 1.f; }
            }
        if (wsum > 0.f) return sum / wsum;
    }
    return g_d.outside / 250.f;
}

bool CameraPos(float out[3]) {   // as lp1_weather.cpp
    __try {
        uint8_t* cam = *(uint8_t**)0x018D0CDC;              // g_sCamera
        uint8_t* ucam = cam ? *(uint8_t**)(cam + 0x30 + 4) : nullptr;  // viewport 0 mpCamera
        if (!ucam) return false;
        float* p = (float*)(ucam + 0x40);                    // mCameraPos
        out[0] = p[0]; out[1] = p[1]; out[2] = p[2];
        return out[0] == out[0] && out[1] == out[1] && out[2] == out[2];
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

float DeltaSeconds() {
    __try {
        uint8_t* m = *(uint8_t**)0x018D08AC;                 // g_sMain: mDeltaTime +0x68 (1.0 = 1/29.97 s)
        float dt = m ? *(float*)(m + 0x68) / 29.97f : 0.f;
        return (dt >= 0.f && dt < 0.5f) ? dt : 0.f;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return 0.f; }
}

const char* UnitClass(uint8_t* obj) {
    Lp2LockSnap lp2snap403;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try {
        using GetDTI_t = uint8_t*(__fastcall*)(void*, void*);
        uint8_t* dti = ((GetDTI_t)(*(void***)obj)[4])(obj, nullptr);
        return dti ? *(const char**)(dti + 4) : "?";
    } __except (Lp2LockFault(GetExceptionCode(), lp2snap403, "lp1_interior.cpp:403")) { return "?"; }
}

// the live uPlanetColorCorrectFilter: re-walked on its move line every frame (a unit freed by an area change is never
// written), full search only when it's gone (at most every 0.5 s)
bool OnLine(uint8_t* want, int line) {
    __try {
        uint8_t* su = *(uint8_t**)0x018D0CD0;                // g_sPlanetUnit: move lines +0x20, 0x18 each, first +0xC
        for (uint8_t* u = su ? *(uint8_t**)(su + 0x20 + line * 0x18 + 0xC) : nullptr; u; u = *(uint8_t**)(u + 0xC))
            if (u == want) return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    return false;
}

uint8_t* FindUnit() {
    if (g_unit.getQuick() && g_line >= 0 && OnLine(g_unit.raw(), g_line)) return g_unit.raw();
    if (g_tick % 30) return nullptr;
    std::vector<std::pair<uint8_t*, int>> us;
    Lp1LightsFind("uPlanetColorCorrectFilter", us);
    if (us.empty()) { g_line = -1; return nullptr; }
    g_line = us[0].second;
    return us[0].first;
}

float EvalBase(const float* xs, const float* ys, float x) {   // piecewise linear over the scheduler's points
    if (x <= xs[0]) return ys[0];
    for (int i = 0; i < 7; i++) {
        if (xs[i + 1] <= xs[i]) break;   // padding (LP2 pads unused points with 1.0)
        if (x <= xs[i + 1]) return ys[i] + (ys[i + 1] - ys[i]) * (x - xs[i]) / (xs[i + 1] - xs[i]);
    }
    return ys[7];
}

// Lumen3 2026-11-07: LP1 look curves = lerp(out, in, w) at the look's x points, then strength toward the base
void LookWant(uint8_t* want, float w, float s) {
    for (int k = 0; k < 3; k++) {
        const float* bx = (const float*)(g_base + 64 * k);
        const float* by = bx + 8;
        float* ox = (float*)(want + 64 * k);
        float* oy = ox + 8;
        for (int i = 0; i < 8; i++) {
            float x = g_look.sx[k][i];
            float b = EvalBase(bx, by, x);
            float l = g_look.sOut[k][i] + (g_look.sIn[k][i] - g_look.sOut[k][i]) * w;
            ox[i] = x;
            oy[i] = b + (l - b) * s;
        }
    }
}

void ApplyLook(uint8_t* u, float w) {   // Lumen3 2026-11-07
    __try {
        uint8_t* cur = u + kCurveR;
        if (!g_unit.is(u) || !g_wrote || memcmp(cur, g_written, kCurveBytes)) {
            if (!g_unit.is(u) || g_wrote) g_rebases++;
            memcpy(g_base, cur, kCurveBytes);
            memcpy(g_written, cur, kCurveBytes);
            g_unit.set(u);
            g_wrote = true;
        }
        uint8_t want[kCurveBytes];
        LookWant(want, w, g_lp1Strength);
        if (memcmp(cur, want, kCurveBytes)) { memcpy(cur, want, kCurveBytes); g_writes++; }
        memcpy(g_written, want, kCurveBytes);
        g_ours = memcmp(want, g_base, kCurveBytes) != 0;
        g_applied = w;
    } __except (EXCEPTION_EXECUTE_HANDLER) { g_unit.clear(); g_wrote = false; }
}

void ExposureWrite(bool on);

// fixed exposure of the look (uToneMapControl +0xC0 / +0xC4); on = false puts the scheduler's values back
void Exposure(bool on) {   // Lumen3 2026-11-07
    if (on && g_look.lum <= 0.f) on = false;
    if (!on && !g_tmOurs) return;
    if (!(g_tm && g_tmLine >= 0 && OnLine(g_tm, g_tmLine))) {
        g_tm = nullptr; g_tmOurs = false;
        if (!on || (g_tick % 30)) return;
        std::vector<std::pair<uint8_t*, int>> us;
        Lp1LightsFind("uToneMapControl", us);
        if (us.empty()) return;
        g_tm = us[0].first; g_tmLine = us[0].second;
    }
    ExposureWrite(on);
}

}  // namespace
float Lp1Meter(float scale, float lo, float hi);   // Look9 2026-12-23: lp1_meter.cpp
namespace {

// LP1's average of the picture (smoothed as g_adM), < 0 = no meter: the picture LP1 would have = ours x mMidGray x unit (the
// tone map takes picture x mMidGray x exposure, mCompressRange cancels); meter[2] holds LP1's own factor (lp1_look.py)
float MeterLa() {
    const float* w = g_look.meter;
    float mid = *(float*)(g_tm + 0xBC);
    bool on = g_look.haveExp && w[2] > 0.f && mid > 0.f;
    float a = Lp1Meter(on ? mid * g_look.ex[0] / w[2] : 0.f, w[0], w[1]);
    if (a <= 0.f) { g_meterLa = -1.f; return -1.f; }
    if (g_meterLa <= 0.f) g_meterLa = a;
    else g_meterLa += (a - g_meterLa) * (g_look.adTau > 1e-3f ? 1.f - expf(-DeltaSeconds() / g_look.adTau) : 1.f);
    return g_meterLa;
}

// Lumen8 2026-11-29: the exposure for this frame: the look's lum, or LP1's per-view adaptation around it ("adapt")
float ExposureLum() {
    float lum = g_look.lum;
    if (!(g_adaptDoor >= 0 ? g_adaptDoor : g_adapt) || g_look.adK <= 0.f) { g_adM = -1.f; return lum; }
    float m = *(float*)(g_tm + 0x44);    // mAvgLuminance[0]: measured every frame, before the clamp
    if (!std::isfinite(m) || m <= 0.f) m = g_adM > 0.f ? g_adM : g_look.adRef;
    if (g_adM <= 0.f) g_adM = m;
    else {
        float dt = DeltaSeconds();
        float a = g_look.adTau > 1e-3f ? 1.f - expf(-dt / g_look.adTau) : 1.f;
        g_adM += (m - g_adM) * a;
    }
    float c = (std::min)(g_look.adHi, (std::max)(g_look.adLo, g_adM));
    float fit = lum * powf(c / g_look.adRef, g_look.adK);
    // Look8 2026-12-22: outside LP1's own law; the door's "interior adapt" test values win (g_expDoorOff)
    float la = MeterLa();   // Look9 2026-12-23
    if (!g_look.haveExp || g_expDoorOff) return fit;
    const float* x = g_look.ex;
    if (la <= 0.f) la = (std::min)(x[3], (std::max)(x[2], x[4] / (std::max)(g_adM, 1e-3f)));
    return x[0] * x[1] / la;   // indoors too: LP1 has one rule for the whole stage
}

void ExposureWrite(bool on) {
    __try {
        float* l = (float*)(g_tm + 0xC0);
        if (on) {
            if (!g_tmOurs) { g_tmOrig[0] = l[0]; g_tmOrig[1] = l[1]; g_tmOurs = true; g_tmCenterOurs = false; }
            float lum = ExposureLum();   // Lumen8 2026-11-29
            g_adLum = lum;
            if (l[0] != lum) l[0] = lum;
            if (l[1] != lum) l[1] = lum;
            float* cw = (float*)(g_tm + 0x118);   // Look8 2026-12-22: mCenterWeight (0 = the whole picture, LP1's average)
            if (g_look.haveExp) {
                if (!g_tmCenterOurs) { g_tmCenter = *cw; g_tmCenterOurs = true; }
                if (*cw != 0.f) *cw = 0.f;
            } else if (g_tmCenterOurs) { *cw = g_tmCenter; g_tmCenterOurs = false; }
        } else {
            if (g_tmCenterOurs) { *(float*)(g_tm + 0x118) = g_tmCenter; g_tmCenterOurs = false; }
            l[0] = g_tmOrig[0]; l[1] = g_tmOrig[1]; g_tmOurs = false;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) { g_tm = nullptr; g_tmOurs = false; }
}

// ---------------------------------------------------------------- Lumen3 2026-11-08: character lights + LP1 bloom
// Float blocks we own on live units: base = the scheduler's value (re-taken when someone else writes), we write
// base x scale (lights) or LP1's values (bloom); LP1Filter off / no look values: the bases go back.
struct Owned { uint8_t* unit; int line, off, n; float base[3], written[3]; bool seen; };
std::vector<Owned> g_owned;
unsigned g_ownWrites;

bool ReadF(uint8_t* p, float* out, int n) {
    __try { for (int i = 0; i < n; i++) out[i] = ((float*)p)[i]; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool WriteF(uint8_t* p, const float* v, int n) {
    __try { for (int i = 0; i < n; i++) ((float*)p)[i] = v[i]; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool ReadU(uint8_t* p, uint32_t* out) {
    __try { *out = *(uint32_t*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// mode 0: multiply by k[0..2] (same k), 1: set to v
void Own(uint8_t* u, int line, int off, int n, int mode, const float* v) {
    Owned* o = nullptr;
    for (auto& x : g_owned) if (x.unit == u && x.off == off) { o = &x; break; }
    float cur[3];
    if (!ReadF(u + off, cur, n)) return;
    if (!o) { g_owned.push_back(Owned{u, line, off, n, {}, {}, false}); o = &g_owned.back(); memcpy(o->base, cur, n * 4); memcpy(o->written, cur, n * 4); }
    else if (memcmp(cur, o->written, n * 4)) { memcpy(o->base, cur, n * 4); }   // the scheduler wrote: new base
    float want[3];
    for (int i = 0; i < n; i++) want[i] = mode == 0 ? o->base[i] * v[0] : v[i];
    if (memcmp(cur, want, n * 4) && WriteF(u + off, want, n)) g_ownWrites++;
    memcpy(o->written, want, n * 4);
    o->seen = true;
}

// ---------------------------------------------------------------- Lumen8 2026-11-29: the sea's waves move
// LP1's XfWater VS scrolls its wave map: uv x scale + t x mBumpSpeed (plus two finer octaves at 2x / 4x the scale moving
// 4x / 8x as far; t = XfWaterTime mod 100). Our sea is a baked base map on an unlit plane (stage_mod OCEAN_LP1_STAGES);
// its instance material's UVOffset0 (cMaterialStandard +0xD0, set_UVOffset0 0x00540EB0; the unlit sky-pass shader
// reads it, tested live) scrolls it at LP1's first-octave speed. Found by the base map's path (rTexture +4).
bool OceanMatOf(uint8_t* u, uint8_t** mat) {
    __try {
        uint8_t** arr = *(uint8_t***)(u + 0x124);
        unsigned n = *(unsigned*)(u + 0x128);
        if (!arr || n > 64) return false;
        for (unsigned i = 0; i < n; i++) {
            uint8_t* m = arr[i];
            uint8_t* t = m ? *(uint8_t**)(m + 0x20) : nullptr;
            if (!t) continue;
            const char* p = (const char*)(t + 4);
            size_t L = strnlen(p, 120);
            if (L >= 12 && !_stricmp(p + L - 12, "lpc_ocean_BM")) { *mat = m; return true; }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    return false;
}

}  // namespace
void Lp1SeaFrame(const std::string& stage, bool found, float seconds);   // Look7 2026-12-22: lp1_sea.cpp (LP1's water shader)
namespace {

void OceanWrite(float u, float v) {
    __try {
        float* o = (float*)(g_oceanMat + 0xD0);
        o[0] = u; o[1] = v;
        g_oceanWrites++;
    } __except (EXCEPTION_EXECUTE_HANDLER) { g_oceanMat = nullptr; g_oceanUnit = nullptr; }
}

void Ocean(bool on) {
    struct SeaTick { ~SeaTick() { Lp1SeaFrame(g_stage, g_oceanMat != nullptr, g_oceanT); } } seaTick;   // Look7 2026-12-22: lp1_sea.cpp
    on = on && g_oceanOn && g_look.ocean;
    if (g_oceanUnit && !(g_oceanLine >= 0 && OnLine(g_oceanUnit, g_oceanLine))) { g_oceanUnit = nullptr; g_oceanMat = nullptr; }
    if (!on) {
        if (g_oceanMat) { OceanWrite(0.f, 0.f); g_oceanMat = nullptr; g_oceanUnit = nullptr; }
        return;
    }
    if (!g_oceanMat) {
        if (g_tick % 60) return;
        std::vector<std::pair<uint8_t*, int>> us;
        Lp1LightsFind("uScr", us);
        for (auto& [u, line] : us) {
            uint8_t* m = nullptr;
            if (OceanMatOf(u, &m)) { g_oceanUnit = u; g_oceanLine = line; g_oceanMat = m; break; }
        }
        if (!g_oceanMat) return;
        Log("lp1 look: %s: the sea scrolls at %.3f / %.3f repeats per second (x%.2f)", g_stage.c_str(),
            g_look.oceanSpeed[0], g_look.oceanSpeed[1], g_oceanSpeedK);
    }
    g_oceanT = fmodf(g_oceanT + DeltaSeconds(), 1000.f);   // 0.1 x 1000 s = whole repeats: no jump at the wrap
    float u = g_look.oceanSpeed[0] * g_oceanSpeedK * g_oceanT, v = g_look.oceanSpeed[1] * g_oceanSpeedK * g_oceanT;
    OceanWrite(u - floorf(u), v - floorf(v));
}

void LooksExtra(bool on) {
    if (!on && g_owned.empty()) return;
    const bool shadows = on && Lp1ShadowLightsActive();   // Lumen10 2026-12-02: every 2nd tick then (it moves with you)
    if (g_tick % (shadows ? 2 : 15)) return;
    if (shadows) Lp1ShadowLightsUpdate();
    for (auto& x : g_owned) x.seen = false;
    std::vector<std::pair<uint8_t*, int>> us;
    bool lights = on && (g_look.charRig != 1.f || g_look.charStage != 1.f || shadows);   // Lumen10: + shadows
    bool bloom = on && g_look.bloomThr > 0.f;
    if (lights) {
        static const char* kCls[] = {"uInfiniteLight", "uHemiSphereLight", "uPointLight", "uSpotLight"};   // Lumen10: + spot
        for (int c = 0; c < 4; c++) {
            us.clear();
            Lp1LightsFind(kCls[c], us);
            for (auto& [u, line] : us) {
                uint32_t g = 0;
                if (!ReadU(u + 0x28, &g)) continue;                       // uLight mGroup
                float k = (g & 0x210000) ? g_look.charRig : (g & 0x2000) ? g_look.charStage : 1.f;   // human rig / LP1's
                uint32_t attr = 0;
                if (shadows && !(c < 3 && ReadU(u + 0x24, &attr) && Lp1ShadowLightsPerUnit(attr)))   // Doors1: SH lights dim per unit
                    k *= Lp1ShadowLightsScale(Lp1ShadowLightsGroup(u, c, g));   // Lumen10 2026-12-02; Doors1: LP1's own group
                bool mine = false;
                for (auto& x : g_owned) if (x.unit == u && x.off == 0x40) { mine = true; break; }
                if (k == 1.f && !mine) continue;   // Lumen10: once owned, keep writing (back to x1 when out of shadow)
                Own(u, line, 0x40, 3, 0, &k);                             // uLight mColor
                if (c == 1) Own(u, line, 0x1A0, 3, 0, &k);                // uHemiSphereLight mRevColor
            }
        }
    }
    if (bloom) {
        us.clear();
        Lp1LightsFind("uBloomFilter", us);
        for (auto& [u, line] : us) {
            Own(u, line, 0x50, 1, 1, &g_look.bloomThr);                    // mBloomThrethold
            Own(u, line, 0x60, 3, 1, g_look.bloomCol);                     // mBloomColor
        }
    }
    if (on && g_look.haveShadow && g_lp1Shadow) {   // Look8 2026-12-22: LP1's cast-shadow strength on the scenery
        us.clear();
        Lp1LightsFind("uAmbientLight", us);
        for (auto& [u, line] : us) {
            Own(u, line, 0x40, 3, 1, g_look.shadow);                       // mColor
            Own(u, line, 0x1A0, 1, 1, &g_look.shadow[3]);                  // mLightMapAtten
            Own(u, line, 0x1A4, 1, 1, &g_look.shadow[3]);                  // mEnvMapAtten
        }
    }
    // what we no longer want (look off, values gone): bases back on live units; dead units just dropped
    std::vector<Owned> keep;
    for (auto& x : g_owned) {
        if (x.seen) { keep.push_back(x); continue; }
        if (OnLine(x.unit, x.line)) {
            float cur[3];
            if (ReadF(x.unit + x.off, cur, x.n) && !memcmp(cur, x.written, x.n * 4)) WriteF(x.unit + x.off, x.base, x.n);
        }
    }
    g_owned.swap(keep);
}

void Apply(uint8_t* u, float a) {
    __try {
        uint8_t* cur = u + kCurveR;
        if (!g_unit.is(u) || !g_wrote || memcmp(cur, g_written, kCurveBytes)) {   // new unit, or the scheduler wrote
            if (!g_unit.is(u) || g_wrote) g_rebases++;
            memcpy(g_base, cur, kCurveBytes);
            memcpy(g_written, cur, kCurveBytes);
            g_unit.set(u);
            g_wrote = true;
        }
        uint8_t want[kCurveBytes];
        if (a <= 0.f) {
            memcpy(want, g_base, kCurveBytes);
        } else {
            for (int k = 0; k < 3; k++) {
                const float* bx = (const float*)(g_base + 64 * k);
                const float* by = bx + 8;
                float* ox = (float*)(want + 64 * k);
                float* oy = ox + 8;
                for (int i = 0; i < 8; i++) {
                    float x = g_d.sx[k][i];
                    float b = EvalBase(bx, by, x);
                    ox[i] = x;
                    oy[i] = b + (g_d.sy[k][i] - b) * a;
                }
            }
        }
        if (memcmp(cur, want, kCurveBytes)) { memcpy(cur, want, kCurveBytes); g_writes++; }
        memcpy(g_written, want, kCurveBytes);
        g_ours = memcmp(want, g_base, kCurveBytes) != 0;   // Lumen3 2026-11-07
        g_applied = a;
    } __except (EXCEPTION_EXECUTE_HANDLER) { g_unit.clear(); g_wrote = false; }
}

void RestoreBase() {   // put the scheduler's curves back before forgetting them (reload / stage change)
    __try {
        if (g_unit.getQuick() && g_wrote && g_line >= 0 && OnLine(g_unit.raw(), g_line)) memcpy(g_unit.raw() + kCurveR, g_base, kCurveBytes);
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

// Cine2 2026-11-07: an LP1 cut-scene with its own grade (lpc\demo\<name>\lp1_look.txt, curves fitted on matched LP1
// frames; LP1's demos are bluer and 1.2-1.7x brighter than ours) replaces the stage's look while it is on screen: its
// "out" curves at full weight (Chris's FilterGamma / FilterSaturation shaping as for the stage), the stage's fixed
// exposure kept. Afterwards the stage's look comes back. true = this frame is the demo's.
std::string g_demoLook, g_demoStage;
Look g_stageLook;

// Cine8 2026-11-26: LP1's uLevelCorrectFilter (draw 0x00582CF0, XfFilter PS "FilterColorCorrect"; setters 0x005835F0
// etc. divide the property values by 255): t = sat((x - inBlack) / (inWhite - inBlack) x (outWhite - outBlack) +
// outBlack), out = t ^ (1 / gamma). Note the output levels come BEFORE the gamma.
volatile int g_demoRaw;            // door "interior raw on": identity curves under a cut-scene (its picture before the grade)
float g_gradeFrame = -1.f;         // the demo frame the LP1 grade was last built for
float g_gradeLc[15];

float LcEval(const float* v, int c, float x) {
    float inB = v[c] / 255.f, inW = v[3 + c] / 255.f, g = v[6 + c], oB = v[9 + c] / 255.f, oW = v[12 + c] / 255.f;
    float d = inW - inB;
    if (fabsf(d) < 1e-6f) d = 1e-6f;
    float t = (std::min)(1.f, (std::max)(0.f, (x - inB) / d * (oW - oB) + oB));
    if (g <= 1e-4f) return t >= 1.f ? 1.f : 0.f;
    return t > 0.f ? powf(t, 1.f / g) : 0.f;
}

void LcAt(float fr, float out[15]) {   // LP1 key semantics: hold, or (key flag) linear toward the next key
    const auto& ks = g_look.lc;
    size_t i = 0;
    for (size_t k = 0; k < ks.size(); k++) if (ks[k].f <= fr) i = k;
    memcpy(out, ks[i].v, sizeof(ks[i].v));
    if (ks[i].lerp && i + 1 < ks.size() && ks[i + 1].f > ks[i].f && fr >= ks[i].f) {
        float t = (std::min)(1.f, (fr - ks[i].f) / (ks[i + 1].f - ks[i].f));
        for (int j = 0; j < 15; j++) out[j] += (ks[i + 1].v[j] - out[j]) * t;
    }
}

float PreEval(int c, float x) {
    return g_look.havePre ? EvalBase(g_look.preX[c], g_look.preY[c], x) : x;
}

// the tone curves of LP1's grade at demo frame fr: 8 points per channel, dense where the power curve bends, with
// points at the input levels where LP1's output leaves 0 / reaches 1 (flat parts stay flat)
void BuildLp1Grade(float fr) {
    float v[15] = {};
    bool ownsLc = ::Lp1DemoPostOwnsGrade();
    if (!g_look.lc.empty()) LcAt(fr, v);
    memcpy(g_gradeLc, v, sizeof(v));
    g_gradeFrame = fr;
    for (int c = 0; c < 3; c++) {
        float xs[8];
        if (g_demoRaw) {
            for (int i = 0; i < 8; i++) xs[i] = i / 7.f;
            for (int i = 0; i < 8; i++) { g_look.sx[c][i] = xs[i]; g_look.sOut[c][i] = g_look.sIn[c][i] = xs[i]; }
            continue;
        }
        if (ownsLc) {   // Cine9 2026-12-02: LP1's level correct runs at Present (lp1_demopost.cpp, after a pass LP1 draws
                        // before it: d22x06's HSV); here only our raw picture -> LP1's picture before its grade
            for (int i = 0; i < 8; i++) {
                xs[i] = i / 7.f;
                g_look.sx[c][i] = xs[i];
                g_look.sOut[c][i] = g_look.sIn[c][i] = PreEval(c, xs[i]);
            }
            continue;
        }
        float inB = v[c] / 255.f, d = (v[3 + c] - v[c]) / 255.f, oB = v[9 + c] / 255.f, oW = v[12 + c] / 255.f;
        float lo = 0.f, hi = 1.f;
        if (!g_look.havePre && fabsf(oW - oB) > 1e-4f && fabsf(d) > 1e-6f) {
            lo = (std::min)(1.f, (std::max)(0.f, inB - oB * d / (oW - oB)));
            hi = (std::min)(1.f, (std::max)(0.f, inB + (1.f - oB) * d / (oW - oB)));
            if (hi < lo + 0.05f) { lo = 0.f; hi = 1.f; }
        }
        bool head = lo > 0.002f, tail = hi < 0.998f;
        int n = 8 - head - tail, k = 0;
        if (head) xs[k++] = 0.f;
        for (int i = 0; i < n; i++) xs[k++] = lo + (hi - lo) * powf(i / (float)(n - 1), 1.4f);
        if (tail) xs[k++] = 1.f;
        for (int i = 0; i < 8; i++) {
            float y = LcEval(v, c, PreEval(c, xs[i]));
            if (i && y < g_look.sOut[c][i - 1]) y = g_look.sOut[c][i - 1];
            g_look.sx[c][i] = xs[i];
            g_look.sOut[c][i] = g_look.sIn[c][i] = y;
        }
    }
}

bool DemoLookStep() {
    const char* dm = Lp1DemoLookName();
    std::string want = dm ? dm : "";
    if (g_demoStage != g_stage) { g_demoLook.clear(); g_demoStage = g_stage; }   // a new stage loaded its own look
    if (want != g_demoLook) {
        if (!g_demoLook.empty()) g_look = g_stageLook;
        else g_stageLook = g_look;
        if (!want.empty()) {
            float lum = g_look.lum;
            LoadLook(g_gameDir + L"\\nativePC\\lpc\\demo\\" + std::wstring(want.begin(), want.end()) + L"\\", want);
            if (g_look.lum <= 0.f) g_look.lum = lum;
        }
        Reshape();
        g_gradeFrame = -1.f;   // Cine8 2026-11-26
        g_demoLook = want;
        Log("lp1 look: %s", want.empty() ? "cut-scene over: the stage's look again" : ("cut-scene " + want + ": its own grade").c_str());
    }
    if (want.empty() || !g_look.have || !g_lp1) return false;
    const char* area = CurrentArea();
    if (!area || _stricmp(area, "aArea_1_08")) return false;
    if (g_reshape) { g_reshape = false; Reshape(); }   // Cine8 2026-11-26: after "interior raw off"
    Exposure(true);
    if (g_look.lp1Grade || g_demoRaw) {   // Cine8 2026-11-26: LP1's own grade at this frame (or none: raw)
        char nm[64];
        float fr;
        if (Lp1DemoNow(nm, sizeof(nm), &fr)) g_gradeFrame = fr;
        BuildLp1Grade(g_gradeFrame < 0.f ? 0.f : g_gradeFrame);
    }
    uint8_t* u = FindUnit();
    if (u) ApplyLook(u, 0.f);
    return true;
}

bool CurveText(int k, char* s, size_t n) {   // the live curve's y values (door status)
    __try {
        const float* y = (const float*)(g_unit.raw() + kCurveR + 64 * k) + 8;
        sprintf_s(s, n, "%c y %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f", "RGB"[k], y[0], y[1], y[2], y[3], y[4], y[5], y[6], y[7]);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

}  // namespace

// Lumen3 2026-11-07: Settings > DISPLAY rows (ui\ui_setpages.cpp writes the ini itself); applied on the next frame.
// which: 0 LP1Filter, 1 FilterGamma, 2 FilterSaturation
float Lp1LookFilterValue(int which) { return which == 0 ? (float)g_lp1 : which == 1 ? g_fGamma : g_fSat; }
void Lp1LookFilterSet(int which, float v) {
    if (which == 0) g_lp1 = v != 0.f;
    else if (which == 1) g_fGamma = (std::min)(1.5f, (std::max)(0.f, v));
    else g_fSat = (std::min)(1.5f, (std::max)(0.f, v));
    g_reshape = true;
}

// LiveUnit 2026-11-30: at the area exit (before LP2 frees the old area's units) forget the units we write: the colour
// filter, the tone map, the sea and the owned light / bloom blocks. FindUnit used to take g_unit back while "something"
// sat at that address on its old line, so after a same-stage reload (tables unchanged, no reset below) a new unit there
// got the old area's base curves. Nothing is written back: the old area's units are going. g_unit is also a LiveUnit:
// this frame runs during the old area's teardown too and can find the old filter again after the exit (FindUnit /
// RestoreBase then need getQuick(): same area instance, vtable, alive flags; Apply compares with is()).
static void InteriorAreaExit() {
    g_unit.clear(); g_wrote = false; g_line = -1; g_ours = false;
    g_tm = nullptr; g_tmOurs = false; g_tmLine = -1;
    g_oceanUnit = nullptr; g_oceanMat = nullptr; g_oceanLine = -1;
    Lp1SeaFrame("", false, 0.f);   // Look7 2026-12-22
    g_owned.clear();
}

// game thread, every frame (dev\warp.cpp hkAreaMove, next to Lp1LightsFrame)
void Lp1InteriorFrame() {
    static bool hooked = (AreaExitAddHook(&InteriorAreaExit, "lp1_interior"), true);   // LiveUnit 2026-11-30
    (void)hooked;
    g_tick++;
    std::string tables = Lp1TablesLoaded() ? Lp1CurrentTable() : std::string();
    if (tables != g_table || g_reload) {
        RestoreBase();   // else our curves would become the next "scheduler" base (seen after a door reload)
        g_reload = false;
        g_expDoorOff = false; g_inShare = 0.f;   // Look8 2026-12-22
        g_table = tables;
        g_stage = StageOf(tables);
        Lp1ShadowLightsStage(g_stage);   // Lumen10 2026-12-02
        ReadIni();
        Load(g_stage);
        Reshape();   // Lumen3 2026-11-07
        g_unit.clear(); g_wrote = false; g_line = -1; g_ours = false;
        g_w = g_target = g_applied = 0.f;
        g_oceanUnit = nullptr; g_oceanMat = nullptr; g_oceanLine = -1;   // Lumen8 2026-11-29
        Lp1SeaFrame("", false, 0.f);   // Look7 2026-12-22: sea.txt is read again for the new stage
    }
    if (DemoLookStep()) return;   // Cine2 2026-11-07
    if (!g_d.have) { Exposure(false); LooksExtra(false); return; }
    const char* area = CurrentArea();
    if (!area || _stricmp(area, "aArea_1_08")) { g_unit.clear(); g_wrote = false; g_ours = false; g_tm = nullptr; g_tmOurs = false; g_owned.clear(); return; }
    if ((g_tick % 600) == 0) { ReadIni(); Reshape(); }
    if (g_reshape) { g_reshape = false; Reshape(); }   // door "write ini:LP1Look.InteriorFilter 0" applies within 10 s
    const bool look = g_lp1 && g_look.have;   // Lumen3 2026-11-07: LP1's look everywhere
    Exposure(look);
    LooksExtra(look);   // Lumen3 2026-11-08: character lights, LP1 bloom
    Ocean(look);        // Lumen8 2026-11-29: the sea's waves move

    g_camOk = CameraPos(g_cam);
    float t = g_force >= 0.f ? g_force : (g_camOk ? TargetAt(g_cam) : -1.f);
    if (t >= 0.f) {
        bool was = g_target >= 0.5f;
        g_target = t;
        if ((t >= 0.5f) != was)
            Log("lp1 interior: %s -> %s (camera %.0f %.0f %.0f)", g_stage.c_str(), t >= 0.5f ? "inside" : "outside", g_cam[0], g_cam[1], g_cam[2]);
    }
    float goal = g_enabled ? g_target : 0.f;   // Lumen3 2026-11-07: InteriorFilter=0 = no inside part in both modes
    float dt = DeltaSeconds();
    float step = g_blend > 0.f ? dt / g_blend : 1.f;
    if (g_w < goal) g_w = (std::min)(goal, g_w + step);
    else if (g_w > goal) g_w = (std::max)(goal, g_w - step);
    float e = g_w * g_w * (3.f - 2.f * g_w);   // eased: no visible start / stop of the blend
    g_inShare = (std::min)(1.f, e);             // Look8 2026-12-22: the exposure and centre weight follow it (next frame)
    float a = g_d.haveCurve ? e * g_strength : 0.f;

    uint8_t* u = FindUnit();
    if (!u) return;
    if (look) { ApplyLook(u, (std::min)(1.5f, e * g_strength)); return; }   // Lumen3 2026-11-07: inside share x InteriorFilterStrength
    if (a <= 0.f && (!g_wrote || !g_unit.is(u) || !g_ours)) {   // nothing of ours on it: leave it alone
        if (!g_unit.is(u)) { g_unit.set(u); g_wrote = false; g_ours = false; }
        g_applied = 0.f;
        return;
    }
    Apply(u, a);
}

namespace door {

Json InteriorCommand(const std::vector<std::string>& args, const std::string& agent) {
    auto arg = [&](size_t i) { return i < args.size() ? args[i] : std::string(); };
    std::string sub = Lower(arg(0));
    Json j = Json::Object();
    if (sub == "force") {
        std::string v = Lower(arg(1));
        if (v == "off" || v.empty()) g_force = -1.f;
        else {
            float f = (float)atof(v.c_str());
            if (!(f >= 0.f && f <= 1.f)) { j["ok"] = false; j["error"] = "interior force <0..1|off>"; return j; }
            g_force = f;
        }
        Log("lp1 interior: door force %s (%s)", v.c_str(), agent.c_str());
    } else if (sub == "reload") {
        g_reload = true;
    } else if (sub == "adapt") {   // Lumen8 2026-11-29: interior adapt <k> <Mref> <Mlo> <Mhi> <tau> | on | off (test)
        std::string v = Lower(arg(1));
        if (v == "on" || v == "off") g_adaptDoor = v == "on";
        else if (v == "ini") { g_adaptDoor = -1; g_expDoorOff = false; }
        else {
            float k = (float)atof(arg(1).c_str()), r = (float)atof(arg(2).c_str()), lo = (float)atof(arg(3).c_str());
            float hi = (float)atof(arg(4).c_str()), tau = (float)atof(arg(5).c_str());
            if (!(k >= 0.f && k <= 2.f && r > 0.f && lo >= 0.f && hi > lo && tau >= 0.f && tau < 30.f)) {
                j["ok"] = false; j["error"] = "interior adapt <k> <Mref> <Mlo> <Mhi> <tau> | on | off | ini"; return j;
            }
            g_look.adK = k; g_look.adRef = r; g_look.adLo = lo; g_look.adHi = hi; g_look.adTau = tau;
            g_expDoorOff = true;   // Look8 2026-12-22
        }
        Log("lp1 look: door adapt %s k %.3f ref %.3f clamp %.2f..%.2f tau %.2f (%s)", (g_adaptDoor >= 0 ? g_adaptDoor : g_adapt) ? "on" : "off", g_look.adK,
            g_look.adRef, g_look.adLo, g_look.adHi, g_look.adTau, agent.c_str());
    } else if (sub == "raw") {   // Cine8 2026-11-26: a cut-scene's picture before its grade (identity tone curves)
        g_demoRaw = Lower(arg(1)) != "off";
        if (!g_demoRaw) g_reshape = true;
        Log("lp1 look: door raw %s (%s)", g_demoRaw ? "on" : "off", agent.c_str());
    } else if (!sub.empty() && sub != "status") {
        j["ok"] = false; j["error"] = "interior [status] | force <0..1|off> | reload | raw on|off | adapt ...";
        return j;
    }
    j["ok"] = true;
    j["stage"] = g_stage;
    j["loaded"] = g_d.have;
    j["why"] = g_why;
    j["enabled"] = g_enabled;
    j["strength"] = g_strength;
    j["blend_s"] = g_blend;
    j["force"] = g_force;
    j["target"] = g_target;
    j["weight"] = g_w;                 // ramped 0..1 (before easing / strength)
    j["applied"] = g_applied;          // what is in the curves now: eased weight x strength
    j["outside_weight"] = g_d.outside / 250.f;
    j["grid"] = std::to_string(g_d.nx) + "x" + std::to_string(g_d.nz);
    if (g_camOk) { Json c = Json::Array(); for (float v : g_cam) c.push(Json(v)); j["camera"] = c; }
    char b[32];
    sprintf_s(b, "0x%08X", (unsigned)(uintptr_t)g_unit.raw());
    j["unit"] = b;
    j["writes"] = g_writes;
    j["rebases"] = g_rebases;
    j["lp1filter"] = g_lp1;                                  // Lumen3 2026-11-07: [LP1Look] LP1Filter
    j["lp1_strength"] = g_lp1Strength;
    j["look"] = g_look.have;
    j["look_inside_curves"] = g_look.haveIn;
    j["look_lum"] = g_look.lum;
    j["look_active"] = g_lp1 && g_look.have;
    j["exposure_fixed"] = g_tmOurs;
    j["adapt"] = (g_adaptDoor >= 0 ? g_adaptDoor : g_adapt) && g_look.adK > 0.f;
    j["adapt_door"] = g_adaptDoor;                // Lumen8 2026-11-29: LP1's per-view exposure
    j["adapt_k"] = g_look.adK;
    j["adapt_ref"] = g_look.adRef;
    j["adapt_M"] = g_adM;
    j["lp1_meter"] = g_meterLa;                   // Look9 2026-12-23
    j["lp1_exposure"] = g_look.haveExp && !g_expDoorOff;     // Look8 2026-12-22
    j["lp1_shadow"] = g_look.haveShadow && g_lp1Shadow;
    j["inside_share"] = g_inShare;
    j["exposure_lum"] = g_adLum;
    j["ocean"] = g_look.ocean && g_oceanOn;                  // Lumen8 2026-11-29: the sea's waves
    j["ocean_found"] = g_oceanMat != nullptr;
    j["ocean_writes"] = g_oceanWrites;
    j["ocean_t"] = g_oceanT;
    j["filter_gamma"] = g_fGamma;                            // Lumen3 2026-11-07: [LP1Look] FilterGamma / FilterSaturation
    j["filter_saturation"] = g_fSat;
    j["charlight"] = std::to_string(g_look.charRig) + " " + std::to_string(g_look.charStage);   // Lumen3 2026-11-08
    j["bloom_threshold"] = g_look.bloomThr;
    j["raw"] = (int)g_demoRaw;                               // Cine8 2026-11-26: LP1 cut-scene grade
    j["lp1_grade"] = g_look.lp1Grade;
    j["lp1_grade_keys"] = (unsigned)g_look.lc.size();
    j["lp1_grade_pre"] = g_look.havePre;
    j["grade_frame"] = g_gradeFrame;
    {
        Json lc = Json::Array();
        for (float x : g_gradeLc) lc.push(Json(x));
        j["grade_lc"] = lc;
    }
    j["owned_blocks"] = (unsigned)g_owned.size();
    j["owned_writes"] = g_ownWrites;
    if (g_unit.raw()) {
        Json cs = Json::Array();
        char s[160];
        for (int k = 0; k < 3; k++)
            if (CurveText(k, s, sizeof(s))) cs.push(Json(s));
        j["curves"] = cs;
    }
    return j;
}

}  // namespace door
