// LP1 SceneBox effect colour per zone (Geo, 2026-11-26). Notes: notes\engine\effects.md "LP1 SceneBox zones on LP1
// stages: what each field does and what we do (Geo)".
//
// LP1 (LostPlanetDX10.exe): a SceneBox zone whose SUCCESS mask has 0x80 sets the effect colour (u8 x3), intensity
// and rate (FUN_00693CF0: out[0xC..0xE] = zone +0xA0 / +0xA4 / +0xA8). Effects made through the zone-colour
// constructors (sPlanetEffect::create 0x0067B140 with its last flag, vfunc_21 / vfunc_22, FUN_0067B260: gameplay
// effects, hits, smoke ...) ask the zones at their position once at spawn (FUN_00695EE0(.., 0x80, pos)) and keep
// colour / intensity / rate (+0xF1..+0xF8); the draw (uPlanetEffectEdit::vfunc_25 0x008FFA00) blends each particle
// colour toward the zone colour by rate and the brightness toward the intensity by rate. LP1's core weather
// (setupTiles) and scenery sets (uPlanetEffectField) never ask.
// LP2 has the same three fields in rSceneBox2 (content type 4): every uPlanetEffectVFR asks sSceneBox2 at its position
// every colour-check interval (+0x270; FUN_00DDD580 -> FUN_0086DCC0(sb2, pos, 0) -> record, +8 colour bytes, +0xC
// intensity, +0x10 rate -> unit +0x1E8 / +0x1EC (x 255) / +0x1F0, flag bit 24 of +0x1E8). On an LP1 stage that
// SceneBox2 is aArea_1_08's (one jungle zone: colour b4 d9 f7, intensity 0.8, rate 0.7) for every effect everywhere.
// Here, on LP1 stages (aArea_1_08 with an LP1 mission loaded, not while an LP1 demo plays), FUN_0086DCC0 answers from
// LP1's zones instead: the most specific (lowest PRIORITY) zone with SUCCESS 0x80 containing the position (quad x/z,
// height y0 - 1 m .. y1 + 1 m, as lp1_fx.cpp); none = no zone colour (LP1: the flag stays off). Units of LP1's own stage
// sets (lp1_fx.cpp: core weather + scenery sets) get no zone colour, as in LP1.
// Data: lpc\fx\<stage>\fx.txt (or zones.txt) zone lines, which lp1_effects.py (Geo 2026-11-26) ends with
// "<r> <g> <b> <intensity> <rate>"; older files have no colour: then nothing changes.
// LPC.ini [LP1Test] ZoneEffectColor=1 (0 = 1-08's SceneBox2 colour as before), ZoneColorLp1Fx=0 (1 = LP1's stage sets
// take the zone colour too, 2 = they keep 1-08's). Door: zonecolor [status] | at <x> <y> <z> | reload.
#include "../door/door_internal.h"
#include "../lpc.h"
#include "mission.h"
#include "lp1_demo.h"
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

using door::Json;

int Lp1FxUnits(void** out, int max);   // lp1_fx.cpp

namespace {

constexpr uintptr_t kColorCheck = 0x00DDD580;   // uPlanetEffectVFR colour check, __fastcall(unit), plain RET
constexpr uintptr_t kSb2Query = 0x0086DCC0;     // sSceneBox2 effect-colour zone at pos, __thiscall(sb2, pos*, int), RET 8

struct Rec {                       // the caller reads +8 colour bytes, +0xC intensity, +0x10 rate
    uint8_t pad[8];
    uint8_t rgb[4];
    float intensity, rate;
};
struct Zone { int prio; float y0, y1; float x[4], z[4]; Rec rec; };
struct Table { std::string stage; std::vector<Zone> zones; int lines = 0; };

std::atomic<const Table*> g_table{nullptr};   // published on the game thread; old tables are kept (tiny, per stage load)
std::string g_loadedFor;
int g_on = -1, g_fxMode = 0;

// LP1 stage-set units, published every frame from the game thread; colour checks run on move workers
constexpr int kMaxUnits = 256, kBufs = 4;
void* g_units[kBufs][kMaxUnits];
int g_unitN[kBufs];
std::atomic<int> g_unitBuf{0};

thread_local void* t_unit;          // the unit whose colour check is running on this thread

std::atomic<long> g_asked{0}, g_zoned{0}, g_none{0}, g_fxSkipped{0}, g_passed{0};

using ColorCheck_t = void(__fastcall*)(void* unit);
using Query_t = void*(__fastcall*)(void* sb2, void* edx, const float* pos, int p3);
ColorCheck_t oColorCheck;
Query_t oQuery;

bool InQuad(const Zone& z, float x, float zz) {
    int pos = 0, neg = 0;
    for (int i = 0; i < 4; i++) {
        int j = (i + 1) & 3;
        float c = (z.x[j] - z.x[i]) * (zz - z.z[i]) - (z.z[j] - z.z[i]) * (x - z.x[i]);
        if (c > 0) pos++;
        else if (c < 0) neg++;
    }
    return !(pos && neg);
}

const Zone* ZoneAt(const Table* t, float x, float y, float z) {
    const Zone* best = nullptr;
    for (const Zone& q : t->zones)
        if (y >= q.y0 - 100.f && y <= q.y1 + 100.f && (!best || q.prio < best->prio) && InQuad(q, x, z)) best = &q;
    return best;
}

void Load(const std::string& stage) {
    Table* t = new Table();
    t->stage = stage;
    std::wstring dir = g_gameDir + L"\\nativePC\\lpc\\fx\\" + std::wstring(stage.begin(), stage.end());
    FILE* f = _wfopen((dir + L"\\fx.txt").c_str(), L"rb");
    if (!f) f = _wfopen((dir + L"\\zones.txt").c_str(), L"rb");
    if (f) {
        char line[512];
        while (fgets(line, sizeof(line), f)) {
            Zone z{};
            unsigned mask = 0;
            int on = 0, r = 0, g = 0, b = 0;
            float wf, wd[3], in = 0, rate = 0;
            int n = sscanf_s(line, "zone %d %f %f %u %d %f %f %f %f %f %f %f %f %f %f %f %f %d %d %d %f %f", &z.prio,
                             &z.y0, &z.y1, &mask, &on, &wf, &wd[0], &wd[1], &wd[2], &z.x[0], &z.z[0], &z.x[1], &z.z[1],
                             &z.x[2], &z.z[2], &z.x[3], &z.z[3], &r, &g, &b, &in, &rate);
            if (n < 17) continue;
            t->lines++;
            if (n < 22 || !(mask & 0x80)) continue;
            z.rec.rgb[0] = (uint8_t)r; z.rec.rgb[1] = (uint8_t)g; z.rec.rgb[2] = (uint8_t)b; z.rec.rgb[3] = 0xFF;
            z.rec.intensity = in;
            z.rec.rate = rate;
            t->zones.push_back(z);
        }
        fclose(f);
    }
    g_table.store(t);
    Log("lp1 zonecolor: %s: %zu of %d SceneBox zones set the effect colour (SUCCESS 0x80)%s; [LP1Test] ZoneEffectColor=%d "
        "ZoneColorLp1Fx=%d", stage.c_str(), t->zones.size(), t->lines, t->lines && t->zones.empty() ?
        " - no colour in the zone lines (lp1_effects.py before Geo 2026-11-26?)" : "", g_on, g_fxMode);
}

void ReadIni() {
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    g_on = GetPrivateProfileIntW(L"LP1Test", L"ZoneEffectColor", 1, ini.c_str());
    g_fxMode = GetPrivateProfileIntW(L"LP1Test", L"ZoneColorLp1Fx", 0, ini.c_str());
}

// the stage's table, or null when 1-08's SceneBox2 should answer
const Table* Active() {
    if (g_on <= 0) return nullptr;
    const Table* t = g_table.load();
    if (!t || t->zones.empty()) return nullptr;
    const char* area = CurrentArea();
    if (!area || _stricmp(area, "aArea_1_08")) return nullptr;
    if (Lp1DemoPlaying()) return nullptr;   // cut-scene grades were fitted with 1-08's colour (Fog / Cine2)
    return t;
}

bool IsLp1FxUnit(void* u) {
    int b = g_unitBuf.load();
    for (int i = 0; i < g_unitN[b]; i++)
        if (g_units[b][i] == u) return true;
    return false;
}

// last results (door status): what LP2 stored in the unit (+0x1E8 colour bytes + flag bit 24, +0x1EC intensity x 255,
// +0x1F0 rate)
struct Seen { uint32_t col; float in, rate; };
Seen g_seen[8];
std::atomic<unsigned> g_seenN{0};

void __fastcall hkColorCheck(void* unit) {
    void* prev = t_unit;
    t_unit = unit;
    oColorCheck(unit);
    t_unit = prev;
    __try {
        uint8_t* u = (uint8_t*)unit;
        Seen s{*(uint32_t*)(u + 0x1E8), *(float*)(u + 0x1EC), *(float*)(u + 0x1F0)};
        g_seen[g_seenN++ & 7] = s;
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

void* __fastcall hkQuery(void* sb2, void* edx, const float* pos, int p3) {
    const Table* t = Active();
    if (!t || !pos) return oQuery(sb2, edx, pos, p3);
    g_asked++;
    if (t_unit && IsLp1FxUnit(t_unit)) {
        if (g_fxMode == 2) { g_passed++; return oQuery(sb2, edx, pos, p3); }
        if (g_fxMode == 0) { g_fxSkipped++; return nullptr; }
    }
    const Zone* z = ZoneAt(t, pos[0], pos[1], pos[2]);
    if (!z) { g_none++; return nullptr; }
    g_zoned++;
    return (void*)&z->rec;
}

void OnLoad(const char* stage) {
    if (g_on < 0) ReadIni();
    g_loadedFor = stage ? stage : "";
    Load(g_loadedFor);
}

void OnFrame(const char*, double, float) {
    int nb = (g_unitBuf.load() + 1) % kBufs;
    g_unitN[nb] = Lp1FxUnits(g_units[nb], kMaxUnits);
    g_unitBuf.store(nb);
}

void OnUnload(const char*) {
    static Table empty;
    g_table.store(&empty);
    g_unitN[(g_unitBuf.load() + 1) % kBufs] = 0;
    g_unitBuf.store((g_unitBuf.load() + 1) % kBufs);
}

const Lp1StageHook kHook = {"zonecolor", nullptr, OnLoad, OnFrame, nullptr, OnUnload};

bool CameraPos(float out[3]) {
    __try {
        uint8_t* cam = *(uint8_t**)0x018D0CDC;                        // g_sCamera
        uint8_t* ucam = cam ? *(uint8_t**)(cam + 0x30 + 4) : nullptr;  // viewport 0 mpCamera
        if (!ucam) return false;
        float* p = (float*)(ucam + 0x40);                              // mCameraPos
        out[0] = p[0]; out[1] = p[1]; out[2] = p[2];
        return out[0] == out[0];
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

Json ZoneJson(const Zone* z) {
    Json j = Json::Object();
    if (!z) { j["zone"] = Json(); return j; }
    j["prio"] = z->prio;
    char b[64];
    _snprintf_s(b, _TRUNCATE, "%02x%02x%02x", z->rec.rgb[0], z->rec.rgb[1], z->rec.rgb[2]);
    j["color"] = Json(std::string(b));
    j["intensity"] = z->rec.intensity;
    j["rate"] = z->rec.rate;
    j["y0"] = z->y0; j["y1"] = z->y1;
    return j;
}

}  // namespace

void Lp1ZoneColorInstall() {
    ReadIni();
    Lp1MissionAddHook(&kHook);
    HookCode((void*)kColorCheck, (void*)hkColorCheck, (void**)&oColorCheck, "uPlanetEffectVFR colour check 0x00DDD580 (LP1 zone colour)");
    HookCode((void*)kSb2Query, (void*)hkQuery, (void**)&oQuery, "sSceneBox2 effect colour 0x0086DCC0 (LP1 zone colour)");
    Log("lp1 zonecolor: installed (ZoneEffectColor=%d, ZoneColorLp1Fx=%d)", g_on, g_fxMode);
}

namespace door {

Json ZoneColorCommand(const std::vector<std::string>& args, const std::string& agent) {
    (void)agent;
    std::string sub = args.empty() ? "status" : door::Lower(args[0]);
    Json j = Json::Object();
    j["ok"] = true;
    const Table* t = g_table.load();
    if (sub == "reload") {
        ReadIni();
        if (!g_loadedFor.empty()) Load(g_loadedFor);
        t = g_table.load();
    }
    j["enabled"] = g_on;
    j["lp1fx_mode"] = g_fxMode;
    j["stage"] = Json(t ? t->stage : std::string());
    j["zones"] = t ? (double)t->zones.size() : 0.0;
    j["zone_lines"] = t ? t->lines : 0;
    j["active"] = Active() != nullptr;
    j["asked"] = (double)g_asked.load(); j["zoned"] = (double)g_zoned.load(); j["no_zone"] = (double)g_none.load();
    j["lp1fx_skipped"] = (double)g_fxSkipped.load(); j["lp1fx_passed"] = (double)g_passed.load();
    j["lp1fx_units"] = g_unitN[g_unitBuf.load()];
    Json seen = Json::Array();
    unsigned n = g_seenN.load();
    for (unsigned i = n > 8 ? n - 8 : 0; i < n; i++) {
        const Seen& s = g_seen[i & 7];
        char b[96];
        _snprintf_s(b, _TRUNCATE, "%s %02x%02x%02x intensity %.1f rate %.2f", (s.col & 0x1000000) ? "zone" : "none",
                    s.col & 0xFF, (s.col >> 8) & 0xFF, (s.col >> 16) & 0xFF, s.in, s.rate);
        seen.push(Json(std::string(b)));
    }
    j["last_units"] = seen;
    float p[3];
    bool have = false;
    if (sub == "at" && args.size() >= 4) {
        p[0] = (float)atof(args[1].c_str()); p[1] = (float)atof(args[2].c_str()); p[2] = (float)atof(args[3].c_str());
        have = true;
    } else {
        have = CameraPos(p);
    }
    if (have && t) {
        Json pj = Json::Array(); pj.push(Json(p[0])); pj.push(Json(p[1])); pj.push(Json(p[2]));
        j["pos"] = pj;
        j["here"] = ZoneJson(ZoneAt(t, p[0], p[1], p[2]));
    }
    if (sub != "status" && sub != "reload" && sub != "at") { j["ok"] = false; j["error"] = "zonecolor [status] | at <x> <y> <z> | reload"; }
    return j;
}

}  // namespace door
