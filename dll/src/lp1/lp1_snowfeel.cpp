// LP1 snow on Wayne and the snow kicked up by steps / jumps / landings / rolls, on LP1 stages (SnowFeel, 2026-11-28).
// Chris (s104): "the snow when walking around, do you think it should look more snowy? also shouldn't Wayne have snow
// on his character model if he's rolling around and such?" Write-ups: notes\engine\effects.md "Snow kicked up and snow
// on Wayne (SnowFeel)", notes\lp1-missions.md "Snow feel (SnowFeel)".
//
// 1. Snow on Wayne (LP1 uHm00 0x008233B0, every frame unless status +0xBEC & 0x1C): a timer +0x1AD4 adds the frame's
//    ticks; every 10 ticks the counter +0x1AD8 (u8) goes +1 while mEnvironment +0xB8E bit 2 is set, else -1 (0..255).
//    Counter 0 = model groups 45-51 hidden (uModel parts bits +0x130 & 0xFE000), else shown; the same byte goes to
//    mMaterialTransparency[7] (+0x12D7), the alpha of material 19 = hm00-06 (a snow texture with a mottled alpha) via
//    uCharacter::vfunc_19 0x0070A900. So the layer fades in over 85 s in falling snow and out over 85 s elsewhere.
//    Bit 2 comes from uCtrlPlayer::vfunc_19 0x006C1E80 -> 0x007017F0: sSceneBox 0x00693FE0 = "it snows on you": stages
//    0x104 / 0x141 / 0x204 / 0x810 when the player's zone weather (sSceneBox +0x8A6C) is on, 0x122 / 0x131 / 0x132 /
//    0x201 / 0x820 when it is on and sSceneBox +0x40 >= 50, never on other stages (s223, s111) or 0x401-0x413 / 0x501-2.
//    The appear actions (4, 0x0E) / (4, 0x10) (uHuman::vfunc_543 / 544 -> 0x00823650) set the counter to 255.
//    Only Wayne's model (hm00) has the layer; LP1's squad models (hm41 / hm44 / hm46) have none.
//    Ours: lp1_char.py keeps the layer in Wayne's parts (meshes 57-63, groups 45-51; LP1CHAR_SNOW=0 = old parts). Here:
//    the same counter per human wearing Wayne's parts, parts bits of groups 45-51 at uBaseModel +0x15C (LP2's PartsDisp
//    +0x158), alpha = counter / 255 into the layer material's BaseMapFactor.w (cMaterial +0x5C, per-instance copy
//    from uBaseModel::get_mpMaterials 0x0053C410). "It snows on you" = lp1_fx's zone weather at your position
//    (Lp1FxWeatherAtPos); the +0x40 >= 50 test of the second stage list is not known and is left out (weather on).
// 2. Snow kicked up (LP1 0x0067ECE0 effect ids, tables 0x00C6A1B8; deep snow = Havok material 1 -> variant 100):
//    - each foot plant (0x00715A80 -> 0x007025B0 + uHuman::vfunc_221): sl_HM\hm__00 (you, ids 0x26 and 0x30) or
//      hm__50 (others, 0x2B / 0x31) twice, plus once more on ordinary snow (0x00702660, material 0 only), plus a
//      footprint (createFootMark 0x0067D9E0, hm__10 / hm__51, ordinary snow only: NOT ported yet, see notes);
//    - jump take-off hm__01, landing hm__02 at the unit (uHuman jump acts 0x00831750 / 0x008394A0 / 0x008337B0);
//    - roll (LP1 motion 0x2A, 44 frames, 512 cm): hm__05 at its group-1 event 0x10, frame 15 (0x00830D20);
//    - knock-down landing (motions 0x72 / 0x73, event 8 frames 0 / 20): hm__03 (uCharacter::vfunc_223): NOT ported
//      (LP2's knock-down acts not mapped yet).
//    Ours: LP2's foot contact (uCharacterBase::vfunc_332 0x009B7C40, the footstep SE, slot 332 = vtable +0x530) is
//    chained per class vtable (your class, uHm41) -- Sound5's MinHook on the function itself stays in the chain --
//    and spawns lp1_effects.py's lpc\fx\unit\{foot,squad}_{snow,deepsnow}.efl; acts (+0xB78: mode low byte, step
//    high byte) give the jump (0 / 3, 4), landing (out of 3 / 4 / 0x0A) and roll (0 / 0x0D, 0x51: LP1's frame 15 of
//    44 = 0.47 s of LP2's 41-frame roll). lp1_fx's distance-walked foot puffs (FootFrame) are off while this runs.
// SnowFeel2 2026-11-28: footprints (hm__10 you / hm__51 others as LP2 kind-2 ground quads, lpc\fx\unit\print*_l|r, on
//    ordinary snow = variant 0; the foot by the contact's side of the body), knock-down landing (act (3, 0x11): hm__03
//    when the body is back on the floor and 20 frames later), and every floor LP1 has a variant for (LP1's Havok
//    material from lpc\<stage>\sound\floormat.bin -> materialVariant(m, 1): <kind>_v1 / 2 / 4 / 9 / 10 / 11 / 12).
//    [LP1Test] SnowPrints=1, SnowPrintsSwap=0.
// Switches: [LP1Test] SnowFeel=1 (all), SnowCover=1 (the layer), SnowKick=1 (the effects), SnowStepSpawns=0 (0 = LP1's
// 3 / 2 per step; n = fixed). Door: snowfeel [status] | cover <0..255|auto> | rate <ticks>.
#include "../door/door_internal.h"
#include "../lpc.h"
#include "../liveunit.h"
#include "mission.h"
#include "lp1_demo.h"
#include "../lp2_locks.h"
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <algorithm>
#include <map>
#include <string>
#include <vector>

using door::Json;

int Lp1FxWeatherAtPos(float x, float y, float z);                    // lp1_fx.cpp (SnowFeel): -1 no zones, 0 / 1
int Lp1FxSnowAt(const float p[3]);                                   // lp1_fx.cpp: -1 none, 0 snow, 1 deep snow
bool Lp1FxSpawnUnit(const char* efl, const float pos[3], float yaw); // lp1_fx.cpp: lpc\fx\unit\<efl>.efl
void Lp1FxFootExternal(bool on);                                     // lp1_fx.cpp: its distance-walked puffs off

namespace {

typedef unsigned char u8;
constexpr DWORD kPlanetUnit = 0x018D0CD0;   // sPlanetUnit: move lines at +0x20, 0x18 each, first unit +0xC, next +0xC
constexpr DWORD kMain = 0x018D08AC;         // g_sMain: +0x68 mDeltaTime (ticks), +0x38 mFps
constexpr DWORD kVtHm41 = 0x01514690;       // uHm41::vftable (the squad)
// Squad7 2026-12-08 (parity s223-SQ24): s223's squad leader is an LP2 uHm04 (record 0, group 50). LP1 kicks up hm__50
// at his plants too (real LP1 s223 tour, Fx5's lp1_tour223.jsonl: the leader, LP1 vtable 0xBA37D8, 123 plants / 76 of
// them in his run act 0x78; the six walking members 81-115 each). Ours chained only uHm41: the leader made no snow.
constexpr DWORD kVtHm04 = 0x014DDE88;       // uHm04::vftable (s223's squad leader)
constexpr int kLineParty = 13, kLineChar = 23, kLineParts = 34;
constexpr int kSlotFoot = 0x530;            // vtable slot 332: uCharacterBase::vfunc_332 0x009B7C40 (thiscall pos, joint, material; RET 0xC)
constexpr unsigned kLayerBits = 0xFE000;    // groups 45..51 in the second parts word
using FootSe_t = void(__fastcall*)(u8* self, void* edx, const float* pos, int joint, int material);
using GetMat_t = u8*(__thiscall*)(u8* model, int idx);   // uBaseModel::get_mpMaterials, RET 4 (copies a shared one)
const GetMat_t GetMat = (GetMat_t)0x0053C410;

template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
template <class T> bool Wr(void* p, T v) {
    __try { *(T*)p = v; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
u8* Ptr(DWORD a) { u8* p = nullptr; Rd((void*)a, &p); return p; }
template <class F> void EachOnLine(int line, F f) {
    u8* su = Ptr(kPlanetUnit);
    if (!su) return;
    u8* u = nullptr;
    Rd(su + 0x20 + line * 0x18 + 0xC, &u);
    for (int n = 0; u && n < 4096; n++) {
        f(u);
        u8* next = nullptr;
        if (!Rd(u + 0xC, &next)) break;
        u = next;
    }
}

// ---- settings / state
bool g_on = true, g_coverOn = true, g_kickOn = true;
int g_stepSpawns = 0;          // 0 = LP1's rule
bool g_printsOn = true;        // SnowFeel2: LP1's footprints ([LP1Test] SnowPrints)
bool g_printsSwap = false;     // SnowFeel2: left / right prints swapped ([LP1Test] SnowPrintsSwap)
bool g_leaderSteps = true;     // Squad7 2026-12-08: s223's leader (uHm04) kicks up hm__50 too ([LP1Test] SnowLeaderSteps)
bool g_countEmpty = true;     // Squad7 2026-12-08: census counts LP1's empty-variant creates ([LP1Test] SnowCountEmpty; SpawnAt)
float g_rate = 10.f;           // LP1: one counter step per 10 ticks
int g_forceCover = -1;         // door: fixed counter (-1 = LP1's rule)
bool g_ikOn = true;            // Steps3: LP1's IK foot rule for your steps ([LP1Test] SnowIkFeet)
float g_ikSettle = 0.03f;       // Steps3: an IK edge counts after holding this long ([LP1Test] SnowIkSettle, s)
int g_ikLog = 0;               // Steps3: door snowfeel ik log on|acts|off: every plant / lift / jump / landing (acts: + every act change) as a mission log line
double g_tpAt = -1e9;          // Steps3: when you last moved > 150 cm in one frame (teleport / warp)
bool g_ikSnapOn = true;        // Steps3 round 2 ([LP1Test] SnowIkSnap): no foot edges while a teleport's ground snap settles you
bool g_ikSnap = false;         // Steps3 round 2: you are settling after a teleport (until you stand still or an airborne act)
double g_snapAt = 0, g_snapMin = 0;   // Steps3 round 2: when the snap began, and its shortest end (a landing: 0.8 s)
float g_snapYaw = 0.f, g_snapY = 0.f;   // g_snapY: your height when the snap began (a drop > g_ikFall is a fall)
float g_ikFall = 60.f;         // Steps3 round 2 ([LP1Test] SnowIkFall, cm): LP1 sinks 26-40 cm teleports with the feet on (jump
                               // state 1) but falls (jump 3, then lands: both feet + hm__02) at 250+; LP2 often falls without an act
unsigned g_ikDropLands = 0;    // door status ik_drop_landings         // Steps3 round 2: your yaw when the snap began (a turn ends it: LP1's turn step)
unsigned g_ikSnapTurns = 0;    // Steps3 round 2: snaps ended by a turn in place (door status ik_snap_turns)
double g_youLandAt = 0;        // Steps3 round 2: KickUnit saw your landing (an airborne act ended): both feet plant
unsigned g_ikSnaps = 0, g_ikSnapEdges = 0, g_ikLandFeet = 0;   // door status ik_snaps / ik_snap_edges / ik_land_feet
float g_hspeed = 0.f;          // Steps3: your horizontal speed over the last 0.1 s (cm/s)
float g_ikLate = 0.6f;          // Steps3: a plant whose ray misses waits this long for the floor ([LP1Test] SnowIkLate, s)
std::string g_stage;
int g_stageNo = 0;             // 0x104 for s104
bool g_loaded = false;

struct Cover { int counter = 0; float acc = 0.f; bool snowing = false; int parts = 0; int mats = 0; };
std::map<u8*, Cover> g_cover;  // per human wearing Wayne's parts
struct Kick { unsigned short act = 0; bool air = false; double rollAt = 0; double seen = 0; bool down = false, downAir = false; double downAt = 0; };
std::map<u8*, Kick> g_kick;
std::map<DWORD, FootSe_t> g_vtOrig;   // patched class vtables -> original slot 332
unsigned g_steps = 0, g_stepFx = 0, g_jumps = 0, g_lands = 0, g_rolls = 0, g_spawnFail = 0, g_layerWrites = 0;

void ReadIni() {
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    g_on = GetPrivateProfileIntW(L"LP1Test", L"SnowFeel", 1, ini.c_str()) != 0;
    g_coverOn = GetPrivateProfileIntW(L"LP1Test", L"SnowCover", 1, ini.c_str()) != 0;
    g_leaderSteps = GetPrivateProfileIntW(L"LP1Test", L"SnowLeaderSteps", 1, ini.c_str()) != 0;   // Squad7 2026-12-08
    g_countEmpty = GetPrivateProfileIntW(L"LP1Test", L"SnowCountEmpty", 1, ini.c_str()) != 0;   // Squad7 2026-12-08 (SpawnAt)
    g_kickOn = GetPrivateProfileIntW(L"LP1Test", L"SnowKick", 1, ini.c_str()) != 0;
    g_stepSpawns = GetPrivateProfileIntW(L"LP1Test", L"SnowStepSpawns", 0, ini.c_str());
    g_printsOn = GetPrivateProfileIntW(L"LP1Test", L"SnowPrints", 1, ini.c_str()) != 0;
    g_printsSwap = GetPrivateProfileIntW(L"LP1Test", L"SnowPrintsSwap", 0, ini.c_str()) != 0;
    if (g_stepSpawns < 0 || g_stepSpawns > 8) g_stepSpawns = 0;
    g_ikOn = GetPrivateProfileIntW(L"LP1Test", L"SnowIkFeet", 1, ini.c_str()) != 0;   // Steps3: LP1's IK foot rule for you
    wchar_t sb[32];
    GetPrivateProfileStringW(L"LP1Test", L"SnowIkSettle", L"0.03", sb, 32, ini.c_str());
    g_ikSettle = (float)_wtof(sb);
    if (!(g_ikSettle >= 0.f && g_ikSettle < 2.f)) g_ikSettle = 0.03f;
    GetPrivateProfileStringW(L"LP1Test", L"SnowIkLate", L"0.6", sb, 32, ini.c_str());
    g_ikLate = (float)_wtof(sb);
    if (!(g_ikLate >= 0.f && g_ikLate < 5.f)) g_ikLate = 0.6f;
    g_ikSnapOn = GetPrivateProfileIntW(L"LP1Test", L"SnowIkSnap", 1, ini.c_str()) != 0;   // Steps3 round 2
    g_ikFall = (float)GetPrivateProfileIntW(L"LP1Test", L"SnowIkFall", 60, ini.c_str());
}

bool Pos(u8* u, float p[3]) { return Rd(u + 0x30, &p[0]) && Rd(u + 0x34, &p[1]) && Rd(u + 0x38, &p[2]); }
float Yaw(u8* u) {   // facing from the unit's quaternion (+0x40 x y z w)
    float q[4];
    if (!Rd(u + 0x40, &q[0]) || !Rd(u + 0x44, &q[1]) || !Rd(u + 0x48, &q[2]) || !Rd(u + 0x4C, &q[3])) return 0.f;
    return atan2f(2.f * (q[3] * q[1] + q[0] * q[2]), 1.f - 2.f * (q[1] * q[1] + q[0] * q[0]));
}
bool IsHuman(u8* u, bool* squad) {   // a party human (line 13) or the squad (uHm41)
    DWORD vt = 0;
    if (!Rd(u, &vt)) return false;
    *squad = vt == kVtHm41 || (vt == kVtHm04 && g_leaderSteps);   // Squad7 2026-12-08: the leader too
    if (*squad) return true;
    bool found = false;
    EachOnLine(kLineParty, [&](u8* p) { if (p == u) found = true; });
    return found;
}

// ---- LP1's "it snows on you" (0x00693FE0)
int StageRule(int st) {   // 1 = zone weather, 2 = zone weather + intensity >= 50 (not known: weather), 0 = never
    if (st == 0x104 || st == 0x141 || st == 0x204 || st == 0x810) return 1;
    if (st == 0x122 || st == 0x131 || st == 0x132 || st == 0x201 || st == 0x820) return 2;
    return 0;
}
bool SnowsOn(u8* u) {
    if (!StageRule(g_stageNo) || Lp1DemoPlaying()) return false;
    float p[3];
    if (!Pos(u, p)) return false;
    return Lp1FxWeatherAtPos(p[0], p[1] + 100.f, p[2]) == 1;
}

// ---- the layer on the part models
bool WaynePart(u8* part) {
    u8* res = nullptr;
    if (!Rd(part + 0xE0, &res) || !res) return false;
    char path[24] = {0};
    for (int i = 0; i < 23; i++) if (!Rd(res + 4 + i, &path[i]) || !path[i]) break;
    return _strnicmp(path, "lpc\\char\\wayne\\", 15) == 0;
}
bool SnowMaterial(u8* mat) {   // BaseMap (+0x20) = ...\hm00-06_BM
    u8* tex = nullptr;
    if (!Rd(mat + 0x20, &tex) || !tex) return false;
    char path[64] = {0};
    for (int i = 0; i < 63; i++) if (!Rd(tex + 4 + i, &path[i]) || !path[i]) break;
    size_t n = strlen(path);
    return n >= 10 && _stricmp(path + n - 10, "hm00-06_BM") == 0;
}
u8* MatCopy(u8* part, int i) {
    Lp2LockSnap snap;
    __try { return GetMat(part, i); } __except (Lp2LockFault(GetExceptionCode(), snap, "lp1_snowfeel.cpp GetMat")) { return nullptr; }
}
void ApplyLayer(u8* owner, Cover& c) {
    c.parts = c.mats = 0;
    float alpha = c.counter / 255.f;
    EachOnLine(kLineParts, [&](u8* part) {
        u8* parent = nullptr;
        if (!Rd(part + 0x24, &parent) || parent != owner || !WaynePart(part)) return;
        c.parts++;
        unsigned bits = 0;
        if (Rd(part + 0x15C, &bits)) {
            unsigned want = c.counter > 0 ? (bits | kLayerBits) : (bits & ~kLayerBits);
            if (want != bits) Wr(part + 0x15C, want);
        }
        u8* mats = nullptr; int n = 0;
        if (!Rd(part + 0x124, &mats) || !Rd(part + 0x128, &n) || !mats || n <= 0 || n > 64) return;
        for (int i = 0; i < n; i++) {
            u8* m = nullptr;
            if (!Rd(mats + 4 * i, &m) || !m || !SnowMaterial(m)) continue;
            int flags = 0;
            if (Rd(m + 0x10, &flags) && flags < 0) m = MatCopy(part, i);   // shared with the model: this unit's copy
            if (!m) continue;
            float cur = -1.f;
            if (Rd(m + 0x5C, &cur) && fabsf(cur - alpha) > 1e-4f) { Wr(m + 0x5C, alpha); g_layerWrites++; }
            c.mats++;
        }
    });
}
bool WearsWayne(u8* owner) {
    bool yes = false;
    EachOnLine(kLineParts, [&](u8* part) { u8* parent = nullptr; if (!yes && Rd(part + 0x24, &parent) && parent == owner && WaynePart(part)) yes = true; });
    return yes;
}
void CoverFrame(float ticks) {
    EachOnLine(kLineParty, [&](u8* u) {
        auto it = g_cover.find(u);
        if (it == g_cover.end()) {
            if (!WearsWayne(u)) return;
            it = g_cover.emplace(u, Cover()).first;
        }
        Cover& c = it->second;
        c.snowing = SnowsOn(u);
        c.acc += ticks;
        if (c.acc > g_rate) {   // LP1: "10.0 < timer" then timer = 0 (one step per check, the rest dropped)
            c.acc = 0.f;
            if (c.snowing) { if (c.counter < 255) c.counter++; }
            else if (c.counter > 0) c.counter--;
        }
        if (g_forceCover >= 0) c.counter = g_forceCover;
        ApplyLayer(u, c);
    });
}

// ---- snow kicked up
// SnowFeel2 2026-11-28: LP1's floor material under the step (the same lpc\<stage>\sound\floormat.bin as Sound5's
// footsteps: LP1's Havok triangles + material byte; LP1's ray 60 cm above to 115 cm below), turned into the effect
// variant by sPlanetEffect::materialVariant 0x0067B2E0 (second argument 1, which every id here uses); snow.bin when
// there is no floor file. Variants the sets have: 0 (ordinary snow), 100 (deep), 1 / 2 / 4 / 9 / 10 / 11 / 12.
struct Floor { float x0 = 0, z0 = 0, cell = 1; uint32_t nx = 0, nz = 0; std::vector<float> v; std::vector<uint32_t> t, start, ref; } g_floor;
bool LoadFloor(const std::string& stage) {
    g_floor = Floor();
    FILE* f = _wfopen((g_gameDir + L"\\nativePC\\lpc\\" + std::wstring(stage.begin(), stage.end()) + L"\\sound\\floormat.bin").c_str(), L"rb");
    if (!f) return false;
    struct { char m[4]; uint32_t ver, nv, nt; float x0, z0, cell; uint32_t nx, nz; } h;
    bool ok = fread(&h, sizeof h, 1, f) == 1 && !memcmp(h.m, "LPFM", 4) && h.ver == 1 && h.nx && h.nz &&
              (uint64_t)h.nx * h.nz < 4000000 && h.nv < 4000000 && h.nt < 4000000;
    if (ok) {
        g_floor.x0 = h.x0; g_floor.z0 = h.z0; g_floor.cell = h.cell; g_floor.nx = h.nx; g_floor.nz = h.nz;
        g_floor.v.resize((size_t)h.nv * 3); g_floor.t.resize((size_t)h.nt * 4); g_floor.start.resize((size_t)h.nx * h.nz + 1);
        ok = fread(g_floor.v.data(), 4, g_floor.v.size(), f) == g_floor.v.size() &&
             fread(g_floor.t.data(), 4, g_floor.t.size(), f) == g_floor.t.size() &&
             fread(g_floor.start.data(), 4, g_floor.start.size(), f) == g_floor.start.size();
        if (ok) { g_floor.ref.resize(g_floor.start.back()); ok = fread(g_floor.ref.data(), 4, g_floor.ref.size(), f) == g_floor.ref.size(); }
        for (size_t i = 0; ok && i < g_floor.t.size(); i += 4) ok = g_floor.t[i] < h.nv && g_floor.t[i + 1] < h.nv && g_floor.t[i + 2] < h.nv;
        for (size_t i = 0; ok && i < g_floor.ref.size(); i++) ok = g_floor.ref[i] < h.nt;
    }
    fclose(f);
    if (!ok) g_floor = Floor();
    return ok;
}
int FloorAt(float x, float y, float z, float* height, float* ny = nullptr, float up = 60.f, float down = 115.f) {   // LP1 Havok material byte (-1 = none), floor height
    const Floor& F = g_floor;
    if (!F.nx) return -1;
    int gx = (int)floorf((x - F.x0) / F.cell), gz = (int)floorf((z - F.z0) / F.cell);
    if (gx < 0 || gz < 0 || gx >= (int)F.nx || gz >= (int)F.nz) return -1;
    size_t k = (size_t)gz * F.nx + gx;
    float top = y + up, bot = y - down, best = -1e30f;   // Steps3: up / down = LP1's foot ray (0x0070FB00) for the IK rule
    int mat = -1;
    float bestNy = 1.f;
    for (uint32_t i = F.start[k]; i < F.start[k + 1]; i++) {
        const uint32_t* t = &F.t[(size_t)F.ref[i] * 4];
        const float* a = &F.v[(size_t)t[0] * 3]; const float* b = &F.v[(size_t)t[1] * 3]; const float* c = &F.v[(size_t)t[2] * 3];
        float d = (b[0] - a[0]) * (c[2] - a[2]) - (c[0] - a[0]) * (b[2] - a[2]);
        if (fabsf(d) < 1e-6f) continue;
        float u = ((x - a[0]) * (c[2] - a[2]) - (c[0] - a[0]) * (z - a[2])) / d;
        float v = ((b[0] - a[0]) * (z - a[2]) - (x - a[0]) * (b[2] - a[2])) / d;
        if (u < -1e-4f || v < -1e-4f || u + v > 1.0001f) continue;
        float hh = a[1] + u * (b[1] - a[1]) + v * (c[1] - a[1]);
        if (hh <= top && hh >= bot && hh > best) {
            best = hh; mat = (int)(t[3] & 0xFF);
            float e1[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, e2[3] = {c[0] - a[0], c[1] - a[1], c[2] - a[2]};
            float n[3] = {e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0]};
            float L = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
            bestNy = L > 0.f ? fabsf(n[1]) / L : 1.f;
        }
    }
    if (height && mat >= 0) *height = best;
    if (ny) *ny = bestNy;
    return mat;
}
int MaterialVariant(int m) {   // LP1 sPlanetEffect::materialVariant(m, 1) 0x0067B2E0
    if (m < 0) return -1;
    if (m == 0 || m == 8) return 0;
    if (m == 1) return 100;
    if (m == 2 || m == 4 || m == 5 || m == 0xF || m == 0x11 || m == 0x12 || m == 0x1F) return 2;
    if (m == 3 || m == 0xB || m == 0xC || (m >= 0x14 && m <= 0x19) || (m >= 0x1B && m <= 0x1E) || m == 0x20 || m == 0x22 || m == 0x23) return 3;
    if (m == 6 || m == 7) return 8;
    if (m == 9 || m == 0xFF) return 5;
    if (m == 10) return 12;
    if (m == 0x13 || m == 0xFD) return 7;
    if (m == 0x1A || m == 0x21) return 6;
    if (m == 0x24) return 10;
    if (m == 0x25) return 11;
    if (m == 0x26) return 9;
    if (m == 0x27) return 4;
    return 1;
}
// the floor under p: LP1 raw material (-1 none), effect variant (-1 = LP1 spawns nothing), height
struct Ground { int raw = -1, variant = -1, lp1v = -1; float y = 0, ny = 1.f; };   // lp1v: LP1's variant before the "set has it" test
Ground GroundAt(const float p[3]) {
    Ground g;
    g.y = p[1];
    if (g_floor.nx) {
        g.raw = FloorAt(p[0], p[1], p[2], &g.y, &g.ny);
        g.variant = MaterialVariant(g.raw);
        g.lp1v = g.variant;
    } else {
        int m = Lp1FxSnowAt(p);   // no floor file: snow.bin (0 snow, 1 deep)
        g.raw = m;
        g.variant = m < 0 ? -1 : m == 1 ? 100 : 0;
        g.lp1v = g.variant;
    }
    switch (g.variant) { case 0: case 100: case 1: case 2: case 4: case 9: case 10: case 11: case 12: break; default: g.variant = -1; }
    return g;
}
const char* VariantName(int v, char* buf, size_t n) {
    if (v == 0) return "snow";
    if (v == 100) return "deepsnow";
    _snprintf_s(buf, n, _TRUNCATE, "v%d", v);
    return buf;
}
unsigned g_prints = 0, g_downs = 0, g_otherFloor = 0;
unsigned g_sqSteps = 0, g_sqFx = 0;   // Fx5: the squad's (not your) steps and their effects (door snowfeel status)
std::map<int, unsigned> g_rawSeen;   // LP1 raw floor material per step (door status)
std::map<void*, unsigned> g_sqUnit;   // Fx5: squad steps per unit (door status "squad_units")
std::map<std::pair<void*, int>, unsigned> g_sqJoint;   // Squad7 2026-12-08: per unit and foot joint ("squad_joints")
std::map<std::pair<int, int>, unsigned> g_matPair;   // Squad7 2026-12-08: (floormat raw, LP2 contact material) per step ("step_mat_pairs")
std::map<std::string, unsigned> g_sets;   // Fx5: effects made per LP1 set name (door status "sets"; MissionDiff census)
const char* Lp1SetOf(const char* kind) {   // our kind -> LP1's set (lp1_effects.py SnowFeel table)
    static const char* m[][2] = {{"foot", "hm__00"}, {"squad", "hm__50"}, {"jump", "hm__01"}, {"land", "hm__02"},
                                 {"roll", "hm__05"}, {"down", "hm__03"}};
    for (auto& e : m) if (!strcmp(kind, e[0])) return e[1];
    return kind;
}
// Squad7 2026-12-08: LP1 still creates the set on a floor whose variant the set has no instance for (s223's raw 3, variant 3:
// sPlanetEffect::create 0x0067B140 returns an effect that shows nothing). LP1's census (MissionDiff's Frida tracer on create)
// counts those: real LP1 s223 tour (Fx5's plants + the 20261208-132044 reference, same run): 170 of 719 squad plants on raw
// 3 (floormat = the material LP1's foot ray passes to footPlant 0x007025B0: 87 of 90 squad plants in LP1s, 2026-12-08), each with
// hm__50 creates. Ours counts them too ("sets", "empty_creates"; nothing is spawned): [LP1Test] SnowCountEmpty=1.
unsigned g_emptyFx = 0, g_sqEmpty = 0;
void SpawnAt(const char* kind, int variant, const float p[3], float yaw, int n, int lp1v = -1) {
    if (variant < 0) {
        if (lp1v >= 0 && g_countEmpty) { g_sets[Lp1SetOf(kind)] += n; g_emptyFx += n; }
        return;
    }
    char efl[96], vb[8];
    _snprintf_s(efl, _TRUNCATE, "lpc\\fx\\unit\\%s_%s", kind, VariantName(variant, vb, sizeof vb));
    for (int k = 0; k < n; k++) {
        if (Lp1FxSpawnUnit(efl, p, yaw)) { g_stepFx++; g_sets[Lp1SetOf(kind)]++; }
        else g_spawnFail++;
    }
}
// ---- Steps3 2026-12-08: LP1's foot rule for your own steps (hm__00). LP1 uCharacter::footContacts 0x00715A80 plants
// a foot on its IK "down" bit edge (joint +4 bit 2: up -> down = 0x007025B0 + uHuman::vfunc_221, 2 x hm__00 where the
// ray 0x0070FB00 hits: 50 up, 15 + heel x 1.25 + 1 down; down -> up on raw material 0 = 0x00702660, 1 x hm__00), with
// no movement needed: a foot lands after any drop, a turn in place, the stage start. LP2's human contacts
// (uHuman::vfunc_236 0x00C76760) are a per-foot timer that runs only while the action category != 0 and the unit moved
// >= 1 cm that frame (15 / 24 ticks per foot), so ours made no step when you land or turn in place (s223 tour: LP1
// 12-15 hm__00, all from the tour's 26 cm teleport drops + the start; ours 0). LP2 keeps the same IK event list for
// humans (count +0x19EC, joints +0x19F0, joint array +0x254 / id map +0x258, 0x90 each, flags +4, world pos +0x80;
// Fx5's hkH236 count), so your class's slot 236 (vtable +0x3B0) is chained here: the IK edges, held [LP1Test]
// SnowIkSettle s (0.03, measured 12-08: 0.1 drops every other step of a walk; LP2's waist plane flickers, Fx5), make your plants; LP2's slot-332 contacts keep the footstep
// sound but make no effect for you. Airborne (mJump +0x17BC state +0x17C0 = 2 / 4) the bits are not read (LP1's gate).
// [LP1Test] SnowIkFeet=1 (0 = LP2's contacts as before). A plant whose ray misses (LP2 sets the down bit while you
// still drop) rides down with you up to SnowIkLate s (0.6). Door: snowfeel ik on|off | settle <s> | late <s> | reset.
constexpr int kSlot236 = 0x3B0;
using V236_t = void(__fastcall*)(u8* self, void* edx);
std::map<DWORD, V236_t> g_vt236;   // your class's vtable -> original slot 236
struct IkFoot { bool S = false, raw = false; double rawT = 0; float pos[3] = {}; };
std::map<uint64_t, IkFoot> g_ik;   // (unit << 8) | joint
struct IkOut { void* unit; bool lift; float pos[3]; double due = 0; float off = 0; int joint = -1; };   // joint: a landing's foot (re-read)   // due/off: a plant waiting for the floor
std::vector<IkOut> g_ikPend;   // main thread: plants whose ray missed (still falling), retried until due
std::vector<std::string> g_ikLast;   // door status ik_last (main thread only)
std::vector<IkOut> g_ikQ;   // confirmed edges, spawned on the main thread (OnFrame)
SRWLOCK g_ikLock = SRWLOCK_INIT;
unsigned g_ikCalls = 0, g_ikRaw = 0, g_ikPlants = 0, g_ikLifts = 0, g_ikMiss = 0, g_ikNot0 = 0, g_youLp2 = 0;
thread_local bool t_ikYou = false;   // inside your slot-236 call under the IK rule: hkFoot makes no effect for you
void __fastcall hkFoot(u8* self, void* edx, const float* pos, int joint, int material) {
    DWORD vt = 0;
    FootSe_t orig = nullptr;
    if (Rd(self, &vt)) { auto it = g_vtOrig.find(vt); if (it != g_vtOrig.end()) orig = it->second; }
    if (t_ikYou) {   // Steps3: your plants come from the IK rule; LP2's contact keeps its footstep sound
        g_youLp2++;
        if (orig) orig(self, edx, pos, joint, material);
        return;
    }
    if (g_on && g_kickOn && g_loaded && pos) {
        bool squad = false;
        float p[3], u[3];
        if (IsHuman(self, &squad) && Rd(pos, &p[0]) && Rd(pos + 1, &p[1]) && Rd(pos + 2, &p[2]) && Pos(self, u)) {
            if (fabsf(u[1] - p[1]) < 200.f) p[1] = u[1];   // LP2's contact can sit under the floor (Sound5)
            Ground g = GroundAt(p);
            g_steps++;
            g_matPair[std::make_pair(g.raw, material)]++;   // Squad7 2026-12-08: floormat raw vs LP2 ray material
            g_rawSeen[g.raw]++;
            if (g.variant >= 0) {
                bool you = (void*)self == Lp1MissionPlayer();
                float yaw = Yaw(self);
                // LP1: 0x007025B0 + uHuman::vfunc_221 = 2 spawns, + 0x00702660 on raw material 0
                int n = g_stepSpawns ? g_stepSpawns : (g.raw == 0 ? 3 : 2);
                unsigned before = g_stepFx;
                SpawnAt(you ? "foot" : "squad", g.variant, p, yaw, n);
                if (!you) { g_sqSteps++; g_sqFx += g_stepFx - before; g_sqUnit[(void*)self]++; g_sqJoint[std::make_pair((void*)self, joint)]++; }
                if (g.variant != 0 && g.variant != 100) g_otherFloor++;
                // createFootMark 0x0067D9E0 -> uPlanetEffectMark (hm__10 / hm__51): materialVariant(material, 1); the sets
                // only have variant 0 (ordinary snow). Real LP1 (LP1r, s104 start, deep snow): no prints, only the lumps.
                if (g.variant == 0 && g_printsOn) {
                    // which foot: the contact's side of the body (LP1 group 0 / 1 = vtable 0x394 / 0x398's foot)
                    float rx = -cosf(yaw), rz = sinf(yaw);   // facing (sin, cos); LP2 model right side = -x
                    bool right = (p[0] - u[0]) * rx + (p[2] - u[2]) * rz > 0.f;
                    // our prints lie flat (LP2 kind 2, emitter yaw only): on a slope lift them by the slope over the
                    // print's half length so they don't sink into the snow (approximation; LP1's mark is not decoded)
                    float ny = (std::max)(g.ny, 0.5f), lift = 18.f * sqrtf(1.f - ny * ny) / ny;
                    float q[3] = {p[0], (std::max)(g.y, u[1] - 5.f) + 1.f + lift, p[2]};
                    char efl[64];
                    _snprintf_s(efl, _TRUNCATE, "lpc\\fx\\unit\\%s_%s", you ? "print" : "printsq", (right != g_printsSwap) ? "r" : "l");
                    if (Lp1FxSpawnUnit(efl, q, yaw)) { g_prints++; g_sets[you ? "hm__10" : "hm__51"]++; } else g_spawnFail++;
                }
            } else if (g.lp1v >= 0 && g_countEmpty) {   // Squad7 2026-12-08: LP1 creates the set, nothing shows (SpawnAt)
                bool you = (void*)self == Lp1MissionPlayer();
                SpawnAt(you ? "foot" : "squad", -1, p, 0.f, g_stepSpawns ? g_stepSpawns : 2, g.lp1v);
                if (!you) g_sqEmpty++;
            }
        }
    }
    if (orig) orig(self, edx, pos, joint, material);
}
void PatchVtable(u8* u) {
    DWORD vt = 0;
    if (!Rd(u, &vt) || !vt || g_vtOrig.count(vt)) return;
    FootSe_t* slot = (FootSe_t*)(vt + kSlotFoot);
    FootSe_t cur = nullptr;
    if (!Rd(slot, &cur) || !cur || cur == hkFoot) return;
    DWORD old = 0;
    if (!VirtualProtect(slot, 4, PAGE_EXECUTE_READWRITE, &old)) return;
    g_vtOrig[vt] = cur;
    *slot = hkFoot;
    VirtualProtect(slot, 4, old, &old);
    Log("lp1 snowfeel: foot contact of vtable %08X chained (slot 332 was %p)", vt, (void*)cur);
}
// ---- Steps3: the IK rule (see hkFoot)
bool IkFor(u8* self) { return g_on && g_kickOn && g_loaded && g_ikOn && (void*)self == Lp1MissionPlayer(); }
void __fastcall hkYou236(u8* self, void* edx) {
    DWORD vt = 0;
    V236_t orig = nullptr;
    if (Rd(self, &vt)) { auto it = g_vt236.find(vt); if (it != g_vt236.end()) orig = it->second; }
    bool rule = IkFor(self);
    struct Ev { uint32_t j; bool now; float pos[3]; };
    Ev ev[6];
    uint32_t n = 0;
    int jump = 0;
    if (rule && Rd(self + 0x17C0, &jump) && jump != 2 && jump != 4) {   // LP1 0x00715A80: not while airborne
        uint32_t c = 0; u8* remap = nullptr; u8* J = nullptr;
        if (Rd(self + 0x19EC, &c) && c > 0 && c <= 6 && Rd(self + 0x258, &remap) && Rd(self + 0x254, &J) && remap && J)
            for (uint32_t i = 0; i < c; i++) {
                uint32_t j = 0; u8 idx = 0xFF, f = 0;
                if (!Rd(self + 0x19F0 + 4 * i, &j) || !Rd(remap + (j & 0xFF), &idx) || idx == 0xFF || !Rd(J + idx * 0x90 + 4, &f)) continue;
                Ev& e = ev[n];
                e.j = j & 0xFF; e.now = (f & 2) != 0;
                if (!Rd(J + idx * 0x90 + 0x80, &e.pos[0]) || !Rd(J + idx * 0x90 + 0x84, &e.pos[1]) || !Rd(J + idx * 0x90 + 0x88, &e.pos[2])) continue;
                n++;
            }
    }
    t_ikYou = rule;
    if (orig) orig(self, edx);
    t_ikYou = false;
    if (!rule) return;
    double t = door::Now();
    uint64_t base = (uint64_t)(uintptr_t)self << 8;
    AcquireSRWLockExclusive(&g_ikLock);
    for (uint32_t i = 0; i < n; i++) {
        auto ins = g_ik.try_emplace(base | ev[i].j);
        IkFoot& r = ins.first->second;
        if (ins.second) { r.S = r.raw = ev[i].now; r.rawT = t; }
        if (ev[i].now != r.raw) { r.raw = ev[i].now; r.rawT = t; g_ikRaw++; }
        for (int k = 0; k < 3; k++) r.pos[k] = ev[i].pos[k];   // a landing plants where the foot is when it has held
    }
    g_ikCalls++;
    ReleaseSRWLockExclusive(&g_ikLock);
}
bool Airborne(unsigned short act);
bool FootPos(u8* self, int j, float p[3]) {   // Steps3 round 2: the joint's world position now (joint +0x80)
    u8* remap = nullptr; u8* J = nullptr; u8 idx = 0xFF;
    if (!Rd(self + 0x258, &remap) || !Rd(self + 0x254, &J) || !remap || !J || !Rd(remap + (j & 0xFF), &idx) || idx == 0xFF) return false;
    return Rd(J + idx * 0x90 + 0x80, &p[0]) && Rd(J + idx * 0x90 + 0x84, &p[1]) && Rd(J + idx * 0x90 + 0x88, &p[2]);
}
// every frame (main thread): an edge counts once its state has held g_ikSettle s (LP2 calls slot 236 only on frames
// with IK events, so the hold can't be checked there)
int IkConfirm(u8* self, bool snap, bool landed) {   // -> feet planted by a landing
    double t = door::Now();
    uint64_t base = (uint64_t)(uintptr_t)self << 8;
    AcquireSRWLockExclusive(&g_ikLock);
    for (auto it = g_ik.begin(); it != g_ik.end();)   // other units' (a previous character of yours) entries
        it = (it->first >> 8) != (uint64_t)(uintptr_t)self ? g_ik.erase(it) : std::next(it);
    int feet = 0;
    for (auto it = g_ik.lower_bound(base); it != g_ik.end() && (it->first >> 8) == (uint64_t)(uintptr_t)self; ++it) {
        IkFoot& r = it->second;
        if (landed) {
            feet++;   // Steps3 round 2: LP1's landing (rno2 0x41) brings both feet down: one plant each
            float fp[3];
            if (FootPos(self, (int)(it->first & 0xFF), fp)) for (int k = 0; k < 3; k++) r.pos[k] = fp[k];
            r.S = true; r.raw = true; r.rawT = t;
            g_ikLandFeet++;
            if (g_ikQ.size() < 64) { IkOut o{self, false, {r.pos[0], r.pos[1], r.pos[2]}}; o.joint = (int)(it->first & 0xFF); g_ikQ.push_back(o); }
            continue;
        }
        if (r.raw == r.S || t - r.rawT < g_ikSettle) continue;
        r.S = r.raw;
        if (snap) { g_ikSnapEdges++; continue; }   // Steps3 round 2: a ground snap keeps LP1's feet down (below)
        if (g_ikQ.size() < 64) g_ikQ.push_back({self, !r.S, {r.pos[0], r.pos[1], r.pos[2]}});
    }
    ReleaseSRWLockExclusive(&g_ikLock);
    return feet;
}
void PatchYou236(u8* u) {
    DWORD vt = 0;
    if (!Rd(u, &vt) || !vt || g_vt236.count(vt)) return;
    V236_t* slot = (V236_t*)(vt + kSlot236);
    V236_t cur = nullptr;
    if (!Rd(slot, &cur) || !cur || cur == hkYou236) return;
    DWORD old = 0;
    if (!VirtualProtect(slot, 4, PAGE_EXECUTE_READWRITE, &old)) return;
    g_vt236[vt] = cur;
    *slot = hkYou236;
    VirtualProtect(slot, 4, old, &old);
    Log("lp1 snowfeel: your foot contacts (vtable %08X slot 236, was %p) under LP1's IK foot rule (Steps3)", vt, (void*)cur);
}
void IkSpawnFrame() {   // main thread: the confirmed edges -> LP1's plant (2) / lift (1 on raw material 0) + footprint
    double now = door::Now();
    bool still = false;   // you have stood at the same height for 0.1 s (LP2's collision holds you: on the floor)
    if (u8* me = (u8*)Lp1MissionPlayer()) {
        float u[3];
        if (Pos(me, u)) {
            struct P { double t; float x, y, z; };
            static std::vector<P> ys;
            static float lastD = 0.f;
            if (!ys.empty()) {   // a teleport: > 25 cm in one frame and > 3 x the frame before (a run keeps its step)
                const P& l = ys.back();
                float dx = u[0] - l.x, dy = u[1] - l.y, dz = u[2] - l.z, d = sqrtf(dx * dx + dy * dy + dz * dz);
                unsigned short a0 = 0;
                if (d > 25.f && d > 3.f * lastD && !(Rd(me + 0xB78, &a0) && Airborne(a0))) {
                    g_tpAt = now; ys.clear();
                    if (g_ikSnapOn) {   // Steps3 round 2: a landing's feet (joint >= 0) still wait for the floor
                        if (!g_ikSnap) g_ikSnaps++;
                        g_ikSnap = true;
                        g_snapYaw = Yaw(me); g_snapAt = now; g_snapMin = 0; g_snapY = u[1];
                        g_ikPend.erase(std::remove_if(g_ikPend.begin(), g_ikPend.end(), [](const IkOut& o) { return o.joint < 0; }), g_ikPend.end());
                    }
                }
                lastD = d;
            }
            ys.push_back({now, u[0], u[1], u[2]});
            while (ys.size() > 2 && now - ys[1].t > 0.1) ys.erase(ys.begin());
            float lo = u[1], hi = u[1];
            for (auto& e : ys) { lo = (std::min)(lo, e.y); hi = (std::max)(hi, e.y); }
            still = now - ys.front().t >= 0.1 && hi - lo < 1.f;
            double span = now - ys.front().t;
            g_hspeed = span > 0.02 ? (float)(sqrtf((u[0] - ys.front().x) * (u[0] - ys.front().x) + (u[2] - ys.front().z) * (u[2] - ys.front().z)) / span) : 0.f;
        }
        // Steps3 round 2 (s223 tour, live LP1 per frame, 2026-12-08): a teleport 26-30 cm over the floor sinks LP1's body
        // with jump state 1 (no fall) and the feet ride with it: they stay below LP1's waist plane (uCharacter::vfunc_18
        // 0x0070ED90 sets the joint's down bit from that plane), so LP1 makes no edge there (0 plants on 3 of 4 such
        // teleports, one foot re-planting on the rest). LP2 lifts and drops both feet on every one (ours: 2 plants per
        // teleport, the overshoot). The snap ends when you stand still or an airborne act starts (then the fall rule).
        // LP1 per frame (lp1_you2, 2026-12-09): the one-foot re-plants after a teleport all come while LP1 turns you in
        // place (body yaw swings 30-70 deg within 0.4 s): a turn step. So a turn ends the snap and its edges count.
        unsigned short act = 0;
        if (g_ikSnap) {
            float dy = fabsf(Yaw(me) - g_snapYaw);
            if (dy > 3.14159265f) dy = 6.2831853f - dy;
            bool air = Rd(me + 0xB78, &act) && Airborne(act);
            if (dy > 0.26f) { g_ikSnap = false; g_ikSnapTurns++; }   // > 15 deg
            else if (air) g_ikSnap = false;   // LP2's own fall: KickUnit's landing plants the feet
            else if (now - g_snapAt > 1.5 || (still && now - g_snapAt >= g_snapMin)) {
                g_ikSnap = false;
                if (g_snapMin == 0 && g_snapY - u[1] > g_ikFall) {   // a fall LP2 made without an airborne act: LP1 lands
                    Ground lg = GroundAt(u);
                    g_lands++; g_ikDropLands++;
                    SpawnAt("land", lg.variant, u, Yaw(me), 1, lg.lp1v);
                    if (!g_youLandAt) g_youLandAt = now;
                    if (g_ikLog) Lp1MissionLog("snowfeel ik: drop landing %.0f cm", g_snapY - u[1]);
                }
            }
        }
        // LP1 plants both feet when your unit starts (s223: the stage start's 2 plants, before any teleport); here:
        // the first time a new unit of yours stands still
        static LiveUnit s_me;   // Squad7 2026-12-24: a LiveUnit (the sweep found the raw pointer after the free); identity only
        static double s_startAt = 0;
        if ((void*)s_me.raw() != (void*)me) { s_me.set(me); s_startAt = now; }
        if (s_startAt && still && g_ikOn) { s_startAt = 0; if (!g_youLandAt) g_youLandAt = now; }
        bool landed = g_youLandAt > 0;
        int feet = g_ikOn ? IkConfirm(me, g_ikSnap, landed) : 0;
        if (feet && g_ikSnapOn) {   // LP1's landing motion (rno2 0x41, ~0.8 s) keeps both feet down: no more edges in it
            g_ikSnap = true; g_snapAt = now; g_snapMin = 0.8; g_snapYaw = Yaw(me);
        }
        if (feet || now - g_youLandAt > 1.0) g_youLandAt = 0;   // no foot events seen yet: keep trying up to 1 s
    }
    std::vector<IkOut> q;
    AcquireSRWLockExclusive(&g_ikLock);
    q.swap(g_ikQ);
    ReleaseSRWLockExclusive(&g_ikLock);
    for (IkOut& o : g_ikPend) {   // a plant that came while you were still dropping: the foot rides with you
        float u[3];
        if ((void*)o.unit != Lp1MissionPlayer() || !Pos((u8*)o.unit, u)) continue;
        if (now > o.due) { g_ikMiss++; continue; }
        if (o.joint < 0 || !FootPos((u8*)o.unit, o.joint, o.pos)) o.pos[1] = u[1] + o.off;
        q.push_back(o);
    }
    g_ikPend.clear();
    for (IkOut& o : q) {
        u8* self = (u8*)o.unit;
        if ((void*)self != Lp1MissionPlayer()) continue;   // gone / not you any more
        float heel = 0;
        Rd(self + 0x28C, &heel);   // uModel mHeelHeight (LP1 +0x30C)
        float down = 15.f + heel * 1.25f + 1.f, h = o.pos[1], ny = 1.f;
        Ground g;
        if (g_floor.nx) {
            g.raw = FloorAt(o.pos[0], o.pos[1], o.pos[2], &h, &ny, 50.f, down);
            // the floor file can sit well under LP2's floor (s104 mound: 75-90 cm): while you stand (height held 0.1 s)
            // and the foot is at your feet, hkFoot's longer ray (60 up / 115 down) decides
            float u[3];
            if (g.raw < 0 && !o.lift && (still || o.joint >= 0) && Pos(self, u) && o.pos[1] - u[1] < 25.f)   // a landing's foot: on the floor by definition (Steps3 round 2)
                g.raw = FloorAt(o.pos[0], o.pos[1], o.pos[2], &h, &ny, 60.f, 115.f);
            g.variant = MaterialVariant(g.raw); g.y = h; g.ny = ny;
            switch (g.variant) { case 0: case 100: case 1: case 2: case 4: case 9: case 10: case 11: case 12: break; default: g.variant = -1; }
        } else {
            g = GroundAt(o.pos);
        }
        if (o.due == 0 || g.raw >= 0) {   // door status ik_last: what the edge saw (foot height over the unit, the floor under it)
            float u[3] = {0, 0, 0}, fh = -1e9f; Pos(self, u);
            int fm = g_floor.nx ? FloorAt(o.pos[0], o.pos[1], o.pos[2], &fh, nullptr, 300.f, 1000.f) : -2;
            char b[160];
            _snprintf_s(b, _TRUNCATE, "%.2f %s%s foot-unit %.1f foot-floor %.1f mat %d hit %d", now, o.lift ? "lift" : "land", o.due ? " (late)" : "", o.pos[1] - u[1], fm >= 0 ? o.pos[1] - fh : 9999.f, fm, g.raw);
            AcquireSRWLockExclusive(&g_ikLock);
            g_ikLast.push_back(b);
            if (g_ikLast.size() > 24) g_ikLast.erase(g_ikLast.begin());
            ReleaseSRWLockExclusive(&g_ikLock);
        }
        if (g.raw < 0 && !o.lift && g_ikLate > 0.f) {   // LP2 sets the down bit while you still drop (tour teleports
            float u[3];                                    // 26 cm up: foot 30-40 cm over the floor); LP1's bit comes
            if (Pos(self, u)) {                            // on touch-down: wait for the floor (LP1 plants +0.3..0.5 s)
                IkOut w = o;
                if (!w.due) { w.due = now + (w.joint >= 0 ? 1.5 : g_ikLate); w.off = o.pos[1] - u[1]; }   // a landing's foot: 1.5 s
                g_ikPend.push_back(w);
                continue;
            }
        }
        if (g.raw < 0) { g_ikMiss++; continue; }   // LP1: no plant / lift when the ray misses
        float p[3] = {o.pos[0], g.y, o.pos[2]};
        float yaw = Yaw(self);
        if (o.lift) {
            if (g.raw != 0) { g_ikNot0++; continue; }   // LP1 0x00702660: raw material 0 only
            g_ikLifts++;
            SpawnAt("foot", g.variant, p, yaw, 1);
            if (g_ikLog) Lp1MissionLog("snowfeel ik: lift mat %d tp+%.2f speed %.0f", g.raw, now - g_tpAt, g_hspeed);
            continue;
        }
        g_ikPlants++;
        if (g_ikLog) Lp1MissionLog("snowfeel ik: plant mat %d tp+%.2f speed %.0f yaw %.0f%s%s%s", g.raw, now - g_tpAt, g_hspeed, Yaw(self) * 57.2958f, o.due ? " late" : "", still ? " still" : "", o.joint >= 0 ? " landing" : "");
        g_steps++;
        g_rawSeen[g.raw]++;
        SpawnAt("foot", g.variant, p, yaw, g_stepSpawns ? g_stepSpawns : 2, MaterialVariant(g.raw));   // + LP1's empty creates (Squad7)
        if (g.variant != 0 && g.variant != 100) g_otherFloor++;
        if (g.variant == 0 && g_printsOn) {   // as hkFoot: the print by the foot's side of the body
            float u[3];
            if (!Pos(self, u)) continue;
            float rx = -cosf(yaw), rz = sinf(yaw);
            bool right = (p[0] - u[0]) * rx + (p[2] - u[2]) * rz > 0.f;
            float gny = (std::max)(g.ny, 0.5f), lift = 18.f * sqrtf(1.f - gny * gny) / gny;
            float q2[3] = {p[0], (std::max)(g.y, u[1] - 5.f) + 1.f + lift, p[2]};
            char efl[64];
            _snprintf_s(efl, _TRUNCATE, "lpc\\fx\\unit\\print_%s", (right != g_printsSwap) ? "r" : "l");
            if (Lp1FxSpawnUnit(efl, q2, yaw)) { g_prints++; g_sets["hm__10"]++; } else g_spawnFail++;
        }
    }
}
// Steps3 round 2: + the fall chain (LP1 rno2 = LP2 act step: 0x0A fall start, 0x45 / 0x46 / 0x47 falling, 0x42 fall loop;
// LP1 lands with 0x41, LP2 after a long fall with 0x25..0x28). Before, 0x0A -> 0x45 counted as a landing at the fall's start.
bool Airborne(unsigned short act) {
    unsigned mode = act & 0xFF, step = act >> 8;
    return mode == 0 && (step == 3 || step == 4 || step == 0x0A || step == 0x42 || (step >= 0x45 && step <= 0x47));
}
void KickUnit(u8* u, double now) {
    unsigned short act = 0;
    if (!Rd(u + 0xB78, &act)) return;
    Kick& k = g_kick[u];
    k.seen = now;
    unsigned mode = act & 0xFF, step = act >> 8, pstep = k.act >> 8, pmode = k.act & 0xFF;
    float p[3];
    if (!Pos(u, p)) return;
    float yaw = Yaw(u);
    Ground g = GroundAt(p);
    if (act != k.act) {
        if (g_ikLog > 1) Lp1MissionLog("snowfeel ik: act %04X prev %04X y %.0f floor %.0f unit %s %p", act, k.act, p[1], g.raw >= 0 ? g.y : -99999.f, (void*)u == Lp1MissionPlayer() ? "you" : "other", (void*)u);
        if (mode == 0 && (step == 3 || step == 4) && !(pmode == 0 && (pstep == 3 || pstep == 4))) {   // take-off
            g_jumps++;
            SpawnAt("jump", g.variant, p, yaw, 1, g.lp1v);
            if (g_ikLog) Lp1MissionLog("snowfeel ik: take-off act %04X prev %04X tp+%.2f unit %s %p", act, k.act, now - g_tpAt, (void*)u == Lp1MissionPlayer() ? "you" : "other", (void*)u);
        }
        if (Airborne(k.act) && !Airborne(act)) {   // landing (LP1: jump act step 2, on the ground)
            g_lands++;
            SpawnAt("land", g.variant, p, yaw, 1, g.lp1v);
            if ((void*)u == Lp1MissionPlayer()) g_youLandAt = now;   // Steps3 round 2: LP1 0x41: both feet plant (IkConfirm)
            if (g_ikLog) Lp1MissionLog("snowfeel ik: landing act %04X prev %04X tp+%.2f unit %s %p", act, k.act, now - g_tpAt, (void*)u == Lp1MissionPlayer() ? "you" : "other", (void*)u);
        }
        if (mode == 0 && (step == 0x0D || step == 0x51) && !(pmode == 0 && pstep == step)) k.rollAt = now + 15.0 / 30.0 * 41.0 / 44.0;
        // any damage act (mode 3; LP2's knock-down is (3, 0x11), Ak10's lunge): armed until the act ends
        if (mode == 3 && pmode != 3) { k.down = true; k.downAir = false; }
        if (mode != 3) k.down = false;
        k.act = act;
    }
    if (k.rollAt && now >= k.rollAt) {   // LP1 roll motion 0x2A, event 0x10 at frame 15: the body meets the ground
        k.rollAt = 0;
        g_rolls++;
        SpawnAt("roll", g.variant, p, yaw, 1, g.lp1v);
    }
    // SnowFeel2 2026-11-28: knock-down. LP2 damage acts (mode 3; a plain (3, 0x11) request is a stagger on the spot,
    // the blow's own push makes it a flight); LP1 0x0083C310: flight motion 0x70 / 0x71, then the landing
    // 0x72 / 0x73 whose event 8 at frames 0 and 20 spawns hm__03 (uCharacter::vfunc_223 0x00717460): when the blown
    // body is back on the floor, and 20 frames later
    if (k.down && g.raw >= 0) {
        float above = p[1] - g.y;
        if (above > 30.f) k.downAir = true;
        else if (k.downAir && above < 15.f) {
            k.down = k.downAir = false;
            g_downs++;
            SpawnAt("down", g.variant, p, yaw, 1, g.lp1v);
            k.downAt = now + 20.0 / 30.0;
        }
    }
    if (k.downAt && now >= k.downAt) { k.downAt = 0; SpawnAt("down", g.variant, p, yaw, 1, g.lp1v); }
}
void KickFrame(double now) {
    if (g_ikOn) { if (u8* me = (u8*)Lp1MissionPlayer()) PatchYou236(me); }   // Steps3: your IK foot rule
    IkSpawnFrame();
    EachOnLine(kLineParty, [&](u8* u) { PatchVtable(u); KickUnit(u, now); });
    EachOnLine(kLineChar, [&](u8* u) { DWORD vt = 0; if (Rd(u, &vt) && vt == kVtHm41) { PatchVtable(u); KickUnit(u, now); } });
    if (g_kick.size() > 64)
        for (auto it = g_kick.begin(); it != g_kick.end();) it = now - it->second.seen > 5.0 ? g_kick.erase(it) : std::next(it);
    // Squad7 2026-12-08 (parity s223-SQ24): s223's leader is an LP2 uHm04 (kVtHm04); LP1 kicks up snow at his plants too
    if (g_leaderSteps) EachOnLine(kLineChar, [&](u8* u) { DWORD vt = 0; if (Rd(u, &vt) && vt == kVtHm04) { PatchVtable(u); KickUnit(u, now); } });
}

void OnLoad(const char* stage) {
    ReadIni();
    g_stage = stage ? stage : "";
    g_stageNo = (g_stage.size() == 4 && g_stage[0] == 's') ? (int)strtoul(g_stage.c_str() + 1, nullptr, 16) : 0;
    g_cover.clear(); g_kick.clear();
    g_emptyFx = g_sqEmpty = 0; g_sqJoint.clear(); g_matPair.clear();   // Squad7 2026-12-08
    g_steps = g_stepFx = g_jumps = g_lands = g_rolls = g_spawnFail = g_layerWrites = 0;
    g_sqSteps = g_sqFx = 0;
    g_prints = g_downs = g_otherFloor = 0;
    g_rawSeen.clear(); g_sets.clear(); g_sqUnit.clear();
    AcquireSRWLockExclusive(&g_ikLock);   // Steps3
    g_ik.clear(); g_ikQ.clear(); g_ikPend.clear();
    g_ikCalls = g_ikRaw = g_ikPlants = g_ikLifts = g_ikMiss = g_ikNot0 = g_youLp2 = 0;
    g_ikSnaps = g_ikSnapEdges = g_ikLandFeet = g_ikSnapTurns = g_ikDropLands = 0; g_ikSnap = false; g_youLandAt = 0;   // Steps3 round 2
    ReleaseSRWLockExclusive(&g_ikLock);
    bool fl = LoadFloor(g_stage);   // SnowFeel2: LP1 floor materials (else snow.bin)
    Log("lp1 snowfeel: %s floor materials: %s", g_stage.c_str(), fl ? "floormat.bin" : "none (snow.bin only)");
    g_loaded = g_on;
    Lp1FxFootExternal(g_on && g_kickOn);
    Log("lp1 snowfeel: %s (stage rule %d): snow on Wayne %s, kicked-up snow %s", g_stage.c_str(), StageRule(g_stageNo),
        g_on && g_coverOn ? "on" : "off", g_on && g_kickOn ? "on" : "off");
}
void OnFrame(const char*, double now, float) {
    if (!g_loaded) return;
    float ticks = 0.f;
    if (u8* mn = Ptr(kMain)) { float d = 0.f; if (Rd(mn + 0x68, &d) && d >= 0.f && d < 10.f) ticks = d; }
    if (g_coverOn) CoverFrame(ticks);
    if (g_kickOn) KickFrame(now);
}
void OnUnload(const char*) {
    if (g_loaded) Log("lp1 snowfeel: %s unloaded: %u steps (%u effects, %u failed), %u jumps, %u landings, %u rolls", g_stage.c_str(), g_steps, g_stepFx, g_spawnFail, g_jumps, g_lands, g_rolls);
    g_loaded = false;
    g_cover.clear(); g_kick.clear();
    Lp1FxFootExternal(false);
}
using ReqAct_t = void(__thiscall*)(void* unit, int mode, int step);   // action request, vtable +0xE8 (as lp1_squad)
bool ReqAct(void* u, int mode, int step) {
    Lp2LockSnap snap;
    __try { ((ReqAct_t)(*(void***)u)[0xE8 / 4])(u, mode, step); return true; }
    __except (Lp2LockFault(GetExceptionCode(), snap, "lp1_snowfeel.cpp ReqAct")) { return false; }
}
const Lp1StageHook kHook = {"snow feel (SnowFeel)", nullptr, OnLoad, OnFrame, nullptr, OnUnload};

}  // namespace

void Lp1SnowFeelInstall() {
    ReadIni();
    Lp1MissionAddHook(&kHook);
    Log("lp1 snowfeel: %s ([LP1Test] SnowFeel / SnowCover / SnowKick)", g_on ? "on" : "off");
}

namespace door {
Json SnowFeelCommand(const std::vector<std::string>& args, const std::string& agent) {
    (void)agent;
    std::string sub = args.empty() ? "status" : door::Lower(args[0]);
    Json j = Json::Object();
    j["ok"] = true;
    if (sub == "cover" && args.size() > 1) {
        std::string v = door::Lower(args[1]);
        g_forceCover = v == "auto" ? -1 : (std::max)(0, (std::min)(255, atoi(v.c_str())));
    } else if (sub == "rate" && args.size() > 1) {
        float r = (float)atof(args[1].c_str());
        if (r > 0.f && r < 1000.f) g_rate = r;
    } else if (sub == "act" && args.size() > 2) {   // test: an LP2 action request on your character (3 0x11 = knock-down)
        void* me = Lp1MissionPlayer();
        j["requested"] = me && ReqAct(me, (int)strtol(args[1].c_str(), nullptr, 0), (int)strtol(args[2].c_str(), nullptr, 0));
    } else if (sub == "reload") {
        ReadIni();
    } else if (sub == "ik" && args.size() > 1) {   // Steps3: LP1's IK foot rule for your steps
        std::string v = door::Lower(args[1]);
        if (v == "on" || v == "1") g_ikOn = true;
        else if (v == "off" || v == "0") g_ikOn = false;
        else if (v == "settle" && args.size() > 2) { float s = (float)atof(args[2].c_str()); if (s >= 0.f && s < 2.f) g_ikSettle = s; }
        else if (v == "snap" && args.size() > 2) g_ikSnapOn = door::Lower(args[2]) == "on";   // Steps3 round 2
        else if (v == "log" && args.size() > 2) g_ikLog = door::Lower(args[2]) == "acts" ? 2 : door::Lower(args[2]) == "on" ? 1 : 0;
        else if (v == "late" && args.size() > 2) { float s = (float)atof(args[2].c_str()); if (s >= 0.f && s < 5.f) g_ikLate = s; }
        else if (v == "reset") {
            AcquireSRWLockExclusive(&g_ikLock);
            g_ikCalls = g_ikRaw = g_ikPlants = g_ikLifts = g_ikMiss = g_ikNot0 = g_youLp2 = 0;
            g_ikSnaps = g_ikSnapEdges = g_ikLandFeet = g_ikSnapTurns = g_ikDropLands = 0;
            ReleaseSRWLockExclusive(&g_ikLock);
            g_steps = g_stepFx = g_jumps = g_lands = g_rolls = g_prints = g_downs = 0; g_sets.clear();
        }
    } else if (sub != "status") {
        j["ok"] = false; j["error"] = "snowfeel [status] | cover <0..255|auto> | rate <ticks> | act <mode> <step> | ik on|off|settle <s>|late <s>|reset | reload"; return j;
    }
    j["enabled"] = g_on; j["cover_on"] = g_coverOn; j["kick_on"] = g_kickOn; j["loaded"] = g_loaded;
    j["stage"] = Json(g_stage); j["stage_rule"] = StageRule(g_stageNo);
    j["rate_ticks"] = g_rate; j["forced"] = g_forceCover;
    Json cs = Json::Array();
    for (auto& kv : g_cover) {
        char b[160];
        _snprintf_s(b, _TRUNCATE, "%p counter %d snowing %d parts %d layer materials %d", (void*)kv.first, kv.second.counter, kv.second.snowing ? 1 : 0, kv.second.parts, kv.second.mats);
        cs.push(Json(std::string(b)));
    }
    j["wayne"] = cs;
    if (!g_cover.empty()) j["counter"] = (double)g_cover.begin()->second.counter;
    j["steps"] = (double)g_steps; j["step_effects"] = (double)g_stepFx; j["spawn_failed"] = (double)g_spawnFail;
    j["jumps"] = (double)g_jumps; j["landings"] = (double)g_lands; j["rolls"] = (double)g_rolls;
    j["squad_steps"] = (double)g_sqSteps; j["squad_step_effects"] = (double)g_sqFx;
    j["empty_creates"] = (double)g_emptyFx; j["squad_empty_steps"] = (double)g_sqEmpty; j["count_empty"] = g_countEmpty;   // Squad7 2026-12-08
    { Json sj = Json::Object(); for (auto& kv : g_sqJoint) { char b[32]; _snprintf_s(b, _TRUNCATE, "%p:%d", kv.first.first, kv.first.second); sj[b] = (double)kv.second; } j["squad_joints"] = sj; }
    { Json mp = Json::Object(); for (auto& kv : g_matPair) { char k[32]; _snprintf_s(k, _TRUNCATE, "%d/%d", kv.first.first, kv.first.second); mp[k] = (double)kv.second; } j["step_mat_pairs"] = mp; }   // Squad7 2026-12-08
    j["prints"] = (double)g_prints; j["knockdowns"] = (double)g_downs; j["other_floor_steps"] = (double)g_otherFloor;
    { Json fm = Json::Object(); for (auto& kv : g_rawSeen) { char b[16]; _snprintf_s(b, _TRUNCATE, "%d", kv.first); fm[b] = (double)kv.second; } j["step_floor_materials"] = fm; }
    { Json ss = Json::Object(); for (auto& kv : g_sets) ss[kv.first.c_str()] = (double)kv.second; j["sets"] = ss; }
    { Json su = Json::Object(); for (auto& kv : g_sqUnit) { char b[24]; _snprintf_s(b, _TRUNCATE, "%p", kv.first); su[b] = (double)kv.second; } j["squad_units"] = su; }
    j["floor_file"] = g_floor.nx != 0; j["prints_on"] = g_printsOn;
    j["layer_writes"] = (double)g_layerWrites; j["vtables"] = (double)g_vtOrig.size();
    // Steps3: your IK foot rule (ik_raw = IK edges seen, plants / lifts = confirmed and spawned, lp2_contacts_you = LP2's
    // timer contacts for you while the rule runs: sound only)
    j["ik_on"] = g_ikOn; j["ik_settle"] = (double)g_ikSettle; j["ik_late"] = (double)g_ikLate; j["ik_log"] = (double)g_ikLog;
        j["ik_snap_on"] = g_ikSnapOn; j["ik_snaps"] = (double)g_ikSnaps; j["ik_snap_edges"] = (double)g_ikSnapEdges; j["ik_land_feet"] = (double)g_ikLandFeet; j["ik_snap_turns"] = (double)g_ikSnapTurns; j["ik_drop_landings"] = (double)g_ikDropLands; j["ik_fall_cm"] = (double)g_ikFall;   // Steps3 round 2 j["ik_vtables"] = (double)g_vt236.size();
    j["ik_calls"] = (double)g_ikCalls; j["ik_raw"] = (double)g_ikRaw; j["ik_plants"] = (double)g_ikPlants; j["ik_lifts"] = (double)g_ikLifts;
    j["ik_miss"] = (double)g_ikMiss; j["ik_lift_not0"] = (double)g_ikNot0; j["lp2_contacts_you"] = (double)g_youLp2;
    { Json Lp1TengLandStatus(); j["teng_landing"] = Lp1TengLandStatus(); }   // Steps3: lp1_tengland.cpp (T-ENG pickup landings)
    { Json il = Json::Array(); AcquireSRWLockExclusive(&g_ikLock); for (auto& s : g_ikLast) il.push(Json(s)); ReleaseSRWLockExclusive(&g_ikLock); j["ik_last"] = il; }
    return j;
}
}  // namespace door
