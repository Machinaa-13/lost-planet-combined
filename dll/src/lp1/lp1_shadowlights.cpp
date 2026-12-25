// LP1 shadow lights on characters (Lumen10, 2026-12-02; parity s223-VI06). notes\engine\rendering.md
// "LP1 shadow lights and the hangar spot light (Lumen10)", notes\lp1-rules\look.md section 8.
//
// LP1's per-object light setup (0x0044D590) first walks the stage's shadow lights (uPointShadowLight /
// uCapsuleShadowLight / uCuboidShadowLight, toolPC\missionXX\sNNNobj): for every group bit of a shadow light it keeps the
// max of intensity x falloff at the object's centre (vfunc_13: point 0x0062C3A0 / capsule 0x0062D420 = full inside
// mStart, linear to 0 at mEnd from the point / segment; cuboid 0x0062F7B0 = inside the box, (1 - k (|u| - decay)) per
// axis). Then every light of the object is multiplied by 1 - (that max over the light's own group bits). s223: a point
// shadow light (intensity 1) by the start rooms and a capsule (0.9) along the 16530..17233 corridor make Wayne dark
// there (real LP1, LP1r: cshad_wayne). LP2 has no shadow-light class and lights per group, not per object, so we take
// the factor at the player's centre (pos + 90 cm) and dim the lights through lp1_interior.cpp's LooksExtra (the same
// "own a light colour" path as the character-light scale). Everything in that group near the player is dimmed alike:
// squad members elsewhere get the player's value (an approximation of LP1's per-object rule).
// Doors1 2026-12-22: that approximation is gone for every light that reaches units through the SH (mAttr 2: LP1's soft
// suns, hemispheres, point lights, env_mod.py). LP2's per-object light set-up 0x005984F0 (worker threads) calls each such
// light's vfunc_14 (infinite 0x00531C40, hemisphere 0x00536C70, point 0x00532970: thiscall (ctx, bounding sphere, SH out),
// RET 0xC) and sums the answers; we scale the answer by 1 - the dim at the object's own centre, as LP1 does. The
// per-pixel lights (mAttr 8: the specular sun, the spot light) keep one constant block for all objects, so they still
// take the player's value. Point lights also fall off from the unit's
// centre, as LP1 does (hkSh). [LP1Look] ShadowPerUnit=1 (0 = the player's value for all, LP2's point falloff).
// Data: lpc\<stage>\env\shadowlights.txt (env_mod.py). [LP1Look] ShadowLights=1 (0 = off). Door: lights shadows.
#include "../door/door_internal.h"
#include "../lpc.h"
#include "../liveunit.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace {

struct Shadow {
    int kind;            // 0 point, 1 capsule, 2 cuboid
    uint32_t group;
    float k;             // mIntensity
    float a[3], b[3];    // point: a; capsule: a..b; cuboid: a = centre
    float start, end;
    float yaw, top, bottom, front, back, left, right, decay[3];
};
// Doors1 2026-12-23: LP1's own group of a light that env_mod.py gave LP2's unit bit 0x2000 (LP1's units are 0x2002). LP1
// matches a shadow light with the light's OWN bits, so a 0x2000 shadow light leaves its group-2 suns and lamps alone.
struct OwnGroup {
    int kind;            // 0 sun: v = the direction (+0x1A0), 1 the hemisphere (there is one), 2 lamp: v = the place (+0x1B0)
    uint32_t group;
    float v[3];
    // kind 3, LP1's light point of a unit whose bounding sphere sits elsewhere in LP1: LP1 lights a unit at its sphere's
    // centre (unit +0x2A0), LP2 at its own (+0x210). The NEVEC door uOm8317: v = LP2's centre (the door's middle), to =
    // LP1's (its joint at the hinge edge, floor height). LP2's point lit s223's walkway door by a lamp LP1 doesn't use.
    float to[3];
};
std::vector<Shadow> g_sh;
std::vector<OwnGroup> g_ownGroup;
std::string g_stage;
int g_on = -1;
float g_last[32];        // the factor per group bit last computed (door)
float g_pos[3];
bool g_havePos;

float Seg(const Shadow& s, const float* p) {
    float d[3] = {p[0] - s.a[0], p[1] - s.a[1], p[2] - s.a[2]};
    if (s.kind == 1) {
        float ab[3] = {s.b[0] - s.a[0], s.b[1] - s.a[1], s.b[2] - s.a[2]};
        float L = ab[0] * ab[0] + ab[1] * ab[1] + ab[2] * ab[2];
        if (L >= 0.001f) {
            float t = (ab[0] * d[0] + ab[1] * d[1] + ab[2] * d[2]) / L;
            t = t < 0.f ? 0.f : (t > 1.f ? 1.f : t);
            for (int i = 0; i < 3; i++) d[i] -= ab[i] * t;
        }
    }
    float r = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    if (r > s.end) return 0.f;
    if (r < s.start) return s.k;
    float f = 1.f - (r - s.start) / (s.end - s.start);
    return s.k * (f < 0.f ? 0.f : (f > 1.f ? 1.f : f));
}

float Box(const Shadow& s, const float* p) {
    float dx = p[0] - s.a[0], dy = p[1] - s.a[1], dz = p[2] - s.a[2];
    float c = cosf(s.yaw), sn = sinf(s.yaw);
    float lx = c * dx - sn * dz, lz = sn * dx + c * dz;   // into the box frame (rotation about y by -yaw)
    // faces: x -left..+right, y -bottom..+top, z -back..+front -> unit box
    float u[3] = {(2.f * lx - (s.right - s.left)) / (s.right + s.left),
                  (2.f * dy - (s.top - s.bottom)) / (s.top + s.bottom),
                  (2.f * lz - (s.front - s.back)) / (s.front + s.back)};
    float v = s.k;
    for (int i = 0; i < 3; i++) {
        float a = fabsf(u[i]);
        if (a >= 1.f) return 0.f;
        float d = a - s.decay[i];
        if (d > 0.f) v *= 1.f - d / (1.f - s.decay[i]);
    }
    return v;
}

void Load(const std::string& stage) {
    g_sh.clear();
    g_ownGroup.clear();
    g_stage = stage;
    if (stage.empty()) return;
    std::wstring path = g_gameDir + L"\\nativePC\\lpc\\" + std::wstring(stage.begin(), stage.end()) + L"\\env\\shadowlights.txt";
    FILE* f = _wfopen(path.c_str(), L"rb");
    if (!f) return;
    char ln[512];
    while (fgets(ln, sizeof ln, f)) {
        Shadow s = {};
        char kind[16] = {};
        unsigned g = 0;
        OwnGroup og = {};
        if (sscanf(ln, "%15s %u %f %f %f", kind, &g, &og.v[0], &og.v[1], &og.v[2]) == 5 &&
            (!strcmp(kind, "sun") || !strcmp(kind, "hemi") || !strcmp(kind, "lamp"))) {
            og.kind = kind[0] == 's' ? 0 : kind[0] == 'h' ? 1 : 2;
            og.group = g;
            g_ownGroup.push_back(og);
            continue;
        }
        if (sscanf(ln, "centre %f %f %f %f %f %f", &og.v[0], &og.v[1], &og.v[2], &og.to[0], &og.to[1], &og.to[2]) == 6) {
            og.kind = 3;
            g_ownGroup.push_back(og);
            continue;
        }
        if (sscanf(ln, "%15s %u %f", kind, &g, &s.k) != 3) continue;
        const char* r = ln;
        for (int sp = 0; sp < 3 && *r; r++) if (*r == ' ') sp++;
        s.group = g;
        if (!strcmp(kind, "point") && sscanf(r, "%f %f %f %f %f", &s.a[0], &s.a[1], &s.a[2], &s.start, &s.end) == 5) s.kind = 0;
        else if (!strcmp(kind, "capsule") && sscanf(r, "%f %f %f %f %f %f %f %f", &s.a[0], &s.a[1], &s.a[2], &s.b[0], &s.b[1],
                                                    &s.b[2], &s.start, &s.end) == 8) s.kind = 1;
        else if (!strcmp(kind, "cuboid") && sscanf(r, "%f %f %f %f %f %f %f %f %f %f %f %f %f", &s.a[0], &s.a[1], &s.a[2], &s.yaw,
                                                   &s.top, &s.bottom, &s.front, &s.back, &s.left, &s.right, &s.decay[0],
                                                   &s.decay[1], &s.decay[2]) == 13) s.kind = 2;
        else continue;
        g_sh.push_back(s);
    }
    fclose(f);
    Log("lp1 shadow lights: %s: %zu, %zu lights with LP1's own group (lpc\\%s\\env\\shadowlights.txt)", stage.c_str(),
        g_sh.size(), g_ownGroup.size(), stage.c_str());
}

// ---- per unit (Doors1): an immutable copy of the table for the draw threads; an old one is never freed
// (the OwnGroup list goes with it)
struct Tab { int n; const Shadow* s; int no; const OwnGroup* o; };
Tab* volatile g_tab;
int g_perUnit = -1;
volatile LONG g_dimmed;

void Publish() {
    Tab* t = nullptr;
    if (g_on != 0 && g_perUnit > 0 && (!g_sh.empty() || !g_ownGroup.empty())) {
        const size_t ns = sizeof(Shadow) * g_sh.size(), no = sizeof(OwnGroup) * g_ownGroup.size();
        t = (Tab*)malloc(sizeof(Tab) + ns + no);
        if (t) {
            uint8_t* m = (uint8_t*)(t + 1);
            memcpy(m, g_sh.data(), ns);
            if (no) memcpy(m + ns, g_ownGroup.data(), no);
            *t = {(int)g_sh.size(), (const Shadow*)m, (int)g_ownGroup.size(), (const OwnGroup*)(m + ns)};
        }
    }
    InterlockedExchangePointer((void* volatile*)&g_tab, t);
}

// the light's group as LP1 has it. kind: 0 infinite, 1 hemisphere, 2 point
uint32_t OwnGroupOf(const uint8_t* light, int kind, uint32_t g, const OwnGroup* o, int n) {
    if (!(g & 0x2000)) return g;
    if (kind == 1) {
        for (int i = 0; i < n; i++) if (o[i].kind == 1) return o[i].group;
        return g;
    }
    const float* v = (const float*)(light + (kind == 0 ? 0x1A0 : 0x1B0));
    const float tol = kind == 0 ? 0.002f : 1.f;
    for (int i = 0; i < n; i++)
        if (o[i].kind == kind && fabsf(v[0] - o[i].v[0]) < tol && fabsf(v[1] - o[i].v[1]) < tol &&
            fabsf(v[2] - o[i].v[2]) < tol) return o[i].group;
    return g;
}

// LP1's rule: the strongest shadow light at p that shares a bit with the light's own group g
float Shade(const Tab* t, uint32_t g, const float* p) {
    float m = 0.f;
    for (int i = 0; i < t->n; i++) {
        const Shadow& s = t->s[i];
        if (!(s.group & g) || s.k <= m) continue;
        float v = s.kind == 2 ? Box(s, p) : Seg(s, p);
        if (v > m) m = v;
    }
    return m;
}

// LP1's light point for the unit with this light sphere (LP2 unit +0x210; the door's radius there is the default 100),
// kind 3 rows, else the sphere's centre. The door's centre doesn't move when it opens; people and VSs in the doorway
// have theirs at another height (~95 / 190+ against 174.5).
// Doors1 2026-12-23: the same for units our code makes and moves (lp1_doors.cpp's lit gate and canisters): LP2's centre
// (unit +0x210) -> LP1's (the model's joint), written each mission frame.
struct MovingPoint { volatile LONG on; float v[3], to[3]; };
constexpr int kMovingPoints = 64;      // one per door slot (Mission 2's s102 has 37)
MovingPoint g_moving[kMovingPoints];
volatile int g_movingEnd;              // slots in use end here: every light asks for every unit, so no empty loops

const float* LightPoint(const float* ball) {
    for (int i = 0, n = g_movingEnd; i < n; i++) {
        const MovingPoint& m = g_moving[i];
        if (m.on && fabsf(ball[0] - m.v[0]) < 3.f && fabsf(ball[2] - m.v[2]) < 3.f && fabsf(ball[1] - m.v[1]) < 40.f) return m.to;
    }
    const Tab* t = g_tab;
    if (!t) return ball;
    for (int i = 0; i < t->no; i++) {
        const OwnGroup& o = t->o[i];
        if (o.kind == 3 && fabsf(ball[0] - o.v[0]) < 3.f && fabsf(ball[2] - o.v[2]) < 3.f && fabsf(ball[1] - o.v[1]) < 3.f)
            return o.to;
    }
    return ball;
}

// ball: the object's bounding sphere (x y z r); sh: the answer, 36 floats (0x90 bytes)
void Dim(uint8_t* light, int kind, const float* ball, float* sh) {
    const Tab* t = g_tab;
    if (!t || (*(uint32_t*)(light + 0x24) & 0xA) != 2) return;
    const float m = Shade(t, OwnGroupOf(light, kind, *(uint32_t*)(light + 0x28), t->o, t->no), ball);
    if (m <= 0.f) return;
    const float k = m >= 1.f ? 0.f : 1.f - m;
    for (int i = 0; i < 36; i++) sh[i] *= k;   // the caller sums all 36 floats
    InterlockedIncrement(&g_dimmed);
}

// ---- Hive10 2026-12-23 (m01-EN02): the soft light a watched object gets (frozen Akrid, lp1_akrid.cpp). The draw threads
// ask every soft light for every object; for a watched place we keep each light's last answer, the game thread sums them.
struct WatchLight { uint8_t* volatile light; volatile DWORD at; float sh[36]; };
// Squad7 2026-12-24: a watch belongs to the area it was made in (exits = AreaExitCount()); the area exit empties the
// lights and the draw threads' answers of the old area's last frames are not taken (the sweep found freed lights here)
struct Watch { volatile LONG on; float c[3]; uint32_t group; unsigned exits; WatchLight l[12]; };
constexpr int kWatches = 24;
Watch g_watch[kWatches];
volatile LONG g_watching;

void Watched(uint8_t* light, const float* ball, const float* sh) {
    const uint32_t g = *(uint32_t*)(light + 0x28);
    const unsigned ex = AreaExitCount();
    for (Watch& w : g_watch) {
        if (!w.on || w.exits != ex || !(g & w.group)) continue;
        const float dx = ball[0] - w.c[0], dy = ball[1] - w.c[1], dz = ball[2] - w.c[2];
        if (dx * dx + dy * dy + dz * dz > 150.f * 150.f) continue;
        for (WatchLight& l : w.l) {
            if (l.light != light && (l.light || InterlockedCompareExchangePointer((void* volatile*)&l.light, light, nullptr))) {
                if (l.light != light) continue;
            }
            memcpy(l.sh, sh, sizeof l.sh);
            l.at = GetTickCount();
            break;
        }
    }
}

void WatchAreaExit() {   // AreaExitAddHook: game thread, before LP2 frees the old area's lights
    for (Watch& w : g_watch)
        for (WatchLight& l : w.l) { l.light = nullptr; l.at = 0; }
}

typedef char(__fastcall* ShFn)(uint8_t*, void*, void*, const float*, float*);
ShFn g_orig[3];
volatile bool g_lp1Stage;
template <int N> char __fastcall hkSh(uint8_t* self, void* edx, void* ctx, const float* ball, float* sh) {
    // a point light's falloff: LP2 takes the distance to the unit's SURFACE (centre distance - ball radius, 0x00532ACF),
    // LP1 to its centre (0x005B4060). LP2's way lights big units (VSs, bosses) too strongly, so LP1 stages get radius 0.
    float centre[4];
    const float* b = ball;
    const float* p = g_lp1Stage ? LightPoint(ball) : ball;
    if (N == 2 && g_lp1Stage) { centre[0] = p[0]; centre[1] = p[1]; centre[2] = p[2]; centre[3] = 0.f; b = centre; }
    char ok = g_orig[N](self, edx, ctx, b, sh);
    if (ok) Dim(self, N, p, sh);
    if (ok && g_watching > 0) Watched(self, ball, sh);
    return ok;
}

void InstallPerUnit() {
    static bool done;
    if (done) return;
    done = true;
    g_perUnit = GetPrivateProfileIntW(L"LP1Look", L"ShadowPerUnit", 1, (g_gameDir + L"\\LPC.ini").c_str());
    if (g_perUnit <= 0) return;
    bool ok = HookCode((void*)0x00531C40, (void*)hkSh<0>, (void**)&g_orig[0], "uInfiniteLight::vfunc_14") &&
              HookCode((void*)0x00536C70, (void*)hkSh<1>, (void**)&g_orig[1], "uHemiSphereLight::vfunc_14") &&
              HookCode((void*)0x00532970, (void*)hkSh<2>, (void**)&g_orig[2], "uPointLight::vfunc_14");
    if (!ok) g_perUnit = 0;
    else AreaExitAddHook(&WatchAreaExit, "lp1_shadowlights watch");
    Log("lp1 shadow lights: per unit %s", ok ? "on" : "FAILED (the player's value for all)");
}

}  // namespace

// from == nullptr: slot off. Game thread; the draw threads read it.
void Lp1LightPointSet(int slot, const float* from, const float* to) {
    if (slot < 0 || slot >= kMovingPoints) return;
    MovingPoint& m = g_moving[slot];
    const bool same = from && fabsf(from[0] - to[0]) < 1.f && fabsf(from[1] - to[1]) < 1.f && fabsf(from[2] - to[2]) < 1.f;
    if (!from || same) {   // LP2's own point is LP1's: nothing to swap
        m.on = 0;
        while (g_movingEnd > 0 && !g_moving[g_movingEnd - 1].on) g_movingEnd = g_movingEnd - 1;
        return;
    }
    memcpy(m.v, from, 12); memcpy(m.to, to, 12);
    m.on = 1;
    if (g_movingEnd <= slot) g_movingEnd = slot + 1;
}

// where the lights measure a unit from: LP2's own point -> the point really used (the door list shows it)
const float* Lp1LightPointAt(const float* point) { return LightPoint(point); }

// Hive10 2026-12-23: watch the soft light at a place (centre, light group) -> slot, -1 = none free / hooks off
int Lp1LightWatch(const float* c, uint32_t group) {
    if (g_perUnit <= 0 || !g_lp1Stage) return -1;
    for (int i = 0; i < kWatches; i++) {
        Watch& w = g_watch[i];
        if (w.on) continue;
        for (WatchLight& l : w.l) { l.light = nullptr; l.at = 0; }
        for (int k = 0; k < 3; k++) w.c[k] = c[k];
        w.group = group;
        w.exits = AreaExitCount();
        InterlockedExchange(&w.on, 1);
        InterlockedIncrement(&g_watching);
        return i;
    }
    return -1;
}
void Lp1LightWatchMove(int i, const float* c) {
    if (i >= 0 && i < kWatches && g_watch[i].on) for (int k = 0; k < 3; k++) g_watch[i].c[k] = c[k];
}
void Lp1LightWatchEnd(int i) {
    if (i >= 0 && i < kWatches && InterlockedExchange(&g_watch[i].on, 0)) InterlockedDecrement(&g_watching);
}
// the sum of the answers of the last half second (36 floats); returns how many lights
int Lp1LightWatchSum(int i, float* sh) {
    memset(sh, 0, 36 * sizeof(float));
    if (i < 0 || i >= kWatches || !g_watch[i].on) return 0;
    int n = 0;
    const DWORD now = GetTickCount();
    for (WatchLight& l : g_watch[i].l) {
        if (!l.light || now - l.at > 500) continue;
        for (int k = 0; k < 36; k++) sh[k] += l.sh[k];
        n++;
    }
    return n;
}

namespace {
bool ReadPos(float* p) {
    uint8_t* u = (uint8_t*)door::PlayerUnit();
    if (!u) return false;
    __try { for (int i = 0; i < 3; i++) p[i] = *(float*)(u + 0x30 + 4 * i); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

}  // namespace

// lp1_interior.cpp's StageOf result on a stage change (or "" off LP1 stages)
void Lp1ShadowLightsStage(const std::string& stage) {
    if (g_on < 0) g_on = GetPrivateProfileIntW(L"LP1Look", L"ShadowLights", 1, (g_gameDir + L"\\LPC.ini").c_str());
    if (stage == g_stage) return;
    Load(stage);
    if (!stage.empty() && g_on != 0) InstallPerUnit();
    g_lp1Stage = !stage.empty();
    Publish();
}
// Doors1: this light is already dimmed per unit in its SH answer, so its colour must stay whole
bool Lp1ShadowLightsPerUnit(uint32_t attr) { return g_perUnit > 0 && (attr & 0xA) == 2; }
bool Lp1ShadowLightsActive() { return g_on != 0 && !g_sh.empty(); }

// once per LooksExtra pass: the player's centre
void Lp1ShadowLightsUpdate() {
    g_havePos = ReadPos(g_pos);
    if (g_havePos) g_pos[1] += 90.f;
    for (float& x : g_last) x = 0.f;
    if (!g_havePos || !Lp1ShadowLightsActive()) return;
    for (auto& s : g_sh) {
        float v = s.kind == 2 ? Box(s, g_pos) : Seg(s, g_pos);
        if (v <= 0.f) continue;
        for (int b = 0; b < 32; b++)
            if ((s.group >> b) & 1) g_last[b] = (std::max)(g_last[b], v);
    }
}

// Doors1 2026-12-23: LP1's own group of a light (lp1_interior.cpp's LooksExtra). kind: 0 infinite, 1 hemisphere, 2 point
uint32_t Lp1ShadowLightsGroup(const uint8_t* light, int kind, uint32_t g) {
    if (kind > 2) return g;
    __try { return OwnGroupOf(light, kind, g, g_ownGroup.data(), (int)g_ownGroup.size()); }
    __except (EXCEPTION_EXECUTE_HANDLER) { return g; }
}

// light multiplier for a light of group g: 1 - max over its bits
float Lp1ShadowLightsScale(uint32_t g) {
    if (!Lp1ShadowLightsActive()) return 1.f;
    float m = 0.f;
    for (int b = 0; b < 32; b++)
        if ((g >> b) & 1) m = (std::max)(m, g_last[b]);
    return 1.f - (m > 1.f ? 1.f : m);
}

std::string Lp1ShadowLightsStatus() {
    char b[320];
    snprintf(b, sizeof b, "stage %s, %zu shadow lights, %s; per unit %s, %ld answers dimmed; player centre %.0f %.0f %.0f; scale(0x2000) %.3f",
             g_stage.c_str(), g_sh.size(), Lp1ShadowLightsActive() ? "on" : "off", g_perUnit > 0 ? "on" : "off", g_dimmed,
             g_pos[0], g_pos[1], g_pos[2], Lp1ShadowLightsScale(0x2000));
    return b;
}

// door "lights shadows <x> <y> <z>": what an object with its centre there keeps of this light (1 = all), and LP1's own group
float Lp1ShadowLightsAt(const uint8_t* light, int kind, const float* p, uint32_t* own) {
    const Tab* t = g_tab;
    __try {
        const uint32_t g = *(const uint32_t*)(light + 0x28);
        *own = t ? OwnGroupOf(light, kind, g, t->o, t->no) : g;
        if (!t) return 1.f;
        const float m = Shade(t, *own, p);
        return m >= 1.f ? 0.f : 1.f - m;
    } __except (EXCEPTION_EXECUTE_HANDLER) { *own = 0; return -1.f; }
}
