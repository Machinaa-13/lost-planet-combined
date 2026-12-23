// LP1 cut-scene cloth (Cine9, 2026-12-02; parity m01-CS15). Notes: notes\engine\lp1.md "LP1 cloth (Cine9)",
// notes\lp1-rules\units.md "uCloth".
//
// LP1's demos place uCloth records that hang chains of joints (the hood / coat strands of Wayne hmc0, hm84, hm80,
// hm01, hm02) under gravity; LP2 has no uCloth class, so ours stayed in the bind pose. This is LP1's solver
// (uCloth::vfunc_06 0x004CD050: rebuild 0x004C7C70, step 0x004C8520, constraints 0x004CAA30, apply 0x004C9A30)
// on the demo actor's joints, run right after LP2 computed its world matrices (uModel::vfunc_15 0x004ECC30,
// thiscall, plain RET; uActorModel / uPlanetActorModel use it as is).
//   particles P[0..n] (n chain joints + one tip), positions relative to the model's joint 0; rest lengths = the
//   animated joint distances, the tip at `tip` cm along the last segment (n = 1: along -(local up) of the joint).
//   step (type 0 chains): S = n x substeps sub-steps of h = dt / 60 / S (dt = the unit's frame delta, 1 = 1/30 s):
//     F = (0, -9.8 g, 0); springs to both neighbours k = 16 n x stretch, damping 0.024 n x relative velocity;
//     P += V h 8, V += F h 3, |V| <= 8; then the constraints. Then 8 S length corrections (0.3 of the error toward
//     both neighbours), each followed by the constraints.
//   constraints: type 0 pins the particle to its animated joint; types 1 / 2 limit the segment below the particle:
//     the orientation that turns the joint's bone axis onto the segment, relative to the one that turns it onto the
//     reference direction (type 1: the segment below particle b2; type 2: joint b2's world up axis), as a quaternion
//     whose x / y / z are clamped to sin(min / 2) .. sin(max / 2) (degrees, per axis). The quaternion is the turn FROM
//     the segment TO the reference (Hair1 2026-12-22; it was the other way round here).
//   per frame: rebuilt (+ mResetIteration 30 steps) when the demo passes an mResetScene key (LP1's scheduler sets it
//     at its keys, the cuts; uCloth::vfunc_06 clears it after the rebuild), then 2 steps; apply: each chain joint
//     turns (with everything below it) so its bone axis lies along its segment. (Rebuilding every frame while the
//     key value is 1 halved the frame rate in d70000: 120 -> 64 fps.)
// Actors are found by model name among the demo scheduler's units (Lp1DemoJson); d22x00's hmc0 / hm84 are not in
// that list (open). Door `cloth limits 0|1|2` / [LP1Test] DemoClothLimits: constraint types 1 / 2 off, LP1's, before Hair1.
// Data: lpc\demo\<demo>\cloth.txt (work\lp1-port\lp1_cloth.py). [LP1Test] DemoCloth=1 (0 = bind pose as before).
// Door: cloth [status] | cloth on|off.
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

typedef unsigned char u8;
struct V3 { float x, y, z; };
V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
V3 operator*(V3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
float Dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
V3 Cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
float Len(V3 a) { return sqrtf(Dot(a, a)); }
V3 Norm(V3 a) { float l = Len(a); return l >= 1.1920929e-07f ? a * (1.f / l) : a; }
bool Bad(V3 a) { return !(a.x == a.x && a.y == a.y && a.z == a.z) || fabsf(a.x) > 1e7f || fabsf(a.y) > 1e7f || fabsf(a.z) > 1e7f; }

// 3x3 rotation, column vectors: world = M * local; columns = the joint's axis rows (+0x50 / +0x60 / +0x70)
struct M3 { float m[3][3]; };
V3 Mul(const M3& a, V3 v) {
    return {a.m[0][0] * v.x + a.m[0][1] * v.y + a.m[0][2] * v.z, a.m[1][0] * v.x + a.m[1][1] * v.y + a.m[1][2] * v.z,
            a.m[2][0] * v.x + a.m[2][1] * v.y + a.m[2][2] * v.z};
}
M3 Mul(const M3& a, const M3& b) {
    M3 r{};
    for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) r.m[i][j] = a.m[i][0] * b.m[0][j] + a.m[i][1] * b.m[1][j] + a.m[i][2] * b.m[2][j];
    return r;
}
M3 T(const M3& a) { M3 r{}; for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) r.m[i][j] = a.m[j][i]; return r; }
M3 Ident() { M3 r{}; r.m[0][0] = r.m[1][1] = r.m[2][2] = 1.f; return r; }
M3 AxisAngle(V3 k, float c, float s) {   // k unit
    float t = 1.f - c;
    M3 r{};
    r.m[0][0] = c + k.x * k.x * t;       r.m[0][1] = k.x * k.y * t - k.z * s; r.m[0][2] = k.x * k.z * t + k.y * s;
    r.m[1][0] = k.y * k.x * t + k.z * s; r.m[1][1] = c + k.y * k.y * t;       r.m[1][2] = k.y * k.z * t - k.x * s;
    r.m[2][0] = k.z * k.x * t - k.y * s; r.m[2][1] = k.z * k.y * t + k.x * s; r.m[2][2] = c + k.z * k.z * t;
    return r;
}
M3 Arc(V3 a, V3 b) {   // shortest rotation taking unit a onto unit b
    float c = Dot(a, b);
    V3 k = Cross(a, b);
    float s = Len(k);
    if (s < 1e-6f) {
        if (c > 0.f) return Ident();
        V3 o = fabsf(a.x) < 0.9f ? V3{1, 0, 0} : V3{0, 1, 0};   // 180 degrees about any perpendicular axis
        return AxisAngle(Norm(Cross(a, o)), -1.f, 0.f);
    }
    return AxisAngle(k * (1.f / s), c, s);
}
struct Q { float x, y, z, w; };
Q ToQ(const M3& a) {
    float tr = a.m[0][0] + a.m[1][1] + a.m[2][2];
    Q q;
    if (tr > 0.f) {
        float s = sqrtf(tr + 1.f) * 2.f;
        q = {(a.m[2][1] - a.m[1][2]) / s, (a.m[0][2] - a.m[2][0]) / s, (a.m[1][0] - a.m[0][1]) / s, 0.25f * s};
    } else if (a.m[0][0] > a.m[1][1] && a.m[0][0] > a.m[2][2]) {
        float s = sqrtf(1.f + a.m[0][0] - a.m[1][1] - a.m[2][2]) * 2.f;
        q = {0.25f * s, (a.m[0][1] + a.m[1][0]) / s, (a.m[0][2] + a.m[2][0]) / s, (a.m[2][1] - a.m[1][2]) / s};
    } else if (a.m[1][1] > a.m[2][2]) {
        float s = sqrtf(1.f + a.m[1][1] - a.m[0][0] - a.m[2][2]) * 2.f;
        q = {(a.m[0][1] + a.m[1][0]) / s, 0.25f * s, (a.m[1][2] + a.m[2][1]) / s, (a.m[0][2] - a.m[2][0]) / s};
    } else {
        float s = sqrtf(1.f + a.m[2][2] - a.m[0][0] - a.m[1][1]) * 2.f;
        q = {(a.m[0][2] + a.m[2][0]) / s, (a.m[1][2] + a.m[2][1]) / s, 0.25f * s, (a.m[1][0] - a.m[0][1]) / s};
    }
    return q;
}
M3 FromQ(Q q) {
    M3 r{};
    float xx = q.x * q.x, yy = q.y * q.y, zz = q.z * q.z, xy = q.x * q.y, xz = q.x * q.z, yz = q.y * q.z;
    float wx = q.w * q.x, wy = q.w * q.y, wz = q.w * q.z;
    r.m[0][0] = 1 - 2 * (yy + zz); r.m[0][1] = 2 * (xy - wz);     r.m[0][2] = 2 * (xz + wy);
    r.m[1][0] = 2 * (xy + wz);     r.m[1][1] = 1 - 2 * (xx + zz); r.m[1][2] = 2 * (yz - wx);
    r.m[2][0] = 2 * (xz - wy);     r.m[2][1] = 2 * (yz + wx);     r.m[2][2] = 1 - 2 * (xx + yy);
    return r;
}

// ---- data (cloth.txt)
struct Con { int p, type, b2; float mn[3], mx[3]; };
struct Chain { int flags = 0, substeps = 1; float gravity = 1.f, tip = 8.f; std::vector<int> ids; std::vector<Con> cons; };
struct Key { float f; int v; };
struct ActorDef { std::string model, name; std::vector<Chain> chains; std::vector<Key> move, reset; };
struct DemoDef { bool loaded = false; std::vector<ActorDef> actors; };

int KeyAt(const std::vector<Key>& ks, float fr, int def) {
    int v = def;
    for (auto& k : ks) if (k.f <= fr) v = k.v;
    return v;
}

void LoadDemo(const std::string& demo, DemoDef& d) {
    d.loaded = true;
    std::wstring p = g_gameDir + L"\\nativePC\\lpc\\demo\\" + std::wstring(demo.begin(), demo.end()) + L"\\cloth.txt";
    FILE* f = nullptr;
    if (_wfopen_s(&f, p.c_str(), L"r") || !f) return;
    char line[1024];
    while (fgets(line, sizeof line, f)) {
        char kind[16] = {}; int a = -1, n = 0;
        if (sscanf_s(line, "%15s %d%n", kind, (unsigned)sizeof kind, &a, &n) < 2 || kind[0] == '#' || a < 0 || a > 16) continue;
        const char* s = line + n;
        if (!strcmp(kind, "actor")) {
            char m[64] = {}, nm[64] = {};
            sscanf_s(s, "%63s %63s", m, (unsigned)sizeof m, nm, (unsigned)sizeof nm);
            if ((int)d.actors.size() <= a) d.actors.resize(a + 1);
            d.actors[a].model = m; d.actors[a].name = nm;
            continue;
        }
        if (a >= (int)d.actors.size()) continue;
        ActorDef& ad = d.actors[a];
        if (!strcmp(kind, "chain")) {
            Chain c; int used = 0;
            if (sscanf_s(s, "%d %d %f %f%n", &c.flags, &c.substeps, &c.gravity, &c.tip, &used) != 4) continue;
            s += used;
            int id;
            while (sscanf_s(s, "%d%n", &id, &used) == 1) { c.ids.push_back(id); s += used; }
            if (!c.ids.empty() && c.ids.size() < 32) ad.chains.push_back(c);
        } else if (!strcmp(kind, "con")) {
            int ch; Con c;
            if (sscanf_s(s, "%d %d %d %d %f %f %f %f %f %f", &ch, &c.p, &c.type, &c.b2, &c.mn[0], &c.mn[1], &c.mn[2], &c.mx[0],
                         &c.mx[1], &c.mx[2]) == 10 && ch >= 0 && ch < (int)ad.chains.size())
                ad.chains[ch].cons.push_back(c);
        } else if (!strcmp(kind, "move") || !strcmp(kind, "reset")) {
            Key k;
            if (sscanf_s(s, "%f %d", &k.f, &k.v) == 2) (kind[0] == 'm' ? ad.move : ad.reset).push_back(k);
        }
    }
    fclose(f);
    Log("lp1 cloth: %s: %zu actors with cloth", demo.c_str(), d.actors.size());
}

// ---- live state
struct ChainSim {
    bool ok = false;
    std::vector<int> jidx;            // joint array index per chain joint
    std::vector<V3> P, V, F, bone;    // particles (n + 1), relative to joint 0; bone axis per chain joint (local)
    std::vector<float> rest;          // n segment lengths (the last one: the tip)
    std::vector<M3> A;                // this update's world rotation per chain joint (the joints don't move while we step)
    std::vector<V3> pin;              // this update's animated joint positions (relative to joint 0)
    std::vector<std::vector<int>> below;   // joint indices turned with chain joint k (itself and its descendants)
};
struct Inst {
    LiveUnit unit;
    u8* rawUnit = nullptr;
    const ActorDef* def = nullptr;
    volatile bool move = false, reset = false;
    volatile LONG resetPending = 0;   // a reset key passed since the last update (LP1 sets mResetScene at the cut keys)
    float lastFrame = -1.f;
    std::vector<ChainSim> sims;
    unsigned steps = 0, applies = 0, rebuilds = 0, nanResets = 0;
    float deflect = 0.f;              // mean turn (degrees) the last apply gave the chain joints away from their animated pose
};

std::mutex g_m;
std::map<std::string, DemoDef> g_demos;
std::vector<Inst*> g_inst;            // the current demo's actors (under g_m; the hook copies pointers)
std::string g_demo;
float g_frame = -1.f;
int g_on = 1;
int g_limits = 1;                     // constraint types 1 / 2: 1 = LP1's, 0 = off, 2 = before Hair1 (sides swapped)
int g_lookTicks = 0;
volatile LONG g_hooked = 0, g_calls = 0;

constexpr uintptr_t kModelV15 = 0x004ECC30;   // uModel::vfunc_15: joint matrices local -> world (thiscall, plain RET)
using V15_t = void(__fastcall*)(u8* self, void* edx);
V15_t oV15;

u8* JointArr(u8* u, uint32_t* n) { *n = *(uint32_t*)(u + 0x250); return *(u8**)(u + 0x254); }
int JointIdx(u8* u, int id) {
    u8* remap = *(u8**)(u + 0x258);
    if (!remap) return -1;
    int i = remap[id & 0xFF];
    uint32_t n = *(uint32_t*)(u + 0x250);
    return i == 0xFF || i >= (int)n ? -1 : i;
}
V3 JPos(u8* J, int i) { float* p = (float*)(J + i * 0x90 + 0x80); return {p[0], p[1], p[2]}; }
M3 JRot(u8* J, int i) {   // columns = the normalized axis rows
    M3 r{};
    for (int c = 0; c < 3; c++) {
        float* row = (float*)(J + i * 0x90 + 0x50 + c * 0x10);
        V3 v = Norm({row[0], row[1], row[2]});
        r.m[0][c] = v.x; r.m[1][c] = v.y; r.m[2][c] = v.z;
    }
    return r;
}
void TurnJoint(u8* J, int i, const M3& R, V3 c) {   // rows (axes) and position about c
    float* m = (float*)(J + i * 0x90 + 0x50);
    for (int r = 0; r < 3; r++) {
        V3 v = Mul(R, V3{m[r * 4], m[r * 4 + 1], m[r * 4 + 2]});
        m[r * 4] = v.x; m[r * 4 + 1] = v.y; m[r * 4 + 2] = v.z;
    }
    V3 p = c + Mul(R, V3{m[12], m[13], m[14]} - c);
    m[12] = p.x; m[13] = p.y; m[14] = p.z;
}

// LP1 0x004C7C70: particles from the animated joints
bool Build(u8* u, const Chain& c, ChainSim& s) {
    s.ok = false;
    uint32_t nj = 0;
    u8* J = JointArr(u, &nj);
    if (!J || nj == 0 || nj > 512) return false;
    int n = (int)c.ids.size();
    s.jidx.assign(n, -1);
    for (int k = 0; k < n; k++) if ((s.jidx[k] = JointIdx(u, c.ids[k])) < 0) return false;
    V3 root = JPos(J, 0);
    s.P.assign(n + 1, V3{0, 0, 0}); s.V.assign(n + 1, V3{0, 0, 0}); s.F.assign(n + 1, V3{0, 0, 0});
    s.bone.assign(n, V3{0, 1, 0}); s.rest.assign(n, c.tip);
    for (int k = 0; k < n; k++) s.P[k] = JPos(J, s.jidx[k]) - root;
    for (int k = 0; k + 1 < n; k++) {
        V3 d = s.P[k] - s.P[k + 1];   // LP1's bone axis: from the child to the parent (bind pose), in the joint's frame
        s.rest[k] = Len(d);
        s.bone[k] = Mul(T(JRot(J, s.jidx[k])), Norm(d));
    }
    if (n > 1) s.bone[n - 1] = Mul(T(JRot(J, s.jidx[n - 1])), Norm(s.P[n - 2] - s.P[n - 1]));
    // the tip: along the last segment (type 0), or (one joint) along -(the joint's local up)
    V3 dir = n > 1 ? Norm(s.P[n - 1] - s.P[n - 2]) : Mul(JRot(J, s.jidx[0]), s.bone[0]) * -1.f;
    float scale = Len(V3{((float*)(J + 0x50))[0], ((float*)(J + 0x50))[1], ((float*)(J + 0x50))[2]});
    s.rest[n - 1] = c.tip * (scale > 0.01f ? scale : 1.f);
    s.P[n] = s.P[n - 1] + dir * s.rest[n - 1];
    // what turns with chain joint k: itself and every joint below it (parent index = joint +4 byte 1)
    s.below.assign(n, {});
    for (int k = 0; k < n; k++) {
        for (int j = 0; j < (int)nj; j++) {
            int a = j, guard = 0;
            while (a >= 0 && a != 0xFF && guard++ < 64) {
                if (a == s.jidx[k]) { s.below[k].push_back(j); break; }
                int p = J[a * 0x90 + 5];
                if (p == a || p >= (int)nj) break;
                a = p;
            }
        }
    }
    s.ok = true;
    return true;
}

// LP1 0x004CAA30
void Constrain(u8* u, u8* J, const Chain& c, ChainSim& s, V3 root) {
    int n = (int)c.ids.size();
    for (const Con& k : c.cons) {
        if (k.p < 0 || k.p >= n) continue;
        if (k.type == 0) {
            s.P[k.p] = s.pin[k.p];
            s.V[k.p] = {0, 0, 0};
            continue;
        }
        if ((k.type != 1 && k.type != 2) || !g_limits) continue;
        V3 seg = s.P[k.p] - s.P[k.p + 1];
        float len = Len(seg);
        if (len < 1e-4f) continue;
        V3 d = seg * (1.f / len), r;
        if (k.type == 1) {
            if (k.b2 < 0 || k.b2 >= n) continue;
            r = Norm(s.P[k.b2] - s.P[k.b2 + 1]);
        } else {
            int ji = JointIdx(u, k.b2);
            if (ji < 0) continue;
            float* row = (float*)(J + ji * 0x90 + 0x60);
            r = Norm(V3{row[0], row[1], row[2]});
        }
        const M3& Aj = s.A[k.p];
        V3 w = Norm(Mul(Aj, s.bone[k.p]));
        M3 Acur = Mul(Arc(w, d), Aj), Aref = Mul(Arc(w, r), Aj);
        // Hair1 2026-12-22: LP1 limits the turn from the segment to the reference (Acur^-1 Aref: 0x004CAA30, the products
        // checked with numbers). We had its inverse, so one-sided limits let the strand swing to the wrong side only
        // (Gale's fringe hung straight down over his cheek instead of slanting). g_limits 2 = that old way.
        const bool old = g_limits == 2;
        Q q = ToQ(old ? Mul(T(Aref), Acur) : Mul(T(Acur), Aref));
        if (q.w < 0.f) { q.x = -q.x; q.y = -q.y; q.z = -q.z; q.w = -q.w; }
        float* comp[3] = {&q.x, &q.y, &q.z};
        bool changed = false;
        for (int a = 0; a < 3; a++) {
            float lo = sinf(k.mn[a] * 0.0087266462f), hi = sinf(k.mx[a] * 0.0087266462f);
            float v = *comp[a];
            if (v < lo) { *comp[a] = lo; changed = true; }
            if (v > hi) { *comp[a] = hi; changed = true; }
        }
        if (!changed) continue;
        float s2 = q.x * q.x + q.y * q.y + q.z * q.z;
        q.w = s2 < 1.f ? sqrtf(1.f - s2) : 0.f;
        M3 lim = FromQ(q);
        V3 nd = Norm(Mul(Mul(Aref, old ? lim : T(lim)), s.bone[k.p]));
        V3 was = s.P[k.p + 1];
        s.P[k.p + 1] = s.P[k.p] - nd * len;
        if (old) continue;
        // LP1: the speed into the limit goes, the rest is halved
        V3 mv = s.P[k.p + 1] - was;
        V3& vel = s.V[k.p + 1];
        if (Dot(mv, mv) > 1e-4f && Dot(vel, vel) > 1e-4f) {
            V3 un = Norm(mv);
            float into = Dot(vel, un);
            if (into < 0.f) vel = (vel - un * into) * 0.5f;
        }
    }
}

// LP1 0x004C8520 (type 0 chains; type 3 = a fixed axis chain is not in Missions 0 / 1)
void Step(u8* u, u8* J, const Chain& c, ChainSim& s, float dt) {
    int n = (int)c.ids.size();
    V3 root = JPos(J, 0);
    int S = n * (c.substeps > 0 ? c.substeps : 1);
    float h = (dt > 4.f ? 4.f : dt) * 0.016666668f / S;
    float k = -(float)n * 16.f, damp = (float)n * 0.024f;
    for (int it = 0; it < S; it++) {
        for (int i = 0; i <= n; i++) s.F[i] = {0.f, -c.gravity * 9.8f, 0.f};
        for (int i = 1; i <= n; i++) {   // spring to the previous particle
            V3 dv = s.P[i] - s.P[i - 1];
            float l = Len(dv);
            V3 un = Norm(dv);
            float st = l - s.rest[i - 1];
            s.F[i] = s.F[i] + un * (st * k) - (s.V[i] - s.V[i - 1]) * damp;
        }
        for (int i = 0; i < n; i++) {    // spring to the next one
            V3 dv = s.P[i] - s.P[i + 1];
            float l = Len(dv);
            V3 un = Norm(dv);
            float st = l - s.rest[i];
            s.F[i] = s.F[i] + un * (st * k) - (s.V[i] - s.V[i + 1]) * damp;
        }
        for (int i = 0; i <= n; i++) {
            s.P[i] = s.P[i] + s.V[i] * (h * 8.f);
            s.V[i] = s.V[i] + s.F[i] * (h * 3.f);
            float v2 = Dot(s.V[i], s.V[i]);
            if (v2 > 64.f) s.V[i] = Norm(s.V[i]) * 8.f;
        }
        Constrain(u, J, c, s, root);
    }
    for (int it = 0; it < S * 8; it++) {   // length corrections
        for (int i = 0; i <= n; i++) s.F[i] = {0, 0, 0};
        for (int i = 1; i <= n; i++) {
            V3 dv = s.P[i] - s.P[i - 1];
            float l = Len(dv);
            s.F[i] = s.F[i] + Norm(dv) * ((s.rest[i - 1] - l) * 0.3f);
        }
        for (int i = 0; i < n; i++) {
            V3 dv = s.P[i] - s.P[i + 1];
            float l = Len(dv);
            s.F[i] = s.F[i] + Norm(dv) * ((s.rest[i] - l) * 0.3f);
        }
        for (int i = 0; i <= n; i++) s.P[i] = s.P[i] + s.F[i];
        Constrain(u, J, c, s, root);
    }
}

// LP1 0x004C9A30: each chain joint turns (with what hangs below it) so its bone axis lies along its segment
float Apply(u8* J, const Chain& c, ChainSim& s) {   // returns the summed turn (radians)
    int n = (int)c.ids.size();
    V3 root = JPos(J, 0);
    float sum = 0.f;
    for (int k = 0; k < n; k++) {
        int ji = s.jidx[k];
        V3 w = Norm(Mul(JRot(J, ji), s.bone[k]));
        V3 d = Norm(s.P[k] - s.P[k + 1]);
        if (Bad(w) || Bad(d)) continue;
        M3 R = Arc(w, d);
        float cs = Dot(w, d);
        sum += acosf(cs > 1.f ? 1.f : cs < -1.f ? -1.f : cs);
        V3 c0 = JPos(J, ji);
        for (int j : s.below[k]) TurnJoint(J, j, R, c0);
        (void)root;
    }
    return sum;
}

void Run(Inst* in, u8* u) {
    uint32_t nj = 0;
    u8* J = JointArr(u, &nj);
    if (!J || !nj) return;
    float dt = *(float*)(u + 0x14);   // cUnit::mDeltaTime (1 = 1/30 s)
    if (!(dt > 0.f) || dt > 8.f) dt = 1.f;
    const ActorDef* ad = in->def;
    if (in->sims.size() != ad->chains.size()) in->sims.assign(ad->chains.size(), ChainSim());
    bool reset = InterlockedExchange(&in->resetPending, 0) != 0;
    float turn = 0.f; int joints = 0;
    V3 root = JPos(J, 0);
    for (size_t i = 0; i < ad->chains.size(); i++) {
        const Chain& c = ad->chains[i];
        ChainSim& s = in->sims[i];
        bool fresh = false;
        if (!s.ok || reset) { if (!Build(u, c, s)) continue; fresh = true; in->rebuilds++; }
        int n = (int)c.ids.size();
        s.A.resize(n); s.pin.resize(n);
        for (int k = 0; k < n; k++) { s.A[k] = JRot(J, s.jidx[k]); s.pin[k] = JPos(J, s.jidx[k]) - root; }
        int steps = 2 + (reset && fresh ? 30 : 0);   // mResetIteration 30
        for (int t = 0; t < steps; t++) Step(u, J, c, s, dt);
        bool bad = false;
        for (auto& p : s.P) bad |= Bad(p);
        if (bad) { s.ok = false; in->nanResets++; continue; }
        in->steps += steps;
        turn += Apply(J, c, s);
        joints += (int)c.ids.size();
        in->applies++;
    }
    if (joints) in->deflect = turn / joints * 57.29578f;
}

Inst* Find(u8* self) {
    std::lock_guard<std::mutex> l(g_m);
    for (Inst* in : g_inst) if (in->rawUnit == self && in->move) return in;
    return nullptr;
}

void RunGuarded(Inst* hit, u8* self) {   // no C++ objects here (__try)
    __try { Run(hit, self); }
    __except (EXCEPTION_EXECUTE_HANDLER) { hit->move = false; Log("lp1 cloth: fault in the solver: off for this actor"); }
}

void __fastcall hkV15(u8* self, void* edx) {
    oV15(self, edx);
    InterlockedIncrement(&g_calls);
    if (!g_on || g_inst.empty()) return;
    Inst* hit = Find(self);
    if (!hit || !hit->unit.getQuick()) return;
    RunGuarded(hit, self);
}

void ClearInst() {   // not deleted: a model update may still hold one (a few hundred bytes per demo)
    for (Inst* in : g_inst) { in->move = false; in->rawUnit = nullptr; }
    g_inst.clear();
}

// the demo's actor units by model path (Lp1DemoJson: the scheduler's units, +0xE0 model path)
void FindUnits(DemoDef& d) {
    Json j = Lp1DemoJson();
    const Json* us = j.get("units");
    if (!us || us->type != Json::Arr) return;
    for (size_t a = 0; a < d.actors.size(); a++) {
        if (a < g_inst.size() && g_inst[a]->rawUnit) continue;
        const ActorDef& ad = d.actors[a];
        if (ad.model.empty()) continue;
        u8* found = nullptr;
        for (auto& e : us->a) {
            const Json* m = e.get("model"); const Json* un = e.get("unit");
            if (!m || !un) continue;
            std::string path = m->s;
            size_t sl = path.find_last_of("\\/");
            std::string base = sl == std::string::npos ? path : path.substr(sl + 1);
            if (_stricmp(base.c_str(), ad.model.c_str())) continue;
            found = (u8*)(uintptr_t)strtoul(un->s.c_str(), nullptr, 16);
            break;
        }
        if (found && a < g_inst.size()) {
            g_inst[a]->unit.set(found);
            g_inst[a]->rawUnit = found;
            Log("lp1 cloth: %s: %s (%s) -> unit %p, %zu chains", g_demo.c_str(), ad.model.c_str(), ad.name.c_str(), found, ad.chains.size());
        }
    }
}

}  // namespace

// game thread, every LP1 stage frame (lp1_demo.cpp Lp1DemoFrame)
void Lp1DemoClothFrame() {
    char name[64] = {};
    float fr = -1.f;
    bool playing = g_on && Lp1DemoNow(name, sizeof name, &fr);
    std::lock_guard<std::mutex> l(g_m);
    if (!playing) {
        if (!g_inst.empty()) ClearInst();
        g_demo.clear();
        g_frame = -1.f;
        return;
    }
    if (g_demo != name) {
        ClearInst();
        g_demo = name;
        DemoDef& d = g_demos[g_demo];
        if (!d.loaded) LoadDemo(g_demo, d);
        for (auto& ad : d.actors) { Inst* in = new Inst; in->def = &ad; g_inst.push_back(in); }
        g_lookTicks = 0;
    }
    g_frame = fr;
    DemoDef& d = g_demos[g_demo];
    bool missing = false;
    for (Inst* in : g_inst) missing |= !in->rawUnit || !in->unit.getQuick();
    if (missing && (g_lookTicks++ % 15) == 0) {
        for (Inst* in : g_inst) if (in->rawUnit && !in->unit.getQuick()) { in->rawUnit = nullptr; in->sims.clear(); }
        FindUnits(d);
    }
    for (Inst* in : g_inst) {
        bool mv = KeyAt(in->def->move, fr, 1) != 0;
        if (mv && !in->move) in->sims.clear();   // switched on: rebuilt from the pose (LP1: the chains are built anew)
        in->move = mv;
        in->reset = KeyAt(in->def->reset, fr, 0) != 0;
        // LP1's scheduler sets mResetScene at its keys (the cuts); uCloth::vfunc_06 clears it after the rebuild
        for (auto& k : in->def->reset)
            if (k.v && k.f <= fr && (k.f > in->lastFrame || in->lastFrame < 0.f || fr < in->lastFrame)) { InterlockedExchange(&in->resetPending, 1); break; }
        in->lastFrame = fr;
    }
}

void Lp1ClothInstall() {
    g_on = (int)GetPrivateProfileIntW(L"LP1Test", L"DemoCloth", 1, (g_gameDir + L"\\LPC.ini").c_str());
    g_limits = (int)GetPrivateProfileIntW(L"LP1Test", L"DemoClothLimits", 1, (g_gameDir + L"\\LPC.ini").c_str());
    bool ok = HookCode((void*)kModelV15, (void*)hkV15, (void**)&oV15, "uModel::vfunc_15 0x004ECC30 (LP1 demo cloth)");
    g_hooked = ok;
    Log("lp1 cloth: installed (DemoCloth=%d, DemoClothLimits=%d, hook %s)", g_on, g_limits, ok ? "ok" : "FAILED");
}

namespace door {
Json ClothCommand(const std::vector<std::string>& args, const std::string& agent) {
    std::string sub = args.empty() ? "" : door::Lower(args[0]);
    Json j = Json::Object();
    std::lock_guard<std::mutex> l(g_m);
    if (sub == "on" || sub == "off") { g_on = sub == "on"; Log("lp1 cloth: %s (%s)", sub.c_str(), agent.c_str()); }
    else if (sub == "limits" && args.size() > 1) g_limits = atoi(args[1].c_str());
    else if (!sub.empty() && sub != "status") { j["ok"] = false; j["error"] = "cloth [status] | on | off | limits 0|1|2"; return j; }
    j["ok"] = true;
    j["limits"] = g_limits;
    j["on"] = g_on; j["hooked"] = (int)g_hooked; j["calls"] = (double)g_calls;
    j["demo"] = g_demo; j["frame"] = g_frame;
    Json a = Json::Array();
    for (Inst* in : g_inst) {
        Json e = Json::Object();
        e["model"] = in->def->model; e["name"] = in->def->name;
        char b[32]; sprintf_s(b, "%p", in->rawUnit); e["unit"] = b;
        e["live"] = in->unit.getQuick() != nullptr;
        e["move"] = (bool)in->move; e["reset"] = (bool)in->reset;
        e["chains"] = (int)in->def->chains.size();
        int ok = 0; for (auto& s : in->sims) ok += s.ok;
        e["chains_built"] = ok;
        e["deflect_deg"] = in->deflect;
        e["steps"] = in->steps; e["applies"] = in->applies; e["rebuilds"] = in->rebuilds; e["nan_resets"] = in->nanResets;
        // the first chain's tip (relative to joint 0) for checks
        if (!in->sims.empty() && in->sims[0].ok) {
            auto& s = in->sims[0];
            Json t = Json::Array(); t.push(Json(s.P.back().x)); t.push(Json(s.P.back().y)); t.push(Json(s.P.back().z));
            e["tip0"] = t;
        }
        a.push(e);
    }
    j["actors"] = a;
    return j;
}
}  // namespace door
