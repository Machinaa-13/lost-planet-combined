// LP1 effects at run time (Flake, 2026-11-04). notes\engine\effects.md "LP1 effects in LP2 (Flake)".
// work\lp1-port\lp1_effects.py converts a stage's LP1 effect sets (rScrList mType 3 / 4) into LP2 effect lists
// (lpc\fx\<stage>\*.efl) and writes lpc\fx\<stage>\fx.txt. Here, on the mission stage load, every listed set is loaded
// (getResource rEffectList) and spawned as one uPlanetEffectVFR at the world origin (FUN_008424a0; the elements carry
// LP1's world positions). Each frame:
//   scenery sets: an element group (bit in the element's groupMask) runs only while the camera is within LP1's cull
//                 distance (ScrList mPara1, + the group's radius; mPara3 bit 0 = horizontal distance) -> unit +0x1A8;
//   core sets:    LP1's 11 weather tiles follow the camera (position + yaw; LP1 0x00905050); a tile emits only while
//                 none of its box corners is in an LP1 zone with weather off (fx.txt "zone" lines, LP1 0x009042C0);
//                 every unit gets LP1's zone wind (SUCCESS 8) as its mWindForceVec (+0x200).
// While a stage has converted effects, 1-08's own LP2 weather (uPlanetEffectVFRWeather) stays hidden (lp1_weather.cpp).
// [LP1Test] Effects=1 (default) on, 0 off. Door: fx status | fx on | fx off | fx reload | fx spawn <efl> [x y z]
#include "../door/door_internal.h"
#include "../lpc.h"
#include "mission.h"
#include "../dev/freecam.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace {

using u8 = uint8_t;
using GetResource_t = void*(__fastcall*)(void* self, void* edx, void* dti, const char* path, uint32_t flags);
using Spawn_t = u8*(__thiscall*)(void* mgr, void* efl, const float* pos, const float* rot, uint32_t p4, float loopFrame);
using Kill_t = void(__thiscall*)(void* unit);

constexpr uintptr_t kGetResource = 0x0049FE10;     // sResource::getResource(dti, path, flags)
constexpr uintptr_t kResMgr = 0x018D0CCC;          // g_sPlanetResource
constexpr uintptr_t kEflGetDTI = 0x0067FA10;       // rEffectList::getDTI: mov eax, &DTI; ret
constexpr uintptr_t kTexGetDTI = 0x00544790;       // rTexture::getDTI
constexpr uintptr_t kEanGetDTI = 0x00756080;       // rEffectAnim::getDTI
constexpr uintptr_t kSpawn = 0x008424A0;           // sPlanetEffectVFR: create uPlanetEffectVFR(efl, pos, euler, ?, loopFrame), RET 0x14
constexpr uintptr_t kEffectMgr = 0x018DE7F0;       // g_sPlanetEffectVFR
constexpr int kEffectLine = 0x30;                  // move line the spawn registers on
constexpr int kOffPos = 0x30, kOffQuat = 0x40, kOffGroup = 0x1A8, kOffWind = 0x200;   // uPlanetEffectVFR mWindForceVec

struct Group { float x, y, z, r; };
struct Tile { float ox, oy, oz, half; };
struct Set {
    std::string efl;
    bool core = false;
    float cull = 0;
    int prewarm = 0, flags = 0;
    std::vector<Group> groups;
    std::vector<Tile> tiles;
    void* res = nullptr;
    u8* unit = nullptr;
    unsigned bits = ~0u;
    int tries = 0;
    unsigned retryAt = 0;
    std::vector<int> coreEl;                 // core: element index -> tile
    std::vector<float> local;                // core: each element instance's emitter offset (x, y, z), read at spawn
    std::vector<double> offSince;            // core: per tile, when it last wanted to be off (0 = on)
    std::vector<bool> tileOn;
    bool muted = false;                      // door "fx solo <name>": the other sets are removed (diagnosis)
    std::vector<int> elSolo;                 // door "fx solo <name>:i,j-k": only these core elements emit (diagnosis)
};
struct Zone { int prio; float y0, y1; unsigned mask; bool on; float wind, wd[3]; float x[4], z[4]; };

std::vector<Set> g_sets;
struct Res { std::string cls, path; void* res = nullptr; };
std::vector<Res> g_res;   // textures / anims the effect lists use: LP2 asks for them cache-only (0x80), so we load them
std::vector<Zone> g_zones;
struct Ground { float x0 = 0, z0 = 0, cell = 0; int nx = 0, nz = 0; std::vector<float> h; } g_ground;   // ground.bin

float GroundAt(float x, float z) {   // highest walkable surface in the cell, -1e9 = none
    if (g_ground.h.empty()) return -1e9f;
    int i = (int)((x - g_ground.x0) / g_ground.cell + 0.5f), j = (int)((z - g_ground.z0) / g_ground.cell + 0.5f);
    if (i < 0 || j < 0 || i >= g_ground.nx || j >= g_ground.nz) return -1e9f;
    return g_ground.h[(size_t)j * g_ground.nx + i];
}

void LoadGround(const std::string& stage) {
    g_ground = Ground();
    std::wstring file = g_gameDir + L"\\nativePC\\lpc\\fx\\" + std::wstring(stage.begin(), stage.end()) + L"\\ground.bin";
    FILE* f = _wfopen(file.c_str(), L"rb");
    if (!f) return;
    char magic[4];
    if (fread(magic, 1, 4, f) == 4 && !memcmp(magic, "GRD1", 4) && fread(&g_ground.x0, 4, 3, f) == 3 && fread(&g_ground.nx, 4, 2, f) == 2 &&
        g_ground.nx > 0 && g_ground.nz > 0 && g_ground.nx * (size_t)g_ground.nz < 16u << 20) {
        g_ground.h.resize((size_t)g_ground.nx * g_ground.nz);
        if (fread(g_ground.h.data(), 4, g_ground.h.size(), f) != g_ground.h.size()) g_ground.h.clear();
    }
    fclose(f);
}
std::string g_stage;
int g_enabled = -1;      // [LP1Test] Effects
bool g_active = false;   // a stage with converted effects is loaded and on
unsigned g_frame = 0;
float g_wind[3];         // LP1 zone wind at the camera

void Ini() {
    if (g_enabled < 0) g_enabled = GetPrivateProfileIntW(L"LP1Test", L"Effects", 1, (g_gameDir + L"\\LPC.ini").c_str());
}

void* DtiFrom(uintptr_t getDti) {
    __try {
        const u8* p = (const u8*)getDti;
        return p[0] == 0xB8 ? *(void**)(p + 1) : nullptr;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return nullptr; }
}

// A missing file is a fatal error in LP2's loader ("Failed open file"), so check first.
bool FileThere(const char* path, const wchar_t* ext) {
    std::string p(path);
    std::wstring w = g_gameDir + L"\\nativePC\\" + std::wstring(p.begin(), p.end()) + ext;
    return GetFileAttributesW(w.c_str()) != INVALID_FILE_ATTRIBUTES;
}

void* LoadRes(uintptr_t getDti, const char* path) {
    const wchar_t* ext = getDti == kTexGetDTI ? L".tex" : getDti == kEanGetDTI ? L".ean" : L".efl";
    // everything but archive effect paths must exist as a loose file
    if ((_strnicmp(path, "effect\\", 7) || strchr(path, '.')) && !FileThere(path, ext)) { Log("lp1 fx: missing %s%ls (not loaded)", path, ext); return nullptr; }
    void* dti = DtiFrom(getDti);
    void* mgr = *(void**)kResMgr;
    if (!dti || !mgr) return nullptr;
    __try { return ((GetResource_t)kGetResource)(mgr, nullptr, dti, path, 1); }
    __except (EXCEPTION_EXECUTE_HANDLER) { return nullptr; }
}
void* LoadEfl(const char* path) { return LoadRes(kEflGetDTI, path); }

void LoadDeps() {   // once per stage load; references are kept (the files stay cached; a few MB)
    int ok = 0;
    for (Res& r : g_res) {
        if (r.res) { ok++; continue; }
        r.res = LoadRes(r.cls == "rTexture" ? kTexGetDTI : kEanGetDTI, r.path.c_str());
        if (r.res) ok++; else Log("lp1 fx: %s %s did not load", r.cls.c_str(), r.path.c_str());
    }
    Log("lp1 fx: %d / %zu textures + anims loaded", ok, g_res.size());
}

u8* Spawn(void* efl, const float pos[3], int loop) {
    void* mgr = *(void**)kEffectMgr;
    if (!mgr || !efl) return nullptr;
    float p[4] = {pos[0], pos[1], pos[2], 0}, r[4] = {0, 0, 0, 0};
    __try { return ((Spawn_t)kSpawn)(mgr, efl, p, r, 0, (float)loop); }
    __except (EXCEPTION_EXECUTE_HANDLER) { return nullptr; }
}

bool UnitAlive(u8* unit) {  // still on its move line (the area may have freed it)
    if (!unit) return false;
    __try {
        u8* su = *(u8**)0x018D0CD0;  // g_sPlanetUnit: move lines at +0x20, 0x18 each, first unit +0xC, next unit +0xC
        if (!su) return false;
        for (u8* u = *(u8**)(su + 0x20 + kEffectLine * 0x18 + 0xC); u; u = *(u8**)(u + 0xC))
            if (u == unit) return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    return false;
}

void Kill(u8* unit) {
    if (!UnitAlive(unit)) return;
    __try { ((Kill_t)(*(void***)unit)[12])(unit); } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

bool Camera(float pos[3], float yaw[2]) {   // yaw: unit (sin, cos) of the horizontal look direction
    if (FreeCamOn()) {   // the free camera overwrites the game camera after the game's own update; reading the camera
                         // object here alternated between the two views frame to frame -> weather tiles jumped (flicker)
        FreeCamPose fp = FreeCamGetPose();
        pos[0] = fp.pos[0]; pos[1] = fp.pos[1]; pos[2] = fp.pos[2];
        float dx = fp.target[0] - fp.pos[0], dz = fp.target[2] - fp.pos[2], l = sqrtf(dx * dx + dz * dz);
        if (!(l > 1e-3f)) { yaw[0] = 0; yaw[1] = 1; } else { yaw[0] = dx / l; yaw[1] = dz / l; }
        return true;
    }
    __try {
        u8* cam = *(u8**)0x018D0CDC;                       // g_sCamera
        u8* uc = cam ? *(u8**)(cam + 0x30 + 4) : nullptr;  // viewport 0 camera
        if (!uc) return false;
        float* p = (float*)(uc + 0x40);
        float* t = (float*)(uc + 0x60);
        pos[0] = p[0]; pos[1] = p[1]; pos[2] = p[2];
        float dx = t[0] - p[0], dz = t[2] - p[2], l = sqrtf(dx * dx + dz * dz);
        if (!(l > 1e-3f)) { yaw[0] = 0; yaw[1] = 1; }
        else { yaw[0] = dx / l; yaw[1] = dz / l; }
        return pos[0] == pos[0];
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// ---- LP1 weather zones (same file and rules as lp1_weather.cpp)
bool InQuad(const Zone& z, float x, float zz) {
    int pos = 0, neg = 0;
    for (int i = 0; i < 4; i++) {
        int j = (i + 1) & 3;
        float c = (z.x[j] - z.x[i]) * (zz - z.z[i]) - (z.z[j] - z.z[i]) * (x - z.x[i]);
        if (c > 0) pos++; else if (c < 0) neg++;
    }
    return !(pos && neg);
}
// LP1 SceneBox: per field, the most specific (lowest PRIORITY) zone whose SUCCESS mask sets it (2 weather, 8 wind)
const Zone* ZoneFor(float x, float y, float z, unsigned mask) {
    const Zone* best = nullptr;
    for (const Zone& q : g_zones)
        if ((q.mask & mask) && y >= q.y0 - 100.f && y <= q.y1 + 100.f && InQuad(q, x, z) && (!best || q.prio < best->prio)) best = &q;
    return best;
}
bool WeatherAt(float x, float y, float z) { const Zone* q = ZoneFor(x, y, z, 2); return q && q->on; }

void LoadList(const std::string& stage) {
    g_sets.clear();
    g_res.clear();
    g_zones.clear();
    std::wstring file = g_gameDir + L"\\nativePC\\lpc\\fx\\" + std::wstring(stage.begin(), stage.end()) + L"\\fx.txt";
    FILE* f = _wfopen(file.c_str(), L"rb");
    if (!f) { Log("lp1 fx: %s: no lpc\\fx\\%s\\fx.txt (run lp1_effects.py --stage %s)", stage.c_str(), stage.c_str(), stage.c_str()); return; }
    char line[512];
    while (fgets(line, sizeof(line), f)) {
        char a[260] = {}, b[32] = {};
        Set s; Group g; Tile t; int bit = 0;
        Zone zn{}; int on = 0;
        if (sscanf_s(line, "zone %d %f %f %u %d %f %f %f %f %f %f %f %f %f %f %f %f", &zn.prio, &zn.y0, &zn.y1, &zn.mask, &on,
                     &zn.wind, &zn.wd[0], &zn.wd[1], &zn.wd[2], &zn.x[0], &zn.z[0], &zn.x[1], &zn.z[1], &zn.x[2], &zn.z[2],
                     &zn.x[3], &zn.z[3]) == 17) {
            zn.on = on != 0; g_zones.push_back(zn);
        } else if (sscanf_s(line, "res %31s %259s", b, (unsigned)sizeof(b), a, (unsigned)sizeof(a)) == 2) {
            Res r; r.cls = b; r.path = a; g_res.push_back(r);
        } else if (sscanf_s(line, "set %259s %31s %f %d %d", a, (unsigned)sizeof(a), b, (unsigned)sizeof(b), &s.cull, &s.prewarm, &s.flags) == 5) {
            s.efl = a; s.core = !_stricmp(b, "core"); g_sets.push_back(s);
        } else if (!g_sets.empty() && sscanf_s(line, "group %d %f %f %f %f", &bit, &g.x, &g.y, &g.z, &g.r) == 5) {
            if (bit >= 0 && bit < 32) { g_sets.back().groups.resize((std::max<size_t>)(g_sets.back().groups.size(), bit + 1)); g_sets.back().groups[bit] = g; }
        } else if (!g_sets.empty() && sscanf_s(line, "core_el %d %d %f %f %f", &bit, &on, &g.x, &g.y, &g.z) == 5) {
            Set& cs = g_sets.back();   // element bit -> tile on, its converted offset (x, y, z) in the camera frame
            if (bit >= 0 && bit < 4096) {
                cs.coreEl.resize((std::max<size_t>)(cs.coreEl.size(), bit + 1), 0); cs.coreEl[bit] = on;
                cs.local.resize(3 * cs.coreEl.size(), 0.f);
                cs.local[3 * bit] = g.x; cs.local[3 * bit + 1] = g.y; cs.local[3 * bit + 2] = g.z;
            }
        } else if (!g_sets.empty() && sscanf_s(line, "tile %d %f %f %f %f", &bit, &t.ox, &t.oy, &t.oz, &t.half) == 5) {
            if (bit >= 0 && bit < 32) { g_sets.back().tiles.resize((std::max<size_t>)(g_sets.back().tiles.size(), bit + 1)); g_sets.back().tiles[bit] = t; }
        }
    }
    fclose(f);
    Log("lp1 fx: %s: %zu effect sets listed", stage.c_str(), g_sets.size());
}

bool SpawnSet(Set& s) {
    if (!s.res) s.res = LoadEfl(s.efl.c_str());
    float origin[3] = {0, 0, 0};
    s.unit = s.res ? Spawn(s.res, origin, s.prewarm > 0 ? s.prewarm : 1) : nullptr;
    s.bits = ~0u;
    if (s.tries++ < 2)
        Log("lp1 fx: %s %s -> res %p unit %p", s.core ? "core" : "set", s.efl.c_str(), s.res, s.unit);
    return s.unit != nullptr;
}

void KillAll() {
    for (Set& s : g_sets) { Kill(s.unit); s.unit = nullptr; }
}

// Which element groups should run now (bit k = group / tile k). 0 = none: the unit is removed (an LP2 effect with no
// active element finishes itself) and spawned again, pre-warmed, when a group comes back in range.
unsigned WantBits(const Set& s, const float cam[3], const float yaw[2]) {
    unsigned bits = 0;
    if (s.core) {
        // LP1 also stops a tile when the ray from the camera to it hits collision. Approximations: indoors (the camera's
        // own zone says weather off) no tile runs. (ground.bin is loaded for a finer test later.)
        if (!WeatherAt(cam[0], cam[1], cam[2])) return 0;
        for (size_t k = 0; k < s.tiles.size(); k++) {
            const Tile& t = s.tiles[k];
            float cx = cam[0] + t.ox * yaw[1] + t.oz * yaw[0], cz = cam[2] - t.ox * yaw[0] + t.oz * yaw[1], cy = cam[1] + t.oy;
            bool on = true;   // (cy > GroundAt(cx, cz) tested: it switched s104's start blizzard off; LP1's ray is from the camera)
            for (int c = 0; c < 8 && on; c++)
                on = WeatherAt(cx + ((c & 1) ? t.half : -t.half), cy + ((c & 2) ? t.half : -t.half), cz + ((c & 4) ? t.half : -t.half));
            if (on) bits |= 1u << k;
        }
    } else {
        for (size_t k = 0; k < s.groups.size(); k++) {
            const Group& g = s.groups[k];
            if (s.cull <= 0) { bits |= 1u << k; continue; }
            float dx = cam[0] - g.x, dy = (s.flags & 1) ? 0.f : cam[1] - g.y, dz = cam[2] - g.z;
            float lim = s.cull + g.r;
            if (dx * dx + dy * dy + dz * dz <= lim * lim) bits |= 1u << k;
        }
    }
    return bits;
}

void FrameSet(Set& s, const float cam[3], const float yaw[2], double now) {
    if (s.muted) { if (s.unit) { Kill(s.unit); s.unit = nullptr; } return; }
    unsigned want = WantBits(s, cam, yaw);
    if (s.unit && !UnitAlive(s.unit)) s.unit = nullptr;
    if (s.core) {
        // tiles switch on at once and off only after 0.5 s (no flicker at zone edges); the unit itself always stays
        // (no active element would end it), an off tile's emitters are parked far below the stage instead
        size_t nt = s.tiles.size();
        s.offSince.resize(nt, 0.0); s.tileOn.resize(nt, true);
        unsigned on = 0;
        for (size_t k = 0; k < nt; k++) {
            if (want & (1u << k)) { s.offSince[k] = 0; s.tileOn[k] = true; }
            else if (s.offSince[k] == 0) s.offSince[k] = now;
            else if (now - s.offSince[k] > 0.5) s.tileOn[k] = false;
            if (s.tileOn[k]) on |= 1u << k;
        }
        if (!s.unit) {
            if (!on || g_frame < s.retryAt) return;
            s.retryAt = g_frame + 30;
            if (!SpawnSet(s)) return;
        }
        // Move the emitters by writing the element's common-block position in the loaded effect list (rEffectList
        // +0x64 = body; record i = 4 u32 (offset << 8 | kind), [0] = common block, position +0x30). Writing the element
        // instances (+0x30) instead made the drawn layer alternate between two positions frame to frame (LP2 rebuilds
        // the instance emitter from the common block), i.e. the weather flicker.
        __try {
            u8* body = *(u8**)((u8*)s.res + 0x64);
            for (size_t i = 0; body && 3 * i + 2 < s.local.size(); i++) {
                int k = i < s.coreEl.size() ? s.coreEl[i] : 0;
                float* q = (float*)(body + (*(uint32_t*)(body + i * 16) >> 8) + 0x30);
                float lx = s.local[3 * i], ly = s.local[3 * i + 1], lz = s.local[3 * i + 2];
                bool elOk = s.elSolo.empty() || std::find(s.elSolo.begin(), s.elSolo.end(), (int)i) != s.elSolo.end();
                if (elOk && k < (int)nt && s.tileOn[k]) {   // camera frame: +Z = horizontal look direction
                    q[0] = cam[0] + lx * yaw[1] + lz * yaw[0];
                    q[1] = cam[1] + ly;
                    q[2] = cam[2] - lx * yaw[0] + lz * yaw[1];
                } else { q[0] = cam[0]; q[1] = -1.0e7f; q[2] = cam[2]; }
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {}
        if (s.bits != ~0u) { *(unsigned*)(s.unit + kOffGroup) = ~0u; s.bits = ~0u; }
    } else {
        if (!want) {                          // nothing in range: no unit
            if (s.unit) { Kill(s.unit); s.unit = nullptr; }
            s.bits = 0;
            return;
        }
        if (!s.unit) {
            if (g_frame < s.retryAt) return;
            s.retryAt = g_frame + 30;         // at most twice a second
            if (!SpawnSet(s)) return;
        }
        if (want != s.bits) { *(unsigned*)(s.unit + kOffGroup) = want; s.bits = want; }
    }
    // LP1 unit wind = zone wind force x direction (cm per tick); LP2 adds mWindForceVec x coef
    float* w = (float*)(s.unit + kOffWind);
    w[0] = g_wind[0]; w[1] = g_wind[1]; w[2] = g_wind[2];
}


// ---- LP1 snow under the feet (milestone b; LP1 0x00715A80 foot plants -> 0x0067ECE0 sl_HM\hm__00 by material)
struct SnowTri { float v[9]; unsigned mat; };
std::vector<SnowTri> g_snow;
std::vector<std::vector<int>> g_snowGrid;
float g_snowX0, g_snowZ0; int g_snowNx, g_snowNz;
const float kSnowCell = 400.f;
void* g_footRes[2];                 // foot_snow, foot_deepsnow
float g_lastFoot[3]; bool g_haveFoot; float g_stepAcc; int g_stepSide; double g_lastStepAt;
int g_steps[2];

void LoadSnow(const std::string& stage) {
    g_snow.clear(); g_snowGrid.clear(); g_footRes[0] = g_footRes[1] = nullptr; g_haveFoot = false;
    std::wstring file = g_gameDir + L"\\nativePC\\lpc\\fx\\" + std::wstring(stage.begin(), stage.end()) + L"\\snow.bin";
    FILE* f = _wfopen(file.c_str(), L"rb");
    if (!f) return;
    char magic[4]; unsigned n = 0;
    if (fread(magic, 1, 4, f) == 4 && !memcmp(magic, "SNW1", 4) && fread(&n, 4, 1, f) == 1 && n < 1000000) {
        g_snow.resize(n);
        if (fread(g_snow.data(), sizeof(SnowTri), n, f) != n) g_snow.clear();
    }
    fclose(f);
    if (g_snow.empty()) return;
    float x0 = 1e30f, z0 = 1e30f, x1 = -1e30f, z1 = -1e30f;
    for (auto& t : g_snow) for (int k = 0; k < 3; k++) { x0 = (std::min)(x0, t.v[3 * k]); x1 = (std::max)(x1, t.v[3 * k]); z0 = (std::min)(z0, t.v[3 * k + 2]); z1 = (std::max)(z1, t.v[3 * k + 2]); }
    g_snowX0 = x0; g_snowZ0 = z0;
    g_snowNx = (int)((x1 - x0) / kSnowCell) + 1; g_snowNz = (int)((z1 - z0) / kSnowCell) + 1;
    if ((size_t)g_snowNx * g_snowNz > 4000000) { g_snow.clear(); return; }
    g_snowGrid.assign((size_t)g_snowNx * g_snowNz, {});
    for (int i = 0; i < (int)g_snow.size(); i++) {
        const auto& t = g_snow[i];
        float a = (std::min)({t.v[0], t.v[3], t.v[6]}), b = (std::max)({t.v[0], t.v[3], t.v[6]});
        float c = (std::min)({t.v[2], t.v[5], t.v[8]}), d = (std::max)({t.v[2], t.v[5], t.v[8]});
        for (int gz = (int)((c - z0) / kSnowCell); gz <= (int)((d - z0) / kSnowCell) && gz < g_snowNz; gz++)
            for (int gx = (int)((a - x0) / kSnowCell); gx <= (int)((b - x0) / kSnowCell) && gx < g_snowNx; gx++)
                g_snowGrid[(size_t)gz * g_snowNx + gx].push_back(i);
    }
    Log("lp1 fx: %s: %zu snow triangles under the feet", stage.c_str(), g_snow.size());
}

// LP1 ground material at a foot position: -1 none, 0 snow, 1 deep snow (Havok material 1)
int SnowAt(const float p[3]) {
    if (g_snow.empty()) return -1;
    int gx = (int)((p[0] - g_snowX0) / kSnowCell), gz = (int)((p[2] - g_snowZ0) / kSnowCell);
    if (gx < 0 || gz < 0 || gx >= g_snowNx || gz >= g_snowNz) return -1;
    int best = -1; float bestDy = 1e9f;
    for (int i : g_snowGrid[(size_t)gz * g_snowNx + gx]) {
        const float* v = g_snow[i].v;
        float ux = v[3] - v[0], uz = v[5] - v[2], wx = v[6] - v[0], wz = v[8] - v[2];
        float det = ux * wz - uz * wx;
        if (fabsf(det) < 1e-3f) continue;
        float dx = p[0] - v[0], dz = p[2] - v[2];
        float s = (dx * wz - dz * wx) / det, t = (ux * dz - uz * dx) / det;
        if (s < 0 || t < 0 || s + t > 1) continue;
        float y = v[1] + s * (v[4] - v[1]) + t * (v[7] - v[1]);
        float dy = fabsf(y - p[1]);
        if (dy < 60.f && dy < bestDy) { bestDy = dy; best = (int)g_snow[i].mat; }
    }
    return best;
}

// LP1 spawns hm__00 at the planted foot on every step (0x00715A80); approximated by distance walked: a step every
// 80 cm (walk) / 125 cm (run), alternating feet 12 cm to the side.
void FootFrame(double now) {
    u8* pl = (u8*)Lp1MissionPlayer();
    if (!pl || g_snow.empty()) { g_haveFoot = false; return; }
    float p[3];
    __try { const float* q = (const float*)(pl + 0x30); p[0] = q[0]; p[1] = q[1]; p[2] = q[2]; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return; }
    if (!g_haveFoot) { memcpy(g_lastFoot, p, sizeof(p)); g_haveFoot = true; g_stepAcc = 0; return; }
    float dx = p[0] - g_lastFoot[0], dz = p[2] - g_lastFoot[2], dy = p[1] - g_lastFoot[1];
    float d = sqrtf(dx * dx + dz * dz);
    if (d > 300.f) { memcpy(g_lastFoot, p, sizeof(p)); return; }   // teleport / warp
    if (d < 0.5f) return;
    double dt = now - g_lastStepAt;
    float speed = dt > 0 ? (float)(g_stepAcc / (std::max)(dt, 0.001)) : 0.f;
    g_stepAcc += d;
    memcpy(g_lastFoot, p, sizeof(p));
    float stride = speed > 250.f ? 125.f : 80.f;
    if (g_stepAcc < stride || fabsf(dy) > 30.f) return;             // airborne / falling: no step
    g_stepAcc = 0; g_lastStepAt = now;
    int m = SnowAt(p);
    if (m < 0) return;
    if (!g_footRes[m]) g_footRes[m] = LoadEfl(m ? "lpc\\fx\\unit\\foot_deepsnow" : "lpc\\fx\\unit\\foot_snow");
    if (!g_footRes[m]) return;
    float side = (g_stepSide ^= 1) ? 12.f : -12.f;
    float fx = p[0] + (dz / d) * side, fz = p[2] - (dx / d) * side;
    float at[3] = {fx, p[1], fz};
    if (Spawn(g_footRes[m], at, 0)) g_steps[m]++;
}

void OnLoad(const char* stage) {
    Ini();
    KillAll();
    g_stage = stage ? stage : "";
    g_active = false;
    if (!g_enabled || g_stage.empty()) return;
    LoadList(g_stage);
    LoadGround(g_stage);
    LoadSnow(g_stage);
    {   // the foot-puff effects' textures / anims (lpc\fx\unit\fx.txt)
        std::wstring file = g_gameDir + L"\\nativePC\\lpc\\fx\\unit\\fx.txt";
        if (FILE* f = _wfopen(file.c_str(), L"rb")) {
            char line[512], a[260], b[32];
            while (fgets(line, sizeof(line), f))
                if (sscanf_s(line, "res %31s %259s", b, (unsigned)sizeof(b), a, (unsigned)sizeof(a)) == 2) { Res r; r.cls = b; r.path = a; g_res.push_back(r); }
            fclose(f);
        }
    }
    g_active = !g_sets.empty() || !g_snow.empty();   // units are spawned by the first frames (only the sets in range)
    if (g_active) LoadDeps();
}

void OnFrame(const char*, double now, float) {
    if (!g_active) return;
    g_frame++;
    float cam[3], yaw[2];
    if (!Camera(cam, yaw)) return;
    const Zone* wz = ZoneFor(cam[0], cam[1], cam[2], 8);
    for (int i = 0; i < 3; i++) g_wind[i] = wz ? wz->wind * wz->wd[i] : 0.f;
    for (Set& s : g_sets) FrameSet(s, cam, yaw, now);
    FootFrame(now);
}

void OnUnload(const char*) {
    // the area unload frees the units itself; only forget them (FrameSet re-checks the move line before every use)
    for (Set& s : g_sets) { s.unit = nullptr; s.res = nullptr; }
    for (Res& r : g_res) r.res = nullptr;
    g_active = false;
}

const Lp1StageHook kHook = {"fx", nullptr, OnLoad, OnFrame, nullptr, OnUnload};

}  // namespace

// lp1_weather.cpp: while converted LP1 effects run, 1-08's LP2 weather stays hidden (LP1 draws its own).
bool Lp1FxOwnsWeather() { return g_active && g_enabled > 0; }

// LP2 makes every uPlanetEffectVFR and all its particles from one 8 MB "EffectVFR" heap (FUN_0084CE10 at start-up,
// PUSH 0x800000 at 0x0084CE8A); a unit whose block doesn't fit dies at once. LP1's own weather alone needs more
// (core00 ~24K particles). Per-frame sprite vertices come from a 1 MB-per-context primitive buffer (0x0085630E,
// MOV [ESP+0x18], 0x100000); sprites past it are skipped. Both are raised here, at DLL load (before sPlanetMain).
// [LP1Test] FxHeapMB (default 32, 8 = LP2's), FxPrimMB (default 8, max 10, 1 = LP2's; x 12 render contexts).
static void PatchImm(uintptr_t at, uint32_t expect, uint32_t value, const char* what) {
    DWORD old;
    __try {
        if (*(uint32_t*)at != expect) { Log("lp1 fx: %s at 0x%08X is 0x%08X, not 0x%08X: not patched", what, (unsigned)at, *(uint32_t*)at, expect); return; }
        if (!VirtualProtect((void*)at, 4, PAGE_EXECUTE_READWRITE, &old)) return;
        *(uint32_t*)at = value;
        VirtualProtect((void*)at, 4, old, &old);
        FlushInstructionCache(GetCurrentProcess(), (void*)at, 4);
        Log("lp1 fx: %s 0x%X -> 0x%X", what, expect, value);
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

void Lp1FxInstall() {
    static bool done;
    if (done) return;
    done = true;
    Ini();
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    int heap = GetPrivateProfileIntW(L"LP1Test", L"FxHeapMB", 32, ini.c_str());
    int prim = GetPrivateProfileIntW(L"LP1Test", L"FxPrimMB", 8, ini.c_str());   // 4 MB overflowed with s104's weather: flakes dropped on alternate frames (flicker); 16 x 12 contexts fails to allocate
    if (heap > 8 && heap <= 64) PatchImm(0x0084CE8B, 0x00800000, (uint32_t)heap << 20, "EffectVFR heap");
    if (prim > 1 && prim <= 10) PatchImm(0x00856312, 0x00100000, (uint32_t)prim << 20, "primitive buffer per context");
    Lp1MissionAddHook(&kHook);
    Log("lp1 fx: %s ([LP1Test] Effects=%d; door 'fx')", g_enabled ? "on" : "off", g_enabled);
}

namespace door {

Json FxCommand(const std::vector<std::string>& args, const std::string& agent) {
    auto arg = [&](size_t i) { return i < args.size() ? args[i] : std::string(); };
    std::string sub = Lower(arg(0));
    if (sub.empty() || sub == "status") {
        Json j = Json::Object(); j["ok"] = true; j["stage"] = g_stage; j["active"] = g_active; j["enabled"] = g_enabled;
        Json a = Json::Array();
        for (const Set& s : g_sets) {
            char b[400];
            _snprintf_s(b, _TRUNCATE, "%s %s res %p unit %p alive %d bits %08X groups %zu tiles %zu", s.core ? "core" : "set",
                        s.efl.c_str(), s.res, s.unit, UnitAlive(s.unit) ? 1 : 0, s.bits, s.groups.size(), s.tiles.size());
            a.push(Json(b));
        }
        j["sets"] = a;
        j["snow_triangles"] = (double)g_snow.size();
        j["foot_puffs"] = (double)g_steps[0];
        j["foot_puffs_deep"] = (double)g_steps[1];
        float pp[3] = {0, 0, 0};
        if (u8* pl = (u8*)Lp1MissionPlayer()) { const float* q = (const float*)(pl + 0x30); pp[0] = q[0]; pp[1] = q[1]; pp[2] = q[2]; }
        j["ground_under_player"] = (double)SnowAt(pp);
        return j;
    }
    Job job;
    job.agent = agent; job.area = "fx"; job.kind = "fx"; job.target = sub;
    if (sub == "on" || sub == "off" || sub == "reload") {
        job.desc = "lp1 fx " + sub;
        job.apply = [sub](Applied& ap, std::string* why) {
            ap.oldv = g_active ? "on" : "off";
            if (sub == "off") { KillAll(); g_active = false; g_enabled = 0; }
            else { g_enabled = 1; std::string st = g_stage.empty() ? Lp1MissionStage() : g_stage; OnLoad(st.c_str()); }
            ap.newv = g_active ? "on" : "off";
            ap.watchSeconds = 3.0;
            return Step::Done;
        };
        return Submit(job);
    }
    if (sub == "solo") {    // fx solo <part of a set name> | all: keep only the matching sets (diagnosis)
        std::string want = Lower(arg(1)), els;
        size_t colon = want.find(':');
        if (colon != std::string::npos) { els = want.substr(colon + 1); want = want.substr(0, colon); }
        std::vector<int> list;   // "0,3,5-7"
        for (size_t p = 0; p < els.size();) {
            int a = atoi(els.c_str() + p), b = a;
            size_t q = els.find_first_of(",-", p);
            if (q != std::string::npos && els[q] == '-') { b = atoi(els.c_str() + q + 1); q = els.find(',', q); }
            for (int v = a; v <= b && v - a < 4096; v++) list.push_back(v);
            if (q == std::string::npos) break;
            p = q + 1;
        }
        job.desc = "lp1 fx solo " + want + (els.empty() ? "" : ":" + els);
        job.apply = [want, list](Applied& ap, std::string* why) {
            int n = 0;
            for (Set& s : g_sets) {
                s.muted = !(want.empty() || want == "all" || Lower(s.efl).find(want) != std::string::npos);
                s.elSolo = s.muted ? std::vector<int>() : list;
                n += !s.muted;
            }
            ap.newv = std::to_string(n) + " sets on";
            return Step::Done;
        };
        return Submit(job);
    }
    if (sub == "spawn") {   // test: fx spawn <efl> [x y z]
        std::string efl = arg(1);
        float p[3] = {(float)atof(arg(2).c_str()), (float)atof(arg(3).c_str()), (float)atof(arg(4).c_str())};
        job.desc = "lp1 fx spawn " + efl;
        job.apply = [efl, p](Applied& ap, std::string* why) {
            if (g_res.empty()) {   // [LP1Test] Effects=0: the stage list wasn't read; its textures / anims are needed
                std::string st = Lp1MissionStage();
                if (!st.empty()) { g_stage = st; LoadList(st); }
            }
            LoadDeps();
            void* r = LoadEfl(efl.c_str());
            u8* u = r ? Spawn(r, p, 30) : nullptr;
            char b[96]; _snprintf_s(b, _TRUNCATE, "res %p unit %p", r, u);
            ap.newv = b;
            if (!u) { *why = std::string("spawn failed: ") + b; return Step::Failed; }
            ap.undo = [u](std::string*) { Kill(u); return true; };
            return Step::Done;
        };
        return Submit(job);
    }
    Json e = Json::Object(); e["ok"] = false; e["error"] = "fx status | on | off | reload | spawn <efl> [x y z]";
    return e;
}

}  // namespace door
