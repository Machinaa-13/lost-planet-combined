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
#include "../door/door_internal.h"
#include "../lpc.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

void Lp1LightsFind(const char* cls, std::vector<std::pair<uint8_t*, int>>& out);  // lp1_lights.cpp (Lumen2)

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
};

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

uint8_t* g_unit;                         // the uPlanetColorCorrectFilter we write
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
}

void Load(const std::string& stage) {
    g_d = Data();
    g_why = "no stage";
    if (stage.empty()) return;
    std::wstring dir = g_gameDir + L"\\nativePC\\lpc\\" + std::wstring(stage.begin(), stage.end()) + L"\\env\\";
    FILE* f = _wfopen((dir + L"interior.bin").c_str(), L"rb");
    if (!f) { g_why = "no env\\interior.bin"; Log("lp1 interior: %s: no env\\interior.bin (no LP1 filter inside)", stage.c_str()); return; }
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
    if (!ok) { g_why = "bad interior.bin"; Log("lp1 interior: %s: bad interior.bin", stage.c_str()); g_d = Data(); return; }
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
    if (got != 7) { g_why = "no env\\interior_filter.txt"; Log("lp1 interior: %s: no interior_filter.txt curves", stage.c_str()); g_d = Data(); return; }
    g_d.haveCurve = true;
    g_d.have = true;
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
    __try {
        using GetDTI_t = uint8_t*(__fastcall*)(void*, void*);
        uint8_t* dti = ((GetDTI_t)(*(void***)obj)[4])(obj, nullptr);
        return dti ? *(const char**)(dti + 4) : "?";
    } __except (EXCEPTION_EXECUTE_HANDLER) { return "?"; }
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
    if (g_unit && g_line >= 0 && OnLine(g_unit, g_line)) return g_unit;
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

void Apply(uint8_t* u, float a) {
    __try {
        uint8_t* cur = u + kCurveR;
        if (u != g_unit || !g_wrote || memcmp(cur, g_written, kCurveBytes)) {   // new unit, or the scheduler wrote
            if (u != g_unit || g_wrote) g_rebases++;
            memcpy(g_base, cur, kCurveBytes);
            memcpy(g_written, cur, kCurveBytes);
            g_unit = u;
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
                    float x = g_d.cx[k][i];
                    float b = EvalBase(bx, by, x);
                    ox[i] = x;
                    oy[i] = b + (g_d.cy[k][i] - b) * a;
                }
            }
        }
        if (memcmp(cur, want, kCurveBytes)) { memcpy(cur, want, kCurveBytes); g_writes++; }
        memcpy(g_written, want, kCurveBytes);
        g_applied = a;
    } __except (EXCEPTION_EXECUTE_HANDLER) { g_unit = nullptr; g_wrote = false; }
}

void RestoreBase() {   // put the scheduler's curves back before forgetting them (reload / stage change)
    __try {
        if (g_unit && g_wrote && g_line >= 0 && OnLine(g_unit, g_line)) memcpy(g_unit + kCurveR, g_base, kCurveBytes);
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

bool CurveText(int k, char* s, size_t n) {   // the live curve's y values (door status)
    __try {
        const float* y = (const float*)(g_unit + kCurveR + 64 * k) + 8;
        sprintf_s(s, n, "%c y %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f", "RGB"[k], y[0], y[1], y[2], y[3], y[4], y[5], y[6], y[7]);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

}  // namespace

// game thread, every frame (dev\warp.cpp hkAreaMove, next to Lp1LightsFrame)
void Lp1InteriorFrame() {
    g_tick++;
    std::string tables = Lp1TablesLoaded() ? Lp1CurrentTable() : std::string();
    if (tables != g_table || g_reload) {
        RestoreBase();   // else our curves would become the next "scheduler" base (seen after a door reload)
        g_reload = false;
        g_table = tables;
        g_stage = StageOf(tables);
        ReadIni();
        Load(g_stage);
        g_unit = nullptr; g_wrote = false; g_line = -1;
        g_w = g_target = g_applied = 0.f;
    }
    if (!g_d.have) return;
    const char* area = CurrentArea();
    if (!area || _stricmp(area, "aArea_1_08")) { g_unit = nullptr; g_wrote = false; return; }
    if ((g_tick % 600) == 0) ReadIni();   // door "write ini:LP1Look.InteriorFilter 0" applies within 10 s

    g_camOk = CameraPos(g_cam);
    float t = g_force >= 0.f ? g_force : (g_camOk ? TargetAt(g_cam) : -1.f);
    if (t >= 0.f) {
        bool was = g_target >= 0.5f;
        g_target = t;
        if ((t >= 0.5f) != was)
            Log("lp1 interior: %s -> %s (camera %.0f %.0f %.0f)", g_stage.c_str(), t >= 0.5f ? "inside" : "outside", g_cam[0], g_cam[1], g_cam[2]);
    }
    float goal = g_enabled ? g_target : 0.f;
    float dt = DeltaSeconds();
    float step = g_blend > 0.f ? dt / g_blend : 1.f;
    if (g_w < goal) g_w = (std::min)(goal, g_w + step);
    else if (g_w > goal) g_w = (std::max)(goal, g_w - step);
    float e = g_w * g_w * (3.f - 2.f * g_w);   // eased: no visible start / stop of the blend
    float a = e * g_strength;

    uint8_t* u = FindUnit();
    if (!u) return;
    if (a <= 0.f && (!g_wrote || u != g_unit || g_applied <= 0.f)) {   // nothing of ours on it: leave it alone
        if (u != g_unit) { g_unit = u; g_wrote = false; }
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
    } else if (!sub.empty() && sub != "status") {
        j["ok"] = false; j["error"] = "interior [status] | force <0..1|off> | reload";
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
    sprintf_s(b, "0x%08X", (unsigned)(uintptr_t)g_unit);
    j["unit"] = b;
    j["writes"] = g_writes;
    j["rebases"] = g_rebases;
    if (g_unit) {
        Json cs = Json::Array();
        char s[160];
        for (int k = 0; k < 3; k++)
            if (CurveText(k, s, sizeof(s))) cs.push(Json(s));
        j["curves"] = cs;
    }
    return j;
}

}  // namespace door
