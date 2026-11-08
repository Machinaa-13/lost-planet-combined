// LP1 stage weather (Horizon, 2026-11-02). Every LP1 stage runs inside aArea_1_08, whose script list (mType 16
// effect\efl_SCR\aArea_0\ep0\area0_snow2) creates 10 uPlanetEffectVFRWeather units: snowfall / blizzard streaks
// everywhere, also indoors (Chris, s104 warehouse). LP1 switches its weather per zone (rSceneBoxLayout, SUCCESS
// WEATHER TYPE GENERATOR / SCROLL); env_mod.py writes those zones per stage to nativePC\lpc\<stage>\env\weather.txt:
//   start <0|1>                               weather at the LP1 start position
//   zone <priority> <y0> <y1> <0|1> x0 z0 x1 z1 x2 z2 x3 z3      quad in x/z (LP1's four mSetPos corners) + height
// Each ~0.25 s the camera position picks the most specific zone (lowest PRIORITY) that contains it; outside every zone
// the last state stays (start state at first). Weather off = the class's draw is skipped (dev\shotcam.cpp, the same
// switch as the door's fx.weather, but a separate "auto" flag, so a photo / door hide still wins).
// [LP1Test] Weather=1 (default) LP1 zones; 0 = leave 1-08's weather alone. Stage = from the loaded LP1 table name.
#include "lpc.h"
#include "dev/shotcam.h"
#include <string>
#include <vector>

bool Lp1FxOwnsWeather();   // Flake 2026-11-04: src\lp1\lp1_fx.cpp (LP1's own converted weather is running)
bool Lp1FxNoLp1Weather();  // Flake3 2026-11-07: lp1_fx.cpp: LP1 has no core weather on this stage (s121): no snowfall

namespace {
struct Zone { int prio; float y0, y1; bool on; float x[4], z[4]; };
std::string g_table;          // table set the zones were loaded for
std::string g_stage;
std::vector<Zone> g_zones;
bool g_have;                  // a weather file was found for the current stage
int g_state = -1;             // 1 on, 0 off, -1 unknown
bool g_applied;               // the auto switch is registered and set to g_state
int g_enabled = -1;
unsigned g_tick;

std::string StageOf(const std::string& tables) {
    std::string t = tables;
    for (auto& c : t) c = (char)tolower((unsigned char)c);
    size_t p = t.find("redirect_env_full_s");
    if (p != std::string::npos && p + 22 <= t.size()) return t.substr(p + 18, 4);
    if (t.find("redirect_env_full.txt") != std::string::npos) return "s112";
    return "";
}

void Load(const std::string& stage) {
    g_zones.clear();
    g_have = false;
    g_state = -1;
    g_applied = false;
    if (stage.empty()) return;
    std::wstring file = g_gameDir + L"\\nativePC\\lpc\\" + std::wstring(stage.begin(), stage.end()) + L"\\env\\weather.txt";
    FILE* f = _wfopen(file.c_str(), L"rb");
    if (!f) { Log("lp1 weather: %s: no env\\weather.txt (1-08's weather stays)", stage.c_str()); return; }
    char line[512];
    while (fgets(line, sizeof(line), f)) {
        int on = 0, prio = 0;
        Zone z{};
        if (sscanf_s(line, "start %d", &on) == 1) g_state = on ? 1 : 0;
        else if (sscanf_s(line, "zone %d %f %f %d %f %f %f %f %f %f %f %f", &prio, &z.y0, &z.y1, &on, &z.x[0], &z.z[0],
                          &z.x[1], &z.z[1], &z.x[2], &z.z[2], &z.x[3], &z.z[3]) == 12) {
            z.prio = prio;
            z.on = on != 0;
            g_zones.push_back(z);
        }
    }
    fclose(f);
    g_have = true;
    if (g_state < 0) g_state = 0;
    Log("lp1 weather: %s: %zu zones, start %s", stage.c_str(), g_zones.size(), g_state ? "on" : "off");
}

bool InQuad(const Zone& z, float x, float zz) {
    int pos = 0, neg = 0;
    for (int i = 0; i < 4; i++) {
        int j = (i + 1) & 3;
        float c = (z.x[j] - z.x[i]) * (zz - z.z[i]) - (z.z[j] - z.z[i]) * (x - z.x[i]);
        if (c > 0) pos++;
        else if (c < 0) neg++;
    }
    return !(pos && neg);  // same side of every edge (either winding)
}

bool CameraPos(float out[3]) {
    __try {
        uint8_t* cam = *(uint8_t**)0x018D0CDC;              // g_sCamera
        uint8_t* ucam = cam ? *(uint8_t**)(cam + 0x30 + 4) : nullptr;  // viewport 0 mpCamera
        if (!ucam) return false;
        float* p = (float*)(ucam + 0x40);                    // mCameraPos
        out[0] = p[0]; out[1] = p[1]; out[2] = p[2];
        return out[0] == out[0] && out[1] == out[1] && out[2] == out[2];
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
}  // namespace

void Lp1WeatherFrame() {
    if (g_enabled < 0) {
        g_enabled = GetPrivateProfileIntW(L"LP1Test", L"Weather", 1, (g_gameDir + L"\\LPC.ini").c_str());
        Log("lp1 weather: [LP1Test] Weather=%d (%s)", g_enabled, g_enabled ? "LP1 zones" : "1-08's weather as is");
    }
    if (!g_enabled || (++g_tick & 7)) return;
    std::string tables = Lp1TablesLoaded() ? Lp1CurrentTable() : std::string();
    if (tables != g_table) {
        g_table = tables;
        std::string st = StageOf(tables);
        if (st != g_stage || st.empty()) { g_stage = st; Load(st); }
        else { g_state = -1; g_applied = false; Load(st); }
        if (!g_have) { std::string why; ShotAutoHideClass("uPlanetEffectVFRWeather", false, &why); }
    }
    if (!g_have) return;
    const char* area = CurrentArea();
    if (!area || _stricmp(area, "aArea_1_08")) { g_applied = false; return; }
    float p[3];
    if (CameraPos(p)) {
        const Zone* best = nullptr;
        for (const Zone& z : g_zones)
            if (p[1] >= z.y0 - 100.f && p[1] <= z.y1 + 100.f && InQuad(z, p[0], p[2]) && (!best || z.prio < best->prio)) best = &z;
        if (best && (best->on ? 1 : 0) != g_state) {
            g_state = best->on ? 1 : 0;
            g_applied = false;
            Log("lp1 weather: %s zone prio %d -> %s (camera %.0f %.0f %.0f)", g_stage.c_str(), best->prio,
                g_state ? "on" : "off", p[0], p[1], p[2]);
        }
    }
    static bool s_fxOwn;   // Flake 2026-11-04: LP1 effects draw LP1's weather, so 1-08's stays hidden
    if ((Lp1FxOwnsWeather() || Lp1FxNoLp1Weather()) != s_fxOwn) { s_fxOwn = !s_fxOwn; g_applied = false; }   // Flake3 2026-11-07: || NoLp1Weather
    if (!g_applied) {
        std::string why;
        g_applied = ShotAutoHideClass("uPlanetEffectVFRWeather", g_state == 0 || s_fxOwn, &why);  // Flake 2026-11-04: || s_fxOwn  // no live unit yet: retry
    }
}
