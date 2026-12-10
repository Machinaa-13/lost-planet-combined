// The Green Eye's move effects and foot sounds, as LP1 (Hive4, 2026-12-02; parity s223-EN04 / EN05). API: lp1_ak10fx.h.
// Notes: notes\engine\lp1.md "Green Eye beam, stomp / foot effects, turn (Hive4)"; data lp1_ak10_fx.py convert_moves.
//
// What LP1's uAk10 does (read in LP1's code, measured in LP1h with work\tools\frida\ak10_trace.py):
// 1. Stomp / rear-up (actStomp 0x00775BA0 / actRear 0x00775D40, each event bit 0): besides the attack volume and the
//    shake (lp1_ak10.cpp), a kind-4 effect by id (0x0067ECE0): 0x04000069 = effect\sl_AK\ak1022 (stomp) / 0x04000103 =
//    ak1024 (rear), all groups, at the root with the unit's forward as its direction. Ak10 (2026-11-03) took these ids
//    for SE requests (AK_1000 0x69 / AK_COMMON_00 3): they are effects; the stomp's sounds are the motion's own SE
//    events (motion 0x30: AK_1000 180 at joint 0 ...), which lp1_unitsfx.cpp plays at the joints.
// 2. Feet (uAk10 +0x2D60: 20 FootEffectControl, 0x50 each, set up in uAk10::setup 0x0077D990; update 0x0077D2D0 from
//    vfunc_53 every update): foot point = joint mJntNo's matrix x mOfs; when it moved < 20 cm since the last update,
//    is below mCheckHeight (s223 51 cm, s224 71, else 0; the plane y = h) and the cooldown is out: "on the ground",
//    the effect 0x0400006A (ak1001, the snow puff) where the joint -> foot line meets the plane (else at (x, h, z)),
//    direction up, + its SE (0x00774740: AK_1000 request table 0x00B7B9F4[mSeIndex], 0x00B7BA1C while unit +0x1148
//    bit 26) at that point through 0x0068D550 (positional, owner = the control), cooldown 8 frames. It leaves the
//    ground when the foot rises > 10 cm and moves > 20 cm in an update, or is above the plane.
//    LP1 tests the distances per update (LP1h runs 120 updates a second) and counts the cooldown on +0x68 (30 per
//    second, measured); ours scales each update's distances to 1/120 s ([LP1Test] Ak10FootHz) and counts dt x 30.
// 3. Beam (uAk10::spawnBeam 0x00776320, acts 0x13 / 0x14 (mode 5) and 0x17 (mode 4)): the kind-2 effect 0x0200004A
//    (ak1009, a flash on joint 50) and a uShellEffectA0 (ctor 0x00914AD0, init 0x00914730): an effect unit of
//    effect\sl_AK\ak1010 group 1 (mode 4) / 0 (mode 5) on joint 0x32 (50) + (0, -340, 362), its direction (+0x30) =
//    the aim (+0x190, set by 0x00914B40) - the origin; the act keeps it alive (keep mask bit 1, set every frame by
//    aimHead) until it plays 0x3A. LP2 has uShellA0 (init 0x00E28750) but dropped modes 4..8 (default case). Ours:
//    the converted list on joint 50 with the offset as its local position and a local rotation that points its +Z at
//    the aim, rewritten every frame; ended when the act stops aiming.
#include "../lpc.h"
#include "../door/json.h"
#include "../liveunit.h"
#include "mission.h"
#include "lp1_ak10.h"
#include "lp1_ak10fx.h"
#include "../lp2_locks.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <deque>
#include <iterator>
#include <map>
#include <mutex>
#include <string>
#include <vector>

bool Lp1FxLoadResList(const char* rel);                         // lp1_fx.cpp
bool Lp1FxSpawnUnit(const char* efl, const float pos[3], float yaw);
void* Lp1FxSpawnOn(const char* efl, void* parent, int joint);
void* Lp1FxSpawnFree(const char* efl, const float pos[3]);
bool Lp1FloorBelow(const float q[3], float down, float hit[3]);   // lp1_fxtwin.cpp (Dead2)
bool Lp1FxUnitLive(void* u);
void Lp1FxEnd(void* u);
bool Lp1UnitSfxPlayClass(void* unit, int slot, int req, const float* pos);   // lp1_unitsfx.cpp

namespace {

typedef unsigned char u8;
template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
template <class T> bool Wr(void* p, T v) {
    __try { *(T*)p = v; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// ---------------------------------------------------------------- settings / data
bool g_fxOn = true, g_feetOn = true;
float g_footHz = 120.f;   // [LP1Test] Ak10FootHz: LP1's update rate the foot thresholds are per (LP1h: 120)
const char* kList = "lpc\\fx\\ak10\\ak10_moves.txt";
std::map<std::string, std::string> g_efl;   // move name -> effect list (no extension) or ""
int g_footSe[20] = {}, g_footSe2[20] = {};
int g_beamJoint = 50;
float g_beamOfs[3] = {0.f, -340.f, 362.f};
bool g_data = false, g_resLoaded = false;
std::string g_stage;

// LP1 uAk10::setup 0x0077D990: the 20 FootEffectControl (+0x20 mOfs, +0x30 mJntNo, +0x34 mSeIndex; mIsMove 1)
struct FootDef { float ofs[3]; int joint, se; };
const FootDef kFeet[20] = {
    {{1222, -305, 0}, 49, 0}, {{1092, -285, 0}, 45, 1}, {{1075, -211, 0}, 13, 2}, {{1037, -185, 0}, 17, 3},
    {{944, -180, 0}, 21, 4},  {{920, -178, 0}, 25, 5},  {{870, -175, 0}, 29, 6},  {{853, -161, 0}, 33, 7},
    {{780, -158, 0}, 37, 8},  {{655, -130, 0}, 41, 9},
    {{-1222, -305, 0}, 47, 0}, {{-1092, -285, 0}, 43, 1}, {{-1075, -211, 0}, 11, 2}, {{-1037, -185, 0}, 15, 3},
    {{-944, -180, 0}, 19, 4},  {{-920, -178, 0}, 23, 5},  {{-870, -175, 0}, 27, 6},  {{-853, -161, 0}, 31, 7},
    {{-780, -158, 0}, 35, 8},  {{-655, -130, 0}, 39, 9}};
float CheckHeight(const std::string& st) { return st == "s223" ? 51.f : st == "s224" ? 71.f : 0.f; }   // setup's mCheckHeight

void LoadData() {
    g_efl.clear();
    g_data = false;
    std::wstring file = g_gameDir + L"\\nativePC\\" + std::wstring(kList, kList + strlen(kList));
    FILE* f = _wfopen(file.c_str(), L"rb");
    if (!f) return;
    char line[1024];
    while (fgets(line, sizeof(line), f)) {
        char a[64], b[260];
        if (sscanf_s(line, "fx %63s %259s", a, (unsigned)sizeof(a), b, (unsigned)sizeof(b)) == 2) {
            g_efl[a] = strcmp(b, "-") == 0 ? std::string() : std::string(b);
        } else if (!strncmp(line, "footse ", 7) || !strncmp(line, "footse2 ", 8)) {
            int* t = line[6] == '2' ? g_footSe2 : g_footSe;
            const char* p = strchr(line, ' ');
            for (int i = 0; i < 20 && p; i++) {
                t[i] = (int)strtol(p, (char**)&p, 10);
            }
        } else if (!strncmp(line, "beam ", 5)) {
            sscanf_s(line, "beam %d %f %f %f", &g_beamJoint, &g_beamOfs[0], &g_beamOfs[1], &g_beamOfs[2]);
        }
    }
    fclose(f);
    g_data = !g_efl.empty();
}
const char* Efl(const char* name) {
    auto it = g_efl.find(name);
    return it == g_efl.end() || it->second.empty() ? nullptr : it->second.c_str();
}

// ---------------------------------------------------------------- queue (any thread -> game thread)
struct Req { int kind; u8* unit; float a[3]; float yaw; int mode; unsigned exits; };   // kind 0 stomp, 1 rear, 2 muzzle, 3 beam, 4 beam end
std::mutex g_lock;
std::deque<Req> g_q;
void Push(const Req& r) {
    std::lock_guard<std::mutex> l(g_lock);
    if (g_q.size() < 512) g_q.push_back(r);
}

// ---------------------------------------------------------------- counters / state
double g_frameNow;   // OnFrame's clock (the same as Beam::since)
long g_groundHits, g_stomps, g_rears, g_muzzles, g_beams, g_beamEnds, g_beamFrames, g_feet, g_footSeOk, g_footSeFail, g_spawnFail;
std::string g_last;
struct Beam {
    LiveUnit owner;
    void* fx = nullptr;
    void* muzzle = nullptr;   // the ak1009 flash on joint 50: turned to the beam too (its axis-6 elements fly along mDir)
    unsigned fxExits = 0;
    int mode = 0;
    float aim[3] = {}, origin[3] = {}, dir[3] = {};
    bool rayOk = false;
    double since = 0;
    bool landed = false;      // Hive4 round 2: the stream reached the ground (LP1 +0x1A1): no more ground hits
    int landTick = 0;         // Dead2 2026-12-10: the last 20-tick landing test
};
std::mutex g_beamLock;                  // g_beams (Lp1Ak10FxBeamRay reads it from the unit step)
std::map<u8*, Beam> g_beam;
std::map<u8*, void*> g_muzzle;          // the last flash per unit (this area instance; checked with Lp1FxUnitLive)
struct FootState { float old[3] = {}; float timer = 0.f; bool ground = false, init = false; };
struct UnitFeet { LiveUnit unit; FootState f[20]; long plants = 0; };
std::map<u8*, UnitFeet> g_feetState;

// joint id -> joint block (LP2 unit +0x258 id map, +0x254 joints, 0x90 each: rows +0x50 / +0x60 / +0x70, origin +0x80)
bool JointMatrix(u8* u, int id, float m[4][3]) {
    u8* remap = nullptr; u8* J = nullptr; u8 idx = 0xFF;
    if (!Rd(u + 0x258, &remap) || !Rd(u + 0x254, &J) || !remap || !J || !Rd(remap + (id & 0xFF), &idx) || idx == 0xFF) return false;
    for (int r = 0; r < 4; r++)
        for (int c = 0; c < 3; c++)
            if (!Rd(J + idx * 0x90 + 0x50 + r * 0x10 + c * 4, &m[r][c])) return false;
    return std::isfinite(m[3][0]) && std::isfinite(m[3][1]) && std::isfinite(m[3][2]);
}
void Xform(const float m[4][3], const float* l, float* w) {
    for (int c = 0; c < 3; c++) w[c] = l[0] * m[0][c] + l[1] * m[1][c] + l[2] * m[2][c] + m[3][c];
}

// ---------------------------------------------------------------- feet (LP1 FootEffectControl::update 0x0077D2D0)
void Feet(u8* u, float secs) {
    UnitFeet& U = g_feetState[u];
    if (!U.unit.is(u)) { U = UnitFeet(); U.unit.set(u); }
    // Foes 2026-12-02: LP1 makes a group's Green Eye at its wake; LP2 makes the hosts at the load, asleep. An asleep host
    // (+0xD80 bit 21, as lp1_akrid.cpp's nests) has no feet in LP1: ours planted all of them and played AK_1000
    // 180..184 once at the stage start (MissionDiff s223: an extra set at +0.6 s). Its feet start fresh at the wake, as
    // a unit LP1 just made (first update: no plant; then the standing feet plant: LP1's wake set, +137.7 s).
    DWORD d80 = 0;
    if (Rd(u + 0xD80, &d80) && ((d80 >> 21) & 1)) { for (auto& s : U.f) s.init = false; return; }
    const float h = CheckHeight(g_stage);
    DWORD f1148 = 0;
    Rd(u + 0x1148, &f1148);   // LP1 +0x1148 bit 26 picks the second SE table (not seen set in s223)
    const char* efl = Efl("foot");
    for (int i = 0; i < 20; i++) {
        const FootDef& d = kFeet[i];
        FootState& s = U.f[i];
        float m[4][3], p[3];
        if (!JointMatrix(u, d.joint, m)) continue;
        Xform(m, d.ofs, p);
        if (!s.init) { memcpy(s.old, p, sizeof(p)); s.init = true; continue; }
        const float dx = p[0] - s.old[0], dy = p[1] - s.old[1], dz = p[2] - s.old[2];
        // LP1 tests the raw distance per update; measured LP1 (LP1h) updates 120 times a second: per 1/120 s here
        const float k = secs > 1e-5f ? (1.f / g_footHz) / secs : 1.f;
        const float dist = sqrtf(dx * dx + dy * dy + dz * dz) * k;
        const float rise = dy * k;
        if (s.timer > 0.f) s.timer -= secs * 30.f;   // mSetOffTimer counts +0x68: 30 per second (LP1h)
        if (!s.ground) {
            if (dist < 20.f && p[1] < h && s.timer <= 0.f) {
                s.ground = true;
                // the joint -> foot line through the plane y = h (0x009F0500), else (x, h, z)
                float q[3] = {p[0], h, p[2]};
                const float j0 = m[3][1], j1 = p[1];
                if ((j0 - h) * (j1 - h) <= 0.f && fabsf(j1 - j0) > 1e-3f) {
                    const float t = (h - j0) / (j1 - j0);
                    q[0] = m[3][0] + (p[0] - m[3][0]) * t; q[2] = m[3][2] + (p[2] - m[3][2]) * t;
                }
                if (efl && Lp1FxSpawnUnit(efl, q, 0.f)) {} else if (efl) g_spawnFail++;
                const int req = ((f1148 >> 26) & 1) ? g_footSe2[d.se % 20] : g_footSe[d.se % 20];
                if (req > 0) { if (Lp1UnitSfxPlayClass(u, 0, req, q)) g_footSeOk++; else g_footSeFail++; }
                s.timer = 8.f;
                g_feet++; U.plants++;
            }
        } else if ((rise > 10.f && dist > 20.f) || p[1] > h) {
            s.ground = false;
        }
        memcpy(s.old, p, sizeof(p));
    }
}

// ---------------------------------------------------------------- beam (uShellEffectA0 modes 4 / 5)
// local rotation (xyzw) that turns +Z onto v (unit length)
void QuatFromZ(const float v[3], float q[4]) {
    const float d = v[2];   // z . v
    if (d < -0.9999f) { q[0] = 0.f; q[1] = 1.f; q[2] = 0.f; q[3] = 0.f; return; }
    float ax = -v[1], ay = v[0];   // z x v = (-vy, vx, 0)
    q[0] = ax; q[1] = ay; q[2] = 0.f; q[3] = 1.f + d;
    const float n = sqrtf(q[0] * q[0] + q[1] * q[1] + q[3] * q[3]);
    for (int i = 0; i < 4; i++) q[i] /= n;
}
using SetDir_t = void(__fastcall*)(u8* fx, void* edx, const float* dir);   // uEffect::set_mDir 0x005A5410 (thiscall, RET 4)
bool SetDir(u8* fx, const float d[3]) {
    __declspec(align(16)) float v[4] = {d[0], d[1], d[2], 0.f};
    Lp2LockSnap snap;
    __try { ((SetDir_t)0x005A5410)(fx, nullptr, v); return true; }
    __except (Lp2LockFault(GetExceptionCode(), snap, "lp1_ak10fx.cpp SetDir")) { return false; }
}
// Hive4 round 2: LP1 uShellEffectA0::vfunc_40 (modes 4..7) every 20 ticks until +0x1A1: a ray down at the stream's head
// (node 0) within +-20 cm of the owner's height; a hit -> its own list's group 10 there (dir = the beam's, flat) + two
// kind-6 shells 10 m beside (0x0091B120, not ported). vfunc_41 (modes 4 / 6) sets +0x1A1 when a ray ahead of the head
// hits geometry. LP1h: mode 4 lands 1.36 / 1.42 s in (the head on the floor ~37 m out), mode 5 never reaches the floor.
// Dead2 2026-12-10 (s223-EN04): LP1's rule itself, for modes 4 and 5: every 20 ticks the head (origin + dir x (70 t +
// t^2 / 2), 30 ticks a second) casts down onto our LP1 floor; a floor within +-20 cm of the owner's height lands
// (`beamhit` = ak1010 group 10 there, once). LP1u s7 (path beams 0x13 / 0x14 over the corridor floor): LP1's ice
// crystal clusters (group 10's type-5 meshes effect\efm_AK\efm2000\efm_2000_02, hold 200 frames) cover the stairs in
// front of the Green Eye; ours made none (the old rule only let a downward stream land, when it crossed the owner's
// height). Hive4's LP1h cliff site: the floor under the head is not at the owner's height there, so no landing (as LP1).
// Mode 4 now samples at 0.67 / 1.33 s (LP1h lands 1.36 / 1.42 s; the old rule 1.8 s).
int g_landRule = 1;   // [LP1Test] Ak10LandRule (0 = the old crossing rule, mode 4 only)
void GroundHit(u8* u, Beam& b, const float o[3], const float d[3], double now) {
    if (b.landed) return;
    float oy = 0.f;
    if (!Rd(u + 0x34, &oy)) return;
    const float t = (float)(now - b.since) * 30.f;
    float len = 70.f * t + 0.5f * t * t;
    if (len > 15600.f) len = 15600.f;
    if (g_landRule > 0) {
        const int tick = (int)(t / 20.f);
        if (tick <= b.landTick) return;
        b.landTick = tick;
        const float head[3] = {o[0] + d[0] * len, o[1] + d[1] * len, o[2] + d[2] * len};
        float hit[3];
        if (!Lp1FloorBelow(head, 5000.f, hit) || fabsf(hit[1] - oy) > 20.f) return;
        b.landed = true;
        const char* e = Efl("beamhit");
        if (g_fxOn && e) { if (!Lp1FxSpawnUnit(e, hit, atan2f(d[0], d[2]))) g_spawnFail++; else g_groundHits++; }
        return;
    }
    if (b.mode != 4 || d[1] > -0.01f) return;
    const float need = (oy - o[1]) / d[1];   // distance along the beam to the owner's height
    if (need <= 0.f || len < need) return;
    b.landed = true;
    const float q[3] = {o[0] + d[0] * need, oy, o[2] + d[2] * need};
    const char* e = Efl("beamhit");
    if (g_fxOn && e) { if (!Lp1FxSpawnUnit(e, q, atan2f(d[0], d[2]))) g_spawnFail++; else g_groundHits++; }
}
void BeamFrame(u8* u, Beam& b) {
    float m[4][3];
    if (!JointMatrix(u, g_beamJoint, m)) { b.rayOk = false; return; }
    float o[3];
    Xform(m, g_beamOfs, o);
    float d[3] = {b.aim[0] - o[0], b.aim[1] - o[1], b.aim[2] - o[2]};
    const float n = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    if (n < 1e-3f) return;
    for (int i = 0; i < 3; i++) d[i] /= n;
    {
        std::lock_guard<std::mutex> l(g_beamLock);
        memcpy(b.origin, o, sizeof(o)); memcpy(b.dir, d, sizeof(d)); b.rayOk = true;
    }
    if (b.mode == 4 || (b.mode == 5 && g_landRule > 0)) GroundHit(u, b, o, d, g_frameNow);   // Dead2: + mode 5
    if (!b.fx || !Lp1FxUnitLive(b.fx)) return;
    // Hive4 round 2: the effect unit is free (not parented: a unit on joint 50 took the joint's scale and its stream all
    // but vanished): world position = the origin, every frame, as LP1's shell does (+0x40 from the joint each update)
    u8* fx = (u8*)b.fx;
    for (int i = 0; i < 3; i++) Wr(fx + 0x30 + 4 * i, o[i]);
    // LP1's shell keeps its direction in the effect's mDir (+0x50), which the axis-6 instances emit along. LP2's uEffect
    // has the same (mDir +0x170, uEffect::set_mDir 0x005A5410: world direction, turned into the parent joint's space,
    // also sets the unit's rotation); the converted elements emit along it (the default mDir is up: the stream rose)
    auto mz = g_muzzle.find(u);
    if (mz != g_muzzle.end() && mz->second && Lp1FxUnitLive(mz->second)) SetDir((u8*)mz->second, d);
    if (!SetDir(fx, d)) {
        float q[4];
        QuatFromZ(d, q);
        for (int i = 0; i < 4; i++) Wr(fx + 0x40 + 4 * i, q[i]);
    }
    g_beamFrames++;
}
void EndBeam(Beam& b) {
    if (b.fx && Lp1FxUnitLive(b.fx)) Lp1FxEnd(b.fx);
    b.fx = nullptr;
}

// ---------------------------------------------------------------- game thread
void EnsureRes() {
    if (g_resLoaded) return;
    g_resLoaded = true;
    if (g_data) Lp1FxLoadResList(kList);
}
void OnLoad(const char* stage) {
    g_stage = stage ? stage : "";
    LoadData();
    g_resLoaded = false;
    { std::lock_guard<std::mutex> l(g_lock); g_q.clear(); }
    { std::lock_guard<std::mutex> l(g_beamLock); g_beam.clear(); g_muzzle.clear(); }
    g_feetState.clear();
    if (g_data) Lp1MissionLog("ak10fx: %s: Green Eye move effects loaded (%zu sets, foot SE %d..%d)", g_stage.c_str(), g_efl.size(), g_footSe[0], g_footSe[19]);
}
void OnUnload(const char*) {
    { std::lock_guard<std::mutex> l(g_beamLock); g_beam.clear(); g_muzzle.clear(); }   // the effect units go with the area
    g_feetState.clear();
}
void OnFrame(const char*, double now, float dt) {
    g_frameNow = now;
    if (!g_data) return;
    void* units[4] = {};
    const int n = Lp1Ak10Units(units, 4);
    if (n <= 0 && g_q.empty()) return;
    EnsureRes();
    std::deque<Req> q;
    { std::lock_guard<std::mutex> l(g_lock); q.swap(g_q); }
    const unsigned exits = AreaExitCount();
    for (const Req& r : q) {
        if (r.exits != exits) continue;   // queued in an earlier area instance
        bool mine = false;
        for (int i = 0; i < n; i++) mine |= units[i] == r.unit;
        if (!mine) continue;
        if (r.kind == 0 || r.kind == 1) {
            const char* e = Efl(r.kind == 0 ? "stomp" : "rear");
            if (g_fxOn && e) { if (!Lp1FxSpawnUnit(e, r.a, r.yaw)) g_spawnFail++; }
            (r.kind == 0 ? g_stomps : g_rears)++;
        } else if (r.kind == 2) {
            const char* e = Efl("muzzle");
            void* mz = (g_fxOn && e) ? Lp1FxSpawnOn(e, r.unit, 0) : nullptr;
            if (g_fxOn && e && !mz) g_spawnFail++;
            if (mz) { std::lock_guard<std::mutex> l(g_beamLock); g_muzzle[r.unit] = mz; }
            g_muzzles++;
        } else if (r.kind == 3) {
            std::lock_guard<std::mutex> l(g_beamLock);
            Beam& b = g_beam[r.unit];
            if (!b.owner.is(r.unit)) { EndBeam(b); b = Beam(); b.owner.set(r.unit); }
            memcpy(b.aim, r.a, sizeof(b.aim));
            if (!b.fx || b.mode != r.mode || b.fxExits != exits || !Lp1FxUnitLive(b.fx)) {
                EndBeam(b);
                b.mode = r.mode;
                const char* e = Efl(r.mode == 4 ? "beam4" : "beam5");
                if (g_fxOn && e) {
                    float o[3] = {r.a[0], r.a[1], r.a[2]}, m[4][3];
                    if (JointMatrix(r.unit, g_beamJoint, m)) Xform(m, g_beamOfs, o);
                    b.fx = Lp1FxSpawnFree(e, o);
                    b.fxExits = exits;
                    if (!b.fx) g_spawnFail++;
                }
                b.since = now;
                g_beams++;
                char t[200];
                _snprintf_s(t, _TRUNCATE, "ak10fx: beam mode %d on (LP1 uShellEffectA0, %s) aim (%.0f, %.0f, %.0f)", r.mode,
                            r.mode == 4 ? "ak1010 group 1" : "ak1010 group 0", r.a[0], r.a[1], r.a[2]);
                g_last = t;
                Lp1MissionLog("%s", t);
            }
        } else if (r.kind == 4) {
            std::lock_guard<std::mutex> l(g_beamLock);
            auto it = g_beam.find(r.unit);
            if (it != g_beam.end()) {
                EndBeam(it->second);
                Lp1MissionLog("ak10fx: beam mode %d off after %.2f s (%ld frames aimed)", it->second.mode, now - it->second.since, g_beamFrames);
                g_beam.erase(it);
                g_beamEnds++;
            }
        }
    }
    {
        std::lock_guard<std::mutex> l(g_beamLock);
        for (auto it = g_beam.begin(); it != g_beam.end();) {
            u8* u = it->second.owner.getQuick();
            if (!u) { EndBeam(it->second); it = g_beam.erase(it); continue; }
            it->second.rayOk = false;
            ++it;
        }
    }
    for (auto& kv : g_beam) {   // outside the lock's write paths: BeamFrame takes it for the ray
        u8* u = kv.second.owner.getQuick();
        if (u) BeamFrame(u, kv.second);
    }
    if (g_feetOn) {
        for (int i = 0; i < n; i++) Feet((u8*)units[i], dt);
        for (auto it = g_feetState.begin(); it != g_feetState.end();)
            it = it->second.unit.getQuick() ? std::next(it) : g_feetState.erase(it);
    }
}

const Lp1StageHook kHook = {"ak10fx (Green Eye stomp / foot / beam effects, foot SE)", nullptr, OnLoad, OnFrame, nullptr, OnUnload};

}  // namespace

void Lp1Ak10FxAt(int what, void* unit, const float pos[3], float yaw) {
    Req r = {what, (u8*)unit, {pos[0], pos[1], pos[2]}, yaw, 0, AreaExitCount()};
    Push(r);
}
void Lp1Ak10FxMuzzle(void* unit) { Req r = {2, (u8*)unit, {}, 0.f, 0, AreaExitCount()}; Push(r); }
void Lp1Ak10FxBeam(void* unit, int mode, const float aim[3]) {
    Req r = {3, (u8*)unit, {aim[0], aim[1], aim[2]}, 0.f, mode, AreaExitCount()};
    Push(r);
}
void Lp1Ak10FxBeamEnd(void* unit) { Req r = {4, (u8*)unit, {}, 0.f, 0, AreaExitCount()}; Push(r); }
bool Lp1Ak10FxBeamRay(void* unit, float origin[3], float dir[3]) {
    std::lock_guard<std::mutex> l(g_beamLock);
    auto it = g_beam.find((u8*)unit);
    if (it == g_beam.end() || !it->second.rayOk) return false;
    memcpy(origin, it->second.origin, 12); memcpy(dir, it->second.dir, 12);
    return true;
}

void Lp1Ak10FxInstall() {
    static bool done;
    if (done) return;
    done = true;
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    g_fxOn = GetPrivateProfileIntW(L"LP1Test", L"Ak10Fx", 1, ini.c_str()) != 0;
    g_feetOn = GetPrivateProfileIntW(L"LP1Test", L"Ak10Feet", 1, ini.c_str()) != 0;
    g_landRule = GetPrivateProfileIntW(L"LP1Test", L"Ak10LandRule", 1, ini.c_str());   // Dead2 2026-12-10
    g_footHz = (float)GetPrivateProfileIntW(L"LP1Test", L"Ak10FootHz", 120, ini.c_str());
    if (g_footHz < 10.f) g_footHz = 120.f;
    Lp1MissionAddHook(&kHook);
    Log("lp1 ak10fx: Green Eye move effects %s, feet %s ([LP1Test] Ak10Fx / Ak10Feet; data %s)", g_fxOn ? "on" : "off", g_feetOn ? "on" : "off", kList);
}

namespace door {
Json Ak10FxStatus() {
    Json j = Json::Object();
    j["data"] = g_data; j["fx"] = g_fxOn; j["feet"] = g_feetOn;
    j["stomps"] = (double)g_stomps; j["rears"] = (double)g_rears; j["muzzles"] = (double)g_muzzles;
    j["beams"] = (double)g_beams; j["beam_ends"] = (double)g_beamEnds; j["beam_frames"] = (double)g_beamFrames;
    j["foot_plants"] = (double)g_feet; j["foot_se"] = (double)g_footSeOk; j["foot_se_failed"] = (double)g_footSeFail;
    j["spawn_failed"] = (double)g_spawnFail; j["ground_hits"] = (double)g_groundHits; j["last"] = g_last;
    Json bs = Json::Array();
    {
        std::lock_guard<std::mutex> l(g_beamLock);
        for (auto& kv : g_beam) {
            Json b = Json::Object();
            b["mode"] = (double)kv.second.mode;
            Json o = Json::Array(), d = Json::Array(), a = Json::Array();
            for (int i = 0; i < 3; i++) { o.push(std::round(kv.second.origin[i])); d.push(std::round(kv.second.dir[i] * 1000.f) / 1000.f); a.push(std::round(kv.second.aim[i])); }
            b["origin"] = o; b["dir"] = d; b["aim"] = a; b["fx"] = kv.second.fx != nullptr;
            bs.push(b);
        }
    }
    j["beam"] = bs;
    return j;
}
}  // namespace door
