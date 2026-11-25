// Enemy toughness on LP1 stages: LP1's time-to-kill per class and co-op health scaling (Akfix, 2026-11-24).
// Notes: notes\lp1-missions.md "Enemy toughness and co-op scaling (Akfix)", design notes\coop-scaling.md (Chris).
//
// LP1-ONLY, PER UNIT (Chris 2026-11-24: "is that gonna affect lp2?"). Several LP1 Akrid are LP2's own classes (uAk09,
// uAk00, uAk0D, uAk01 ...) that LP2's chapters use too, so nothing here touches a class table or a shared file: each
// enemy unit is adjusted once, when it first shows up while an LP1 stage's mission runs (Lp1MissionStage() != ""), and
// its own mLifeMax / life are rescaled. LP2 chapters never run this code (no LP1 stage, no mission frame).
//   max = LP2 class max (as the unit was created) x ttk(class) x coop
//   ttk(class): lpc\lp1_toughness.ini [Life] <class>=<factor> (LP1-only converted data; a class not listed = 1.0)
//   coop = 1 + perPlayer x (humans - 1 + botWeight x bots)   (humans = sGameManager mPlayerNum - sNetRuleMediator
//          aiSlot; bots = aiSlot; perPlayer / botWeight = host rules [Rules] CoopHealthPerPlayer (0.5) and
//          CoopBotWeight (0.5, 0..1) through Thermal's HostRule(): a guest gets the host's values). Solo: 1.0.
// Dynamic: when coop changes (a join / leave, a bot parked, a host rule changed mid-game) every living tracked enemy
// keeps its life FRACTION and gets the new max; enemies created later start at the new max. No player count limit.
// Enemies: units with category (+0x1F) 1 human / 2 VS / 3 Akrid and control status (+0xCD0) 3 (computer side), alive.
// [LP1Test] Toughness=1 (0 = off: LP2's class values everywhere); door `mission tough [humans N|bots N|auto]`.
#include "../lpc.h"
#include "../door/json.h"
#include "mission.h"
#include "lp1_teng.h"
#include "../ui/enemy_names.h"
#include "../lp2_locks.h"   // Hang 2026-11-25: Lp2LockSnap / Lp2LockFault
#include <vector>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <unordered_map>

using door::Json;

namespace {

using u8 = unsigned char;
constexpr DWORD kPlanetUnit = 0x018D0CD0;   // g_sPlanetUnit: line i at +0x20 + 0x18 i, first unit +0xC
constexpr DWORD kGameManager = 0x018520C0;  // sGameManager*: mPlayerNum +0x254
constexpr DWORD kNetRule = 0x01852850;      // sNetRuleMediator*: aiSlot +0x72
using GetLife_t = float(__thiscall*)(u8*);         // 0x009B6F80 (life is stored XOR-ed)
using SetLife_t = void(__thiscall*)(u8*, float);   // 0x009B6FA0 (RET 4)

template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
template <class T> bool Wr(void* p, T v) {
    __try { *(T*)p = v; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool LifeGet(u8* u, float* v) { Lp2LockSnap lp2snap48; __try { *v = ((GetLife_t)0x009B6F80)(u); return true; } __except (Lp2LockFault(GetExceptionCode(), lp2snap48, "lp1_tough.cpp:48")) { return false; } }
bool LifeSet(u8* u, float v) { Lp2LockSnap lp2snap49; __try { ((SetLife_t)0x009B6FA0)(u, v); return true; } __except (Lp2LockFault(GetExceptionCode(), lp2snap49, "lp1_tough.cpp:49")) { return false; } }

struct Tracked { float baseMax = 0.f, ttk = 1.f, applied = 1.f; DWORD type = 0; };
std::unordered_map<u8*, Tracked> g_units;
std::map<std::string, float> g_ttk;   // class name -> factor (lpc\lp1_toughness.ini [Life])
bool g_on = true;
int g_forceHumans = -1, g_forceBots = -1;   // door / [LP1Test] CoopForceHumans / CoopForceBots (tests); -1 = real
float g_coop = 1.f;
int g_humans = 1, g_bots = 0;
float g_perPlayer = 0.5f, g_botWeight = 0.5f;
long g_adjusted, g_rescaled;
double g_rulesRead = -1;
std::string g_stage;
std::recursive_mutex g_lock;

std::string ClassName(u8* u) { const char* n = EnemyClassName(u); return n ? n : "?"; }

void LoadTable() {
    g_ttk.clear();
    std::wstring p = g_gameDir + L"\\nativePC\\lpc\\lp1_toughness.ini";
    wchar_t buf[8192] = {};
    DWORD n = GetPrivateProfileSectionW(L"Life", buf, 8192, p.c_str());
    for (wchar_t* k = buf; k < buf + n && *k; k += wcslen(k) + 1) {
        std::wstring kv(k);
        size_t eq = kv.find(L'=');
        if (eq == std::wstring::npos) continue;
        std::string name(kv.begin(), kv.begin() + eq);
        float f = (float)_wtof(kv.c_str() + eq + 1);
        if (f > 0.01f && f < 100.f) g_ttk[name] = f;
    }
}

float RuleF(const char* key, float def, float lo, float hi) {
    std::string v = HostRule(key);
    if (v.empty()) return def;
    float f = (float)atof(v.c_str());
    return (f >= lo && f <= hi) ? f : def;
}

void Counts(int* humans, int* bots) {
    u8* gm = nullptr; u8* rule = nullptr;
    u8 n = 1, ai = 0;
    if (Rd((void*)kGameManager, &gm) && gm) Rd(gm + 0x254, &n);
    if (Rd((void*)kNetRule, &rule) && rule) Rd(rule + 0x72, &ai);
    int h = (int)n - (int)ai, b = (int)ai;
    if (h < 1) h = 1;
    if (g_forceHumans >= 1) h = g_forceHumans;
    if (g_forceBots >= 0) b = g_forceBots;
    *humans = h; *bots = b;
}

bool Enemy(u8* u) {
    DWORD f = 0; u8 cat = 0, cs = 0;
    return Rd(u + 4, &f) && ((f & 7) == 1 || (f & 7) == 2) && Rd(u + 0x1F, &cat) && cat >= 1 && cat <= 3 &&
           Rd(u + 0xCD0, &cs) && cs == 3;
}

void Apply(u8* u, Tracked& t, float scale, bool keepFraction) {
    float life = 0.f, max = 0.f;
    if (!LifeGet(u, &life) || !Rd(u + 0x18D4, &max) || max <= 0.f) return;
    float newMax = t.baseMax * t.ttk * scale;
    if (newMax < 1.f) newMax = 1.f;
    float frac = keepFraction ? life / max : 1.f;
    if (!(frac > 0.f)) return;   // dead / dying: leave it
    if (frac > 1.f) frac = 1.f;
    Wr<float>(u + 0x18D4, newMax);
    LifeSet(u, newMax * frac);
    t.applied = scale;
}

void OnLoad(const char* stage) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    g_units.clear();
    g_stage = stage ? stage : "";
    LoadTable();
    g_rulesRead = -1;
}
void OnUnload(const char*) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    g_units.clear();
    g_stage.clear();
}

void OnFrame(const char* stage, double now, float) {
    if (!g_on) return;
    std::lock_guard<std::recursive_mutex> l(g_lock);
    if (now - g_rulesRead > 1.0) {
        g_rulesRead = now;
        g_perPlayer = RuleF("CoopHealthPerPlayer", 0.5f, 0.f, 10.f);
        g_botWeight = RuleF("CoopBotWeight", 0.5f, 0.f, 1.f);
    }
    Counts(&g_humans, &g_bots);
    float coop = 1.f + g_perPlayer * ((float)(g_humans - 1) + g_botWeight * (float)g_bots);
    if (coop < 0.1f) coop = 0.1f;
    bool changed = std::fabs(coop - g_coop) > 1e-4f;
    if (changed) Lp1MissionLog("tough: co-op health x%.2f (was x%.2f): %d human(s), %d bot(s), +%.2f per player, bots x%.2f",
                               coop, g_coop, g_humans, g_bots, g_perPlayer, g_botWeight);
    g_coop = coop;
    // new enemies: adjust once; tracked ones: rescale on a change (life fraction kept)
    u8* su = nullptr;
    if (!Rd((void*)kPlanetUnit, &su) || !su) return;
    for (int line = 0; line < 64; line++) {
        u8* u = nullptr;
        Rd(su + 0x20 + line * 0x18 + 0xC, &u);
        for (int guard = 0; u && guard < 4000; guard++) {
            if (Enemy(u)) {
                auto it = g_units.find(u);
                DWORD type = 0;
                Rd(u + 0x1C, &type);
                if (it != g_units.end() && it->second.type != type) { g_units.erase(it); it = g_units.end(); }   // slot reused
                if (it == g_units.end()) {
                    Tracked t;
                    t.type = type;
                    if (Rd(u + 0x18D4, &t.baseMax) && t.baseMax > 0.f) {
                        auto c = g_ttk.find(ClassName(u));
                        t.ttk = c != g_ttk.end() ? c->second : 1.f;
                        if (t.ttk != 1.f || g_coop != 1.f) { Apply(u, t, g_coop, false); g_adjusted++; }
                        g_units[u] = t;
                    }
                } else if (std::fabs(it->second.applied - g_coop) > 1e-4f) {
                    Apply(u, it->second, g_coop, true);
                    g_rescaled++;
                }
            }
            if (!Rd(u + 0xC, &u)) break;
        }
    }
}

const Lp1StageHook kHook = {"toughness (Akfix)", nullptr, OnLoad, OnFrame, nullptr, OnUnload};

}  // namespace

void Lp1ToughInstall() {
    static bool done;
    if (done) return;
    done = true;
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    g_on = GetPrivateProfileIntW(L"LP1Test", L"Toughness", 1, ini.c_str()) != 0;
    g_forceHumans = GetPrivateProfileIntW(L"LP1Test", L"CoopForceHumans", -1, ini.c_str());
    g_forceBots = GetPrivateProfileIntW(L"LP1Test", L"CoopForceBots", -1, ini.c_str());
    Lp1MissionAddHook(&kHook);
    Log("lp1 tough: [LP1Test] Toughness=%d (LP1 stages only: lpc\\lp1_toughness.ini + co-op health per unit)", g_on);
}

namespace door {
Json ToughCommand(const std::vector<std::string>& args, const std::string&) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    for (size_t i = 1; i + 1 < args.size(); i += 2) {   // mission tough humans N | bots N   (test; -1 = real)
        if (args[i] == "humans") g_forceHumans = atoi(args[i + 1].c_str());
        else if (args[i] == "bots") g_forceBots = atoi(args[i + 1].c_str());
    }
    if (args.size() > 1 && args[1] == "auto") g_forceHumans = g_forceBots = -1;
    Json j = Json::Object();
    j["ok"] = true;
    j["on"] = g_on;
    j["stage"] = g_stage;
    j["coop"] = g_coop;
    j["humans"] = g_humans;
    j["bots"] = g_bots;
    j["force_humans"] = g_forceHumans;
    j["force_bots"] = g_forceBots;
    j["per_player"] = g_perPlayer;
    j["bot_weight"] = g_botWeight;
    j["tracked"] = (double)g_units.size();
    j["adjusted"] = (double)g_adjusted;
    j["rescaled"] = (double)g_rescaled;
    Json t = Json::Object();
    for (auto& kv : g_ttk) t[kv.first] = kv.second;
    j["ttk"] = t;
    return j;
}
}  // namespace door
