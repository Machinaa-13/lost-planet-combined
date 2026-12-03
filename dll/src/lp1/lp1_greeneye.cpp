// LP1's Green Eye (uAk10, s223, Mission 0) weak points 1:1, what Tough5's GeLook (lp1_tough.cpp) left open
// (GreenEye, 2026-11-28; parity s223-EN11). API: lp1_greeneye.h. Notes: notes\engine\lp1.md "Green Eye break effects,
// sound, glow, shapes (GreenEye)". Data: work\lp1-port\lp1_ak10_fx.py -> lpc\fx\ak10\ (effect lists + ak10_fx.txt).
//
// What LP1 does, and what this file does for our Green Eye (LP1 model on an LP2 uAk20 host, lp1_ak10.cpp):
// 1. Part break (uAk10::vfunc_151 0x00783B00 -> 0x00781460, record 0x00CA6C00 + part x 0x20): the shape goes off,
//    SE 0x35 of the unit's SE slot 0 (AK_1000) at the shape's centre (0x0068D550), the record's first effect at once
//    (0x0067DFB0: ak1030..ak1036, the burst), and `wait` LP1 frames later (DmgPartsBreakControl 0x00774660) the mesh
//    swap (lp1_tough.cpp) with the second effect (ak1020 drips / ak1040 for the inner parts) and its keep mask.
// 2. Stage 1 (vfunc_53 0x0077EB10, all 8 outer parts broken): ak1004 groups 11..14 (the inner sacs' glow) with keep
//    masks 0x400..0x2000. Stage 2 (inner 4 broken): ak1004 group 10 (the core, mask 0x1000000) and ak1038 (once).
// 3. Keep masks: uPlanetEffectEdit::vfunc_20 0x00900E30 keeps an effect while mask & unit +0x1140; vfunc_53 rebuilds
//    +0x1140 every frame (0x804002, per outer part 4.. (whole) / 0x8000.. (broken), inner parts 0x400.. while whole,
//    0x1000000 at stage 2, else 0x2000000.. per broken inner part; nothing once life is 0). Ours: the same bits from
//    Lp1ToughGeState; an effect whose mask no longer matches is ended (Lp1FxEnd).
// 4. Glow (Akrid glow table, LP1 +0x1A1C, read per material by uAkrid::vfunc_216 0x007BB950): vfunc_53 sets entry
//    2..9 from the outer parts' life (parts 4 5 6 7 0 1 2 3), 10..13 from the inner parts (8..11) at stage 1, 14 / 15
//    from the unit's life at stage 2 (0x007BBB20: (255, 255 f, 255 f, (2 - r) x 3), f = clamp((r - 0.2) x 1.25)) ->
//    scale (a, a f, a f): white x 3 at full life (LP1's bright lime sacs), red and darker as a part is hurt. The
//    entry index is the material's id (material word 0 bits 14..21; ak10 materials 4..17 = ids 2..15). LP2 has the
//    same table (uAkrid +0x2318, vfunc_77 0x00B16230), but our uAk20 host has none (+0x2318 = 0): the material got
//    LP2's default (1, 1, 1) = the dull sacs. LP1 hands the shader scale x the material's colour (+0x60, the file's
//    floats 20..22: (0, 0.7, 0.28) on the sacs; uCharacter::vfunc_19 0x0070A900 MULSS by [ESI+0x60..0x68]); LP2
//    (uCharacter::vfunc_24 0x009AF090) writes vfunc_77's value INTO +0x60, so ours hands LP2 the product ("glow"
//    lines of ak10_fx.txt). lp1_akfix.cpp's vfunc_77 hook asks Lp1GreenEyeGlow first. Measured (brightest third of
//    the sac pixels, same view): LP1 (168, 194, 44), ours (109, 189, 91); scale alone (as LP2 takes it for uAk40 in
//    lp1_akfix.cpp) (205, 204, 87) = the yellow / peach look. The red LP1 adds comes from the lit sac texture / LP1's
//    bloom, not from the glow (not matched).
// 5. Shapes: LP1's hit list registers only shapes with +0x87 set in the collision (0x009B65A0); a switched-off shape
//    lets shots through. LP2's hit list does the same with node +0x177 (0x00F9E7B0); the shapes were all on, so a
//    broken sac / the hidden inner sacs / core caught bullets for 0 damage. Ours writes +0x177 = LP1's state for
//    shapes 0x30..0x3D every frame (unit +0x10D0 hit list: +4 nodes, +0x14 count).
// 6. T-ENG (GreenEye2, 2026-11-29): every part break also drops LP1's thermal energy: 0x00781460 -> FUN_00779550(shape)
//    = FUN_00863900(shape centre, 0x28A, (centre - joint 4) normalised x 10, 4, 600): 650 T-ENG in 4 pickups (162, 162,
//    162, 164) flung out along that direction with a 0.6 random spread (0x009EFEC0), each a T-ENG pickup (record
//    0x00CB2AB0) with +0xB8A = 600. LP2 has the same function: FUN_00CE3FE0(pos, amount, dir, count, life) (cdecl;
//    0x00CE3C70 spawns LP2's T-ENG pickup uOm7000 from record 0x017D2A90, +0xB74 = life; LP2's own default 600 =
//    0x0140D600). Ours calls it with LP1's numbers at the break. [LP1Test] GreenEyeTeng=1.
// 7. Death (GreenEye2): lp1_ak10.cpp ports LP1's death act (motion 0x6F, then LP2's ice carcass). LP1 ends a unit's
//    effects whose keep mask is 0 only when the unit dies (uPlanetEffectEdit::vfunc_20 0x00900E30): ours too now (the
//    masked ones go with the keep bits, 0 once life is 0).
// Effects come back at the same addresses after a stage change: every pointer here is kept with its area instance
// (AreaExitCount, Crash.md) and dropped when it is not this one.
// Switches [LP1Test]: GreenEyeFx=1, GreenEyeSe=1, GreenEyeGlow=1, GreenEyeShapes=1 (0 = Tough5's state), GreenEyeTeng=1.
// Door: `mission greeneye [fx <efl> [unit]]`.
#include "../lpc.h"
#include "../door/json.h"
#include "mission.h"
#include "lp1_greeneye.h"
#include "../lp2_locks.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>
#include <iterator>

using door::Json;

bool Lp1FxLoadResList(const char* rel);                         // lp1_fx.cpp (GreenEye)
void* Lp1FxSpawnOn(const char* efl, void* parent, int joint);
bool Lp1FxUnitLive(void* u);
void Lp1FxEnd(void* u);
bool Lp1UnitSfxPlayClass(void* unit, int slot, int req, const float* pos);   // lp1_unitsfx.cpp (GreenEye)

namespace {

typedef unsigned char u8;
constexpr DWORD kPlanetUnit = 0x018D0CD0;
constexpr int kAkridLine = 23;
constexpr DWORD kHostClass = 0x03200000;   // uAk20 (lp1_ak10.cpp's host)
const char* kData = "lpc\\fx\\ak10\\ak10_fx.txt";

template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
template <class T> bool Wr(void* p, T v) {
    __try { *(T*)p = v; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

bool g_fxOn = true, g_seOn = true, g_glowOn = true, g_shapesOn = true, g_tengOn = true;
long g_teng = 0, g_tengFail = 0;
struct Rec { int part = -1, shape = 0, wait = 0; std::string now, later; DWORD mask = 0; };
struct StageFx { int stage; std::string efl; DWORD mask; };
Rec g_rec[12];
std::vector<StageFx> g_stageFx;
int g_seReq = 0x35;
float g_col[16][3]; DWORD g_hasCol;   // LP1's file glow colour per material id (ak10_fx.txt "glow" lines)
bool g_data, g_dataTried, g_resLoaded;

struct Ev { u8* u; int kind; int a; std::string efl; unsigned exits = AreaExitCount(); };   // kind 0 break, 1 stage, 2 test spawn
std::mutex g_q;
std::vector<Ev> g_ev;
struct Due { double t; u8* u; int part; unsigned exits = AreaExitCount(); };
std::vector<Due> g_due;
struct Live { u8* fx; u8* owner; DWORD mask; std::string efl; double t; unsigned exits = AreaExitCount(); };
std::vector<Live> g_live;
struct Ge { float glow[16][3] = {}; DWORD set = 0; DWORD bits = 0; float life = -1.f; int stage = 0; bool flagSet = false; bool setup = false; };   // Hive4: + setup
std::unordered_map<u8*, Ge> g_ge;
std::mutex g_geLock;                        // g_ge: game thread writes, the render thread's glow call reads
std::set<unsigned> g_matsSeen;
double g_now;
long g_spawned, g_spawnFail, g_ended, g_se, g_seFail, g_shapeWrites, g_glowCalls, g_breaks, g_stages;

bool NativeFile(const char* rel) {
    std::wstring w(rel, rel + strlen(rel));
    DWORD a = GetFileAttributesW((g_gameDir + L"\\nativePC\\" + w).c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

void LoadData() {
    if (g_dataTried) return;
    g_dataTried = true;
    for (Rec& r : g_rec) r = Rec();
    g_stageFx.clear();
    g_hasCol = 0;
    std::wstring file = g_gameDir + L"\\nativePC\\" + std::wstring(kData, kData + strlen(kData));
    FILE* f = _wfopen(file.c_str(), L"rb");
    if (!f) { Log("lp1 greeneye: %s missing (work\\lp1-port\\lp1_ak10_fx.py): no break / stage effects", kData); return; }
    char line[512];
    int n = 0;
    while (fgets(line, sizeof(line), f)) {
        char a[260] = {}, b[260] = {};
        int p = 0, sh = 0, w = 0, st = 0;
        unsigned m = 0;
        if (sscanf_s(line, "break %d %i %d %259s %259s %i", &p, &sh, &w, a, (unsigned)sizeof(a), b, (unsigned)sizeof(b), &m) == 6 && p >= 0 && p < 12) {
            Rec& r = g_rec[p];
            r.part = p; r.shape = sh; r.wait = w; r.now = strcmp(a, "-") ? a : ""; r.later = strcmp(b, "-") ? b : ""; r.mask = m;
            n++;
        } else if (sscanf_s(line, "stage %d %259s %i", &st, a, (unsigned)sizeof(a), &m) == 3 && strcmp(a, "-")) {
            g_stageFx.push_back({st, a, (DWORD)m});
            n++;
        } else if (sscanf_s(line, "se break %i", &m) == 1) {
            g_seReq = (int)m;
        } else {
            int id = -1; float r = 0, gg = 0, bb = 0;
            if (sscanf_s(line, "glow %d %f %f %f", &id, &r, &gg, &bb) == 4 && id >= 0 && id < 16) {
                g_col[id][0] = r; g_col[id][1] = gg; g_col[id][2] = bb; g_hasCol |= 1u << id;
            }
        }
    }
    fclose(f);
    g_data = n > 0;
    Log("lp1 greeneye: %s: %d break / stage effect lines, break SE request %d, glow colours 0x%04lX", kData, n, g_seReq, g_hasCol);
}

// LP1's +0x1140 from our part state (see the header comment, 3.)
DWORD KeepBits(const Lp1GeState& s, bool alive) {
    if (!alive) return 0;
    DWORD b = 0x804002;
    static const DWORD whole[8] = {0x4, 0x8, 0x10, 0x20, 0x40, 0x80, 0x100, 0x200};
    static const DWORD broke[8] = {0x8000, 0x10000, 0x20000, 0x40000, 0x80000, 0x100000, 0x200000, 0x400000};
    for (int p = 0; p < 8; p++) b |= s.broken[p] ? broke[p] : whole[p];
    for (int p = 8; p < 12; p++) if (!s.broken[p]) b |= 0x400u << (p - 8);
    if (s.stage == 2) b |= 0x1000000;
    else for (int p = 8; p < 12; p++) if (s.broken[p]) b |= 0x2000000u << (p - 8);
    return b;
}

bool LifeOf(u8* u, float* life, float* mx) {
    using GetLife_t = float(__thiscall*)(u8*);
    Lp2LockSnap snap;
    __try { *life = ((GetLife_t)0x009B6F80)(u); *mx = *(float*)(u + 0x18D4); return true; }
    __except (Lp2LockFault(GetExceptionCode(), snap, "lp1_greeneye.cpp LifeOf")) { return false; }
}

// LP1 0x007BBB20: table (255, 255 f, 255 f, (2 - r) x 3) -> vfunc_216's scale x a / 255 = (a, a f, a f)
void GlowEntry(Ge& g, int e, float r) {
    float f = r < 0.2f ? 0.f : (r - 0.2f) * 1.25f;
    if (f > 1.f) f = 1.f;
    if (f < 0.f) f = 0.f;
    float a = ((1.f - r) + 1.f) * 3.f;
    g.glow[e][0] = a; g.glow[e][1] = a * f; g.glow[e][2] = a * f;
    g.set |= 1u << e;
}

void Spawn(u8* owner, const std::string& efl, DWORD mask, const char* what) {
    if (!g_fxOn || efl.empty()) return;
    if (!g_resLoaded) { g_resLoaded = true; Lp1FxLoadResList(kData); }
    u8* fx = (u8*)Lp1FxSpawnOn(efl.c_str(), owner, 0);
    if (!fx) { g_spawnFail++; Lp1MissionLog("greeneye: %p %s: effect %s did NOT spawn", owner, what, efl.c_str()); return; }
    g_spawned++;
    { std::lock_guard<std::mutex> l(g_geLock); g_live.push_back({fx, owner, mask, efl, g_now}); }
    Lp1MissionLog("greeneye: %p %s: effect %s (keep mask 0x%08lX)", owner, what, efl.c_str(), mask);
}

bool ShapeCentre(u8* u, int shape, float out[3]) {
    u8* arr = nullptr; DWORD cnt = 0; u8* node = nullptr;
    if (!Rd(u + 0x10D4, &arr) || !Rd(u + 0x10E4, &cnt) || !arr || shape < 0 || (DWORD)shape >= cnt || !Rd(arr + 4 * shape, &node) || !node) return false;
    float lo[3], hi[3];
    for (int i = 0; i < 3; i++) if (!Rd(node + 0x10 + 4 * i, &lo[i]) || !Rd(node + 0x20 + 4 * i, &hi[i])) return false;
    for (int i = 0; i < 3; i++) out[i] = (lo[i] + hi[i]) * 0.5f;
    return true;
}

// LP1 0x006A1BD0 jointPos by joint ID -> LP2 +0x258 ID table, +0x254 joints (0x90 each, world translation +0x80)
bool JointPos(u8* u, int id, float out[3]) {
    u8* remap = nullptr; u8* J = nullptr; u8 idx = 0xFF;
    if (!Rd(u + 0x258, &remap) || !Rd(u + 0x254, &J) || !remap || !J || !Rd(remap + (id & 0xFF), &idx) || idx == 0xFF) return false;
    return Rd(J + idx * 0x90 + 0x80, &out[0]) && Rd(J + idx * 0x90 + 0x84, &out[1]) && Rd(J + idx * 0x90 + 0x88, &out[2]);
}
using TengDrop_t = char(__cdecl*)(const float* pos, unsigned amount, const float* dir, unsigned count, unsigned life);
bool SafeTengDrop(const float* pos, const float* dir) {
    Lp2LockSnap snap;
    __try { return ((TengDrop_t)0x00CE3FE0)(pos, 0x28A, dir, 4, 600) != 0; }
    __except (Lp2LockFault(GetExceptionCode(), snap, "lp1_greeneye.cpp TengDrop")) { return false; }
}
void TengDrop(u8* u, int part, const float c[3]) {   // LP1 FUN_00779550 (see 6. at the top)
    if (!g_tengOn) return;
    float j4[3], d[3];
    if (!JointPos(u, 4, j4)) { g_tengFail++; return; }
    for (int i = 0; i < 3; i++) d[i] = c[i] - j4[i];
    float l = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    if (l < 1e-3f) { d[0] = 0.f; d[1] = 1.f; d[2] = 0.f; l = 1.f; }
    for (int i = 0; i < 3; i++) d[i] = d[i] / l * 10.f;
    float pos[4] = {c[0], c[1], c[2], 0.f}, dir[4] = {d[0], d[1], d[2], 0.f};
    bool ok = SafeTengDrop(pos, dir);
    if (ok) g_teng++; else g_tengFail++;
    Lp1MissionLog("greeneye: %p part %d broken: T-ENG 650 in 4 pickups at (%.0f, %.0f, %.0f) %s (LP1 FUN_00779550 -> LP2 0x00CE3FE0)",
                  u, part, c[0], c[1], c[2], ok ? "dropped" : "NOT dropped");
}

void OnBreakNow(u8* u, int part) {
    g_breaks++;
    if (part < 0 || part >= 12 || g_rec[part].part != part) return;
    const Rec& r = g_rec[part];
    {   // GreenEye2: LP1 0x00781460 drops the T-ENG first (FUN_00779550), at the shape's centre
        float c[3];
        if (ShapeCentre(u, r.shape, c)) TengDrop(u, part, c);
        else { g_tengFail++; Lp1MissionLog("greeneye: %p part %d: shape 0x%02X not found: no T-ENG drop", u, part, r.shape); }
    }
    if (g_seOn) {   // LP1 0x00781460: FUN_0068D550(slot 0, 0x35, unit, shape centre, unit, 1)
        float p[3];
        if (!ShapeCentre(u, r.shape, p) && !(Rd(u + 0x30, &p[0]) && Rd(u + 0x34, &p[1]) && Rd(u + 0x38, &p[2]))) p[0] = p[1] = p[2] = 0.f;
        bool ok = Lp1UnitSfxPlayClass(u, 0, g_seReq, p);
        if (ok) g_se++; else g_seFail++;
        Lp1MissionLog("greeneye: %p part %d (shape 0x%02X) broken: SE AK_1000 %d %s", u, part, r.shape, g_seReq, ok ? "played" : "NOT played (UnitSfx off / bank missing)");
    }
    char what[32];
    sprintf_s(what, "part %d break", part);
    Spawn(u, r.now, 0, what);
    g_due.push_back({g_now + r.wait / 30.0, u, part});   // LP1 frames as GeLook's mesh swap (Tough5: 12 -> 0.4 s)
}

void OnStageNow(u8* u, int stage) {
    if (stage > 0) g_stages++;   // Hive4: stage 0 = the set-up's effects, not a stage change
    char what[32];
    sprintf_s(what, "stage %d", stage);
    for (const StageFx& s : g_stageFx)
        if (s.stage == stage) Spawn(u, s.efl, s.mask, what);
}

void ShapeGate(u8* u, const Lp1GeState& s) {
    u8* arr = nullptr; DWORD cnt = 0;
    if (!Rd(u + 0x10D4, &arr) || !Rd(u + 0x10E4, &cnt) || !arr || cnt > 256) return;
    for (int sh = 0x30; sh <= 0x3D && (DWORD)sh < cnt; sh++) {
        u8* node = nullptr; u8 on = 0;
        if (!Rd(arr + 4 * sh, &node) || !node || !Rd(node + 0x177, &on)) continue;
        u8 want = s.shapeOn[sh] ? 1 : 0;
        if (on != want && Wr(node + 0x177, want)) g_shapeWrites++;
    }
}

void OnLoad(const char*) {
    g_dataTried = false; g_resLoaded = false;
    LoadData();
    std::lock_guard<std::mutex> l(g_geLock);
    g_ge.clear(); g_live.clear(); g_due.clear();
    std::lock_guard<std::mutex> q(g_q);
    g_ev.clear();
}
void OnUnload(const char*) {
    std::lock_guard<std::mutex> l(g_geLock);
    g_ge.clear(); g_live.clear(); g_due.clear();
}

bool OnAkridLine(u8* unit) {   // GreenEye2: the unit is still on the Akrid line (not freed / deleted)
    u8* su = nullptr;
    if (!unit || !Rd((void*)kPlanetUnit, &su) || !su) return false;
    u8* u = nullptr;
    Rd(su + 0x20 + kAkridLine * 0x18 + 0xC, &u);
    for (int n = 0; u && n < 4000; n++) {
        if (u == unit) return true;
        if (!Rd(u + 0xC, &u)) break;
    }
    return false;
}

void OnFrame(const char*, double now, float) {
    g_now = now;
    const unsigned exits = AreaExitCount();
    std::vector<Ev> ev;
    { std::lock_guard<std::mutex> q(g_q); ev.swap(g_ev); }
    for (const Ev& e : ev) {
        if (e.exits != exits || !OnAkridLine(e.u)) continue;   // GreenEye2: queued before a stage change / unit gone
        if (e.kind == 0) OnBreakNow(e.u, e.a);
        else if (e.kind == 1) OnStageNow(e.u, e.a);
        else Spawn(e.u, e.efl, 0, "door test");
    }
    for (size_t i = 0; i < g_due.size();) {
        if (g_due[i].exits != exits || !OnAkridLine(g_due[i].u)) { g_due.erase(g_due.begin() + i); continue; }   // GreenEye2
        if (now >= g_due[i].t) {
            const Rec& r = g_rec[g_due[i].part];
            char what[32];
            sprintf_s(what, "part %d broken (later)", g_due[i].part);
            Spawn(g_due[i].u, r.later, r.mask, what);
            g_due.erase(g_due.begin() + i);
        } else i++;
    }
    // the Green Eyes on the Akrid line
    std::unordered_map<u8*, DWORD> bits;
    std::vector<u8*> setup;   // Hive4 2026-12-02: Green Eyes seen for the first time: uAk10::setup's effects ("stage 0" lines)
    u8* su = nullptr;
    if (Rd((void*)kPlanetUnit, &su) && su) {
        u8* u = nullptr;
        Rd(su + 0x20 + kAkridLine * 0x18 + 0xC, &u);
        for (int n = 0; u && n < 4000; n++) {
            DWORD type = 0;
            Lp1GeState s;
            if (Rd(u + 0x1C, &type) && (type & 0xFFFF0000) == kHostClass && Lp1ToughGeState(u, &s)) {
                float life = 0.f, mx = 0.f;
                bool alive = LifeOf(u, &life, &mx) && life > 0.f;
                bits[u] = KeepBits(s, alive);
                if (g_shapesOn) ShapeGate(u, s);
                std::lock_guard<std::mutex> l(g_geLock);
                Ge& g = g_ge[u];
                if (!g.setup) { g.setup = true; setup.push_back(u); }
                g.bits = bits[u]; g.stage = s.stage; g.life = mx > 0.f ? life / mx : -1.f;
                if (alive) {   // LP1 vfunc_53: only the current stage's entries change; earlier ones keep their values
                    static const int outer[8] = {4, 5, 6, 7, 0, 1, 2, 3};
                    if (s.stage == 0) for (int e = 0; e < 8; e++) GlowEntry(g, 2 + e, s.ratio[outer[e]]);
                    else if (s.stage == 1) for (int e = 0; e < 4; e++) GlowEntry(g, 10 + e, s.ratio[8 + e]);
                    else if (s.stage == 2 && mx > 0.f) { GlowEntry(g, 14, life / mx); GlowEntry(g, 15, life / mx); }
                }
                DWORD f2 = 0;   // uCharacter::vfunc_24 0x009AF090 asks vfunc_77 only with mUCharFlag2 (+0xD84) bit 28
                if (g_glowOn && Rd(u + 0xD84, &f2) && !(f2 & 0x10000000) && Wr(u + 0xD84, f2 | 0x10000000)) g.flagSet = true;
            }
            u8* next = nullptr;
            if (!Rd(u + 0xC, &next)) break;
            u = next;
        }
    }
    // Hive4 2026-12-02 (s223-EN06): uAk10::setup 0x0077D990 spawns 0x0500005B..63 (ak1004 groups 0..8, the sac glows) and
    // 0x05000069 / 6A (ak1006 groups 0 / 1) with keep masks 2, 0x40..0x200, 4..0x20, 0x800000, 0x4000; Ak10 (2026-11-03)
    // had read these ids as "16 body / crawl SE loops". They live while the keep bits match (the outer part still whole).
    for (u8* u : setup) if (g_fxOn) OnStageNow(u, 0);
    {   // GreenEye2 2026-11-29: forget Green Eyes gone from the Akrid line (deleted / dead), so nothing uses their pointer
        std::lock_guard<std::mutex> l(g_geLock);
        for (auto it = g_ge.begin(); it != g_ge.end();) it = bits.count(it->first) ? std::next(it) : g_ge.erase(it);
    }
    // keep masks (uPlanetEffectEdit::vfunc_20): an effect with a mask lives while it matches its owner's bits
    std::vector<Live> end;
    {
        std::lock_guard<std::mutex> l(g_geLock);
        for (size_t i = 0; i < g_live.size();) {
            Live& L = g_live[i];
            bool live = L.exits == exits && Lp1FxUnitLive(L.fx);   // GreenEye2: only this area instance's (Crash.md)
            auto b = bits.find(L.owner);
            // GreenEye2: LP1 ends an effect without a mask only when its unit dies (keep bits 0 = dead / gone)
            bool keep = live && (L.mask ? (b != bits.end() && (b->second & L.mask)) : (b != bits.end() ? b->second != 0 : OnAkridLine(L.owner)));
            if (live && !keep) end.push_back(L);
            if (!keep) g_live.erase(g_live.begin() + i); else i++;
        }
    }
    for (const Live& L : end) {
        Lp1FxEnd(L.fx);
        g_ended++;
        Lp1MissionLog("greeneye: %p effect %s ended (keep mask 0x%08lX no longer set)", L.owner, L.efl.c_str(), L.mask);
    }
}

const Lp1StageHook kHook = {"greeneye (Green Eye break effects / SE / glow / shapes)", "s223", OnLoad, OnFrame, nullptr, OnUnload};

}  // namespace

void Lp1GreenEyeOnBreak(void* unit, int part) {
    std::lock_guard<std::mutex> q(g_q);
    g_ev.push_back({(u8*)unit, 0, part, ""});
}
void Lp1GreenEyeOnStage(void* unit, int stage) {
    std::lock_guard<std::mutex> q(g_q);
    g_ev.push_back({(u8*)unit, 1, stage, ""});
}
bool Lp1GreenEyeGlow(void* unit, unsigned material, float* out) {
    if (!g_glowOn || material >= 16) return false;
    std::lock_guard<std::mutex> l(g_geLock);
    auto it = g_ge.find((u8*)unit);
    if (it == g_ge.end()) return false;
    g_matsSeen.insert(material);
    // LP1 (uCharacter::vfunc_19 0x0070A900) hands the shader the table's scale x the material's colour (+0x60); LP2's
    // vfunc_24 puts vfunc_77's value in that +0x60 slot, so the colour goes in here. An entry LP1 never set reads its
    // default scale (1, 1, 1).
    if (!(g_hasCol & (1u << material))) return false;
    const float* c = g_col[material];
    bool set = (it->second.set & (1u << material)) != 0;
    for (int i = 0; i < 3; i++) out[i] = (set ? it->second.glow[material][i] : 1.f) * c[i];
    g_glowCalls++;
    return true;
}

void Lp1GreenEyeInstall() {
    static bool done;
    if (done) return;
    done = true;
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    g_fxOn = GetPrivateProfileIntW(L"LP1Test", L"GreenEyeFx", 1, ini.c_str()) != 0;
    g_seOn = GetPrivateProfileIntW(L"LP1Test", L"GreenEyeSe", 1, ini.c_str()) != 0;
    g_glowOn = GetPrivateProfileIntW(L"LP1Test", L"GreenEyeGlow", 1, ini.c_str()) != 0;
    g_shapesOn = GetPrivateProfileIntW(L"LP1Test", L"GreenEyeShapes", 1, ini.c_str()) != 0;
    g_tengOn = GetPrivateProfileIntW(L"LP1Test", L"GreenEyeTeng", 1, ini.c_str()) != 0;   // GreenEye2 2026-11-29
    Lp1MissionAddHook(&kHook);
    Log("lp1 greeneye: [LP1Test] GreenEyeFx=%d GreenEyeSe=%d GreenEyeGlow=%d GreenEyeShapes=%d GreenEyeTeng=%d (s223 Green Eye weak points as LP1)",
        g_fxOn, g_seOn, g_glowOn, g_shapesOn, g_tengOn);
}

namespace door {
Json GreenEyeCommand(const std::vector<std::string>& args, const std::string&) {
    Json j = Json::Object();
    if (args.size() > 2 && args[1] == "fx") {   // test: fx <efl> [unit] -> spawned on that (else the first) Green Eye at the next frame
        std::lock_guard<std::mutex> l(g_geLock);
        if (g_ge.empty()) { j["ok"] = false; j["error"] = "no Green Eye seen this stage"; return j; }
        u8* who = g_ge.begin()->first;
        if (args.size() > 3) {
            u8* want = (u8*)(uintptr_t)strtoul(args[3].c_str(), nullptr, 0);
            if (!g_ge.count(want)) { j["ok"] = false; j["error"] = "not a Green Eye seen this frame: " + args[3]; return j; }
            who = want;
        }
        std::lock_guard<std::mutex> q(g_q);
        g_ev.push_back({who, 2, 0, args[2]});
        j["ok"] = true; j["queued"] = args[2];
        return j;
    }
    for (size_t i = 1; i + 1 < args.size(); i += 2) {   // fx|se|glow|shapes on|off (test switches)
        bool v = args[i + 1] == "on";
        if (args[i] == "fx") g_fxOn = v; else if (args[i] == "se") g_seOn = v;
        else if (args[i] == "glow") g_glowOn = v; else if (args[i] == "shapes") g_shapesOn = v;
        else if (args[i] == "teng") g_tengOn = v;
    }
    j["ok"] = true;
    j["fx"] = g_fxOn; j["se"] = g_seOn; j["glow"] = g_glowOn; j["shapes"] = g_shapesOn; j["data"] = g_data;
    j["spawned"] = (double)g_spawned; j["spawn_failed"] = (double)g_spawnFail; j["ended"] = (double)g_ended;
    j["se_played"] = (double)g_se; j["se_failed"] = (double)g_seFail; j["shape_writes"] = (double)g_shapeWrites;
    j["glow_calls"] = (double)g_glowCalls; j["breaks"] = (double)g_breaks; j["stages"] = (double)g_stages;
    j["teng"] = g_tengOn; j["teng_drops"] = (double)g_teng; j["teng_failed"] = (double)g_tengFail;
    Json ms = Json::Array();
    std::lock_guard<std::mutex> l(g_geLock);
    for (unsigned m : g_matsSeen) ms.push((double)m);
    j["materials_asked"] = ms;
    Json units = Json::Object();
    for (auto& kv : g_ge) {
        char ad[16], b[16]; sprintf_s(ad, "0x%08X", (unsigned)(uintptr_t)kv.first); sprintf_s(b, "0x%08lX", kv.second.bits);
        Json x = Json::Object(); x["stage"] = (double)kv.second.stage; x["keep_bits"] = std::string(b); x["life"] = kv.second.life;
        x["flag_set"] = kv.second.flagSet;
        Json gl = Json::Object();
        for (int e = 0; e < 16; e++)
            if (kv.second.set & (1u << e)) {
                Json v = Json::Array();
                for (int c = 0; c < 3; c++) v.push(std::round(kv.second.glow[e][c] * 1000.f) / 1000.f);
                gl[std::to_string(e)] = v;
            }
        x["glow"] = gl;
        units[ad] = x;
    }
    j["units"] = units;
    Json lv = Json::Array();
    for (auto& L : g_live) {
        char ad[16], o[16], m[16]; sprintf_s(ad, "0x%08X", (unsigned)(uintptr_t)L.fx); sprintf_s(o, "0x%08X", (unsigned)(uintptr_t)L.owner);
        sprintf_s(m, "0x%08lX", L.mask);
        Json x = Json::Object(); x["fx"] = std::string(ad); x["owner"] = std::string(o); x["mask"] = std::string(m); x["efl"] = L.efl; x["t"] = L.t;
        lv.push(x);
    }
    j["live"] = lv;
    return j;
}
}  // namespace door
