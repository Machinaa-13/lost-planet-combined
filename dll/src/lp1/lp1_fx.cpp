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
#include "lp1_demo.h"       // Room1 2026-12-24: Lp1DemoNow
#include "../dev/freecam.h"
#include "../lp2_locks.h"   // Hang 2026-11-25: Lp2LockSnap / Lp2LockFault
#include <algorithm>
#include <intrin.h>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>
#include <map>     // Flake2 2026-11-06: fx keys
#include <tuple>
#include <iterator>
#include <unordered_map>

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
constexpr uintptr_t kModGetDTI = 0x00545A60;       // rModel::getDTI (Puff 2026-11-24: LP1 type-5 effect models)
uintptr_t ResGetDti(const std::string& cls) { return cls == "rTexture" ? kTexGetDTI : cls == "rModel" ? kModGetDTI : kEanGetDTI; }   // Puff 2026-11-24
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
    int tries = 0, deaths = 0;   // spawns / units that ended on their own (fx status)
    bool ended = false;          // Map104: ended by itself in this area instance (not an area exit): LP1 has it once
    unsigned retryAt = 0;
    std::vector<int> coreEl;                 // core: element index -> tile
    std::vector<float> local;                // core: each element instance's emitter offset (x, y, z), read at spawn
    std::vector<double> offSince;            // core: per tile, when it last wanted to be off (0 = on)
    std::vector<bool> tileOn;
    bool muted = false;                      // door "fx solo <name>": the other sets are removed (diagnosis)
    std::vector<float> push;                 // door "fx test push <cm> <elements>": emitter pushed away from the camera (draw order test)
    std::vector<int> elSolo;                 // door "fx solo <name>:i,j-k": only these core elements emit (diagnosis)
    bool cullDone = false;                   // Flake3 2026-11-07: element outdoor flags computed (g_cullFlags row = set index)
};
struct Zone { int prio; float y0, y1; unsigned mask; bool on; float wind, wd[3]; float x[4], z[4]; };

std::vector<Set> g_sets;
int g_nWeatherZones;   // Flake3 2026-11-07: zones in fx.txt that set the weather (SUCCESS bit 2)

// ---- Flake3 2026-11-07: LP1 snow stays out of interiors (Chris: "effects like snow shouldn't be inside the warehouse").
// LP1 keeps its weather out by two rules only (notes\engine\effects.md "Snow indoors (Flake3)"): a core weather tile
// (uPlanetEffectWeather::tick 0x009042C0) emits only while its centre and corners are in zones with weather on and the
// segment camera -> tile centre hits no collision; scenery sets (uPlanetEffectField 0x00901E50) only have their distance
// cull. Particles that leave an outdoor emitter are never tested again: in LP1 they drift through walls too, but LP1's
// interiors are closed and its winds weak, so nothing reaches inside. Ours reach the s104 warehouse (and 1-08's LP2
// weather fills Mission 2's tunnels), so every SPRITE born from an outdoor emitter is tested at draw time against
// Lumen3's inside/outside grid (lpc\<stage>\env\interior.bin, lp1_interior.py; 0 = open sky .. 1 = deep inside, by
// height) AND LP1's own weather zones (only where LP1 says "weather off", so snow under cliff overhangs that LP1's zones
// leave on stays): faded out between FxIndoorFadeLo and FxIndoorFadeHi (no popping at doorways), dropped above. Emitters that
// are themselves inside (s104's hall dust and lamps, all of s111 / s223) are never touched. [LP1Test] FxIndoorCull=1.
struct Indoor {
    float cell = 0, x0 = 0, z0 = 0; int nx = 0, nz = 0; std::vector<uint32_t> first; std::vector<float> ey; std::vector<uint8_t> ew;
    std::vector<Zone> zones;   // LP1 SceneBox zones that set the weather (SUCCESS bit 2), from fx.txt or fx\<stage>\zones.txt
};
int g_stageCore = -1;          // the stage's LP1 core weather: 1 there is one, 0 LP1 has no falling snow there (s121), -1 unknown
Indoor* volatile g_indoor;                  // read by the draw workers; replaced on a stage load
std::vector<Indoor*> g_indoorOld;           // retired grids (freed two loads later: no worker still reads them)
int g_cullOn = -1;                          // [LP1Test] FxIndoorCull
float g_cullLo = 0.30f, g_cullHi = 0.70f;   // [LP1Test] FxIndoorFadeLo / FxIndoorFadeHi (percent in the ini)
constexpr int kCullUnits = 48, kCullEls = 4096;
struct CullUnit { uintptr_t base, end; int row; };      // row -1 = every element (1-08's LP2 weather)
CullUnit g_cullTab[2][kCullUnits]; volatile LONG g_cullTabN[2], g_cullCur;   // double-buffered for the workers
uint8_t g_cullFlags[kCullUnits][kCullEls];  // row = set index: 1 = element emits outdoors (its sprites are tested)
volatile LONG g_cullFaded, g_cullDropped, g_cullLp2Units; LONG g_cullTested;
volatile float g_cullSample[2][4];          // last tested sprite (x, y, z, weight): [0] our sets, [1] LP2 weather

// ---- Flicker2 2026-11-24: LP1's sprite depth offset (s104 whole-frame flashes while turning, flicker_s104 point 0).
// LP1 and LP2 both pull a sprite toward the camera for the depth test only (element draw +0x0C, a signed 16-bit cm value
// in every vertex at +0x14; LP1's ESL +0x74 is converted 1:1). LP2's vertex shader moves the point by the full amount
// along the view axis and projects that (LP2 sa\DX11 package "BINORMAL int" prim VS: z/w of pos - fViewI[2] * bias), so
// every sprite nearer than |bias| + near clip gets z < 0 and is clipped as a whole. LP1's shader (XfPrim, constant
// ZofsTrans = projection column 2, set in 0x00457030) adds the first-order term ofs * (P22 + P32) / w to clip z instead:
// the same shift far away, much less near the eye, never clipped beyond ~1 m. s104's camera weather (core00) carries
// LP1 haze sprites with -500 cm around the camera: LP2 clipped every haze puff within 5 m, and puffs at that edge
// popped in and out frame to frame while the camera moved (9-20 whole-frame flashes per turn; bias 0 = none). The
// exact LP2 shift that gives LP1's depth is dk / (d + k), k = bias (1 + 1/near), d = the sprite's view depth: written
// per sprite at submit time for our LP1 units only ([LP1Test] FxLp1DepthOffset=1; 0 = LP2's rule; door fx test lp1bias).
constexpr int kBiasUnits = 48;
constexpr int kDemoUnits = 24;             // Cine4 2026-11-25: cut-scene effect units with LP1 GPU flakes (rows kBiasUnits + k)
constexpr int kTabUnits = kBiasUnits + kDemoUnits;
// Room1 2026-12-24 (d11x00 f655-785, Wayne's blue-green light): cut-scene sets marked "lp1" in gpu.txt (ik_hm0002) follow LP1's
// depth-offset rule too: three 5 m glow sprites have -120 .. -150 cm, the camera is 1.5 m away, LP2's full shift put them behind the
// lens. Only these sets: on all cut-scene sprites the rule brings d22x06's haze (-500 cm) as a grey veil over f98 / f500 / f659 that
// LP1's pictures don't have (GAP, effects.md). [LP1Test] DemoDepthOffset=1; door fx test demodepth 0|1.
int g_demoDepth = -1;                      // [LP1Test] DemoDepthOffset
bool g_demoLp1[kDemoUnits];                // this row's set is marked "lp1"
struct BiasUnit { uintptr_t base, end; int row; bool core; };   // row = set index (Blizzard 2026-11-24: g_gpuFlags); core = camera weather (Lumen6)
BiasUnit g_biasTab[2][kTabUnits]; volatile LONG g_biasTabN[2], g_biasCur;   // our LP1 effect units (instances array)
int g_biasOn = -1;                          // [LP1Test] FxLp1DepthOffset
DWORD g_tlsPrim = TLS_OUT_OF_INDEXES;       // per draw worker: drawType0's ECX (its +0xC14 = CBViewProjectionEx data)
volatile LONG g_biasFixed, g_biasBehind, g_biasNoView;
// ---- Blizzard 2026-11-24: LP1's GPU snow flakes (ESL type 9, XfPrimGpuParticle) keep LP1's size rule on any screen.
// LP1 sizes them in clip space, not in the world: sGpuParticle's draw (0x0044A170) sets PatternSize.w = cell x viewport
// width / 1280 and gXfScreen = (W, H, 1 / W, 1 / H); the GS adds +- gXfScreen.zw x size x 1024 to the clip position,
// so a flake's clip-space width is size x cell x 102.4 whatever the resolution, aspect or FOV (only 1 / w shrinks it).
// LP2 sprites (our conversion) are world-sized: clip width = world size x P00. So at Hor+ 32:9 LP1's flakes are twice
// as big against the scene as at 16:9 (measured in game\LP1d: 1600x900 vs 3840x1080, same pose), and they don't grow
// when the camera zooms. lp1_effects.py's TYPE9_SCALE matches LP1 at 16:9 with a 50 degree vertical FOV.
// Flake 2026-11-25: Blizzard's factor 1.2063 / P00 used OUR FOV; LP1 always draws at FOV 50, so at Chris's FOV 71 32:9 it
// gave 3.06x (LP1: 2.0x) and the flakes were huge. Chris then asked for small, unobtrusive flakes ("they clip with enemies
// and block line of sight"), so this is a personal setting now, [Display] WeatherParticles (Settings > DISPLAY):
//   Small (default): world-sized, x FxFlakeSmallScale (0.75: ours were ~1.26x LP1's linear size at 16:9, Blizzard's blob
//                    test) -> about LP1's 16:9 size or smaller at ANY aspect / FOV (a wider FOV only makes them smaller);
//                    plus a near fade: alpha 0 within FxFlakeNear0 cm of the camera, full from FxFlakeNear1 cm.
//   LP1: LP1's clip-space rule against LP1's FOV-50 world: x aspect / (16/9), aspect = P11 / P00 (FOV-independent):
//        2.0 at 32:9, 1.0 at 16:9. No near fade (LP1 has none for type 9).
// [Display] WeatherOpacity (10..100 %) scales the flakes' alpha in both modes. Applied in place to the frame's sprite
// vertices at submit time, once per sprite (vertex +0x18, s16 = size x 256 - 32768; alpha = vertex +0xF).
// Door: fx test gpusize 0 (off: converted size) | 1 (LP1) | 2 (Small).
uint8_t g_gpuFlags[kBiasUnits][4096];       // [set][element] 1 = converted from an LP1 type-9 GPU flake
int g_gpuOn = -1;                           // 0 off, 1 LP1, 2 Small ([Display] WeatherParticles)
int g_flakeOpacity = 100;                   // [Display] WeatherOpacity, percent
float g_flakeSmall = 0.75f, g_flakeNear0 = 150.f, g_flakeNear1 = 400.f;   // [LP1Test] FxFlakeSmallScale / FxFlakeNear0 / 1
// Lumen5 2026-11-26: LP1 mode x [LP1Test] FxFlakeLp1Scale (default 1.0 = LP1's size; door fx test lp1scale for A/B).
// Measured against Eye's s104 LP1 shots with the refitted s104 look (near-flake blob area p90 at s0 / s1 / s2 / s3 / s4 /
// s8 / h8): x1.0 -> 0.97 of LP1's, x0.89 -> 0.97, x0.79 -> 0.83; flake coverage 0.62 / 0.45 / 0.48 of LP1's. Under the old,
// flatter look the same blobs read 1.6x: the blob measure follows the grade, so judge it with the shipped look.
float g_flakeLp1 = 1.0f;
volatile LONG g_gpuScaled, g_gpuFadedNear; volatile float g_gpuLastK;
// Lumen6 2026-11-26: Small also keeps the camera weather's haze puffs (core sets, the elements that are not flakes) out of
// the first metres in front of the lens: alpha smoothstep 0 at FxHazeNear0 cm view depth -> full at FxHazeNear1. LP1
// itself fades five of its six haze groups that way (renderFlags 0x10 -> DepthBlend 256 / 512 cm, converted to LP2's
// flags04 0x4); only the front tile's puffs (3 m ahead, renderFlags 2) have no fade, so in Small the front tile gets the
// same fade and a puff can't sit as a grey veil right in front of the camera. LP1 mode: LP1's own rule, unchanged.
// [LP1Test] FxHazeNear0 / FxHazeNear1 (default 256 / 512, LP1's DepthBlend distances); FxHazeNear1 = 0 = off. Door:
// fx test hazenear <cm1> (0 = off), fx status haze_near_faded.
float g_hazeNear0 = 256.f, g_hazeNear1 = 512.f;
volatile LONG g_hazeFadedNear;
// Lumen11 2026-12-02: LP1's type-7 lens flares are SCREEN-space (LP1 uEffectEdit draw case 7 0x004F5B00 -> 0x004D1500,
// XfPrim screen VS: centre = the light's viewport pixel, corners = rect half x scale in viewport pixels, z 0 = never
// depth-tested). Per sub-sprite: position = lerp(light px, mirrored px (W - x, H - y), tpos) (the ghosts); alpha x
// (1 - distance / +0x114) (0 beyond) x edge fade (off-screen by e px: 1 - e / r, r = (W + H) / 2 / w x +0x104) x the
// light's occlusion test (+0x118, a +0x11C cm sphere; ours: 5 segments to the light against the stage collision).
// lp1_effects.py writes every sub-sprite (not only those at the light) with fx.txt 'flare' lines; here, per sprite at
// submit time: the LP2 sprite size that gives LP1's pixel size at its view depth (LP2 halfH = size x rect_h / 2 cm,
// LP1 halfH = scale x rect_h / 2 px; px -> cm = 2 d / (P11 x FxFlareRefHeight)), the ghost's world point at the
// light's depth, the fades, and a depth bias that puts it 30 cm in front of the camera (no geometry cuts it, as in LP1).
// s111's core haze and the s104 warehouse doorway glow are such flares. [LP1Test] FxFlareScreen=1 (0 = the world
// sprites at the light as before, ghosts hidden), FxFlareRefHeight (LP1's viewport height the pixel sizes are measured
// at). Door: fx test flare 0|1, fx test flareh <px>; fx status flares / flare_drawn / flare_hidden.
struct Flare { int row, el; float scale, tpos, fade, edge, occ, pos[3]; int streak; };
constexpr int kFlares = 512;
Flare g_flares[kFlares]; volatile LONG g_flareN;
int16_t g_flareOf[kBiasUnits][4096];        // [set][element] -> g_flares index, -1 = not a flare sub-sprite
float g_flareVis[kFlares]; volatile LONG g_flareVisFrame[kFlares];
int g_flareOn = -1; float g_flareRefH = 1440.f;
volatile LONG g_flareDrawn, g_flareHidden;
// Hive6 2026-12-22: LP1 type-12 glow sprites (type 0 + a 0x20 glare block, draw 0x004F6B30) fade with the view: alpha x
// (1 - 2 acos(axis . to camera) / cone), hidden past it, x (1 - distance / fade). lp1_effects.py writes them as fx.txt
// 'cone' lines. s111's 7 hive glows shine only toward the back of the chamber; always on, they filled the hive's sac
// holes with haze. [LP1Test] FxGlareCone=1 (0 = always on as before). Door: fx test cone 0|1; fx status cones /
// cone_faded / cone_hidden.
struct Cone { float cone, fade, ax[3]; };
constexpr int kCones = 256;
Cone g_cones[kCones]; volatile LONG g_coneN;
int16_t g_coneOf[kBiasUnits][4096];         // [set][element] -> g_cones index, -1 = none
int g_coneOn = 1;
volatile LONG g_coneFaded, g_coneHidden;
// Cine4 2026-11-25: LP1 cut-scenes (lp1_demo.cpp) draw their flakes from units LP2's scheduler spawns, not from our stage
// sets, so the rule above didn't reach them (d22x06's snow). lp1_demo hands over its timeline's effect units every frame
// (Lp1FxDemoUnits); the ones whose effect list has a line in lpc\fx\demo\<demo>\gpu.txt (lp1_demo_fx.py) join the table
// as rows kBiasUnits + k with these flags. Size / near fade / opacity only: Flicker2's depth-offset rule stays stage-only.
uint8_t g_demoGpu[kDemoUnits][4096];
struct DemoGpuUnit { uintptr_t unit, efl; };
DemoGpuUnit g_demoUnits[kDemoUnits]; int g_demoN;
std::string g_demoGpuName;                                       // the demo whose gpu.txt is loaded
std::vector<std::pair<std::string, std::vector<uint16_t>>> g_demoGpuList;   // effect list name (lower case) -> elements

float IndoorCell(const Indoor& d, int i, int j, float y) {   // as lp1_interior.cpp CellWeight: < 0 = no entry
    if (i < 0 || j < 0 || i >= d.nx || j >= d.nz) return -1.f;
    uint32_t a = d.first[(size_t)j * d.nx + i], b = d.first[(size_t)j * d.nx + i + 1];
    int w = -1;
    for (uint32_t k = a; k < b; k++) { if (d.ey[k] <= y) w = d.ew[k]; else break; }
    return w < 0 ? -1.f : w / 250.f;
}
float IndoorAt(const Indoor& d, float x, float y, float z) {   // bilinear over the 4 nearest cells; < 0 = no data (off the floors)
    if (!d.nx) return -1.f;
    float fx = (x - d.x0) / d.cell - 0.5f, fz = (z - d.z0) / d.cell - 0.5f;
    int i = (int)floorf(fx), j = (int)floorf(fz);
    float tx = fx - i, tz = fz - j, sum = 0.f, ws = 0.f;
    for (int dj = 0; dj < 2; dj++)
        for (int di = 0; di < 2; di++) {
            float v = IndoorCell(d, i + di, j + dj, y);
            if (v < 0.f) continue;
            float k = (di ? tx : 1.f - tx) * (dj ? tz : 1.f - tz) + 1e-4f;
            sum += v * k; ws += k;
        }
    return ws > 0.f ? sum / ws : -1.f;
}
bool ZoneQuad(const Zone& z, float x, float zz) {
    int pos = 0, neg = 0;
    for (int i = 0; i < 4; i++) {
        int j = (i + 1) & 3;
        float c = (z.x[j] - z.x[i]) * (zz - z.z[i]) - (z.z[j] - z.z[i]) * (x - z.x[i]);
        if (c > 0) pos++; else if (c < 0) neg++;
    }
    return !(pos && neg);
}
bool WeatherOffAt(const Indoor& d, float x, float y, float z) {   // LP1: the most specific zone that sets the weather says off
    const Zone* best = nullptr;
    for (const Zone& q : d.zones)
        if (y >= q.y0 - 100.f && y <= q.y1 + 100.f && (!best || q.prio < best->prio) && ZoneQuad(q, x, z)) best = &q;
    return best && !best->on;
}
void LoadZones(Indoor* d, const std::string& stage) {   // fx.txt (converted stages) or zones.txt (lp1_effects.py --zones-only)
    std::wstring dir = g_gameDir + L"\\nativePC\\lpc\\fx\\" + std::wstring(stage.begin(), stage.end());
    FILE* f = _wfopen((dir + L"\\fx.txt").c_str(), L"rb");
    bool fx = f != nullptr;
    if (!f) f = _wfopen((dir + L"\\zones.txt").c_str(), L"rb");
    if (!f) return;
    char line[512];
    int core = 0;
    while (fgets(line, sizeof(line), f)) {
        Zone zn{}; int on = 0; char a[260] = {}, b[32] = {}; float c1; int i1, i2;
        if (sscanf_s(line, "zone %d %f %f %u %d %f %f %f %f %f %f %f %f %f %f %f %f", &zn.prio, &zn.y0, &zn.y1, &zn.mask, &on,
                     &zn.wind, &zn.wd[0], &zn.wd[1], &zn.wd[2], &zn.x[0], &zn.z[0], &zn.x[1], &zn.z[1], &zn.x[2], &zn.z[2],
                     &zn.x[3], &zn.z[3]) == 17) {
            zn.on = on != 0;
            if (zn.mask & 2) d->zones.push_back(zn);
        } else if (!fx && sscanf_s(line, "core %259s", a, (unsigned)sizeof(a)) == 1) core = _stricmp(a, "none") ? 1 : 0;
        else if (fx && sscanf_s(line, "set %259s %31s %f %d %d", a, (unsigned)sizeof(a), b, (unsigned)sizeof(b), &c1, &i1, &i2) == 5 && !_stricmp(b, "core")) core = 1;
    }
    fclose(f);
    g_stageCore = core;
}

void LoadIndoor(const std::string& stage) {
    if (g_cullOn < 0) {
        std::wstring ini = g_gameDir + L"\\LPC.ini";
        g_cullOn = GetPrivateProfileIntW(L"LP1Test", L"FxIndoorCull", 1, ini.c_str());
        g_cullLo = GetPrivateProfileIntW(L"LP1Test", L"FxIndoorFadeLo", 30, ini.c_str()) / 100.f;
        g_cullHi = GetPrivateProfileIntW(L"LP1Test", L"FxIndoorFadeHi", 70, ini.c_str()) / 100.f;
        if (!(g_cullHi > g_cullLo)) g_cullHi = g_cullLo + 0.01f;
    }
    g_cullTabN[0] = g_cullTabN[1] = 0;
    Indoor* old = g_indoor;
    g_indoor = nullptr;
    g_stageCore = -1;
    if (old) g_indoorOld.push_back(old);
    while (g_indoorOld.size() > 2) { delete g_indoorOld.front(); g_indoorOld.erase(g_indoorOld.begin()); }
    if (stage.empty()) return;
    std::wstring file = g_gameDir + L"\\nativePC\\lpc\\" + std::wstring(stage.begin(), stage.end()) + L"\\env\\interior.bin";
    FILE* f = _wfopen(file.c_str(), L"rb");
    if (!f) {
        Indoor* z = new Indoor();   // no grid: no culling, but the zones still say whether LP1 has weather here at all
        LoadZones(z, stage);
        g_indoor = z;
        Log("lp1 fx indoor: %s: no env\\interior.bin (run lp1_interior.py --stage %s): weather not kept out of interiors; LP1 core weather %s",
            stage.c_str(), stage.c_str(), g_stageCore > 0 ? "yes" : g_stageCore == 0 ? "NONE (1-08's weather stays hidden)" : "unknown");
        return;
    }
    Indoor* d = new Indoor();
    char magic[4] = {}; uint32_t h[8] = {};
    bool ok = fread(magic, 1, 4, f) == 4 && !memcmp(magic, "LPCI", 4) && fread(h, 4, 8, f) == 8 && h[0] == 1;
    uint32_t ne = 0;
    if (ok) {
        memcpy(&d->cell, &h[1], 4); memcpy(&d->x0, &h[2], 4); memcpy(&d->z0, &h[3], 4);
        d->nx = (int)h[4]; d->nz = (int)h[5]; ne = h[6];
        ok = d->nx >= 0 && d->nz >= 0 && d->nx <= 4096 && d->nz <= 4096 && ne < 50000000 && d->cell > 1.f;
    }
    if (ok && d->nx) {
        d->first.resize((size_t)d->nx * d->nz + 1);
        ok = fread(d->first.data(), 4, d->first.size(), f) == d->first.size() && d->first.back() == ne;
        if (ok) {
            std::vector<uint8_t> raw((size_t)ne * 8);
            ok = fread(raw.data(), 1, raw.size(), f) == raw.size();
            d->ey.resize(ne); d->ew.resize(ne);
            for (uint32_t i = 0; ok && i < ne; i++) { memcpy(&d->ey[i], &raw[i * 8], 4); d->ew[i] = raw[i * 8 + 4]; }
        }
    }
    fclose(f);
    if (!ok) { delete d; Log("lp1 fx indoor: %s: bad interior.bin", stage.c_str()); return; }
    // nx 0 = a stage that is inside everywhere (s111, s223): nothing there is "outdoor", no culling
    LoadZones(d, stage);
    g_indoor = d;
    Log("lp1 fx indoor: %s: grid %dx%d (%.0f cm)%s, %zu LP1 weather zones, LP1 core weather %s; [LP1Test] FxIndoorCull=%d fade %.2f..%.2f",
        stage.c_str(), d->nx, d->nz, d->cell, d->nx ? "" : " (inside everywhere: no culling)", d->zones.size(),
        g_stageCore > 0 ? "yes" : g_stageCore == 0 ? "NONE (1-08's weather stays hidden)" : "unknown", g_cullOn, g_cullLo, g_cullHi);
}
struct Res { std::string cls, path; void* res = nullptr; };
std::vector<Res> g_res;   // textures / anims the effect lists use: LP2 asks for them cache-only (0x80), so we load them
std::vector<Res> g_evRes; bool g_evResDone; std::map<std::string, void*> g_evEfl; int g_evSpawned, g_evFailed;   // Flake4 2026-11-08: event hit effects (Lp1FxSpawnHit)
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
// ---- Flake4 2026-11-08: LP1's camera ray for the core weather tiles (lpc\fx\<stage>\col.bin from lp1_effects.py:
// 'COL1', u32 n, n x 9 f32, the stage's static collision faces with attribute & 0x63000), on a 400 cm x/z grid.
struct ColTri { float v[9]; };
std::vector<ColTri> g_col;
std::vector<uint32_t> g_colFirst, g_colIdx;   // grid cell -> [first, next first) into g_colIdx
float g_colX0, g_colZ0; int g_colNx, g_colNz;
const float kColCell = 400.f;
volatile LONG g_rayBlocked, g_rayTests;
int g_tileRay = -1;   // [LP1Test] FxTileRay (-1 = not read yet)
int g_tileRayInZone = -1;   // Indoor 2026-11-28: [LP1Test] FxTileRayInZone (ray / corners only for a tile centre in a weather zone)
bool ColLoaded() { return !g_col.empty(); }

void LoadCol(const std::string& stage) {
    g_col.clear(); g_colFirst.clear(); g_colIdx.clear(); g_colNx = g_colNz = 0;
    std::wstring file = g_gameDir + L"\\nativePC\\lpc\\fx\\" + std::wstring(stage.begin(), stage.end()) + L"\\col.bin";
    FILE* f = _wfopen(file.c_str(), L"rb");
    if (!f) return;
    char magic[4]; unsigned n = 0;
    if (fread(magic, 1, 4, f) == 4 && !memcmp(magic, "COL1", 4) && fread(&n, 4, 1, f) == 1 && n < 2000000) {
        g_col.resize(n);
        if (fread(g_col.data(), sizeof(ColTri), n, f) != n) g_col.clear();
    }
    fclose(f);
    if (g_col.empty()) return;
    float x0 = 1e30f, z0 = 1e30f, x1 = -1e30f, z1 = -1e30f;
    for (auto& t : g_col) for (int k = 0; k < 3; k++) { x0 = (std::min)(x0, t.v[3 * k]); x1 = (std::max)(x1, t.v[3 * k]); z0 = (std::min)(z0, t.v[3 * k + 2]); z1 = (std::max)(z1, t.v[3 * k + 2]); }
    g_colX0 = x0; g_colZ0 = z0;
    g_colNx = (int)((x1 - x0) / kColCell) + 1; g_colNz = (int)((z1 - z0) / kColCell) + 1;
    if ((size_t)g_colNx * g_colNz > 4000000) { g_col.clear(); g_colNx = g_colNz = 0; return; }
    std::vector<std::vector<uint32_t>> cells((size_t)g_colNx * g_colNz);
    for (uint32_t i = 0; i < g_col.size(); i++) {
        const float* v = g_col[i].v;
        int ga = (int)(((std::min)({v[0], v[3], v[6]}) - x0) / kColCell), gb = (int)(((std::max)({v[0], v[3], v[6]}) - x0) / kColCell);
        int gc = (int)(((std::min)({v[2], v[5], v[8]}) - z0) / kColCell), gd = (int)(((std::max)({v[2], v[5], v[8]}) - z0) / kColCell);
        for (int gz = gc; gz <= gd && gz < g_colNz; gz++)
            for (int gx = ga; gx <= gb && gx < g_colNx; gx++) cells[(size_t)gz * g_colNx + gx].push_back(i);
    }
    g_colFirst.resize(cells.size() + 1);
    for (size_t c = 0; c < cells.size(); c++) { g_colFirst[c] = (uint32_t)g_colIdx.size(); g_colIdx.insert(g_colIdx.end(), cells[c].begin(), cells[c].end()); }
    g_colFirst[cells.size()] = (uint32_t)g_colIdx.size();
    Log("lp1 fx: %s: %zu collision faces for the weather tiles' camera ray (grid %dx%d)", stage.c_str(), g_col.size(), g_colNx, g_colNz);
}

bool SegTri(const float a[3], const float d[3], const float* v) {   // segment a + t d, t in [0, 1] (Moller-Trumbore, both sides)
    float e1[3] = {v[3] - v[0], v[4] - v[1], v[5] - v[2]}, e2[3] = {v[6] - v[0], v[7] - v[1], v[8] - v[2]};
    float p[3] = {d[1] * e2[2] - d[2] * e2[1], d[2] * e2[0] - d[0] * e2[2], d[0] * e2[1] - d[1] * e2[0]};
    float det = e1[0] * p[0] + e1[1] * p[1] + e1[2] * p[2];
    if (fabsf(det) < 1e-6f) return false;
    float inv = 1.f / det, s[3] = {a[0] - v[0], a[1] - v[1], a[2] - v[2]};
    float u = (s[0] * p[0] + s[1] * p[1] + s[2] * p[2]) * inv;
    if (u < 0.f || u > 1.f) return false;
    float q[3] = {s[1] * e1[2] - s[2] * e1[1], s[2] * e1[0] - s[0] * e1[2], s[0] * e1[1] - s[1] * e1[0]};
    float w = (d[0] * q[0] + d[1] * q[1] + d[2] * q[2]) * inv;
    if (w < 0.f || u + w > 1.f) return false;
    float t = (e2[0] * q[0] + e2[1] * q[1] + e2[2] * q[2]) * inv;
    return t >= 0.f && t <= 1.f;
}

bool SegHit(const float a[3], const float b[3]) {
    if (g_col.empty()) return false;
    InterlockedIncrement(&g_rayTests);
    float d[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]};
    int ga = (std::max)(0, (int)(((std::min)(a[0], b[0]) - g_colX0) / kColCell)), gb = (std::min)(g_colNx - 1, (int)(((std::max)(a[0], b[0]) - g_colX0) / kColCell));
    int gc = (std::max)(0, (int)(((std::min)(a[2], b[2]) - g_colZ0) / kColCell)), gd = (std::min)(g_colNz - 1, (int)(((std::max)(a[2], b[2]) - g_colZ0) / kColCell));
    for (int gz = gc; gz <= gd; gz++)
        for (int gx = ga; gx <= gb; gx++) {
            size_t c = (size_t)gz * g_colNx + gx;
            for (uint32_t k = g_colFirst[c]; k < g_colFirst[c + 1]; k++)
                if (SegTri(a, d, g_col[g_colIdx[k]].v)) return true;
        }
    return false;
}

std::string g_stage;
int g_enabled = -1;      // [LP1Test] Effects
bool g_active = false;   // a stage with converted effects is loaded and on
unsigned g_frame = 0;
float g_wind[3];         // LP1 zone wind at the camera
int g_keepSets = -1;   // Map104 2026-12-02: [LP1Test] FxKeepSets (scenery set units kept out of range, as LP1)
static void KeepSetsIni() { g_keepSets = GetPrivateProfileIntW(L"LP1Test", L"FxKeepSets", 1, (g_gameDir + L"\\LPC.ini").c_str()); }
bool g_noWind, g_holdEmitters, g_noInstWrite;   // g_noInstWrite: door "fx test inst 0" (A/B of the instance position writes)
volatile unsigned g_coreTileBits, g_missionFrames;   // fx stats columns: tiles on, mission frames so far   // door "fx test wind 0" / "fx test hold 1" (flicker diagnosis)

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
    const wchar_t* ext = getDti == kTexGetDTI ? L".tex" : getDti == kEanGetDTI ? L".ean" : getDti == kModGetDTI ? L".mod" : L".efl";   // Puff 2026-11-24: .mod
    // everything but archive effect paths must exist as a loose file
    if ((_strnicmp(path, "effect\\", 7) || strchr(path, '.')) && !FileThere(path, ext)) { Log("lp1 fx: missing %s%ls (not loaded)", path, ext); return nullptr; }
    void* dti = DtiFrom(getDti);
    void* mgr = *(void**)kResMgr;
    if (!dti || !mgr) return nullptr;
    Lp2LockSnap lp2snap372;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try { return ((GetResource_t)kGetResource)(mgr, nullptr, dti, path, 1); }
    __except (Lp2LockFault(GetExceptionCode(), lp2snap372, "lp1_fx.cpp:372")) { return nullptr; }
}
void* LoadEfl(const char* path) { return LoadRes(kEflGetDTI, path); }

void LoadDeps() {   // once per stage load; references are kept (the files stay cached; a few MB)
    int ok = 0;
    for (Res& r : g_res) {
        if (r.res) { ok++; continue; }
        r.res = LoadRes(ResGetDti(r.cls), r.path.c_str());   // Puff 2026-11-24: + rModel
        if (r.res) ok++; else Log("lp1 fx: %s %s did not load", r.cls.c_str(), r.path.c_str());
    }
    Log("lp1 fx: %d / %zu textures + anims loaded", ok, g_res.size());
}

// Effects come back at the SAME addresses after a stage change (pooled), so "still on the effect line" alone may be a
// new effect of the new area (Crash.md). Every unit this file spawns is kept with AreaExitCount() at its spawn; a unit of
// an earlier area instance is never alive to us (never killed, moved or written). GreenEye2 2026-11-29.
std::unordered_map<u8*, unsigned> g_spawnExits;
unsigned g_spawnExitsAt = ~0u;
void SpawnExitsSync() {
    unsigned ex = AreaExitCount();
    if (ex != g_spawnExitsAt) { g_spawnExits.clear(); g_spawnExitsAt = ex; }   // every older entry is of a gone area
}
u8* SpawnRaw(void* efl, const float pos[3], int loop) {
    void* mgr = *(void**)kEffectMgr;
    if (!mgr || !efl) return nullptr;
    float p[4] = {pos[0], pos[1], pos[2], 0}, r[4] = {0, 0, 0, 0};
    Lp2LockSnap lp2snap391;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try { return ((Spawn_t)kSpawn)(mgr, efl, p, r, 0, (float)loop); }
    __except (Lp2LockFault(GetExceptionCode(), lp2snap391, "lp1_fx.cpp:391")) { return nullptr; }
}
bool OnEffectLine(u8* unit);
u8* Spawn(void* efl, const float pos[3], int loop) {
    u8* u = SpawnRaw(efl, pos, loop);
    if (u) {
        SpawnExitsSync();
        if (g_spawnExits.size() > 2048)   // footstep puffs end by themselves: drop the ones gone from the line
            for (auto it = g_spawnExits.begin(); it != g_spawnExits.end();) it = OnEffectLine(it->first) ? std::next(it) : g_spawnExits.erase(it);
        g_spawnExits[u] = g_spawnExitsAt;
    }
    return u;
}

bool UnitAlive(u8* unit) {  // ours, of this area instance, and still on its move line (the area may have freed it)
    if (!unit) return false;
    SpawnExitsSync();
    auto it = g_spawnExits.find(unit);
    if (it == g_spawnExits.end() || it->second != AreaExitCount()) return false;
    return OnEffectLine(unit);
}

// Map104 2026-12-02: the unit was spawned in this area instance (so it ended by itself, not with an area exit)
bool EndedHere(u8* unit) {
    SpawnExitsSync();
    auto it = g_spawnExits.find(unit);
    return it != g_spawnExits.end() && it->second == AreaExitCount();
}

bool OnEffectLine(u8* unit) {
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
    Lp2LockSnap lp2snap408;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try { ((Kill_t)(*(void***)unit)[12])(unit); } __except (Lp2LockFault(GetExceptionCode(), lp2snap408, "lp1_fx.cpp:408")) {}
}

// Blizzard 2026-11-24: LP1's camera weather follows LP1's GAME camera, also while a free camera shows another view
// (measured in game\LP1d with lp1ref's free camera: player in the s104 warehouse + free camera at the snowy start = no
// snow, no haze at all in the start view; player back outside = the blizzard is around the player's camera, in the middle
// of the free camera's view). Ours followed the free camera, so every free-camera comparison (Eye's review, Parity's
// events) had the weather in a different place than LP1: around the shot camera in ours, around the player in LP1.
// [LP1Test] FxFreecamWeather=0 (default) = LP1's rule; 1 = the weather follows the free camera (photo-mode look).
// Door: fx test freecamweather 0|1.
int g_freecamWeather = -1;
static void FreecamWeatherIni() { if (g_freecamWeather < 0) g_freecamWeather = GetPrivateProfileIntW(L"LP1Test", L"FxFreecamWeather", 0, (g_gameDir + L"\\LPC.ini").c_str()); }
bool Camera(float pos[3], float yaw[2]) {   // yaw: unit (sin, cos) of the horizontal look direction
    FreecamWeatherIni();   // (no C++ temporaries next to the __try below)
    FreeCamPose gp;
    if (FreeCamOn() && !g_freecamWeather && FreeCamGamePose(&gp)) {   // the game's camera of this frame, captured before
        pos[0] = gp.pos[0]; pos[1] = gp.pos[1]; pos[2] = gp.pos[2];  // the free camera overwrote it (no frame-to-frame hop)
        float dx = gp.target[0] - gp.pos[0], dz = gp.target[2] - gp.pos[2], l = sqrtf(dx * dx + dz * dz);
        if (!(l > 1e-3f)) { yaw[0] = 0; yaw[1] = 1; } else { yaw[0] = dx / l; yaw[1] = dz / l; }
        return pos[0] == pos[0];
    }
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
    memset(g_gpuFlags, 0, sizeof g_gpuFlags);   // Blizzard 2026-11-24
    memset(g_flareOf, 0xFF, sizeof g_flareOf); g_flareN = 0;   // Lumen11 2026-12-02
    memset(g_coneOf, 0xFF, sizeof g_coneOf); g_coneN = 0;      // Hive6 2026-12-22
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
        } else if (!g_sets.empty() && !strncmp(line, "gpu ", 4)) {   // Blizzard 2026-11-24: elements from LP1 type-9 flakes
            size_t row = g_sets.size() - 1;
            if (row < (size_t)kBiasUnits) for (const char* q = line + 4; *q;) {
                char* e = nullptr; long v = strtol(q, &e, 10);
                if (e == q) break;
                if (v >= 0 && v < 4096) g_gpuFlags[row][v] = 1;
                q = *e == ',' ? e + 1 : e;
            }
        } else if (!g_sets.empty() && !strncmp(line, "flare ", 6)) {   // Lumen11 2026-12-02: el scale tpos fade edge occ x y z streak
            Flare fl{}; int e = -1;
            size_t row = g_sets.size() - 1;
            if (sscanf_s(line, "flare %d %f %f %f %f %f %f %f %f %d", &e, &fl.scale, &fl.tpos, &fl.fade, &fl.edge, &fl.occ,
                         &fl.pos[0], &fl.pos[1], &fl.pos[2], &fl.streak) >= 9 && row < (size_t)kBiasUnits && e >= 0 && e < 4096 && g_flareN < kFlares) {
                fl.row = (int)row; fl.el = e;
                g_flares[g_flareN] = fl; g_flareVis[g_flareN] = 1.f; g_flareVisFrame[g_flareN] = -1;
                g_flareOf[row][e] = (int16_t)g_flareN; g_flareN = g_flareN + 1;
            }
        } else if (!g_sets.empty() && !strncmp(line, "cone ", 5)) {   // Hive6 2026-12-22: el cone fade axis
            Cone cn{}; int e = -1;
            size_t row = g_sets.size() - 1;
            if (sscanf_s(line, "cone %d %f %f %f %f %f", &e, &cn.cone, &cn.fade, &cn.ax[0], &cn.ax[1], &cn.ax[2]) == 6 &&
                row < (size_t)kBiasUnits && e >= 0 && e < 4096 && g_coneN < kCones) {
                g_cones[g_coneN] = cn; g_coneOf[row][e] = (int16_t)g_coneN; g_coneN = g_coneN + 1;
            }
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
    g_nWeatherZones = 0;   // Flake3 2026-11-07
    for (const Zone& z : g_zones) g_nWeatherZones += (z.mask & 2) ? 1 : 0;
    Log("lp1 fx: %s: %zu effect sets listed, %ld lens flare sub-sprites (screen-space %s)", stage.c_str(), g_sets.size(),
        g_flareN, g_flareOn > 0 ? "on" : "off");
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
        // Flake3 2026-11-07: LP1's own per-tile rule (uPlanetEffectWeather::tick 0x009042C0) by default: a tile is off when
        // the most specific weather zone at its centre or at any of its 8 corners says off; no zone there = on. The old
        // stand-in for LP1's camera ray ("the camera's zone says off -> every tile off") also hid the snow you see
        // through a doorway from inside; flakes that drift through walls are faded out per sprite instead (IndoorCull).
        // [LP1Test] FxTileRule=0 = the old camera rule.
        static int s_rule = -1; int& s_ray = g_tileRay;   // Flake4 2026-11-08 (door: fx test ray 0|1)
        if (s_rule < 0) s_rule = GetPrivateProfileIntW(L"LP1Test", L"FxTileRule", 1, (g_gameDir + L"\\LPC.ini").c_str());
        // Flake4 2026-11-08: LP1's camera ray (FxTileRay=1, needs lpc\fx\<stage>\col.bin): a tile whose centre is behind
        // collision from the camera does not emit (0x009042C0 -> FUN_0043AE50(seg, 0, 2, 0x63000)).
        if (s_ray < 0) s_ray = GetPrivateProfileIntW(L"LP1Test", L"FxTileRay", 1, (g_gameDir + L"\\LPC.ini").c_str());
        if (!s_rule && !WeatherAt(cam[0], cam[1], cam[2])) return 0;
        // s111 / s223 have no zone that sets the weather: by LP1's rule their core sets (core05 / core30: faint haze and
        // dust motes) run everywhere the camera ray reaches. Flake3 kept them off (never compared); Flake4 2026-11-08:
        // LP1 shows them (Chris: s111 "has fog at the beginning"), so they run when the camera ray is available
        // ([LP1Test] FxCoreNoZones=1; 0 = off as before).
        static int s_noZones = -1;
        if (s_noZones < 0) s_noZones = GetPrivateProfileIntW(L"LP1Test", L"FxCoreNoZones", 1, (g_gameDir + L"\\LPC.ini").c_str());
        // Indoor 2026-11-28: LP1 tests the corners and the camera ray only when the tile CENTRE is in a zone that sets the
        // weather (0x009042C0: FUN_00695EE0(.., 2, centre) false = no such zone -> the tile stays on, nothing else is
        // tested). s223 / s111 have no weather zone at all, so LP1 runs all 11 tiles everywhere there, indoors too (read
        // live in real LP1 at 7 s223 indoor spots: 11 of 11 tile units emitting). Flake4's FxCoreNoZones path ran them
        // "where the camera ray reaches" instead. [LP1Test] FxTileRayInZone=1 (default) = LP1's rule; 0 = the old one.
        int& s_inZone = g_tileRayInZone;   // (door: fx test rayzone 0|1)
        if (s_inZone < 0) s_inZone = GetPrivateProfileIntW(L"LP1Test", L"FxTileRayInZone", 1, (g_gameDir + L"\\LPC.ini").c_str());
        if (s_rule && !g_nWeatherZones && !(s_noZones && (s_inZone || (s_ray && ColLoaded())))) return 0;
        auto ok = [](float x, float y, float z) { if (s_rule) { const Zone* q = ZoneFor(x, y, z, 2); return !q || q->on; } return WeatherAt(x, y, z); };
        for (size_t k = 0; k < s.tiles.size(); k++) {
            const Tile& t = s.tiles[k];
            float cx = cam[0] + t.ox * yaw[1] + t.oz * yaw[0], cz = cam[2] - t.ox * yaw[0] + t.oz * yaw[1], cy = cam[1] + t.oy;
            if (s_rule && s_inZone && !ZoneFor(cx, cy, cz, 2)) { bits |= 1u << k; continue; }   // Indoor 2026-11-28 (see above)
            bool on = !s_rule || ok(cx, cy, cz);   // (cy > GroundAt(cx, cz) tested: it switched s104's start blizzard off; LP1's ray is from the camera)
            for (int c = 0; c < 8 && on; c++)
                on = ok(cx + ((c & 1) ? t.half : -t.half), cy + ((c & 2) ? t.half : -t.half), cz + ((c & 4) ? t.half : -t.half));
            if (on && s_rule && s_ray) {   // Flake4 2026-11-08: LP1's segment camera (+30 cm towards the tile) -> tile centre
                float dx = cx - cam[0], dy = cy - cam[1], dz = cz - cam[2], l = sqrtf(dx * dx + dy * dy + dz * dz);
                if (l > 31.f) {
                    float a[3] = {cam[0] + dx / l * 30.f, cam[1] + dy / l * 30.f, cam[2] + dz / l * 30.f}, b[3] = {cx, cy, cz};
                    if (SegHit(a, b)) { on = false; g_rayBlocked++; }
                }
            }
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
    if (g_keepSets < 0) KeepSetsIni();
    if (s.muted) { if (s.unit) { Kill(s.unit); s.unit = nullptr; } return; }
    unsigned want = WantBits(s, cam, yaw);
    if (s.unit && !UnitAlive(s.unit)) { if (EndedHere(s.unit)) s.ended = true; s.unit = nullptr; s.deaths++; }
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
        if (!g_holdEmitters) __try {
            u8* body = *(u8**)((u8*)s.res + 0x64);
            for (size_t i = 0; body && 3 * i + 2 < s.local.size(); i++) {
                int k = i < s.coreEl.size() ? s.coreEl[i] : 0;
                float* q = (float*)(body + (*(uint32_t*)(body + i * 16) >> 8) + 0x30);
                float lx = s.local[3 * i], ly = s.local[3 * i + 1], lz = s.local[3 * i + 2];
                bool elOk = s.elSolo.empty() || std::find(s.elSolo.begin(), s.elSolo.end(), (int)i) != s.elSolo.end();
                // Flake3 2026-11-07: a tile that wants off but is still held on (0.5 s hysteresis) keeps its emitters
                // where they are: following the camera then carried them over the door sill into an interior
                if (elOk && k < (int)nt && s.tileOn[k] && !(want & (1u << k))) continue;
                if (elOk && k < (int)nt && s.tileOn[k]) {   // camera frame: +Z = horizontal look direction
                    q[0] = cam[0] + lx * yaw[1] + lz * yaw[0];
                    q[1] = cam[1] + ly;
                    q[2] = cam[2] - lx * yaw[0] + lz * yaw[1];
                    if (i < s.push.size() && s.push[i] != 0.f) {
                        float dx = q[0] - cam[0], dy = q[1] - cam[1], dz = q[2] - cam[2], d = sqrtf(dx * dx + dy * dy + dz * dz);
                        if (d > 1.f) { q[0] += dx / d * s.push[i]; q[1] += dy / d * s.push[i]; q[2] += dz / d * s.push[i]; }
                    }
                    // The element instance keeps the emitter position it had at spawn (+0x30 local, +0xB0 world; LP2
                    // does not copy it from the common block again), and LP2 uses that point for the element's
                    // distance cull (uEffect::vfunc_63 0x005F6B60, LOD table in sEffect +0x1D4) and its draw-order key
                    // (0x005F7090). Left stale, a tile's key / cull came from where the camera was at spawn: turning
                    // or walking dropped whole tiles for frames ("it disappears when I move the camera", Chris
                    // 2026-11-05). Keep both in step with the emitter (unit at the origin, so world = local).
                    if (s.unit && *(uint16_t*)(s.unit + 0x1C0) > i && !g_holdEmitters && !g_noInstWrite) {
                        u8* inst = *(u8**)(s.unit + 0x1CC) + i * 0x230;
                        float* ip = (float*)(inst + 0x30); ip[0] = q[0]; ip[1] = q[1]; ip[2] = q[2];
                        float* wp = (float*)(inst + 0xB0); wp[0] = q[0]; wp[1] = q[1]; wp[2] = q[2];
                    }
                } else {
                    q[0] = cam[0]; q[1] = -1.0e7f; q[2] = cam[2];
                    // Flake3 2026-11-07: park the element instance's emitter too. It keeps its own copy (+0x30 / +0xB0)
                    // and emits from there: with only the common block parked, an "off" tile went on snowing where it
                    // was last on, e.g. just inside the s104 warehouse after you walked (or warped) in.
                    if (s.unit && *(uint16_t*)(s.unit + 0x1C0) > i && !g_holdEmitters && !g_noInstWrite) {
                        u8* inst = *(u8**)(s.unit + 0x1CC) + i * 0x230;
                        float* ip = (float*)(inst + 0x30); ip[0] = q[0]; ip[1] = q[1]; ip[2] = q[2];
                        float* wp = (float*)(inst + 0xB0); wp[0] = q[0]; wp[1] = q[1]; wp[2] = q[2];
                    }
                }
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {}
        g_coreTileBits = on;
        if (s.bits != ~0u) { *(unsigned*)(s.unit + kOffGroup) = ~0u; s.bits = ~0u; }
    } else {
        if (!want) {                          // nothing in range
            // Map104 2026-12-02 (MissionDiff: s10414 created 16x, s10411 7x ... in one s104 tour; LP1 once each):
            // LP1's createScrSet (0x00679A70) makes the set's unit once at the load and its groups only switch with the
            // cull range. So the unit stays and its groups go off. A set whose elements run out (s10414: loop counts
            // 30..50, it ends by itself) is not made again either: LP1 has it once. [LP1Test] FxKeepSets=1 (0 = kill out
            // of range and spawn again on every entry, the old way).
            if (s.unit && g_keepSets) {
                if (s.bits != 0) { *(unsigned*)(s.unit + kOffGroup) = 0; s.bits = 0; }
                return;
            }
            if (s.unit) { Kill(s.unit); s.unit = nullptr; }
            s.bits = 0;
            return;
        }
        if (!s.unit) {
            if (g_keepSets && s.ended) return;   // Map104: ended by itself: LP1 makes a scenery set once
            if (g_frame < s.retryAt) return;
            s.retryAt = g_frame + 30;         // at most twice a second
            if (!SpawnSet(s)) return;
        }
        if (want != s.bits) { *(unsigned*)(s.unit + kOffGroup) = want; s.bits = want; }
    }
    // LP1 unit wind = zone wind force x direction (cm per tick); LP2 adds mWindForceVec x coef
    if (g_noWind) return;
    float* w = (float*)(s.unit + kOffWind);
    w[0] = g_wind[0]; w[1] = g_wind[1]; w[2] = g_wind[2];
}


// ---- Flake3 2026-11-07: indoor cull table (see LoadIndoor). Element i of a set emits outdoors when its emitter (the
// common block position in the loaded list; posMode 2, the unit sits at the origin) is outside (grid weight < 0.5, or no
// data: over a cliff, in the sky). Core weather tiles always count as outdoors (they follow the camera).
void CullFlags(size_t row, Set& s) {
    if (row >= (size_t)kCullUnits || !s.res) return;
    Indoor* d = g_indoor;
    memset(g_cullFlags[row], 0, kCullEls);
    int out = 0, cnt = 0;
    if (d && d->nx) __try {
        u8* body = *(u8**)((u8*)s.res + 0x64);
        cnt = (int)*(unsigned*)((u8*)s.res + 0x6C);
        // Lumen17 2026-12-04: set flag 2 (fx.txt, lp1_effects.py: every element motion kind 0) = nothing drifts in from
        // outside: never culled (s10400's garage lamp glows sit at the ceiling; half-weight cells faded them out)
        for (int i = 0; body && i < cnt && i < kCullEls && !(s.flags & 2); i++) {
            const float* q = (const float*)(body + (*(uint32_t*)(body + i * 16) >> 8) + 0x30);
            g_cullFlags[row][i] = s.core || IndoorAt(*d, q[0], q[1], q[2]) < 0.5f;
            out += g_cullFlags[row][i];
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    s.cullDone = true;
    Log("lp1 fx indoor: %s: %d of %d elements emit outdoors (their sprites are faded out inside)", s.efl.c_str(), out, cnt);
}

// Crumble7 2026-12-02: LP1 effect units spawned by other files (lp1_audit's s104 roof entrance sets; Lp1FxDepthOffsetUnit)
// are drawn without a depth shift (row -2). LP2's full shift moved s10422's big white puffs (bias -1000 cm, emitted 4 m
// above the roof) 10 m toward the eye, in front of the roof beams: the white haze that hid the glass shards and the
// Akrid. Flicker2's first-order rule (row >= 0) still moved them ~7 m at that distance (tested: haze in front). LP1's
// frames (game\LP1o rec_roof shots, Parity roof_break) show them behind the beams; shift 0 gives that look.
struct ExtraUnit { u8* unit; unsigned exits; };
ExtraUnit g_extra[16];
SRWLOCK g_extraLock = SRWLOCK_INIT;

void BiasFrame() {   // Flicker2 2026-11-24: our LP1 units for the depth-offset rule (main thread, every mission frame)
    BiasUnit t[kTabUnits];
    int n = 0;
    if (g_biasOn > 0) {   // Crumble7 2026-12-02: other files' LP1 units (row -2: no depth shift)
        AcquireSRWLockExclusive(&g_extraLock);
        for (auto& x : g_extra) {
            if (!x.unit) continue;
            if (x.exits != AreaExitCount() || !OnEffectLine(x.unit)) { x.unit = nullptr; continue; }
            if (n >= kBiasUnits) continue;
            __try {
                u8* b = *(u8**)(x.unit + 0x1CC); unsigned c = *(uint16_t*)(x.unit + 0x1C0);
                if (b && c) t[n++] = {(uintptr_t)b, (uintptr_t)b + c * 0x230, -2, false};
            } __except (EXCEPTION_EXECUTE_HANDLER) {}
        }
        ReleaseSRWLockExclusive(&g_extraLock);
    }
    if (g_biasOn > 0 || g_gpuOn >= 0 || g_flareN > 0 || g_coneN > 0)   // Blizzard 2026-11-24: also for the GPU flake size rule; Lumen11: flares
        for (size_t i = 0; i < g_sets.size() && n < kBiasUnits; i++) {
            Set& s = g_sets[i];
            if (!s.unit || s.muted) continue;
            __try {
                u8* b = *(u8**)(s.unit + 0x1CC); unsigned c = *(uint16_t*)(s.unit + 0x1C0);
                if (b && c) t[n++] = {(uintptr_t)b, (uintptr_t)b + c * 0x230, (int)i, s.core};
            } __except (EXCEPTION_EXECUTE_HANDLER) {}
        }
    for (int k = 0; k < g_demoN && g_gpuOn >= 0; k++) {   // Cine4 2026-11-25: cut-scene units with LP1 GPU flakes
        __try {
            u8* u = (u8*)g_demoUnits[k].unit;
            u8* b = *(u8**)(u + 0x1CC); unsigned c = *(uint16_t*)(u + 0x1C0);
            if (b && c) t[n++] = {(uintptr_t)b, (uintptr_t)b + c * 0x230, kBiasUnits + k, false};
        } __except (EXCEPTION_EXECUTE_HANDLER) {}
    }
    LONG cur = g_biasCur;
    if (n == g_biasTabN[cur] && !memcmp(g_biasTab[cur], t, n * sizeof(BiasUnit))) return;
    LONG nx = cur ^ 1;
    memcpy(g_biasTab[nx], t, n * sizeof(BiasUnit));
    g_biasTabN[nx] = n;
    MemoryBarrier();
    InterlockedExchange(&g_biasCur, nx);
}

void CullFrame() {   // main thread, every mission frame: which effect units' sprites the draw workers test
    BiasFrame();   // Flicker2 2026-11-24
    Indoor* d = g_indoor;
    LONG cur = g_cullCur;
    CullUnit t[kCullUnits];
    int n = 0, lp2 = 0;
    if (g_cullOn > 0 && d && d->nx) {
        for (size_t i = 0; i < g_sets.size() && i < (size_t)kCullUnits && n < kCullUnits; i++) {
            Set& s = g_sets[i];
            if (!s.unit || s.muted || !s.res) continue;
            if (!s.cullDone) CullFlags(i, s);
            __try {
                u8* b = *(u8**)(s.unit + 0x1CC); unsigned c = *(uint16_t*)(s.unit + 0x1C0);
                if (b && c) t[n++] = {(uintptr_t)b, (uintptr_t)b + c * 0x230, (int)i};
            } __except (EXCEPTION_EXECUTE_HANDLER) {}
        }
        // 1-08's own weather (uPlanetEffectVFRWeather, vtable 0x0160A428, move line 48) where no LP1 core weather runs
        // (Mission 2 so far; lp1_weather.cpp switches it per LP1 zone): all of it is outdoor snow
        __try {
            u8* su = *(u8**)0x018D0CD0;
            for (u8* u = su ? *(u8**)(su + 0x20 + 48 * 0x18 + 0xC) : nullptr; u && n < kCullUnits; u = *(u8**)(u + 0xC)) {
                if (*(uintptr_t*)u != 0x0160A428) continue;
                u8* b = *(u8**)(u + 0x1CC); unsigned c = *(uint16_t*)(u + 0x1C0);
                if (b && c) { t[n++] = {(uintptr_t)b, (uintptr_t)b + c * 0x230, -1}; lp2++; }
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {}
    }
    g_cullLp2Units = lp2;
    if (n == g_cullTabN[cur] && !memcmp(g_cullTab[cur], t, n * sizeof(CullUnit))) return;   // unchanged
    LONG nx = cur ^ 1;
    memcpy(g_cullTab[nx], t, n * sizeof(CullUnit));
    g_cullTabN[nx] = n;
    MemoryBarrier();
    InterlockedExchange(&g_cullCur, nx);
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
bool g_footExternal;   // SnowFeel 2026-11-28: lp1_snowfeel.cpp spawns the puffs on LP2's real foot contacts instead
void FootFrame(double now) {
    u8* pl = (u8*)Lp1MissionPlayer();
    if (!pl || g_snow.empty() || g_footExternal) { g_haveFoot = false; return; }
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
    LoadIndoor(g_stage);   // Flake3 2026-11-07: also with Effects=0 (1-08's LP2 weather is kept out of interiors too)
    if (!g_enabled || g_stage.empty()) return;
    LoadList(g_stage);
    LoadGround(g_stage);
    LoadSnow(g_stage);
    LoadCol(g_stage);   // Flake4 2026-11-08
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
    if (!g_active) { CullFrame(); return; }   // Flake3 2026-11-07: LP2 weather units only
    g_frame++;
    g_missionFrames++;
    float cam[3], yaw[2];
    if (!Camera(cam, yaw)) return;
    const Zone* wz = ZoneFor(cam[0], cam[1], cam[2], 8);
    for (int i = 0; i < 3; i++) g_wind[i] = wz ? wz->wind * wz->wd[i] : 0.f;
    for (Set& s : g_sets) FrameSet(s, cam, yaw, now);
    FootFrame(now);
    CullFrame();   // Flake3 2026-11-07
}

void OnUnload(const char*) {
    // the area unload frees the units itself; only forget them (FrameSet re-checks the move line before every use)
    for (Set& s : g_sets) { s.unit = nullptr; s.res = nullptr; }
    for (Res& r : g_res) r.res = nullptr;
    g_evRes.clear(); g_evResDone = false; g_evEfl.clear();   // Flake4 2026-11-08
    g_active = false;
    g_cullTabN[0] = g_cullTabN[1] = 0;   // Flake3 2026-11-07: the units are going away
    g_biasTabN[0] = g_biasTabN[1] = 0;   // Flicker2 2026-11-24
    g_stage.clear();   // Fix2 2026-12-02: the stage is gone (an LP2 chapter unloads it now too): `fx status` said s104 in LP2 1-3
}


// ---- sprite-buffer diagnosis: LP2 effect drawers ask FUN_00712560 (thiscall, size) for another 128 KB chunk of the
// per-frame primitive buffer; when none is granted, the rest of that element's sprites are skipped for the frame.
using PrimChunk_t = void(__fastcall*)(void* self, void* edx, uint32_t size);
PrimChunk_t oPrimChunk;
volatile LONG g_chunkCalls, g_chunkFails; volatile LONG64 g_chunkBytes;
LONG g_chunkFailsTotal, g_chunkCallsLastSec, g_chunkFailsLastSec, g_chunkFrames;
void __fastcall PrimChunkDetour(void* self, void* edx, uint32_t size) {
    void* before = nullptr;
    __try { before = *(void**)((u8*)self + 0x10); } __except (EXCEPTION_EXECUTE_HANDLER) {}   // +0x10 = chunk pointer, +8 = its size
    oPrimChunk(self, edx, size);
    InterlockedIncrement(&g_chunkCalls); InterlockedAdd64(&g_chunkBytes, size);
    void* after = nullptr;
    __try { after = *(void**)((u8*)self + 0x10); } __except (EXCEPTION_EXECUTE_HANDLER) {}
    if (after == before) InterlockedIncrement(&g_chunkFails);
}

const Lp1StageHook kHook = {"fx", nullptr, OnLoad, OnFrame, nullptr, OnUnload};

}  // namespace

// Crumble7 2026-12-02: an LP1 effect unit another file spawned (converted LP1 set): its sprites are drawn without LP2's
// depth shift (see g_extra), until it leaves the effect line or the area ends. Game thread.
void Lp1FxDepthOffsetUnit(void* unit) {
    if (!unit) return;
    AcquireSRWLockExclusive(&g_extraLock);
    ExtraUnit* free = nullptr;
    bool have = false;
    for (auto& x : g_extra) { if (x.unit == unit) have = true; else if (!x.unit && !free) free = &x; }
    if (!have && free) { free->unit = (u8*)unit; free->exits = AreaExitCount(); }
    ReleaseSRWLockExclusive(&g_extraLock);
}
// Break4 2026-12-22 (s223-WC02): an LP1 effect unit another file spawned gets LP1's zone wind as its mWindForceVec
// (+0x200), as lp1_fx's own sets do each frame. Without it the borrowed area's wind (1-08, outdoors) blew sh0100's
// hatch smoke (LP1 windMode 1, k 0.575) out of the room at ~29 cm per tick; in LP1 it stays (s223 zone wind 0).
// Game thread; the caller checks the unit is alive.
void Lp1FxWindUnit(void* unit) {
    if (!unit || g_noWind) return;
    __try { float* w = (float*)((u8*)unit + kOffWind); w[0] = g_wind[0]; w[1] = g_wind[1]; w[2] = g_wind[2]; }
    __except (EXCEPTION_EXECUTE_HANDLER) {}
}
// lp1_weather.cpp: while converted LP1 effects run, 1-08's LP2 weather stays hidden (LP1 draws its own).
bool Lp1FxOwnsWeather() { return g_active && g_enabled > 0; }
// Flake3 2026-11-07: lp1_weather.cpp: LP1's ScrList for this stage has no core weather set (s121): LP1 has no falling snow
// there at all, so 1-08's LP2 weather stays hidden too. [LP1Test] FxIndoorCull=0 = the old behaviour.
bool Lp1FxNoLp1Weather() { return g_cullOn > 0 && g_stageCore == 0; }
// Sound4 2026-11-26: ground.bin's height for lp1_objsfx.cpp (s111 drips land there); -1e9 = no ground / not loaded
float Lp1FxGroundAt(float x, float z) { return GroundAt(x, z); }
// Geo 2026-11-26: lp1_zonecolor.cpp: the live units of LP1's stage sets (core weather + scenery sets). LP1 never gives
// these its SceneBox effect colour (setupTiles / uPlanetEffectField skip the zone-colour constructors). Game thread.
int Lp1FxUnits(void** out, int max) {
    int n = 0;
    for (const Set& s : g_sets)
        if (s.unit && n < max) out[n++] = s.unit;
    return n;
}
bool Lp1EventEffect(unsigned n, const char* who);   // Flake4 2026-11-08: lp1_stage2.cpp (door fx event)
int Lp1WeatherZoneState(); bool Lp1WeatherMasked();   // Flake4 2026-11-08: lp1_weather.cpp

// Flake4 2026-11-08: LP1 event op 0x18's shot-hit effect (lp1_stage2.cpp Lp1EventEffect). lp1_event_fx.py casts LP1's
// static ray offline (stage tama collision + Havok material) and converts the LP1 effect LP1 would spawn there
// (FUN_0067ECE0 -> sh0000 / sh0001 / sh0700 / sh0702, groupNo 1, materialNo by sPlanetEffect::materialVariant) to
// lpc\fx\unit\ev_*.efl; its textures / anims are the res lines of lpc\fx\unit\ev_fx.txt (loaded once per stage, flag 1).
// The effect is yawed to face back along the shot (LP1 passes the direction from -> to; how its emitters use it is
// not decoded: approximation). [LP1Test] EventEffects (lp1_stage2.cpp) switches the whole op.
static u8* SpawnRot(void* mgr, void* res, const float* p, const float* r) {   // Flake4 2026-11-08 (no C++ objects: __try)
    Lp2LockSnap lp2snap925;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try { return ((Spawn_t)kSpawn)(mgr, res, p, r, 0, 0.f); } __except (Lp2LockFault(GetExceptionCode(), lp2snap925, "lp1_fx.cpp:925")) { return nullptr; }
}
// SnowFeel 2026-11-28 (lp1_snowfeel.cpp): zone weather at a position (-1 = no zones), the snow.bin ground, a unit effect
// (lpc\fx\unit\*.efl, textures from lpc\fx\unit\fx.txt loaded at the stage load) spawned with a yaw, foot puffs handover.
int Lp1FxWeatherAtPos(float x, float y, float z) { if (!g_active || g_zones.empty()) return -1; return WeatherAt(x, y, z) ? 1 : 0; }
int Lp1FxSnowAt(const float p[3]) { return g_active ? SnowAt(p) : -1; }
void Lp1FxFootExternal(bool on) { g_footExternal = on; }
bool Lp1FxSpawnUnit(const char* efl, const float pos[3], float yaw) {
    static std::map<std::string, void*> cache;
    static std::string cacheStage;
    if (!efl || !*efl || g_enabled <= 0 || !g_active) return false;
    if (cacheStage != g_stage) { cache.clear(); cacheStage = g_stage; }   // resources go with the stage's
    auto it = cache.find(efl);
    void* res = it != cache.end() ? it->second : (cache[efl] = LoadEfl(efl));
    void* mgr = *(void**)kEffectMgr;
    if (!res || !mgr) return false;
    float p[4] = {pos[0], pos[1], pos[2], 0}, r[4] = {0, yaw, 0, 0};
    return SpawnRot(mgr, res, p, r) != nullptr;
}
bool Lp1FxSpawnHit(const char* efl, const float pos[3], const float from[3]) {
    if (!efl || !*efl || g_enabled <= 0) return false;
    if (!g_evResDone) {
        g_evResDone = true;
        std::wstring file = g_gameDir + L"\\nativePC\\lpc\\fx\\unit\\ev_fx.txt";
        if (FILE* f = _wfopen(file.c_str(), L"rb")) {
            char line[512], a[260], b[32];
            while (fgets(line, sizeof(line), f))
                if (sscanf_s(line, "res %31s %259s", b, (unsigned)sizeof(b), a, (unsigned)sizeof(a)) == 2) { Res r; r.cls = b; r.path = a; g_evRes.push_back(r); }
            fclose(f);
        }
        int ok = 0;
        for (Res& r : g_evRes) { r.res = LoadRes(ResGetDti(r.cls), r.path.c_str()); ok += r.res != nullptr; }   // Puff 2026-11-24: + rModel
        Log("lp1 fx: event hit effects: %d / %zu textures + anims loaded (lpc\\fx\\unit\\ev_fx.txt)", ok, g_evRes.size());
    }
    void*& res = g_evEfl[efl];
    if (!res) res = LoadEfl(efl);
    void* mgr = *(void**)kEffectMgr;
    if (!res || !mgr) { g_evFailed++; return false; }
    float dx = from[0] - pos[0], dz = from[2] - pos[2];
    float p[4] = {pos[0], pos[1], pos[2], 0}, r[4] = {0, (dx * dx + dz * dz > 1.f) ? atan2f(dx, dz) : 0.f, 0, 0};
    u8* u = SpawnRot(mgr, res, p, r);
    if (u) g_evSpawned++; else g_evFailed++;
    return u != nullptr;
}

// GreenEye 2026-11-28: unit effects on another unit's joint (lp1_greeneye.cpp: the Green Eye's break / stage effects,
// lpc\fx\ak10 from lp1_ak10_fx.py). The list's "res" lines (textures / anims / models) are loaded once per file and
// kept; the effect unit is spawned at the parent, then parented (uCoord mpParent +0x24 = the unit, mParentNo +0x28 =
// the joint ID, local position 0): LP2 then follows the joint (elements with common +0x3C use their own joint ID).
std::map<std::string, std::vector<Res>> g_unitRes;
bool Lp1FxLoadResList(const char* rel) {
    if (!rel || !*rel) return false;
    auto it = g_unitRes.find(rel);
    if (it != g_unitRes.end()) return !it->second.empty();
    std::vector<Res>& v = g_unitRes[rel];
    std::wstring file = g_gameDir + L"\\nativePC\\" + std::wstring(rel, rel + strlen(rel));
    if (FILE* f = _wfopen(file.c_str(), L"rb")) {
        char line[512], a[260], b[32];
        while (fgets(line, sizeof(line), f))
            if (sscanf_s(line, "res %31s %259s", b, (unsigned)sizeof(b), a, (unsigned)sizeof(a)) == 2) { Res r; r.cls = b; r.path = a; v.push_back(r); }
        fclose(f);
    }
    int ok = 0;
    for (Res& r : v) { r.res = LoadRes(ResGetDti(r.cls), r.path.c_str()); ok += r.res != nullptr; }
    Log("lp1 fx: unit effects %s: %d / %zu textures + anims + models loaded", rel, ok, v.size());
    return !v.empty();
}
static bool ReadPos(u8* u, float* pos) {
    __try { pos[0] = *(float*)(u + 0x30); pos[1] = *(float*)(u + 0x34); pos[2] = *(float*)(u + 0x38); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
static void Parent(u8* u, void* parent, int joint) {   // no C++ objects: __try
    __try {
        *(void**)(u + 0x24) = parent;
        *(u8*)(u + 0x28) = (u8)joint;
        float* p = (float*)(u + 0x30); p[0] = p[1] = p[2] = 0.f;
        float* q = (float*)(u + 0x40); q[0] = q[1] = q[2] = 0.f; q[3] = 1.f;
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}
void* Lp1FxSpawnOn(const char* efl, void* parent, int joint) {
    if (!efl || !*efl || !parent || g_enabled <= 0) return nullptr;
    void*& res = g_evEfl[efl];
    if (!res) res = LoadEfl(efl);
    float pos[3] = {};
    if (!res || !ReadPos((u8*)parent, pos)) { g_evFailed++; return nullptr; }
    u8* u = Spawn(res, pos, 0);
    if (!u) { g_evFailed++; return nullptr; }
    Parent(u, parent, joint);
    g_evSpawned++;
    return u;
}
// Hive4 2026-12-02: an LP1 unit effect at a world position, not parented (lp1_ak10fx.cpp's beam: a parented unit took
// the owner joint's scale and its particle stream all but vanished); the caller moves / turns it every frame.
void* Lp1FxSpawnFree(const char* efl, const float pos[3]) {
    if (!efl || !*efl || g_enabled <= 0) return nullptr;
    void*& res = g_evEfl[efl];
    if (!res) res = LoadEfl(efl);
    u8* u = res ? Spawn(res, pos, 0) : nullptr;
    if (u) g_evSpawned++; else g_evFailed++;
    return u;
}
bool Lp1FxUnitLive(void* u) { return UnitAlive((u8*)u); }
void Lp1FxEnd(void* u) { Kill((u8*)u); }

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

// ---- fx probe (flicker tool, Flake 2026-11-04): which sort key each element of the first core set gets per frame.
// LP2's type-0 updater FUN_005F7840 (ECX uEffect, EAX element instance, 1 stack arg) submits one 40-byte draw record per
// sprite through FUN_004A68B0 (thiscall ctx, records, count; RET 8); record dword 2 is the sort key
// ((layer << 15 | depth15) << 12 | id12, sorted by the command executor 0x00499660). Equal keys are drawn in no fixed
// order. Door "fx probe N" writes <game>\fxprobe.csv: per frame and element, sprites / min / max depth key.
void* oElemUpdate; volatile u8* g_probeInst; volatile int g_probeLeft;
volatile int g_keysLeft;   // Flake2 2026-11-06: fx keys
volatile int g_hideOn;     // Flake2 2026-11-06: fx hide (drop chosen units' / elements' draw records)
// Flake3 2026-11-07: always on now (the indoor cull needs to know which element a record comes from), and the pointer is
// cleared again when the element is done, so records other code submits later on this thread are not attributed to it.
// uEffect::drawType0 is __thiscall-like with EAX = element instance and one stack argument, RET 4.
static void __stdcall StashPrim(void* prim) { if (g_tlsPrim != TLS_OUT_OF_INDEXES) TlsSetValue(g_tlsPrim, prim); }   // Flicker2 2026-11-24
__declspec(naked) void ElemUpdateDetour() {
    __asm {
        mov fs:[0x14], eax          // TIB ArbitraryUserPointer: per thread (elements are drawn on worker threads)
        mov g_probeInst, eax
        push eax                    // Flicker2 2026-11-24: keep drawType0's ECX for this thread (view data for the
        push ecx                    // LP1 depth offset at submit time)
        push edx
        push ecx
        call StashPrim              // __stdcall: pops its argument
        pop edx
        pop ecx
        pop eax
        push dword ptr [esp + 4]    // the one stack argument
        call oElemUpdate            // RET 4 pops the copy
        mov dword ptr fs:[0x14], 0  // Flake3 2026-11-07
        ret 4
    }
}
// Cine14 2026-12-24: LP1's last sprite pass. LP1 0x004D86F0 puts an element with header layer 1 into draw pass 10, and its screen
// filters (tone map, level correct, ...) all run in pass 9 (uFilter mPass 5, table 0x00C57404), so those sprites are drawn AFTER
// the exposure and the grade: their colours are screen colours. LP2 0x005B4EA0 knows 9 / 15 / 11 / 7 (draw block byte 1 = other /
// 1 / 2 / 3 -> instance +0x1DB), 15 is still before our cut-scene filters; pass 16 (uFilter mPass 7) comes after them. Our converter
// writes byte 1 = 4 (no LP2 set uses it; LP2 itself would take pass 9). [LP1Test] FxLatePass=0 = pass 11 as before.
// thiscall-like: EDX = element number, one stack argument (the unit), RET 4. Instance +0x14 = draw block.
using InitState_t = void(__fastcall*)(void* ecx, uint32_t no, u8* unit);
InitState_t oInitState; int g_latePass = 1; volatile LONG g_lateSeen;
void __fastcall InitStateDetour(void* ecx, uint32_t no, u8* unit) {
    oInitState(ecx, no, unit);
    u8* el = *(u8**)(unit + 0x1CC) + no * 0x230; const u8* draw = *(const u8**)(el + 0x14);
    if (draw && draw[1] == 4) { el[0x1DB] = g_latePass ? 16 : 11; InterlockedIncrement(&g_lateSeen); }
}
// Cine14 2026-12-24: LP1's mode-2 ribbon ends at the instance point WITHOUT the element's own offset p0 (0x004DA4A0 gives
// 0x004E3920 the shape sample only); LP2's end point is the spawn point, which has p0 in it: d22x02's gun flame started
// twice as far from the gun. The converter leaves p0 at draw +0x1B8 (u16 0x4C50 "PL", 3 x s16 cm); taken off here.
// historyInitMode2 0x005CDD90: ecx = emitter, stack (unit, particle, draw + 0x1B0, end point), ret 0x10.
using RibbonInit_t = void(__fastcall*)(void* ecx, void* edx, void* unit, void* part, const u8* blk, const float* end);
RibbonInit_t oRibbonInit; int g_ribbonTail = 1; volatile LONG g_ribbonSeen;
void __fastcall RibbonInitDetour(void* ecx, void* edx, void* unit, void* part, const u8* blk, const float* end) {
    if (blk && g_ribbonTail && *(const uint16_t*)(blk + 8) == 0x4C50) {
        float e[8]; memcpy(e, end, sizeof e); const int16_t* p0 = (const int16_t*)(blk + 10);
        for (int i = 0; i < 3; i++) e[i] -= p0[i];
        InterlockedIncrement(&g_ribbonSeen); oRibbonInit(ecx, edx, unit, part, blk, e); return;
    }
    oRibbonInit(ecx, edx, unit, part, blk, end);
}
using Submit_t = int(__fastcall*)(void* ctx, void* edx, uint32_t* recs, int n);
Submit_t oSubmit;
u8* g_probeUnit; FILE* g_probeFile; int g_probeFrame;
u8* g_probeUnits[8]; int g_probeNU; void* g_pCtx[8]; int g_pCtxN[8]; int g_pUnitRecs[8];   // our units: render context of their first record, and how many contexts they used this frame
int g_pCnt[64], g_pMin[64], g_pMax[64], g_pOrder[64], g_pSeq, g_pElCtx[64]; void* g_ctxSeen[32]; int g_ctxSeenN;
int CtxIndex(void* c) { for (int i = 0; i < g_ctxSeenN; i++) if (g_ctxSeen[i] == c) return i; if (g_ctxSeenN < 32) { g_ctxSeen[g_ctxSeenN] = c; return g_ctxSeenN++; } return 31; }
volatile LONG g_submitRejects, g_submitRejectedRecs, g_submitRecs; int g_submitCap, g_submitPeak;
// Flake2 2026-11-06: "fx keys N" = every draw record's FULL sort key per frame (layer | depth15 | id12), grouped by
// (our unit, element, key) -> <game>\fxkeys.csv. Shows ties between units and per-frame changes of the low bits.
std::map<std::tuple<int, int, uint32_t, void*, uint32_t, uint32_t>, int> g_keyAgg;   // src, el, key, ctx, texture handle (dword 0 bits 16-25), the element's own texture
SRWLOCK g_keyLock = SRWLOCK_INIT;
struct VtxCheck { const uint32_t* p; uint32_t h; int src; };   // fx keys: vertex data hashed at submit, checked again at Present
std::vector<VtxCheck> g_vtx;
static uint32_t VtxHash(const uint32_t* p) {
    uint32_t h = 2166136261u;
    __try { for (int i = 0; i < 32; i++) h = (h ^ p[i]) * 16777619u; } __except (EXCEPTION_EXECUTE_HANDLER) { h = 0; }
    return h;
}
FILE* g_keysFile; int g_keysFrame;
static uint32_t HandleTex(uint32_t h) {   // the texture LP2's shared cPrimTexHandleManager (sPrimitive +0x11c) holds at handle h
    __try { u8* sp = *(u8**)0x018DE81C; u8* m = *(u8**)(sp + 0x11C); return *(uint32_t*)(*(u8**)(m + 4) + h * 0x14); }
    __except (EXCEPTION_EXECUTE_HANDLER) { return 0xDEADDEAD; }
}
static uint32_t ElemTex() {   // texture of the element instance this thread is drawing (inst +0x1A0 -> +8, as FUN_005F7610)
    __try { u8* ip = (u8*)(uintptr_t)__readfsdword(0x14); return ip ? *(uint32_t*)(*(u8**)(ip + 0x1A0) + 8) : 0; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return 0xDEADDEAD; }
}
void KeysPresent() {
    if (g_keysLeft <= 0 || !g_keysFile) return;
    AcquireSRWLockExclusive(&g_keyLock);
    for (auto& kv : g_keyAgg)
        fprintf(g_keysFile, "%d,%d,%d,%08X,%u,%u,%03X,%p,%u,%08X,%08X,%d\n", g_keysFrame, std::get<0>(kv.first), std::get<1>(kv.first), std::get<2>(kv.first),
                std::get<2>(kv.first) >> 27, (std::get<2>(kv.first) >> 12) & 0x7FFF, std::get<2>(kv.first) & 0xFFF, std::get<3>(kv.first),
                std::get<4>(kv.first), std::get<5>(kv.first), HandleTex(std::get<4>(kv.first)), kv.second);
    {   // vertex data of this batch overwritten before Present? (per our unit)
        int tot[9] = {}, chg[9] = {};
        for (auto& v : g_vtx) { int s = v.src < 0 ? 8 : (v.src & 7); tot[s]++; if (VtxHash(v.p) != v.h) chg[s]++; }
        for (int s = 0; s < 9; s++) if (tot[s]) fprintf(g_keysFile, "%d,%d,-9,VTX,0,0,0,0,%d,0,0,%d\n", g_keysFrame, s == 8 ? -1 : s, chg[s], tot[s]);
        g_vtx.clear();
    }
    g_keyAgg.clear(); g_keysFrame++;
    if (--g_keysLeft <= 0) { fclose(g_keysFile); g_keysFile = nullptr; }
    ReleaseSRWLockExclusive(&g_keyLock);
}
// record dword 4 = the context's packed constant block (7 pointers: +0 light, +8 texture params, +0x10 colour block,
// ...), attached when the draw flags have any of 0x88900A0. Hash of what the pointers point at (Flake2 2026-11-06).
static uint32_t BlockHash(const uint32_t* rec) {
    uint32_t h = 0;
    __try {
        const uint32_t* blk = (const uint32_t*)(uintptr_t)rec[4];
        if (blk) for (int k = 0; k < 7; k++) {
            h = h * 16777619u ^ (blk[k] ? 1u + k : 0u);
            const uint32_t* q = (const uint32_t*)(uintptr_t)blk[k];
            if (q && (k == 0 || k == 2 || k == 4)) for (int w = 0; w < (k == 4 ? 12 : 4); w++) h = (h ^ q[w]) * 16777619u;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) { h = 0xDEADDEAD; }
    return h;
}
static void Attribute(int* src, int* el) {   // which of our units / elements this thread is drawing (fx probe / keys)
    __try {
        u8* ip = (u8*)(uintptr_t)__readfsdword(0x14);
        for (int k = 0; k < g_probeNU && ip; k++) {
            u8* a2 = *(u8**)(g_probeUnits[k] + 0x1CC); unsigned c2 = *(uint16_t*)(g_probeUnits[k] + 0x1C0);
            if (a2 && ip >= a2 && ip < a2 + c2 * 0x230) { *src = k; *el = (int)((ip - a2) / 0x230); break; }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}
int g_hideU[32], g_hideE[32]; volatile int g_hideN;   // (probe unit index, element or -1); fixed arrays: read by worker threads
// Flake3 2026-11-07: indoor cull of outdoor-born sprites (see LoadIndoor). A type-0 sprite is one record (count 1) with 4
// vertices of 0x20 bytes at record dword 5, all at the sprite centre (the shader expands them): +0 position, +0xC colour
// (byte +0xF alpha; uEffect::drawType0 0x005F7840 skips sprites with alpha 0). Returns true = drop this submit.
static bool IndoorCull(uint32_t* recs, int n) {
    uintptr_t ip = (uintptr_t)__readfsdword(0x14);
    if (!ip) return false;
    LONG cur = g_cullCur, cn = g_cullTabN[cur];
    const CullUnit* cu = nullptr;
    for (LONG k = 0; k < cn && k < kCullUnits; k++)
        if (ip >= g_cullTab[cur][k].base && ip < g_cullTab[cur][k].end) { cu = &g_cullTab[cur][k]; break; }
    if (!cu) return false;
    unsigned el = (unsigned)((ip - cu->base) / 0x230);
    if (cu->row >= 0 && (el >= (unsigned)kCullEls || !g_cullFlags[cu->row][el])) return false;
    Indoor* d = g_indoor;
    if (!d || !d->nx) return false;
    bool drop = false;
    __try {
        for (int i = 0; i < n; i++) {
            u8* v = (u8*)(uintptr_t)recs[i * 10 + 5];
            if (!v || recs[i * 10 + 7] != 4) continue;   // 4 vertices: a sprite
            const float* p = (const float*)v;
            float w = IndoorAt(*d, p[0], p[1], p[2]);
            if (!(g_cullTested++ & 255)) {   // racy counter (statistics only; no locked add per sprite)
                volatile float* smp = g_cullSample[cu->row < 0 ? 1 : 0];
                smp[0] = p[0]; smp[1] = p[1]; smp[2] = p[2]; smp[3] = w;
            }
            if (w <= g_cullLo || !WeatherOffAt(*d, p[0], p[1], p[2])) continue;   // outside, or LP1 lets it snow here
            if (w >= g_cullHi && n == 1) { InterlockedIncrement(&g_cullDropped); drop = true; break; }
            float t = w >= g_cullHi ? 1.f : (w - g_cullLo) / (g_cullHi - g_cullLo);
            unsigned keep = (unsigned)((1.f - t * t * (3.f - 2.f * t)) * 256.f);   // smoothstep fade
            for (int q = 0; q < 4; q++) v[q * 0x20 + 0xF] = (u8)((v[q * 0x20 + 0xF] * keep) >> 8);
            InterlockedIncrement(&g_cullFaded);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    return drop;
}
// Lumen11 2026-12-02: the light's occlusion (LP1: a GPU test of a +0x11C cm sphere at the light): the share of 5 segments
// camera -> light (centre and 4 points occ / 2 away across the view) that reach it without hitting the stage collision.
// Once per flare per frame (the first worker to draw it).
static float FlareVisibility(int fi, const Flare& f, const float* cp, const float* rx, const float* ux) {
    LONG fr = (LONG)g_frame;
    if (InterlockedExchange(&g_flareVisFrame[fi], fr) == fr) return g_flareVis[fi];
    if (!ColLoaded() || f.occ <= 0.f) { g_flareVis[fi] = 1.f; return 1.f; }
    float dir[3] = {f.pos[0] - cp[0], f.pos[1] - cp[1], f.pos[2] - cp[2]};
    float len = sqrtf(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
    if (len < 1.f) { g_flareVis[fi] = 1.f; return 1.f; }
    float back = (std::min)(f.occ, len * 0.5f) / len;   // stop short of the light by the sphere's radius
    int seen = 0;
    for (int k = 0; k < 5; k++) {
        float o = k == 0 ? 0.f : f.occ * 0.5f, sx = k == 1 ? o : k == 2 ? -o : 0.f, sy = k == 3 ? o : k == 4 ? -o : 0.f;
        float b[3];
        for (int a = 0; a < 3; a++) b[a] = f.pos[a] - dir[a] * back + rx[a] * sx + ux[a] * sy;
        if (!SegHit(cp, b)) seen++;
    }
    g_flareVis[fi] = seen / 5.f;
    return g_flareVis[fi];
}
// Lumen11 2026-12-02: one flare sub-sprite's records (see g_flares). vx = CBViewProjectionEx (fViewI at +16, fProj at +32).
static void FlareRecords(uint32_t* recs, int n, int fi, const float* vx) {
    const Flare& f = g_flares[fi];
    const float* rx = vx + 16;        // fViewI rows: right, up, back (toward the viewer), position
    const float* ux = vx + 16 + 4;
    const float* ax = vx + 16 + 8;
    const float* cp = vx + 16 + 12;
    float p00 = vx[32], p11 = vx[32 + 5];
    if (!(p00 > 0.01f && p11 > 0.01f)) return;
    float H = g_flareRefH > 100.f ? g_flareRefH : 1440.f, W = H * p11 / p00;   // our aspect at LP1's pixel scale
    float vis = -1.f;
    for (int i = 0; i < n; i++) {
        u8* v = (u8*)(uintptr_t)recs[i * 10 + 5];
        if (!v || recs[i * 10 + 7] != 4) continue;
        const float* p = (const float*)v;
        float rel[3] = {p[0] - cp[0], p[1] - cp[1], p[2] - cp[2]};
        float xc = rel[0] * rx[0] + rel[1] * rx[1] + rel[2] * rx[2];
        float yc = rel[0] * ux[0] + rel[1] * ux[1] + rel[2] * ux[2];
        float zb = rel[0] * ax[0] + rel[1] * ax[1] + rel[2] * ax[2];
        float d = -zb, dist = sqrtf(rel[0] * rel[0] + rel[1] * rel[1] + rel[2] * rel[2]);
        float k = 1.f;
        if (d <= 1.f) k = 0.f;                                                  // the light is behind the camera
        if (k > 0.f && f.fade > 0.f) k = dist < f.fade ? 1.f - dist / f.fade : 0.f;
        if (k > 0.f) {   // edge fade (LP1 0x004F5B00): the light's pixel off the viewport by e -> 1 - e / r
            float px = (p00 * xc / d + 1.f) * 0.5f * W, py = (1.f - p11 * yc / d) * 0.5f * H;
            float ex = px < 0.f ? -px : px > W ? px - W : 0.f, ey = py < 0.f ? -py : py > H ? py - H : 0.f;
            if (ex > 0.f || ey > 0.f) {
                float r = (W + H) * 0.5f / d * f.edge;
                if (ex > 0.f) k *= ex < r ? 1.f - ex / r : 0.f;
                if (ey > 0.f) k *= ey < r ? 1.f - ey / r : 0.f;
            }
        }
        if (k > 0.f) {
            if (vis < 0.f) vis = FlareVisibility(fi, f, cp, rx, ux);
            k *= vis;
        }
        unsigned keep = k <= 0.f ? 0u : k >= 1.f ? 256u : (unsigned)(k * 256.f);
        for (int q = 0; q < 4; q++) v[q * 0x20 + 0xF] = (u8)((v[q * 0x20 + 0xF] * keep) >> 8);
        if (!keep) { InterlockedIncrement(&g_flareHidden); continue; }
        float size = f.scale * 2.f * d / (p11 * H);
        int sz = (int)(size * 256.f + 0.5f) - 32768;
        if (sz > 32767) sz = 32767;
        int bias = -(int)(d - 30.f);
        if (bias < -32767) bias = -32767;
        if (bias > 0) bias = 0;
        float s = 1.f - 2.f * f.tpos, np[3];   // the ghost: mirrored across the view centre at the light's depth
        for (int a = 0; a < 3; a++) np[a] = cp[a] + rx[a] * xc * s + ux[a] * yc * s + ax[a] * zb;
        for (int q = 0; q < 4; q++) {
            float* vp = (float*)(v + q * 0x20);
            if (f.tpos != 0.f) { vp[0] = np[0]; vp[1] = np[1]; vp[2] = np[2]; }
            *(int16_t*)(v + q * 0x20 + 0x18) = (int16_t)sz;
            *(int16_t*)(v + q * 0x20 + 0x14) = (int16_t)bias;
        }
        InterlockedIncrement(&g_flareDrawn);
    }
}
// Hive6 2026-12-22: one LP1 glow sprite's view-cone / distance fade (see g_cones). cp = the camera position.
static void ConeRecords(uint32_t* recs, int n, const Cone& c, const float* cp) {
    for (int i = 0; i < n; i++) {
        u8* v = (u8*)(uintptr_t)recs[i * 10 + 5];
        if (!v || recs[i * 10 + 7] != 4) continue;
        const float* p = (const float*)v;
        float d[3] = {cp[0] - p[0], cp[1] - p[1], cp[2] - p[2]};
        float len = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]), k = 1.f;
        if (c.fade > 0.f) k = len < c.fade ? 1.f - len / c.fade : 0.f;
        if (k > 0.f && c.cone > 0.f && len > 1e-3f) {
            float dot = (d[0] * c.ax[0] + d[1] * c.ax[1] + d[2] * c.ax[2]) / len;
            float a = 2.f * acosf(dot < -1.f ? -1.f : dot > 1.f ? 1.f : dot);
            k = a < c.cone ? k * (1.f - a / c.cone) : 0.f;
        }
        unsigned keep = (unsigned)(k * 256.f);
        for (int q = 0; q < 4; q++) v[q * 0x20 + 0xF] = (u8)((v[q * 0x20 + 0xF] * keep) >> 8);
        InterlockedIncrement(keep ? &g_coneFaded : &g_coneHidden);
    }
}
// Flicker2 2026-11-24: LP1's depth offset per sprite (see g_biasTab). Vertex +0x14 = the s16 offset (negative = toward
// the camera), the same in all 4 vertices of a sprite (all at its centre; the shader expands them).
static void Lp1DepthOffset(uint32_t* recs, int n) {
    uintptr_t ip = (uintptr_t)__readfsdword(0x14);
    if (!ip) return;
    LONG cur = g_biasCur, cn = g_biasTabN[cur];
    const BiasUnit* bu = nullptr;
    for (LONG k = 0; k < cn && k < kTabUnits; k++)
        if (ip >= g_biasTab[cur][k].base && ip < g_biasTab[cur][k].end) { bu = &g_biasTab[cur][k]; break; }
    if (!bu) return;
    __try {
        u8* prim = g_tlsPrim != TLS_OUT_OF_INDEXES ? (u8*)TlsGetValue(g_tlsPrim) : nullptr;
        const float* vx = prim ? (const float*)(*(uintptr_t*)(prim + 0xC14) & ~(uintptr_t)0xF) : nullptr;   // CBViewProjectionEx
        if (!vx) { InterlockedIncrement(&g_biasNoView); return; }
        unsigned el = (unsigned)((ip - bu->base) / 0x230);   // Blizzard 2026-11-24: LP1 GPU flake size (see g_gpuFlags)
        int fi = bu->row >= 0 && bu->row < kBiasUnits && el < 4096 ? g_flareOf[bu->row][el] : -1;   // Lumen11 2026-12-02
        if (fi >= 0 && fi < g_flareN) {
            if (g_flareOn > 0) { FlareRecords(recs, n, fi, vx); return; }
            if (g_flares[fi].tpos > 0.2f || g_flares[fi].streak)   // off: world sprites at the light as before; no ghosts / streaks
                for (int i = 0; i < n; i++) {
                    u8* v = (u8*)(uintptr_t)recs[i * 10 + 5];
                    if (v && recs[i * 10 + 7] == 4) for (int q = 0; q < 4; q++) v[q * 0x20 + 0xF] = 0;
                }
        }
        int ci = bu->row >= 0 && bu->row < kBiasUnits && el < 4096 ? g_coneOf[bu->row][el] : -1;   // Hive6 2026-12-22
        if (g_coneOn && ci >= 0 && ci < g_coneN) ConeRecords(recs, n, g_cones[ci], vx + 16 + 12);
        const uint8_t* gf = bu->row < 0 ? nullptr : bu->row < kBiasUnits ? g_gpuFlags[bu->row]
                          : bu->row < kBiasUnits + kDemoUnits ? g_demoGpu[bu->row - kBiasUnits] : nullptr;   // Cine4 2026-11-25: + demo rows
        if (g_gpuOn >= 0 && gf && el < 4096 && gf[el]) {
            // Flake 2026-11-25: Small / LP1 size, near fade (Small), opacity (see g_gpuFlags)
            float p00 = vx[32], p11 = vx[32 + 5];
            float k = g_gpuOn == 1 ? (p00 > 0.01f ? (p11 / p00) / (16.f / 9.f) : 1.f) * g_flakeLp1 : g_flakeSmall;
            // Room1 2026-12-24: sparks that are no weather (gpu.txt "... lp1"): LP1's screen size whatever the cut-scene's lens. The
            // conversion holds at FOV 50 (P11 2.1445); no Small size, near fade or opacity
            bool spark = gf[el] == 2;
            if (spark) k = p11 > 0.01f ? 2.1445f / p11 : 1.f;
            if (k > 4.f) k = 4.f;
            g_gpuLastK = k;
            bool fade = !spark && g_gpuOn == 2 && g_flakeNear1 > 0.f;
            unsigned op = spark ? 256 : (unsigned)(g_flakeOpacity < 0 ? 0 : g_flakeOpacity > 100 ? 100 : g_flakeOpacity) * 256 / 100;
            const float* ax = vx + 16 + 8;    // fViewI row 2: the camera's z axis (points back toward the viewer)
            const float* cp = vx + 16 + 12;   // fViewI row 3: the camera position
            bool scale = k < 0.999f || k > 1.001f;
            if (scale || fade || op < 256) {
                LONG nearN = 0;
                for (int i = 0; i < n; i++) {
                    u8* v = (u8*)(uintptr_t)recs[i * 10 + 5];
                    if (!v || recs[i * 10 + 7] != 4) continue;
                    if (scale) {
                        int sz = (int)((*(int16_t*)(v + 0x18) + 32768) * k + 0.5f) - 32768;
                        if (sz > 32767) sz = 32767;
                        for (int q = 0; q < 4; q++) *(int16_t*)(v + q * 0x20 + 0x18) = (int16_t)sz;
                    }
                    unsigned keep = op;
                    if (fade) {
                        const float* p = (const float*)v;
                        float d = (cp[0] - p[0]) * ax[0] + (cp[1] - p[1]) * ax[1] + (cp[2] - p[2]) * ax[2];   // view depth (cm)
                        if (d < g_flakeNear1) {
                            float t = d <= g_flakeNear0 ? 0.f : (d - g_flakeNear0) / (g_flakeNear1 - g_flakeNear0);
                            keep = (unsigned)(keep * t * t * (3.f - 2.f * t));   // smoothstep
                            nearN++;
                        }
                    }
                    if (keep < 256)
                        for (int q = 0; q < 4; q++) v[q * 0x20 + 0xF] = (u8)((v[q * 0x20 + 0xF] * keep) >> 8);
                }
                if (nearN) InterlockedExchangeAdd(&g_gpuFadedNear, nearN);
                InterlockedIncrement(&g_gpuScaled);
            }
        } else if (g_gpuOn == 2 && bu->core && g_hazeNear1 > 0.f) {
            // Lumen6 2026-11-26: Small: the camera weather's haze puffs fade in front of the lens (see g_hazeNear0)
            const float* ax = vx + 16 + 8;
            const float* cp = vx + 16 + 12;
            LONG nearN = 0;
            for (int i = 0; i < n; i++) {
                u8* v = (u8*)(uintptr_t)recs[i * 10 + 5];
                if (!v || recs[i * 10 + 7] != 4) continue;
                const float* p = (const float*)v;
                float d = (cp[0] - p[0]) * ax[0] + (cp[1] - p[1]) * ax[1] + (cp[2] - p[2]) * ax[2];
                if (d >= g_hazeNear1) continue;
                float t = d <= g_hazeNear0 ? 0.f : (d - g_hazeNear0) / (g_hazeNear1 - g_hazeNear0);
                unsigned keep = (unsigned)(256.f * t * t * (3.f - 2.f * t));
                for (int q = 0; q < 4; q++) v[q * 0x20 + 0xF] = (u8)((v[q * 0x20 + 0xF] * keep) >> 8);
                nearN++;
            }
            if (nearN) InterlockedExchangeAdd(&g_hazeFadedNear, nearN);
        }
        if (g_biasOn <= 0 || (bu->row >= kBiasUnits && !(g_demoDepth > 0 && g_demoLp1[bu->row - kBiasUnits]))) return;   // Cine4 2026-11-25; Room1 2026-12-24: demo rows too
        const float* ax = vx + 16 + 8;    // fViewI row 2: the camera's z axis (points back toward the viewer)
        const float* cp = vx + 16 + 12;   // fViewI row 3: the camera position
        float p22 = vx[32 + 10], p32 = vx[32 + 14];   // fProj: near = P32 / P22
        float nearc = (p22 != 0.f) ? p32 / p22 : 0.f;
        float kf = nearc > 1.f ? 1.f + 1.f / nearc : 1.f;
        for (int i = 0; i < n; i++) {
            u8* v = (u8*)(uintptr_t)recs[i * 10 + 5];
            if (!v || recs[i * 10 + 7] != 4) continue;
            int b = *(int16_t*)(v + 0x14);
            if (b >= 0) continue;
            const float* p = (const float*)v;
            float d = (cp[0] - p[0]) * ax[0] + (cp[1] - p[1]) * ax[1] + (cp[2] - p[2]) * ax[2];   // view depth (cm)
            int nb;
            if (!(d > 0.f)) { nb = 0; InterlockedIncrement(&g_biasBehind); }
            else { float k = -b * kf; nb = -(int)(d * k / (d + k) + 0.5f); }
            if (bu->row == -2) nb = 0;   // Crumble7 2026-12-02: event sets matched to LP1's frames (Lp1FxDepthOffsetUnit)
            for (int q = 0; q < 4; q++) *(int16_t*)(v + q * 0x20 + 0x14) = (int16_t)nb;
        }
        InterlockedIncrement(&g_biasFixed);
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}
// Room1 2026-12-24 (d22x06's snow): a cut-scene's wind. LP1 copies sPlanetEffect's keyed mForceVec onto every effect unit
// (uEffectEdit::vfunc_22_updateForceVec 0x004D7AC0); ours had none (mWindForceVec 0; LP1 7 .. 9 cm a tick). lp1_demo_fx.py writes the
// keys to lpc\fx\demo\<demo>\wind.txt; written on the units after every picture and before a pre-run ([LP1Test] DemoWind=1; door fx
// test demowind 0|1). No file = nothing written, as before. (LP2's own updateWindForce 0x00DDABA0 never runs for these units.)
struct WindKey { float frame, v[3]; };
WindKey g_demoWindKeys[32]; int g_demoWindN;
float g_demoFrame = -1.f;                  // the timeline's frame after the last picture (Lp1FxDemoUnits)
int g_demoWind = -1; volatile LONG g_demoWindSet;
void DemoWindOn(uintptr_t u) {
    if (g_demoWind < 0 || g_demoWindN <= 0 || g_demoFrame < 0.f) return;
    int k = 0;
    while (k + 1 < g_demoWindN && g_demoWindKeys[k + 1].frame <= g_demoFrame + 1.f) k++;   // + 1: the picture being made
    static const float none[3] = {};
    __try { memcpy((void*)(u + kOffWind), g_demoWind ? g_demoWindKeys[k].v : none, 12); InterlockedIncrement(&g_demoWindSet); } __except (EXCEPTION_EXECUTE_HANDLER) {}
}
// Room1 2026-12-24 (d11x00's mist): in LP1, whenever the timeline changes mLoopFrame, the effect runs that many ticks extra at its
// next update (setter 0x004D4CF0: only on a new value, +0xC8 -> +0xCA; uEffect::advanceTime 0x004D8E40 uses +0xCA once). d11x00 keys it
// at the cuts (f391 50, f655 60), so the mist has filled the cave when the picture comes. LP2 has the same field (+0x10E) but reads it
// only at the effect's first update (advanceClock 0x005AD5E0, flag +0xE0 bit 0). Setting that bit again gives LP1's ticks: part +
// frames - 1. Our cut-scenes' effect units only ([LP1Test] DemoLoopFrames=1; door fx test demoloop 0|1).
uintptr_t DemoUnitList(uintptr_t u, char* path, size_t n);   // below
int g_demoLoop = -1; volatile LONG g_demoLoopSet;
using SetLoopFn = void(__thiscall*)(uintptr_t, uint32_t);
SetLoopFn oSetLoop;
void __fastcall SetLoopDetour(uintptr_t u, void*, uint32_t v) {
    uint32_t was = v;
    if (g_demoLoop > 0 && v >= 2 && v <= 600 && !g_demoGpuName.empty())
        __try { was = *(uint16_t*)(u + 0x10E); } __except (EXCEPTION_EXECUTE_HANDLER) {}
    oSetLoop(u, v);
    if (was == v) return;
    char path[128] = {};
    if (!DemoUnitList(u, path, sizeof(path)) || _strnicmp(path, "lpc\\fx\\demo\\", 12)) return;
    DemoWindOn(u);
    __try { *(uint32_t*)(u + 0xE0) |= 1; InterlockedIncrement(&g_demoLoopSet); } __except (EXCEPTION_EXECUTE_HANDLER) {}
}
int __fastcall SubmitDetour(void* ctx, void* edx, uint32_t* recs, int n) {
    if (g_cullTabN[g_cullCur] > 0 && IndoorCull(recs, n)) return 0;   // Flake3 2026-11-07: outdoor snow inside an interior
    if (g_biasTabN[g_biasCur] > 0) Lp1DepthOffset(recs, n);          // Flicker2 2026-11-24 (+ Blizzard's GPU flake size)
    if (g_hideOn > 0) {   // Flake2 2026-11-06: fx hide
        int src = -1, el = -1;
        Attribute(&src, &el);
        for (int i = 0; i < g_hideN && i < 32; i++) if (g_hideU[i] == src && (g_hideE[i] < 0 || g_hideE[i] == el)) return 0;
    }
    if (g_keysLeft > 0) {   // Flake2 2026-11-06
        int src = -1, el = -1;
        Attribute(&src, &el);
        uint32_t et = ElemTex();
        AcquireSRWLockExclusive(&g_keyLock);
        for (int i = 0; i < n; i++) {
            uint32_t h = BlockHash(recs + i * 10);
            (void)h; g_keyAgg[std::make_tuple(src, el, recs[i * 10 + 2], ctx, (recs[i * 10] >> 16) & 0x3FFu, et)]++;
            if (recs[i * 10 + 5] && g_vtx.size() < 200000) g_vtx.push_back({(const uint32_t*)(uintptr_t)recs[i * 10 + 5], VtxHash((const uint32_t*)(uintptr_t)recs[i * 10 + 5]), src});
        }
        ReleaseSRWLockExclusive(&g_keyLock);
    }
    if (g_probeLeft > 0 && g_probeUnit) {
        __try {
            for (int k = 0; k < g_probeNU; k++) {
                u8* un = g_probeUnits[k]; u8* a2 = *(u8**)(un + 0x1CC); unsigned c2 = *(uint16_t*)(un + 0x1C0); u8* ip2 = (u8*)(uintptr_t)__readfsdword(0x14);
                if (a2 && ip2 >= a2 && ip2 < a2 + c2 * 0x230) { if (g_pCtx[k] != ctx) { g_pCtx[k] = ctx; g_pCtxN[k]++; } g_pUnitRecs[k] += n; break; }
            }
            u8* arr = *(u8**)(g_probeUnit + 0x1CC); unsigned cnt = *(uint16_t*)(g_probeUnit + 0x1C0);
            u8* ip = (u8*)(uintptr_t)__readfsdword(0x14);
            if (arr && ip >= arr && ip < arr + cnt * 0x230 && cnt <= 64) {
                int e = (int)((ip - arr) / 0x230);
                if (!g_pCnt[e]) { g_pOrder[e] = g_pSeq++; g_pElCtx[e] = CtxIndex(ctx); }
                for (int i = 0; i < n; i++) {
                    int k = (int)((recs[i * 10 + 2] >> 12) & 0x7FFF);
                    if (!g_pCnt[e] || k < g_pMin[e]) g_pMin[e] = k;
                    if (!g_pCnt[e] || k > g_pMax[e]) g_pMax[e] = k;
                    g_pCnt[e]++;
                }
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {}
    }
    int r = oSubmit(ctx, edx, recs, n);
    if (r != 0) { InterlockedIncrement(&g_submitRejects); InterlockedExchangeAdd(&g_submitRejectedRecs, n); }
    InterlockedExchangeAdd(&g_submitRecs, n);
    __try { g_submitCap = *(int*)((u8*)ctx + 0x6C); int u = *(int*)((u8*)ctx + 0x70); if (u > g_submitPeak) g_submitPeak = u; } __except (EXCEPTION_EXECUTE_HANDLER) {}
    return r;
}
void ProbePresent() {   // one row per Present while the probe runs
    if (g_probeLeft <= 0 || !g_probeFile) return;
    fprintf(g_probeFile, "%d", g_probeFrame++);
    for (int e = 0; e < 26; e++) fprintf(g_probeFile, ",%d,%d,%d,%d", g_pCnt[e], g_pCnt[e] ? g_pMin[e] : -1, g_pCnt[e] ? g_pMax[e] : -1, g_pCnt[e] ? g_pOrder[e] : -1);
    for (int k = 0; k < 8; k++) fprintf(g_probeFile, ",%p,%d", k < g_probeNU ? g_pCtx[k] : nullptr, k < g_probeNU ? g_pUnitRecs[k] : 0);
    for (int e = 0; e < 26; e++) fprintf(g_probeFile, ",%d", g_pCnt[e] ? g_pElCtx[e] : -1);
    fprintf(g_probeFile, "\n");
    memset(g_pCnt, 0, sizeof g_pCnt); g_pSeq = 0; memset(g_pCtx, 0, sizeof g_pCtx); memset(g_pCtxN, 0, sizeof g_pCtxN); memset(g_pUnitRecs, 0, sizeof g_pUnitRecs);
    if (--g_probeLeft <= 0) { fclose(g_probeFile); g_probeFile = nullptr; }
}

// Cine4 2026-11-25 (game thread, every frame of a loaded LP1 stage; n = 0 when no cut-scene plays): the cut-scene's
// effect units (uEffect, mpEffectList at +0xF0 (getter 0x005AD4D0), its path at res +4) -> the ones with LP1 GPU flakes join BiasFrame's table.
uintptr_t DemoUnitList(uintptr_t u, char* path, size_t n) {   // the unit's mpEffectList (+0xF0) and its path
    __try {
        uintptr_t efl = *(uintptr_t*)(u + 0xF0);
        if (efl) { strncpy(path, (const char*)(efl + 4), n - 1); path[n - 1] = 0; }
        return efl;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
}
void Lp1FxDemoUnits(const char* demo, void* const* units, int n) {
    std::string name = demo && n > 0 ? demo : "";
    if (name != g_demoGpuName) {
        g_demoGpuName = name;
        g_demoGpuList.clear();
        g_demoN = 0;
        g_demoWindN = 0;   // Room1 2026-12-24
        if (!name.empty()) {
            std::wstring file = g_gameDir + L"\\nativePC\\lpc\\fx\\demo\\" + std::wstring(name.begin(), name.end()) + L"\\wind.txt";
            if (FILE* f = _wfopen(file.c_str(), L"rb")) {
                int k = 0;
                for (WindKey w; k < 32 && fscanf_s(f, "%f %f %f %f", &w.frame, &w.v[0], &w.v[1], &w.v[2]) == 4;) g_demoWindKeys[k++] = w;
                g_demoWindN = k;
                fclose(f);
            }
        }
        if (!name.empty()) {
            std::wstring file = g_gameDir + L"\\nativePC\\lpc\\fx\\demo\\" + std::wstring(name.begin(), name.end()) + L"\\gpu.txt";
            if (FILE* f = _wfopen(file.c_str(), L"rb")) {
                char line[4096];
                while (fgets(line, sizeof(line), f)) {
                    char key[128] = {};
                    int at = 0;
                    if (sscanf_s(line, "%127s %n", key, (unsigned)sizeof(key), &at) < 1 || !at) continue;
                    std::vector<uint16_t> idx;
                    for (const char* q = line + at; *q;) {
                        char* e = nullptr; long v = strtol(q, &e, 10);
                        if (e == q) break;
                        if (v >= 0 && v < 4096) idx.push_back((uint16_t)v);
                        q = *e == ',' ? e + 1 : e;
                    }
                    for (char* c = key; *c; c++) *c = (char)tolower((unsigned char)*c);
                    if (strstr(line + at, " lp1")) for (uint16_t& v : idx) v |= 0x8000;   // Room1 2026-12-24: LP1's size, no weather
                    if (!idx.empty()) g_demoGpuList.push_back({key, idx});
                }
                fclose(f);
            }
            Log("lp1 fx: demo %s: %zu effect lists with LP1 GPU flakes (gpu.txt)", name.c_str(), g_demoGpuList.size());
        }
    }
    { char now[64]; float fr = -1.f; g_demoFrame = Lp1DemoNow(now, sizeof(now), &fr) ? fr : -1.f; }   // Room1 2026-12-24
    for (int i = 0; i < n; i++) {   // Room1 2026-12-24
        char path[128] = {};
        if (DemoUnitList((uintptr_t)units[i], path, sizeof(path)) && !_strnicmp(path, "lpc\\fx\\demo\\", 12)) DemoWindOn((uintptr_t)units[i]);
    }
    if (g_demoGpuList.empty()) { g_demoN = 0; return; }
    int m = 0;
    for (int i = 0; i < n && m < kDemoUnits; i++) {
        uintptr_t u = (uintptr_t)units[i];
        char path[128] = {};
        uintptr_t efl = DemoUnitList(u, path, sizeof(path));
        if (!efl || !path[0]) continue;
        const char* base = strrchr(path, '\\'); base = base ? base + 1 : path;
        std::string key(base);
        for (char& c : key) c = (char)tolower((unsigned char)c);
        for (auto& e : g_demoGpuList) {
            if (e.first != key) continue;
            if (g_demoUnits[m].unit != u || g_demoUnits[m].efl != efl || m >= g_demoN) {   // a new list on this row
                memset(g_demoGpu[m], 0, sizeof g_demoGpu[m]);
                for (uint16_t v : e.second) g_demoGpu[m][v & 0xFFF] = v & 0x8000 ? 2 : 1;
                g_demoLp1[m] = (e.second[0] & 0x8000) != 0;
                g_demoUnits[m] = {u, efl};
            }
            m++;
            break;
        }
    }
    g_demoN = m;
}

// Flake 2026-11-25: Settings > DISPLAY, live. which 0 = WeatherParticles (0 off, 1 LP1, 2 Small), 1 = WeatherOpacity %
int Lp1FxWeatherValue(int which) { return which == 0 ? g_gpuOn : g_flakeOpacity; }
void Lp1FxWeatherSet(int which, int v) { if (which == 0) g_gpuOn = v < 0 ? 0 : v > 2 ? 2 : v; else g_flakeOpacity = v < 0 ? 0 : v > 100 ? 100 : v; }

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
    // Draw records per render context (0x4000 at 0x0085631D, next to the primitive size; cPrim context +0x6C). Every
    // effect sprite is one 40-byte record (FUN_004A68B0 refuses records past the limit). s104's weather alone submits
    // ~25,000 sprites a frame: a third were refused, a different subset each frame = the weather flicker (Flake
    // 2026-11-04, door "fx status" draw_records_rejected). [LP1Test] FxRecordsK (default 64 = 65,536; 16 = LP2's).
    int recs = GetPrivateProfileIntW(L"LP1Test", L"FxRecordsK", 64, ini.c_str());
    if (recs > 16 && recs <= 128) PatchImm(0x0085631D, 0x00004000, (uint32_t)recs << 10, "draw records per context");
    // Flake2 2026-11-06: the frame's temporary vertex buffer (sRender::mTempVertexBufSize, 2 MB; sPlanetMain ctor
    // PUSH 0x200000 at 0x0085602D -> sPlanetRender -> sRender ctor, also the size of its 3 D3D dynamic buffers). Every
    // effect batch copies its sprites' vertices into it (sPrimitive::vfunc_16 -> FUN_0048D280; 32 KB pages taken with
    // InterlockedExchangeAdd by FUN_0048B8C0 from the parallel batch jobs). s104's LP1 weather + scenery need ~3.2 MB:
    // past 2 MB a page request fails and that batch is silently not drawn. Which batches miss out depends on the order
    // the worker jobs ran in, so with a frozen world and a fixed camera the picture still changed from frame to frame:
    // haze clouds and flakes appearing for single frames (the remaining "effects flicker", found with fx hide / fx keys /
    // door time pause). [LP1Test] FxTempVBMB (default 8; 2 = LP2's).
    int tvb = GetPrivateProfileIntW(L"LP1Test", L"FxTempVBMB", 8, ini.c_str());
    if (tvb > 2 && tvb <= 32) PatchImm(0x0085602E, 0x00200000, (uint32_t)tvb << 20, "temporary vertex buffer per frame");
    g_biasOn = GetPrivateProfileIntW(L"LP1Test", L"FxLp1DepthOffset", 1, ini.c_str());   // Flicker2 2026-11-24
    g_demoWind = GetPrivateProfileIntW(L"LP1Test", L"DemoWind", 1, ini.c_str());           // Room1 2026-12-24
    g_demoLoop = GetPrivateProfileIntW(L"LP1Test", L"DemoLoopFrames", 1, ini.c_str());     // Room1 2026-12-24
    g_demoDepth = GetPrivateProfileIntW(L"LP1Test", L"DemoDepthOffset", 1, ini.c_str());   // Room1 2026-12-24
    {   // Flake 2026-11-25: weather particles = a personal setting (see g_gpuFlags); [LP1Test] FxGpuFlakeSize is retired
        wchar_t w[32] = {};
        GetPrivateProfileStringW(L"Display", L"WeatherParticles", L"Small", w, 32, ini.c_str());
        g_gpuOn = !_wcsicmp(w, L"LP1") ? 1 : !_wcsicmp(w, L"Off") ? 0 : 2;
        g_flakeOpacity = GetPrivateProfileIntW(L"Display", L"WeatherOpacity", 100, ini.c_str());
        GetPrivateProfileStringW(L"LP1Test", L"FxFlakeSmallScale", L"0.75", w, 32, ini.c_str()); g_flakeSmall = (float)_wtof(w);
        GetPrivateProfileStringW(L"LP1Test", L"FxFlakeNear0", L"150", w, 32, ini.c_str()); g_flakeNear0 = (float)_wtof(w);
        GetPrivateProfileStringW(L"LP1Test", L"FxFlakeNear1", L"400", w, 32, ini.c_str()); g_flakeNear1 = (float)_wtof(w);
        if (!(g_flakeSmall > 0.05f && g_flakeSmall <= 4.f)) g_flakeSmall = 0.75f;
        GetPrivateProfileStringW(L"LP1Test", L"FxFlakeLp1Scale", L"1.0", w, 32, ini.c_str()); g_flakeLp1 = (float)_wtof(w);   // Lumen5 2026-11-26
        if (!(g_flakeLp1 > 0.05f && g_flakeLp1 <= 4.f)) g_flakeLp1 = 1.0f;
        if (g_flakeNear1 < g_flakeNear0 + 1.f) g_flakeNear1 = g_flakeNear0 + 1.f;
        GetPrivateProfileStringW(L"LP1Test", L"FxHazeNear0", L"256", w, 32, ini.c_str()); g_hazeNear0 = (float)_wtof(w);   // Lumen6 2026-11-26
        GetPrivateProfileStringW(L"LP1Test", L"FxHazeNear1", L"512", w, 32, ini.c_str()); g_hazeNear1 = (float)_wtof(w);
        if (g_hazeNear1 > 0.f && g_hazeNear1 < g_hazeNear0 + 1.f) g_hazeNear1 = g_hazeNear0 + 1.f;
        g_flareOn = GetPrivateProfileIntW(L"LP1Test", L"FxFlareScreen", 1, ini.c_str());   // Lumen11 2026-12-02
        g_coneOn = GetPrivateProfileIntW(L"LP1Test", L"FxGlareCone", 1, ini.c_str());   // Hive6 2026-12-22
        GetPrivateProfileStringW(L"LP1Test", L"FxFlareRefHeight", L"1440", w, 32, ini.c_str()); g_flareRefH = (float)_wtof(w);
        if (!(g_flareRefH >= 240.f && g_flareRefH <= 8640.f)) g_flareRefH = 1440.f;
    }
    g_ribbonTail = GetPrivateProfileIntW(L"LP1Test", L"FxRibbonTail", 1, (g_gameDir + L"\\LPC.ini").c_str());   // Cine14 2026-12-24
    g_latePass = GetPrivateProfileIntW(L"LP1Test", L"FxLatePass", 1, (g_gameDir + L"\\LPC.ini").c_str());   // Cine14 2026-12-24
    HookCode((void*)0x005CDD90, (void*)RibbonInitDetour, (void**)&oRibbonInit, "lp1 fx: mode-2 ribbon end point (LP1 leaves the element's own offset out)");
    HookCode((void*)0x005B4EA0, (void*)InitStateDetour, (void**)&oInitState, "lp1 fx: element init (LP1 layer 1 = after the grade)");
    g_tlsPrim = TlsAlloc();
    Lp1MissionAddHook(&kHook);
    HookCode((void*)0x00712560, (void*)PrimChunkDetour, (void**)&oPrimChunk, "lp1 fx: prim chunk counter");
    HookCode((void*)0x005F7840, (void*)ElemUpdateDetour, (void**)&oElemUpdate, "lp1 fx probe: type-0 element update (EAX = instance)");
    HookCode((void*)0x005AD400, (void*)SetLoopDetour, (void**)&oSetLoop, "lp1 fx: uBaseEffect::set_mLoopFrame (cut-scene pre-run)");   // Room1 2026-12-24
    HookCode((void*)0x004A68B0, (void*)SubmitDetour, (void**)&oSubmit, "lp1 fx probe: draw record submit (sort keys)");
    Log("lp1 fx: %s ([LP1Test] Effects=%d; door 'fx')", g_enabled ? "on" : "off", g_enabled);
}


// ---- frame statistics for flicker hunting (door "fx stats N [stride]"): every stride-th Present, the back buffer's
// mean luminance and an 8 x 8 grid of region means go to <game>\fxstats.csv (time in ms). Called from shot.cpp.
#include <d3d11.h>
namespace {
volatile LONG g_statLeft;
int g_statStride = 1, g_statCount;
FILE* g_statFile;
LARGE_INTEGER g_statT0;
ID3D11Texture2D* g_statStaging;
UINT g_statW, g_statH; DXGI_FORMAT g_statFmt;
}
static volatile int g_presentSleepMs;   // fx test sleep N: frame-rate cap for the flicker tests
// fx stats: the first core set's element instances (unit +0x1C0 u16 count, +0x1CC array, stride 0x230; emitter +0x30)
// and the common-block positions lp1_fx wrote, so a one-frame jump can be matched to an emitter
static u8* g_statUnit; static void* g_statRes;
static int LineCount(int line) {   // units on an sPlanetUnit move line (g_sPlanetUnit 0x018D0CD0 +0x20 + line*0x18, first +0xC, next +0xC)
    int n = 0;
    __try {
        u8* su = *(u8**)0x018D0CD0;
        for (u8* u = su ? *(u8**)(su + 0x20 + line * 0x18 + 0xC) : nullptr; u && n < 100000; u = *(u8**)(u + 0xC)) n++;
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    return n;
}
static void StatInst(FILE* f) {
    float v[26 * 6] = {};
    __try {
        if (g_statUnit) {
            unsigned n = *(uint16_t*)(g_statUnit + 0x1C0); u8* arr = *(u8**)(g_statUnit + 0x1CC);
            for (unsigned i = 0; arr && i < n && i < 26; i++) { const float* q = (const float*)(arr + i * 0x230 + 0x30); v[i * 6] = q[0]; v[i * 6 + 1] = q[1]; v[i * 6 + 2] = q[2]; }
        }
        if (g_statRes) {
            u8* body = *(u8**)((u8*)g_statRes + 0x64); unsigned cnt = *(unsigned*)((u8*)g_statRes + 0x6C);
            for (unsigned i = 0; body && i < cnt && i < 26; i++) { const float* q = (const float*)(body + (*(uint32_t*)(body + i * 16) >> 8) + 0x30); v[i * 6 + 3] = q[0]; v[i * 6 + 4] = q[1]; v[i * 6 + 5] = q[2]; }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    for (int i = 0; i < 26 * 6; i++) fprintf(f, ",%.1f", v[i]);
}
static unsigned g_tvbPeak, g_tvbSize, g_tvbFull, g_tvbFrames;   // Flake2 2026-11-06: temporary vertex buffer use (fx status)
static void TempVbSample() {
    __try {
        u8* r = *(u8**)0x018D0CC8;   // g_sPlanetRender: sRender +0x418FBC mTempVertexBufSize, +0x418FC4 mTempVertexBufPt
        if (!r) return;
        unsigned size = *(unsigned*)(r + 0x418FBC), pt = (unsigned)*(int*)(r + 0x418FC4);
        g_tvbSize = size; g_tvbFrames++;
        if (pt > g_tvbPeak) g_tvbPeak = pt;
        if (pt + 0x8000 > size - 0x20000) g_tvbFull++;   // the next 32 KB page would not fit under the scene's limit (size - 128 KB, the rest is the overlay's): batches were dropped
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}
void Lp1FxPresentStats(IDXGISwapChain* sc) {
    if (g_presentSleepMs > 0) Sleep(g_presentSleepMs);
    TempVbSample();   // Flake2 2026-11-06
    ProbePresent();
    KeysPresent();   // Flake2 2026-11-06
    if (g_statLeft <= 0) return;
    if ((g_statCount++ % g_statStride) != 0) return;
    ID3D11Device* dev = nullptr; ID3D11DeviceContext* ctx = nullptr; ID3D11Texture2D* back = nullptr;
    if (FAILED(sc->GetDevice(__uuidof(ID3D11Device), (void**)&dev)) || !dev) return;
    dev->GetImmediateContext(&ctx);
    if (SUCCEEDED(sc->GetBuffer(0, __uuidof(ID3D11Texture2D), (void**)&back)) && back) {
        D3D11_TEXTURE2D_DESC d; back->GetDesc(&d);
        if (!g_statStaging || d.Width != g_statW || d.Height != g_statH || d.Format != g_statFmt) {
            if (g_statStaging) g_statStaging->Release(), g_statStaging = nullptr;
            D3D11_TEXTURE2D_DESC s = d; s.SampleDesc = {1, 0}; s.Usage = D3D11_USAGE_STAGING; s.BindFlags = 0;
            s.CPUAccessFlags = D3D11_CPU_ACCESS_READ; s.MiscFlags = 0; s.MipLevels = 1; s.ArraySize = 1;
            if (d.SampleDesc.Count == 1) dev->CreateTexture2D(&s, nullptr, &g_statStaging);
            g_statW = d.Width; g_statH = d.Height; g_statFmt = d.Format;
        }
        D3D11_MAPPED_SUBRESOURCE m;
        if (g_statStaging) {
            ctx->CopyResource(g_statStaging, back);
            if (SUCCEEDED(ctx->Map(g_statStaging, 0, D3D11_MAP_READ, 0, &m))) {
                double cell[64] = {}; int n[64] = {}; double all = 0; int na = 0;
                bool rgba = d.Format == DXGI_FORMAT_R8G8B8A8_UNORM || d.Format == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
                bool r10 = d.Format == DXGI_FORMAT_R10G10B10A2_UNORM;
                for (UINT y = 0; y < d.Height; y += 4) {
                    const uint8_t* row = (const uint8_t*)m.pData + (size_t)y * m.RowPitch;
                    for (UINT x = 0; x < d.Width; x += 4) {
                        double l;
                        if (r10) { uint32_t p = ((const uint32_t*)row)[x]; l = (((p & 0x3FF) + ((p >> 10) & 0x3FF) + ((p >> 20) & 0x3FF)) / 3.0) / 4.0; }
                        else l = (row[x * 4] + row[x * 4 + 1] + row[x * 4 + 2]) / 3.0;
                        int c = (int)(y * 8 / d.Height) * 8 + (int)(x * 8 / d.Width);
                        cell[c] += l; n[c]++; all += l; na++;
                    }
                }
                (void)rgba;
                ctx->Unmap(g_statStaging, 0);
                if (g_statFile) {
                    LARGE_INTEGER t, f; QueryPerformanceCounter(&t); QueryPerformanceFrequency(&f);
                    float cp[3] = {0, 0, 0}, cy[2] = {0, 0};
                    Camera(cp, cy);
                    fprintf(g_statFile, "%.2f,%.2f,%u,%u,%.1f,%.1f,%.1f,%.4f", (t.QuadPart - g_statT0.QuadPart) * 1000.0 / f.QuadPart, na ? all / na : 0.0, g_coreTileBits, g_missionFrames, cp[0], cp[1], cp[2], atan2f(cy[0], cy[1]));
                    for (int i = 0; i < 64; i++) fprintf(g_statFile, ",%.2f", n[i] ? cell[i] / n[i] : 0.0);
                    StatInst(g_statFile);
                    { static LONG lc; static LONG64 lb; LONG c = g_chunkCalls; LONG64 b = g_chunkBytes; fprintf(g_statFile, ",%ld,%lld", c - lc, b - lb); lc = c; lb = b; }
                    fprintf(g_statFile, ",%d,%d,%d", LineCount(53), LineCount(44), LineCount(39));
                    fprintf(g_statFile, "\n");
                }
            }
        }
        back->Release();
    }
    if (ctx) ctx->Release();
    dev->Release();
    if (InterlockedDecrement(&g_statLeft) == 0 && g_statFile) { fclose(g_statFile); g_statFile = nullptr; Log("lp1 fx: frame stats done"); }
}
bool Lp1FxStatsStart(int n, int stride) {
    if (g_statLeft > 0 || n < 1) return false;
    std::wstring file = g_gameDir + L"\\fxstats.csv";
    g_statFile = _wfopen(file.c_str(), L"w");
    if (!g_statFile) return false;
    fprintf(g_statFile, "ms,mean,tiles,mframe,camx,camy,camz,yaw");
    for (int i = 0; i < 64; i++) fprintf(g_statFile, ",r%dc%d", i / 8, i % 8);
    for (int i = 0; i < 26; i++) fprintf(g_statFile, ",i%dx,i%dy,i%dz,c%dx,c%dy,c%dz", i, i, i, i, i, i);
    fprintf(g_statFile, ",chunks,chunkbytes,line53,line44,line39");
    g_statUnit = nullptr; g_statRes = nullptr;
    for (Set& s : g_sets) if (s.core && s.unit && !s.muted) { g_statUnit = s.unit; g_statRes = s.res; break; }
    fprintf(g_statFile, "\n");
    QueryPerformanceCounter(&g_statT0);
    g_statStride = stride < 1 ? 1 : stride; g_statCount = 0;
    InterlockedExchange(&g_statLeft, n > 5000 ? 5000 : n);
    return true;
}
bool Lp1FxStatsBusy() { return g_statLeft > 0; }

// fx test fadein|near|size0: live poke of a core set's loaded blocks (record [1] draw, [2] envelope); test only
int PokeCore(void* res, int mode, int v) {
    int n = 0;
    __try {
        u8* body = *(u8**)((u8*)res + 0x64);
        unsigned cnt = *(unsigned*)((u8*)res + 0x6C);
        for (unsigned i = 0; body && i < cnt && i < 4096; i++) {
            uint32_t* rec = (uint32_t*)(body + i * 16);
            if (mode == 0 && (rec[2] & 0xFF) && (rec[2] >> 8)) { *(uint16_t*)(body + (rec[2] >> 8)) = (uint16_t)v; n++; }
            if (mode == 1 && (rec[1] >> 8)) { uint32_t* f = (uint32_t*)(body + (rec[1] >> 8) + 4); *f = v ? (*f | 4) : (*f & ~4u); n++; }
            if (mode == 2 && (rec[1] >> 8)) { float* f = (float*)(body + (rec[1] >> 8) + 0x20); f[0] *= v / 100.f; f[1] *= v / 100.f; n++; }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    return n;
}

// fx test poke <block 0-3> <offset> <u8|u16|u32|f32> <value> [elements "0,3,6"]: write one field of the loaded core sets
// blocks (0 common, 1 draw, 2 envelope, 3 motion); pool/emitter fields take effect on the next spawn (fx solo none + fx solo core00)
int PokeField(void* res, int blk, unsigned off, int type, double v, const std::vector<int>& els) {
    int n = 0;
    __try {
        u8* body = *(u8**)((u8*)res + 0x64);
        unsigned cnt = *(unsigned*)((u8*)res + 0x6C);
        for (unsigned i = 0; body && i < cnt && i < 4096; i++) {
            if (!els.empty() && std::find(els.begin(), els.end(), (int)i) == els.end()) continue;
            uint32_t r = ((uint32_t*)(body + i * 16))[blk & 3];
            if (!(r >> 8)) continue;
            u8* f = body + (r >> 8) + off;
            if (type == 0) *f = (u8)v; else if (type == 1) *(uint16_t*)f = (uint16_t)v;
            else if (type == 2) *(uint32_t*)f = (uint32_t)(int64_t)v; else *(float*)f = (float)v;
            n++;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    return n;
}

int SortBits(void* res, bool on) {   // fx sort on|off: set / clear draw flags04 bit 31 where the file has an offset
    int n = 0;
    __try {
        u8* body = *(u8**)((u8*)res + 0x64); unsigned cnt = *(unsigned*)((u8*)res + 0x6C);
        for (unsigned i = 0; body && i < cnt && i < 4096; i++) {
            uint32_t r = ((uint32_t*)(body + i * 16))[1];
            if (!(r >> 8) || *(float*)(body + (r >> 8) + 0x14) == 0.f) continue;
            uint32_t* f = (uint32_t*)(body + (r >> 8) + 4);
            *f = on ? (*f | 0x80000000u) : (*f & ~0x80000000u); n++;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    return n;
}

static void CoreParked(u8* unit, int* parked, int* total) {   // Flake3 2026-11-07: fx indoor status (scenario fx_indoors)
    __try {
        if (!UnitAlive(unit)) return;
        unsigned n = *(uint16_t*)(unit + 0x1C0); u8* a = *(u8**)(unit + 0x1CC);
        for (unsigned i = 0; a && i < n; i++) { (*total)++; if (((float*)(a + i * 0x230 + 0xB0))[1] < -1.0e6f) (*parked)++; }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}
static int ListCount(void* res) {   // Flake3 2026-11-07: elements in a loaded effect list (+0x6C)
    __try { return res ? (int)*(unsigned*)((u8*)res + 0x6C) : 0; } __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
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
            _snprintf_s(b, _TRUNCATE, "%s %s res %p unit %p alive %d bits %08X groups %zu tiles %zu spawns %d died %d", s.core ? "core" : "set",
                        s.efl.c_str(), s.res, s.unit, UnitAlive(s.unit) ? 1 : 0, s.bits, s.groups.size(), s.tiles.size(), s.tries, s.deaths);
            if (s.unit && UnitAlive(s.unit)) { const float* w = (const float*)(s.unit + kOffWind);
                size_t l = strlen(b); _snprintf_s(b + l, sizeof(b) - l, _TRUNCATE, " wind %.2f %.2f %.2f", w[0], w[1], w[2]); }
            a.push(Json(b));
        }
        j["sets"] = a;
        { char b[96]; _snprintf_s(b, _TRUNCATE, "%.2f %.2f %.2f", g_wind[0], g_wind[1], g_wind[2]); j["zone_wind"] = Json(b); }
        j["snow_triangles"] = (double)g_snow.size();
        j["event_hits_spawned"] = (double)g_evSpawned; j["event_hits_failed"] = (double)g_evFailed;   // Flake4 2026-11-08
        j["lp2_weather_zone_state"] = (double)Lp1WeatherZoneState(); j["lp2_weather_masked"] = Lp1WeatherMasked();   // Flake4 2026-11-08: lp1_weather.cpp
        j["ray_faces"] = (double)g_col.size();   // Flake4 2026-11-08: LP1 camera ray (core tiles)
        j["ray_tests"] = (double)InterlockedExchange(&g_rayTests, 0);
        j["ray_blocked"] = (double)InterlockedExchange(&g_rayBlocked, 0);
        j["ray_in_zone_only"] = (double)g_tileRayInZone;   // Indoor 2026-11-28
        j["core_tiles_on"] = (double)__popcnt(g_coreTileBits);
        j["prim_chunk_calls"] = (double)g_chunkCalls;
        j["prim_chunk_failed"] = (double)g_chunkFails;
        j["draw_records"] = (double)g_submitRecs; j["draw_records_rejected"] = (double)g_submitRejectedRecs; j["draw_record_rejects"] = (double)g_submitRejects;
        j["ribbon_tails"] = (double)g_ribbonSeen; j["late_pass"] = (double)g_latePass; j["late_elements"] = (double)g_lateSeen; j["temp_vb_size"] = (double)g_tvbSize; j["temp_vb_peak_use"] = (double)g_tvbPeak; j["temp_vb_full_frames"] = (double)g_tvbFull; j["temp_vb_frames"] = (double)g_tvbFrames; g_tvbPeak = g_tvbFull = g_tvbFrames = 0;   // Flake2 2026-11-06
        j["draw_record_capacity"] = (double)g_submitCap; j["draw_record_peak_use"] = (double)g_submitPeak; g_submitPeak = 0;   // > 0: sprites were skipped for lack of primitive buffer
        j["gpu_flake_size"] = (double)g_gpuOn; j["gpu_flake_k"] = (double)g_gpuLastK; j["gpu_flake_submits"] = (double)InterlockedExchange(&g_gpuScaled, 0);   // Blizzard 2026-11-24
        j["weather_particles"] = std::string(g_gpuOn == 1 ? "LP1" : g_gpuOn == 2 ? "Small" : "Off"); j["weather_opacity"] = (double)g_flakeOpacity; j["gpu_flake_lp1_scale"] = (double)g_flakeLp1;j["gpu_flake_near_faded"] = (double)InterlockedExchange(&g_gpuFadedNear, 0);   // Flake 2026-11-25
        j["haze_near"] = (double)g_hazeNear1; j["haze_near_faded"] = (double)InterlockedExchange(&g_hazeFadedNear, 0);   // Lumen6 2026-11-26
        j["demo_wind"] = (double)g_demoWind; j["demo_wind_keys"] = (double)g_demoWindN; j["demo_wind_set"] = (double)g_demoWindSet;   // Room1 2026-12-24
        j["demo_loop"] = (double)g_demoLoop; j["demo_loop_set"] = (double)g_demoLoopSet;   // Room1
        j["demo_depth"] = (double)g_demoDepth;   // Room1 2026-12-24
        j["demo_gpu_units"] = (double)g_demoN; j["demo_gpu_lists"] = (double)g_demoGpuList.size();   // Cine4 2026-11-25
        j["freecam_weather"] = (double)g_freecamWeather;
        j["flare_screen"] = (double)g_flareOn; j["flare_ref_height"] = (double)g_flareRefH; j["flares"] = (double)g_flareN;   // Lumen11 2026-12-02
        j["flare_drawn"] = (double)InterlockedExchange(&g_flareDrawn, 0); j["flare_hidden"] = (double)InterlockedExchange(&g_flareHidden, 0);
        j["cone_fade"] = (double)g_coneOn; j["cones"] = (double)g_coneN;   // Hive6 2026-12-22
        j["cone_faded"] = (double)InterlockedExchange(&g_coneFaded, 0); j["cone_hidden"] = (double)InterlockedExchange(&g_coneHidden, 0);
        j["lp1_depth_offset"] = (double)g_biasOn; j["depth_offset_sprites"] = (double)InterlockedExchange(&g_biasFixed, 0);   // Flicker2 2026-11-24
        j["depth_offset_behind"] = (double)InterlockedExchange(&g_biasBehind, 0); j["depth_offset_noview"] = (double)InterlockedExchange(&g_biasNoView, 0);
        {   // Crumble7 2026-12-02: other files' LP1 event units drawn without a depth shift (lp1_audit's s104 roof sets)
            int ne = 0; AcquireSRWLockShared(&g_extraLock); for (auto& x : g_extra) ne += x.unit != nullptr; ReleaseSRWLockShared(&g_extraLock);
            j["event_units_noshift"] = (double)ne;
        }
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
    if (sub == "probe") {   // fx probe N: per-frame sort keys of the first core set's elements -> <game>\fxprobe.csv
        int n = atoi(arg(1).c_str()); if (n <= 0) n = 120;
        if (g_probeLeft > 0) { Json e = Json::Object(); e["ok"] = false; e["error"] = "busy"; return e; }
        g_probeUnit = nullptr;
        for (Set& s : g_sets) if (s.core && s.unit && !s.muted) { g_probeUnit = s.unit; break; }
        g_probeNU = 0;
        for (Set& s : g_sets) if (s.unit && !s.muted && UnitAlive(s.unit) && g_probeNU < 8) g_probeUnits[g_probeNU++] = s.unit;
        std::wstring f = g_gameDir + L"\\fxprobe.csv";
        if (!g_probeUnit && g_probeNU) g_probeUnit = g_probeUnits[0];
        if (!g_probeUnit || _wfopen_s(&g_probeFile, f.c_str(), L"w") || !g_probeFile) { Json e = Json::Object(); e["ok"] = false; e["error"] = "no core set or cannot write"; return e; }
        fprintf(g_probeFile, "frame");
        for (int e = 0; e < 26; e++) fprintf(g_probeFile, ",n%d,kmin%d,kmax%d,ord%d", e, e, e, e);
        for (int k = 0; k < 8; k++) fprintf(g_probeFile, ",ctx%d,recs%d", k, k);
        for (int e = 0; e < 26; e++) fprintf(g_probeFile, ",ectx%d", e);
        fprintf(g_probeFile, "\n");
        memset(g_pCnt, 0, sizeof g_pCnt); g_pSeq = 0; g_probeFrame = 0; g_probeLeft = n;
        for (int i = 0; i < 6000 && g_probeLeft > 0; i++) Sleep(10);
        Json j = Json::Object(); j["ok"] = true; j["frames"] = (double)n;
        Json us = Json::Array();
        for (int k = 0; k < g_probeNU; k++) for (Set& s : g_sets) if (s.unit == g_probeUnits[k]) us.push(Json(s.efl));
        j["units"] = us; return j;
    }
    if (sub == "hide") {   // Flake2 2026-11-06: fx hide <unit index> [element] | clear: drop those draw records (sim untouched)
        if (Lower(arg(1)) == "clear" || arg(1).empty()) { g_hideOn = 0; g_hideN = 0; }
        else {
            if (!g_hideOn) { g_probeNU = 0; for (Set& s : g_sets) if (s.unit && !s.muted && UnitAlive(s.unit) && g_probeNU < 8) g_probeUnits[g_probeNU++] = s.unit; }
            if (g_hideN < 32) { g_hideU[g_hideN] = atoi(arg(1).c_str()); g_hideE[g_hideN] = arg(2).empty() ? -1 : atoi(arg(2).c_str()); g_hideN = g_hideN + 1; }
            g_hideOn = 1;
        }
        Json j = Json::Object(); j["ok"] = true; j["hidden"] = (double)g_hideN;
        Json us = Json::Array(); for (int k = 0; k < g_probeNU; k++) for (Set& s : g_sets) if (s.unit == g_probeUnits[k]) us.push(Json(s.efl));
        j["units"] = us; return j;
    }
    if (sub == "keys") {   // Flake2 2026-11-06: fx keys N: full sort key of every draw record, per frame -> <game>\fxkeys.csv
        int n = atoi(arg(1).c_str()); if (n <= 0) n = 4; if (n > 120) n = 120;
        if (g_keysLeft > 0 || g_probeLeft > 0) { Json e = Json::Object(); e["ok"] = false; e["error"] = "busy"; return e; }
        g_probeNU = 0;
        for (Set& s : g_sets) if (s.unit && !s.muted && UnitAlive(s.unit) && g_probeNU < 8) g_probeUnits[g_probeNU++] = s.unit;
        std::wstring f = g_gameDir + L"\\fxkeys.csv";
        if (_wfopen_s(&g_keysFile, f.c_str(), L"w") || !g_keysFile) { Json e = Json::Object(); e["ok"] = false; e["error"] = "cannot write fxkeys.csv"; return e; }
        fprintf(g_keysFile, "frame,src,el,key,layer,depth,id,ctx,handle,eltex,handletex,count\n");
        AcquireSRWLockExclusive(&g_keyLock); g_keyAgg.clear(); g_vtx.clear(); g_keysFrame = 0; ReleaseSRWLockExclusive(&g_keyLock);
        g_keysLeft = n + 1;   // the first Present only flushes a partial frame (rows of frame 0 = partial)
        for (int i = 0; i < 6000 && g_keysLeft > 0; i++) Sleep(10);
        Json j = Json::Object(); j["ok"] = true; j["frames"] = (double)n;
        Json us = Json::Array();
        for (int k = 0; k < g_probeNU; k++) for (Set& s : g_sets) if (s.unit == g_probeUnits[k]) us.push(Json(s.efl));
        j["units"] = us; return j;
    }
    if (sub == "sort") {    // fx sort on|off: LP1 draw-order offsets (draw flags04 bit 31) on / off in the loaded sets (A/B)
        bool on = Lower(arg(1)) != "off"; int n = 0;
        for (Set& s : g_sets) if (s.res) n += SortBits(s.res, on);
        Json j = Json::Object(); j["ok"] = true; j["sort"] = on; j["elements"] = (double)n; return j;
    }
    if (sub == "stats") {   // fx stats N [stride]: frame statistics to <game>\fxstats.csv (see Lp1FxPresentStats)
        int n = atoi(arg(1).c_str()), stride = arg(2).empty() ? 1 : atoi(arg(2).c_str());
        if (!Lp1FxStatsStart(n ? n : 240, stride)) { Json e = Json::Object(); e["ok"] = false; e["error"] = "busy or cannot write fxstats.csv"; return e; }
        for (int i = 0; i < 6000 && Lp1FxStatsBusy(); i++) Sleep(10);
        Json j = Json::Object(); j["ok"] = true; char gd[MAX_PATH] = {}; WideCharToMultiByte(CP_UTF8, 0, g_gameDir.c_str(), -1, gd, MAX_PATH, nullptr, nullptr); j["file"] = std::string(gd) + "\\fxstats.csv";
        return j;
    }
    if (sub == "test") {    // fx test wind 0|1, fx test hold 0|1 (flicker diagnosis; not undoable, test only)
        std::string what = Lower(arg(1)); int v = atoi(arg(2).c_str());
        if (what == "wind") g_noWind = v == 0;
        else if (what == "hold") g_holdEmitters = v != 0;
        else if (what == "inst") g_noInstWrite = v == 0;
        else if (what == "freecamweather") g_freecamWeather = v != 0 ? 1 : 0;   // Blizzard 2026-11-24 (see Camera)
        else if (what == "lp1bias") g_biasOn = v != 0 ? 1 : 0;
        else if (what == "demowind") g_demoWind = v != 0 ? 1 : 0;     // Room1 2026-12-24: the timeline's wind on its effects
        else if (what == "demoloop") g_demoLoop = v != 0 ? 1 : 0;     // Room1 2026-12-24: LP1's mLoopFrame at every key
        else if (what == "demodepth") g_demoDepth = v != 0 ? 1 : 0;   // Room1 2026-12-24: LP1's depth rule in cut-scenes
        else if (what == "gpusize") g_gpuOn = v < 0 ? 0 : v > 2 ? 2 : v;   // Blizzard 2026-11-24 / Flake 2026-11-25: 0 off, 1 LP1, 2 Small   // Flicker2 2026-11-24: LP1 depth offset rule on / off (A/B)
        else if (what == "opacity") g_flakeOpacity = v < 0 ? 0 : v > 100 ? 100 : v;   // Flake 2026-11-25: flake alpha %, 0 = none (scenario)
        else if (what == "lp1scale") { float f = (float)atof(arg(2).c_str()); if (f > 0.05f && f <= 4.f) g_flakeLp1 = f; }   // Lumen5 2026-11-26: LP1-mode flake scale (A/B)
        else if (what == "hazenear") { float f = (float)atof(arg(2).c_str()); g_hazeNear1 = f > 0.f ? (std::max)(f, g_hazeNear0 + 1.f) : 0.f; }   // Lumen6 2026-11-26: Small haze near fade (0 = off)
        else if (what == "flare") g_flareOn = v != 0;   // Lumen11 2026-12-02: LP1 screen-space lens flares on / off
        else if (what == "cone") g_coneOn = v != 0;   // Hive6 2026-12-22: LP1 glow sprites' view-cone fade on / off
        else if (what == "flareh") { float f = (float)atof(arg(2).c_str()); if (f >= 240.f && f <= 8640.f) g_flareRefH = f; }
        else if (what == "ray") g_tileRay = v != 0;   // Flake4 2026-11-08: LP1 camera ray for the core tiles
        else if (what == "rayzone") g_tileRayInZone = v != 0;   // Indoor 2026-11-28: LP1's no-zone rule on / off
        else if (what == "push") {   // fx test push <cm> <elements "0,3">
            float cm = (float)atof(arg(2).c_str()); std::string l = arg(3);
            for (Set& s : g_sets) if (s.core) {
                s.push.resize(s.local.size() / 3, 0.f);
                for (size_t p = 0; p < l.size();) { size_t e = (size_t)atoi(l.c_str() + p); if (e < s.push.size()) s.push[e] = cm; size_t q = l.find(',', p); if (q == std::string::npos) break; p = q + 1; }
            }
        }
        else if (what == "poke") {
            int blk = atoi(arg(2).c_str()); unsigned off = strtoul(arg(3).c_str(), nullptr, 0);
            std::string ty = Lower(arg(4)); int type = ty == "u8" ? 0 : ty == "u16" ? 1 : ty == "u32" ? 2 : 3;
            double val = ty == "u32" ? (double)strtoul(arg(5).c_str(), nullptr, 0) : atof(arg(5).c_str());
            std::vector<int> els; std::string l = arg(6);
            for (size_t p = 0; p < l.size();) { els.push_back(atoi(l.c_str() + p)); size_t q = l.find(',', p); if (q == std::string::npos) break; p = q + 1; }
            int n = 0;
            std::string only = Lower(arg(7));   // optional set name (default: the core sets)
            for (Set& s : g_sets) if (s.res && (only.empty() ? s.core : Lower(s.efl).find(only) != std::string::npos)) n += PokeField(s.res, blk, off, type, val, els);
            Json j = Json::Object(); j["ok"] = true; j["fields"] = (double)n; return j;
        }
        else if (what == "sleep") g_presentSleepMs = (std::max)(0, (std::min)(v, 100));
        else if (what == "fadein" || what == "near" || what == "size0") {
            int mode = what == "fadein" ? 0 : what == "near" ? 1 : 2, n = 0;
            for (Set& s : g_sets) if (s.core && s.res) n += PokeCore(s.res, mode, v);
            Json j = Json::Object(); j["ok"] = true; j["blocks"] = (double)n; return j;
        }
        Json j = Json::Object(); j["ok"] = true; j["wind"] = !g_noWind; j["hold"] = g_holdEmitters;
        return j;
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
                bool hit = false;   // "a|b": any of several set names
                for (size_t p = 0; p <= want.size();) {
                    size_t q = want.find('|', p); if (q == std::string::npos) q = want.size();
                    std::string w = want.substr(p, q - p);
                    if (!w.empty() && Lower(s.efl).find(w) != std::string::npos) hit = true;
                    p = q + 1;
                }
                s.muted = !(want.empty() || want == "all" || hit);
                s.elSolo = s.muted ? std::vector<int>() : list;
                n += !s.muted;
            }
            ap.newv = std::to_string(n) + " sets on";
            return Step::Done;
        };
        return Submit(job);
    }
    if (sub == "event") {   // Flake4 2026-11-08: fx event <n> = LP1 event op 0x18 entry n (SE + hit effect), as a script would
        unsigned n = (unsigned)atoi(arg(1).c_str());
        job.desc = "lp1 fx event " + arg(1);
        job.apply = [n](Applied& ap, std::string* why) {
            int before = g_evSpawned;
            bool ok = Lp1EventEffect(n, "door");
            char b[96]; _snprintf_s(b, _TRUNCATE, "op ran %d, hit effects spawned %d", ok ? 1 : 0, g_evSpawned - before);
            ap.newv = b;
            if (!ok) { *why = "event effect not run (EventEffects=0 or no lpc/lp1_event_fx.json)"; return Step::Failed; }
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
    if (sub == "indoor") {   // Flake3 2026-11-07: fx indoor [status] | on | off | fade <lo> <hi> | at <x y z>
        std::string what = Lower(arg(1));
        if (what == "on" || what == "off") {
            job.desc = "lp1 fx indoor " + what;
            job.apply = [what](Applied& ap, std::string* why) {
                int old = g_cullOn;
                ap.oldv = old > 0 ? "on" : "off";
                g_cullOn = what == "on" ? 1 : 0;
                ap.newv = what;
                ap.undo = [old](std::string*) { g_cullOn = old; return true; };
                return Step::Done;
            };
            return Submit(job);
        }
        Json j = Json::Object(); j["ok"] = true;
        if (what == "fade") {
            float lo = (float)atof(arg(2).c_str()), hi = (float)atof(arg(3).c_str());
            if (hi > lo && lo >= 0.f && hi <= 1.01f) { g_cullLo = lo; g_cullHi = hi; }
            else { j["ok"] = false; j["error"] = "fade <lo> <hi>, 0 <= lo < hi <= 1"; return j; }
        }
        Indoor* d = g_indoor;
        if (what == "at") {
            float x = (float)atof(arg(2).c_str()), y = (float)atof(arg(3).c_str()), z = (float)atof(arg(4).c_str());
            j["weight"] = d ? (double)IndoorAt(*d, x, y, z) : -2.0;
            return j;
        }
        j["on"] = g_cullOn > 0; j["stage"] = g_stage.empty() ? Lp1MissionStage() : g_stage;
        char b[160];
        _snprintf_s(b, _TRUNCATE, "%dx%d cells of %.0f cm", d ? d->nx : 0, d ? d->nz : 0, d ? d->cell : 0.f);
        j["grid"] = d ? Json(b) : Json("none (no lpc\\<stage>\\env\\interior.bin)");
        j["core_tiles_on"] = (double)g_coreTileBits;   // bits of the core weather's 11 tiles
        { int parked = 0, total = 0; for (const Set& s : g_sets) if (s.core && s.unit) CoreParked(s.unit, &parked, &total);
          j["core_emitters"] = (double)total; j["core_emitters_parked"] = (double)parked; }   // parked = instance emitter at y < -1e6
        j["lp1_weather_zones"] = d ? (double)d->zones.size() : 0.0;
        j["lp1_core_weather"] = g_stageCore > 0 ? "yes" : g_stageCore == 0 ? "none (1-08's weather hidden)" : "unknown";
        j["fade_lo"] = (double)g_cullLo; j["fade_hi"] = (double)g_cullHi;
        j["units"] = (double)g_cullTabN[g_cullCur]; j["lp2_weather_units"] = (double)g_cullLp2Units;
        j["sprites_tested"] = (double)g_cullTested; j["sprites_faded"] = (double)g_cullFaded; j["sprites_dropped"] = (double)g_cullDropped;
        g_cullTested = 0; InterlockedExchange(&g_cullFaded, 0); InterlockedExchange(&g_cullDropped, 0);   // since the last read
        for (int k = 0; k < 2; k++) {
            _snprintf_s(b, _TRUNCATE, "%.0f %.0f %.0f w %.2f", g_cullSample[k][0], g_cullSample[k][1], g_cullSample[k][2], g_cullSample[k][3]);
            j[k ? "sample_lp2_weather" : "sample_lp1_sets"] = Json(b);
        }
        float cam[3], yaw[2];
        if (d && Camera(cam, yaw)) {
            _snprintf_s(b, _TRUNCATE, "%.0f %.0f %.0f w %.2f", cam[0], cam[1], cam[2], IndoorAt(*d, cam[0], cam[1], cam[2]));
            j["camera"] = Json(b);
        }
        Json a = Json::Array();
        for (size_t i = 0; i < g_sets.size() && i < (size_t)kCullUnits; i++) {
            int out = 0, n = 0;
            if (g_sets[i].cullDone && g_sets[i].res) {
                n = ListCount(g_sets[i].res);
                for (int e = 0; e < n && e < kCullEls; e++) out += g_cullFlags[i][e];
            }
            _snprintf_s(b, _TRUNCATE, "%s: %d of %d elements outdoor%s", g_sets[i].efl.c_str(), out, n, g_sets[i].cullDone ? "" : " (not computed yet)");
            a.push(Json(b));
        }
        j["sets"] = a;
        return j;
    }
    Json e = Json::Object(); e["ok"] = false; e["error"] = "fx status | on | off | reload | spawn <efl> [x y z] | indoor [on|off|fade lo hi|at x y z]";
    return e;
}

}  // namespace door
