// LP1 cut-scene fog on LP2's uColorFog (Fog, 2026-11-24). Notes: notes\engine\rendering.md "LP1 cut-scene fog (Fog)",
// notes\lp1-cutscene-audit.md (job rows), shared Fog.md.
//
// What LP1 does (LostPlanetDX10.exe, shader10.arc read in place):
//   - Material fog (sCamera viewport mFogStart / mFogEnd / mFogColor, alpha = cap; LP1's sShader mFogColor /
//     mDistanceFogStart / End write the same viewport fields, setters 0x0046E4A0 / 0x0046E520): XfMaterialStandard /
//     XfMaterialSky blend f = clamp((distance - start) / (end - start), 0, alpha) toward the fog colour, before the x0.5
//     HDR encode (viewport upload 0x0042FC5D: gXfFogFactor = (start, 0, 1 / (end - start), ..), gXfFogColor = colour
//     with alpha). sShader's mHeightFog* keys in d22x02 are not LP1 properties (ignored by LP1 itself).
//   - uNoiseFogFilter (d22x01): a post pass (vfunc_09 0x0058D1E0, XfFilter ps blob 0xc010), blend src alpha:
//     a = saturate(fbm x max((y - hStart) / (hEnd - hStart), (distance - dStart) / (dEnd - dStart)) x alpha),
//     fbm = 4 octaves of the 32^3 VolumeNoise texture along the view direction (0.5 / 0.25 / 0.125 / 0.0625) + bias;
//     the texture's mean is 0.4996, so the mean fbm is 0.468.
// LP2's uNoiseFogFilter / uColorFogFilter draw nothing (slot 9 = null sub). The stand-in is the area's uColorFog
// (line 3): its move (vfunc_07 0x006E3180, thiscall, plain RET) turns the source fields into the constant block
// (+0x40..+0x7C) and shader ids (+0x28 / +0x2C colour, +0x30 height, +0x108 distance type) that its material /
// post draws read. The SceneBox2 updater rewrites the source fields each frame, so we hook the move: while an LP1
// demo with fog keys plays, our values go into the source fields just for the original move, then the old ones come
// back (nothing stays changed when the demo ends).
// Mapping (LP2's curve-table fog, see "Fog types" below):
//   material fog: start, end = start + alpha (end - start), mCurve y = alpha x: min(alpha, LP1's ramp) exactly
//   (alpha 0, as most demos key it: no stage fog under the demo in LP1, so the area's fog curve goes flat 0).
//   noise fog:    start = dStart, end = dStart + (dEnd - dStart) / (mean fbm x alpha), mCurve identity; LP1's height
//                 term as LP2's height fog (hEnd likewise): LP1's mean, with LP2's own max(height, distance).
//   Colours x [LP1Test] DemoFogColorScale (material, 0.5) / DemoFogNoiseColorScale (noise, 1.0): LP1 fogs materials
//   before its x0.5 HDR encode and noise-fogs the encoded buffer; our converted scenery already carries that 0.5.
//
// Data: nativePC\lpc\demo\<demo>\fog.txt (work\lp1-port\lp1_demo_fog.py), lines
//   mat <frame> <lerp 0|1> r g b a start end
//   noise <frame> <lerp 0|1> r g b a dStart dEnd hStart hEnd texScale bias
// A line holds from its frame (lerp 1: toward the next line of its kind). No file = the area's own fog.
// LPC.ini [LP1Test]: DemoFog=1 (0 = off), DemoFogColorScale=0.5, DemoFogNoiseColorScale=1.0, DemoFogRender=0
// (uFog mRenderType: 0 material fog, 1 post pass), DemoFogType=4, DemoFogHeight=1 (LP1's height term as LP2's height fog; 0 = distance only).
// Door: demofog [status] | set <dtype> <ctype> <r> <g> <b> <dens> <start> <end> [render] (manual, any scene; for
// tests) | off (manual off) | tune <name> <value> | reload
#include "../door/door_internal.h"
#include "../lpc.h"
#include "../liveunit.h"
#include "lp1_demo.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <vector>

using door::Json;

namespace {

// uColorFog (class_fields.csv; uFog base): source fields
constexpr int kRenderType = 0x24, kHeightType = 0x80, kHStart = 0x88, kHEnd = 0x8C, kHDens = 0x90, kHColor = 0xA0;
constexpr int kDistType = 0xD0, kColType = 0xD4, kStart = 0xD8, kEnd = 0xDC, kExpDens = 0xE0, kDens = 0xE4,
              kColor = 0xF0, kRangeBase = 0x100;
constexpr uintptr_t kColorFogMove = 0x006E3180;   // uColorFog::vfunc_07
constexpr uintptr_t kColorFogDraw = 0x006E3340;   // uColorFog::vfunc_09
constexpr float kNoiseMean = 0.9375f * 0.4996f;   // LP1 fbm mean (VolumeNoise texels, 4 octaves)

struct Key { int kind; float frame; int lerp; float v[10]; };   // kind 0 mat (r g b a s e), 1 noise (r g b a ds de hs he ts bias)
struct Track { bool loaded = false, have = false; std::vector<Key> keys[2]; };

struct Params {   // what goes into the uColorFog source fields
    int render = 0, dist = 1, col = 0, htype = 0;
    float r = 1, g = 1, b = 1, dens = 0, start = 0, end = 1, hs = 0, he = 1, hdens = 0;
    float curve[8] = {0.f, 1 / 7.f, 2 / 7.f, 3 / 7.f, 4 / 7.f, 5 / 7.f, 6 / 7.f, 1.f};   // mCurve y at x = i / 7 (type 4)
};

using Move_t = void(__fastcall*)(BYTE* self, void* edx);
using Draw_t = void(__fastcall*)(BYTE* self, void* edx, int ctx);   // thiscall, 1 arg, RET 4
Move_t oMove;
Draw_t oDraw;

std::mutex g_m;
std::map<std::string, Track> g_tracks;
int g_on = 1, g_render = 0, g_height = 0;
float g_matScale = 0.5f, g_noiseScale = 1.f;
bool g_manual = false;
Params g_man;
// status (game thread writes, door reads under g_m)
std::string g_demo, g_why = "idle";
float g_frame = -1.f;
Params g_last;
bool g_applied = false;
unsigned g_moves = 0, g_writes = 0;
// LiveUnit 2026-11-30: the uColorFog pointers below are LiveUnits: a new area's uColorFog can get the address of the
// freed one (the area's render type in s_render, the "values went to" unit), so "the same unit" also means the same area
// instance and vtable (LiveUnit::is reads only the live unit LP2 hands the hook). Status shows raw().
LiveUnit g_unit;

int IniInt(const wchar_t* key, int def) {
    return (int)GetPrivateProfileIntW(L"LP1Test", key, def, (g_gameDir + L"\\LPC.ini").c_str());
}
float IniF(const wchar_t* key, float def) {
    wchar_t b[32];
    GetPrivateProfileStringW(L"LP1Test", key, L"", b, 32, (g_gameDir + L"\\LPC.ini").c_str());
    return b[0] ? (float)_wtof(b) : def;
}

void LoadTrack(const std::string& demo, Track& t) {
    t.loaded = true;
    std::wstring p = g_gameDir + L"\\nativePC\\lpc\\demo\\" + std::wstring(demo.begin(), demo.end()) + L"\\fog.txt";
    FILE* f = nullptr;
    if (_wfopen_s(&f, p.c_str(), L"r") || !f) return;
    char line[512];
    while (fgets(line, sizeof line, f)) {
        char kind[16] = {};
        Key k = {};
        int n = sscanf_s(line, "%15s %f %d %f %f %f %f %f %f %f %f %f %f", kind, (unsigned)sizeof kind, &k.frame, &k.lerp,
                         &k.v[0], &k.v[1], &k.v[2], &k.v[3], &k.v[4], &k.v[5], &k.v[6], &k.v[7], &k.v[8], &k.v[9]);
        if (!strcmp(kind, "mat") && n >= 9) k.kind = 0;
        else if (!strcmp(kind, "noise") && n >= 13) k.kind = 1;
        else continue;
        t.keys[k.kind].push_back(k);
    }
    fclose(f);
    t.have = !t.keys[0].empty() || !t.keys[1].empty();
    Log("lp1 demofog: %s: %zu material / %zu noise fog keys", demo.c_str(), t.keys[0].size(), t.keys[1].size());
}

bool Eval(const std::vector<Key>& ks, float frame, float* v) {   // false = no key at or before the frame
    int i = -1;
    for (size_t j = 0; j < ks.size(); j++) if (ks[j].frame <= frame) i = (int)j;
    if (i < 0) return false;
    const Key& a = ks[i];
    memcpy(v, a.v, sizeof a.v);
    if (a.lerp && i + 1 < (int)ks.size() && ks[i + 1].frame > a.frame) {
        const Key& b = ks[i + 1];
        float t = (frame - a.frame) / (b.frame - a.frame);
        for (int c = 0; c < 10; c++) v[c] = a.v[c] + (b.v[c] - a.v[c]) * t;
    }
    return true;
}

// Fog types: LP2 has no runtime shader compiler; the SPK package of aArea_1_08 (every LP1 stage) holds the fog
// permutations its own SceneBox fog uses: distance type 4 (curve table) + colour type 1 (colour curves) + height
// type 1. Type 1 / 0 / 0 (plain linear) exists for characters and effects but not for the lightmapped scenery (the
// stage vanished); height type 1 with distance type 1 drew a black frame. So we use 4 / 1 / 1 and shape the curves.
// LP2's table fog (SPK vertex shader 0xe1fdc, CBFog): x = (view depth - fFogStart) x fFogInvRange, t = tFogTable(x)
// (rgb = the R / G / B curves, a = mCurve), h = saturate((world y - fFogHStart) x fFogHInvRange) x fFogHDensity,
// fog = max(h, t.a), colour = t.rgb x fFogColor (x (1 - h)) + fFogHColor x h. fFogDensity is not read by the table
// variants (the area's mDensity does nothing): the amount lives in mCurve. LP1's noise fog has the same max() form.
// [LP1Test] DemoFogType=4 (default) or 1 (plain linear: tests only).
int g_type = 4;
void Types(Params* p) {
    if (g_type == 4) { p->dist = 4; p->col = 1; p->htype = 1; }
    else { p->dist = 1; p->col = 0; p->htype = 0; }
    p->hdens = 0.f; p->hs = 100.f; p->he = 0.f;
}
void Ramp(Params* p, float top) {   // mCurve: y = top x (x = i / 7)
    for (int i = 0; i < 8; i++) p->curve[i] = top * i / 7.f;
}

// LP1 fog at this demo frame -> LP2 fog. false = no LP1 fog keys now (the area's own fog stays).
bool Map(Track& t, float frame, Params* p) {
    float v[10];
    if (Eval(t.keys[1], frame, v) && v[3] > 0.f) {   // noise fog filter: saturate(k max(x_h, x_d)), k = mean fbm x alpha
        float n = kNoiseMean + v[9];
        float k = n * v[3];
        if (k <= 1e-4f || v[5] <= v[4]) return false;
        p->render = g_render;
        Types(p);
        p->r = v[0] * g_noiseScale; p->g = v[1] * g_noiseScale; p->b = v[2] * g_noiseScale;
        p->dens = 1.f;
        Ramp(p, 1.f);
        p->start = v[4];                          // saturate(k x_d): the ramp reaches 1 at dStart + (dEnd - dStart) / k
        p->end = v[4] + (v[5] - v[4]) / k;
        if (g_height && v[7] != v[6] && p->htype) {   // saturate(k x_h) as LP2's height fog (same orientation)
            p->hs = v[6];
            p->he = v[6] + (v[7] - v[6]) / k;
            p->hdens = 1.f;
        }
        return true;
    }
    if (Eval(t.keys[0], frame, v)) {   // material fog (viewport / sShader): min(alpha, x). Alpha 0 (most demos key it
                                        // so): LP1 draws no stage fog under the demo, so the area's fog goes off too
        if (v[5] <= v[4]) v[5] = v[4] + 1.f;
        p->render = 0;
        Types(p);
        p->r = v[0] * g_matScale; p->g = v[1] * g_matScale; p->b = v[2] * g_matScale;
        p->dens = v[3] > 1.f ? 1.f : v[3] < 0.f ? 0.f : v[3];
        Ramp(p, p->dens);                          // alpha x saturate(x'), x' reaching 1 at start + alpha (end - start)
        p->start = v[4];
        p->end = v[4] + (p->dens > 1e-3f ? p->dens : 1.f) * (v[5] - v[4]);
        p->hdens = 0.f;
        p->dens = 1.f;   // the amount is in the curve; mDensity 1 so it can't count twice (the table pass, if it reads it)
        return true;
    }
    return false;
}

template <class T> void Put(BYTE* u, int off, T v) { *(T*)(u + off) = v; }

// Game thread, once per frame (Lp1DemoFrame): what the next moves write. The move itself runs on LP2's move workers
// (sUnit::moveAllLines 0x004A1380 hands lines to the worker pool, sMain::vfunc_17), so it only copies this under g_m
// and never calls into lp1_demo (its lock) from a worker.
bool g_use = false;
Params g_next;
LiveUnit g_useUnit;          // the uColorFog the current values went to; another one (a new area) gets nothing until
                             // the next Compute (Lp1DemoFrame runs on LP1 stage frames only)

void ComputeLocked() {   // g_m held; lock order g_m -> lp1_demo's (Lp1DemoNow), never the other way round
    Params p;
    bool use = false;
    if (g_manual) { p = g_man; use = true; g_why = "manual (door)"; }
    else if (g_on) {
        char name[32] = {};
        float fr = -1.f;
        if (Lp1DemoNow(name, sizeof name, &fr)) {
            Track& t = g_tracks[name];
            if (!t.loaded) LoadTrack(name, t);
            g_demo = name;
            g_frame = fr;
            use = t.have && Map(t, fr, &p);
            g_why = !t.have ? "demo without fog.txt" : use ? "LP1 fog" : "no LP1 fog at this frame";
        } else { g_demo.clear(); g_frame = -1.f; g_why = "no demo playing"; }
    } else g_why = "[LP1Test] DemoFog=0";
    g_use = use;
    g_next = p;
    g_useUnit.clear();
}
void Compute() {
    std::lock_guard<std::mutex> l(g_m);
    ComputeLocked();
}

bool Peek(Params* p) {   // the draw: what the move used
    std::lock_guard<std::mutex> l(g_m);
    if (!g_applied) return false;
    *p = g_last;
    return true;
}

bool Decide(BYTE* self, Params* p) {   // our fog for this move? (any thread)
    std::lock_guard<std::mutex> l(g_m);
    g_moves++;
    g_unit.set(self);
    if (g_use && !g_useUnit.raw()) g_useUnit.set(self);
    bool use = g_use && g_useUnit.is(self);
    g_applied = use;
    if (use) { *p = g_next; g_last = g_next; g_writes++; }
    return use;
}

// our render type stays on the unit while we apply (the draws, vfunc_09 / vfunc_14, read +0x24 directly); the
// area's own value comes back at the first move without our fog
LiveUnit s_unit;
int s_render = -1;

// The swapped source fields: uFog height block +0x80..+0xB0, uColorFog +0xD0..+0x104, curves +0x10C..+0x20C
// (mCurve, mRCurve, mGCurve, mBCurve: MtHermiteCurve x[8] y[8] each)
constexpr int kCurve = 0x10C, kCurveBytes = 4 * 64;
struct Saved { BYTE r[4], h[0x30], d[0x34], c[kCurveBytes]; };

void Write(BYTE* self, const Params& p, Saved* s) {   // SEH by the caller
    memcpy(s->r, self + kRenderType, sizeof s->r);
    if (s_render >= 0) memcpy(s->r, &s_render, sizeof s->r);   // the area's value, not our last one
    else memcpy(&s_render, s->r, sizeof s->r);
    memcpy(s->h, self + 0x80, sizeof s->h);
    memcpy(s->d, self + kDistType, sizeof s->d);
    memcpy(s->c, self + kCurve, sizeof s->c);
    Put<int>(self, kRenderType, p.render);
    Put<int>(self, kHeightType, p.htype);
    Put<float>(self, kHStart, p.hs);
    Put<float>(self, kHEnd, p.he);
    Put<float>(self, kHDens, p.hdens);
    Put<float>(self, kHColor + 0, p.r);
    Put<float>(self, kHColor + 4, p.g);
    Put<float>(self, kHColor + 8, p.b);
    Put<int>(self, kDistType, p.dist);
    Put<int>(self, kColType, p.col);
    Put<float>(self, kStart, p.start);
    Put<float>(self, kEnd, p.end);
    Put<float>(self, kDens, p.dens);
    Put<float>(self, kColor + 0, p.r);
    Put<float>(self, kColor + 4, p.g);
    Put<float>(self, kColor + 8, p.b);
    Put<float>(self, kColor + 12, 0.f);
    Put<uint8_t>(self, kRangeBase, 0);
    float* c = (float*)(self + kCurve);   // mCurve: our ramp; mRCurve / G / B: flat 1 (the colour is mColor)
    for (int i = 0; i < 8; i++) {
        float x = i / 7.f;
        c[i] = x; c[8 + i] = p.curve[i];
        for (int k = 1; k < 4; k++) { c[16 * k + i] = x; c[16 * k + 8 + i] = 1.f; }
    }
}
void Restore(BYTE* self, const Saved& s, int render) {   // SEH by the caller
    memcpy(self + 0x80, s.h, sizeof s.h);
    memcpy(self + kDistType, s.d, sizeof s.d);
    memcpy(self + kCurve, s.c, sizeof s.c);
    Put<int>(self, kRenderType, render);   // ours stays: the material draws (vfunc_14) read +0x24 directly
}

void CallWith(BYTE* self, void* edx, int arg, bool draw, const Params& p) {   // SEH only (no objects to unwind)
    Saved s;
    __try { Write(self, p, &s); }
    __except (EXCEPTION_EXECUTE_HANDLER) { if (draw) oDraw(self, edx, arg); else oMove(self, edx); return; }
    if (draw) oDraw(self, edx, arg); else oMove(self, edx);
    __try { Restore(self, s, p.render); } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

void RestoreRender(BYTE* self) {
    if (s_render < 0) return;
    __try { Put<int>(self, kRenderType, s_render); } __except (EXCEPTION_EXECUTE_HANDLER) {}
    s_render = -1;
}

// uColorFog::vfunc_07 (move: source fields -> constant block +0x40.. and shader ids) and vfunc_09 (draw: builds the
// fog table texture from the curves when the colour type is 1 or the distance type 4, then the post pass if
// mRenderType != 0) both see our fields
void __fastcall hkMove(BYTE* self, void* edx) {
    if (!s_unit.is(self)) { s_unit.set(self); s_render = -1; }
    Params p;
    if (!Decide(self, &p)) { RestoreRender(self); oMove(self, edx); return; }
    CallWith(self, edx, 0, false, p);
}
void __fastcall hkDraw(BYTE* self, void* edx, int ctx) {
    Params p;
    if (!s_unit.is(self) || !Peek(&p)) { oDraw(self, edx, ctx); return; }
    CallWith(self, edx, ctx, true, p);
}

Json ParamsJson(const Params& p) {
    Json j = Json::Object();
    j["render"] = p.render; j["dist_type"] = p.dist; j["color_type"] = p.col;
    Json c = Json::Array(); c.push(Json(p.r)); c.push(Json(p.g)); c.push(Json(p.b)); j["color"] = c;
    j["density"] = p.dens; j["start"] = p.start; j["end"] = p.end;
    j["height_type"] = p.htype; j["h_start"] = p.hs; j["h_end"] = p.he; j["h_density"] = p.hdens;
    return j;
}

}  // namespace

void Lp1DemoFogFrame() { Compute(); }   // game thread: Lp1DemoFrame (lp1_demo.cpp)

void Lp1DemoFogInstall() {
    g_on = IniInt(L"DemoFog", 1);
    g_render = IniInt(L"DemoFogRender", 0);
    g_height = IniInt(L"DemoFogHeight", 1);
    g_type = IniInt(L"DemoFogType", 4) == 1 ? 1 : 4;
    g_matScale = IniF(L"DemoFogColorScale", 0.5f);
    g_noiseScale = IniF(L"DemoFogNoiseColorScale", 1.f);
    HookCode((void*)kColorFogMove, (void*)hkMove, (void**)&oMove, "uColorFog::vfunc_07 0x006E3180 (LP1 demo fog)");
    HookCode((void*)kColorFogDraw, (void*)hkDraw, (void**)&oDraw, "uColorFog::vfunc_09 0x006E3340 (LP1 demo fog)");
    Log("lp1 demofog: installed (DemoFog=%d, render %d, height %d, colour x%.2f / noise x%.2f)", g_on, g_render, g_height,
        g_matScale, g_noiseScale);
}

namespace door {

Json DemoFogCommand(const std::vector<std::string>& args, const std::string& agent) {
    auto arg = [&](size_t i) { return i < args.size() ? args[i] : std::string(); };
    auto f = [&](size_t i) { return (float)atof(arg(i).c_str()); };
    std::string sub = door::Lower(arg(0));
    Json j = Json::Object();
    std::lock_guard<std::mutex> l(g_m);
    if (sub == "set") {
        if (args.size() < 9) { j["ok"] = false; j["error"] = "demofog set <dtype> <ctype> <r> <g> <b> <dens> <start> <end> [render] [htype hs he hdens]"; return j; }
        Params p;
        p.dist = atoi(arg(1).c_str()); p.col = atoi(arg(2).c_str());
        p.r = f(3); p.g = f(4); p.b = f(5); p.dens = f(6); p.start = f(7); p.end = f(8);
        p.render = args.size() > 9 ? atoi(arg(9).c_str()) : 0;
        Ramp(&p, p.dens);
        if (args.size() > 13) { p.htype = atoi(arg(10).c_str()); p.hs = f(11); p.he = f(12); p.hdens = f(13); }
        g_man = p; g_manual = true;
        g_use = true; g_next = p; g_useUnit = g_unit;   // at once (time pause / step don't run Lp1DemoFrame)
        Log("lp1 demofog: manual fog (%s)", agent.c_str());
    } else if (sub == "off") {
        g_manual = false;
    } else if (sub == "reload") {
        g_tracks.clear();
    } else if (sub == "tune") {
        std::string n = door::Lower(arg(1));
        if (n == "on") g_on = atoi(arg(2).c_str());
        else if (n == "render") g_render = atoi(arg(2).c_str());
        else if (n == "height") g_height = atoi(arg(2).c_str());
        else if (n == "type") g_type = atoi(arg(2).c_str()) == 1 ? 1 : 4;
        else if (n == "colorscale") g_matScale = f(2);
        else if (n == "noisescale") g_noiseScale = f(2);
        else { j["ok"] = false; j["error"] = "demofog tune on|render|height|colorscale|noisescale <value>"; return j; }
    } else if (!sub.empty() && sub != "status") {
        j["ok"] = false; j["error"] = "demofog [status] | set ... | off | tune <name> <value> | reload";
        return j;
    }
    if (sub == "off" || sub == "tune" || sub == "reload") ComputeLocked();   // at once (time pause / step skip Lp1DemoFrame)
    j["ok"] = true;
    j["enabled"] = g_on;
    j["manual"] = g_manual;
    j["render"] = g_render; j["height"] = g_height; j["type"] = g_type;
    j["color_scale"] = g_matScale; j["noise_color_scale"] = g_noiseScale;
    j["demo"] = g_demo; j["frame"] = g_frame; j["why"] = g_why;
    j["applied"] = g_applied;
    if (g_applied) j["params"] = ParamsJson(g_last);
    char b[32];
    sprintf_s(b, "0x%08X", (unsigned)(uintptr_t)g_unit.raw());
    j["unit"] = b;
    j["moves"] = g_moves; j["writes"] = g_writes;
    Json t = Json::Array();
    for (auto& kv : g_tracks) if (kv.second.have) t.push(Json(kv.first));
    j["demos_with_fog"] = t;
    return j;
}

}  // namespace door
