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
#include <vector>
#include <algorithm>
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
bool LifeGet(u8* u, float* v) { __try { *v = ((GetLife_t)0x009B6F80)(u); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; } }
bool LifeSet(u8* u, float v) { __try { ((SetLife_t)0x009B6FA0)(u, v); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; } }

struct Tracked { float baseMax = 0.f, ttk = 1.f, applied = 1.f; DWORD type = 0; };
std::unordered_map<u8*, Tracked> g_units;
std::map<std::string, float> g_ttk;   // class name -> factor (lpc\lp1_toughness.ini [Life])
bool g_on = true;
int g_forceHumans = -1, g_forceBots = -1;   // door / [LP1Test] CoopForceHumans / CoopForceBots (tests); -1 = real
float g_coop = 1.f;
int g_humans = 1, g_bots = 0;
float g_perPlayer = 0.5f, g_botWeight = 0.5f;
long g_adjusted, g_rescaled, g_reapplied;
double g_rulesRead = -1;
std::string g_stage;
std::recursive_mutex g_lock;

std::string ClassName(u8* u) { const char* n = EnemyClassName(u); return n ? n : "?"; }

// Tough 2026-11-24, test tools (LP1 stages; door `mission tough hitlog|hits|pin`): every life drop of an enemy or of
// you between two mission frames (hits-to-kill / melee tables against the LP1 rig's `hitlog`), and a pinned unit
// (position written every frame: test targets stand still).
struct Hit { unsigned seq; double t; u8* u; std::string cls; float was, life; bool you; std::string nearCls; int act; float dist; };
std::vector<Hit> g_hits;
unsigned g_hitSeq = 1;
bool g_hitLog;
std::unordered_map<u8*, float> g_lastLife;
u8* g_pin; float g_pinPos[3]; float g_pinQuat[4]; bool g_pinYaw;
u8* Me() { return (u8*)Lp1MissionPlayer(); }
float Pos(u8* u, int i) { float v = 0.f; Rd(u + 0x30 + 4 * i, &v); return v; }
void LogHit(u8* u, float was, float life, double now, bool you, u8* nearU, float dist) {
    if (g_hits.size() > 20000) g_hits.erase(g_hits.begin(), g_hits.begin() + 5000);
    Hit h{g_hitSeq++, now, u, you ? "you" : ClassName(u), was, life, you, nearU ? ClassName(nearU) : "", 0, dist};
    if (nearU) { u8 m = 0, s = 0; Rd(nearU + 0xB78, &m); Rd(nearU + 0xB79, &s); h.act = m * 256 + s; }
    g_hits.push_back(h);
}
// the nearest live Akrid / enemy to u (for "who hit you": LP2's hit record isn't read here)
u8* Nearest(u8* me, u8* su, float* dist) {
    u8* best = nullptr; float bd = 1e30f;
    for (int line = 0; line < 64; line++) {
        u8* u = nullptr;
        Rd(su + 0x20 + line * 0x18 + 0xC, &u);
        for (int guard = 0; u && guard < 4000; guard++) {
            DWORD f = 0; u8 cat = 0, cs = 0;
            if (u != me && Rd(u + 4, &f) && ((f & 7) == 1 || (f & 7) == 2) && Rd(u + 0x1F, &cat) && cat >= 1 && cat <= 3 &&
                Rd(u + 0xCD0, &cs) && cs == 3) {
                float dx = Pos(u, 0) - Pos(me, 0), dy = Pos(u, 1) - Pos(me, 1), dz = Pos(u, 2) - Pos(me, 2);
                float d = std::sqrt(dx * dx + dy * dy + dz * dz);
                if (d < bd) { bd = d; best = u; }
            }
            if (!Rd(u + 0xC, &u)) break;
        }
    }
    *dist = bd;
    return best;
}

// Tough 2026-11-24: weak points as LP1. LP2 multiplies a hit on an Akrid's weak shape after the class's damage virtual
// (vtable slot 174, +0x2B8: thiscall (this; float damage, int shape, hit*) RET 0xC, called by the damage core
// 0x009D4210 at 0x009D487F); LP1 uses another multiplier (uAk09: LP1 x5, LP2 x6). On LP1 stages only, for a tracked
// enemy, a hit on a listed shape gets damage x scale before LP2's multiplier: lpc\lp1_toughness.ini
//   [Weak] <class>=<scale>:<shape>[,<shape>...]      e.g. uAk09=0.833333:0
// The hooks run the original first and return its value unchanged for every other unit (LP2 chapters included).
struct WeakRule { float scale = 1.f; std::vector<int> shapes; };
std::map<std::string, WeakRule> g_weak;
struct DmgRec { unsigned seq; double t; u8* u; std::string cls; float in, out; int shape; DWORD flags; };
std::vector<DmgRec> g_dmg;
unsigned g_dmgSeq = 1;
bool g_dmgLog;
volatile bool g_lp1Stage;   // an LP1 stage's mission is loaded (OnLoad .. OnUnload)
long g_weakHits;

void LoadTable() {
    g_ttk.clear();
    g_weak.clear();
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
    n = GetPrivateProfileSectionW(L"Weak", buf, 8192, p.c_str());
    for (wchar_t* k = buf; k < buf + n && *k; k += wcslen(k) + 1) {
        std::string kv;
        for (wchar_t* c = k; *c; c++) kv += (char)*c;
        size_t eq = kv.find('='), colon = kv.find(':');
        if (eq == std::string::npos || colon == std::string::npos || colon < eq) continue;
        WeakRule r;
        r.scale = (float)atof(kv.c_str() + eq + 1);
        for (size_t i = colon + 1; i < kv.size();) {
            r.shapes.push_back(atoi(kv.c_str() + i));
            size_t c = kv.find(',', i);
            if (c == std::string::npos) break;
            i = c + 1;
        }
        if (r.scale > 0.01f && r.scale < 100.f && !r.shapes.empty()) g_weak[kv.substr(0, eq)] = r;
    }
}

using V174_t = float(__fastcall*)(u8* self, void* edx, float dmg, int shape, u8* hit);
V174_t oV174Ak09, oV174Ak00, oV174Ak0B, oV174Base;
float WeakAdjust(u8* self, float in, float out, int shape, u8* hit) {
    if (!g_lp1Stage) return out;
    std::lock_guard<std::recursive_mutex> l(g_lock);
    if (g_units.find(self) == g_units.end()) return out;   // not an LP1-stage enemy we track
    std::string cls = ClassName(self);
    float res = out;
    auto it = g_weak.find(cls);
    if (it != g_weak.end())
        for (int s : it->second.shapes)
            if (s == (shape & 0xFF)) { res = out * it->second.scale; g_weakHits++; break; }
    if (g_dmgLog) {
        if (g_dmg.size() > 20000) g_dmg.erase(g_dmg.begin(), g_dmg.begin() + 5000);
        DWORD fl = 0;
        if (hit) Rd(hit + 0x58, &fl);
        g_dmg.push_back({g_dmgSeq++, 0.0, self, cls, in, res, shape, fl});
    }
    return res;
}
float __fastcall hkV174Ak09(u8* s, void* e, float d, int sh, u8* h) { return WeakAdjust(s, d, oV174Ak09(s, e, d, sh, h), sh, h); }
float __fastcall hkV174Ak00(u8* s, void* e, float d, int sh, u8* h) { return WeakAdjust(s, d, oV174Ak00(s, e, d, sh, h), sh, h); }
float __fastcall hkV174Ak0B(u8* s, void* e, float d, int sh, u8* h) { return WeakAdjust(s, d, oV174Ak0B(s, e, d, sh, h), sh, h); }
float __fastcall hkV174Base(u8* s, void* e, float d, int sh, u8* h) { return WeakAdjust(s, d, oV174Base(s, e, d, sh, h), sh, h); }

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
    g_lp1Stage = !g_stage.empty();
    LoadTable();
    g_rulesRead = -1;
}
void OnUnload(const char*) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    g_units.clear();
    g_stage.clear();
    g_lastLife.clear();
    g_lp1Stage = false;
    g_pin = nullptr;
}

void TestFrame(double now) {   // Tough 2026-11-24: pin + hit log (door tests only; off unless asked)
    if (g_pin) {
        DWORD f = 0;
        if (!Rd(g_pin + 4, &f) || !((f & 7) == 1 || (f & 7) == 2)) g_pin = nullptr;
        else for (int i = 0; i < 3; i++) { Wr<float>(g_pin + 0x30 + 4 * i, g_pinPos[i]); Wr<float>(g_pin + 0xC20 + 4 * i, g_pinPos[i]); }
        if (g_pin && g_pinYaw) for (int i = 0; i < 4; i++) Wr<float>(g_pin + 0x40 + 4 * i, g_pinQuat[i]);
    }
    if (!g_hitLog) return;
    u8* su = nullptr;
    if (!Rd((void*)kPlanetUnit, &su) || !su) return;
    u8* me = Me();
    for (int line = 0; line < 64; line++) {
        u8* u = nullptr;
        Rd(su + 0x20 + line * 0x18 + 0xC, &u);
        for (int guard = 0; u && guard < 4000; guard++) {
            if (Enemy(u) || u == me) {
                float lf = 0.f;
                if (LifeGet(u, &lf)) {
                    auto it = g_lastLife.find(u);
                    if (it != g_lastLife.end() && lf < it->second - 1e-3f && it->second > 0.f) {
                        float d = 0.f; u8* n = u == me ? Nearest(me, su, &d) : nullptr;
                        LogHit(u, it->second, lf, now, u == me, n, d);
                    }
                    g_lastLife[u] = lf;
                }
            }
            if (!Rd(u + 0xC, &u)) break;
        }
    }
}

void OnFrame(const char* stage, double now, float) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    TestFrame(now);
    if (!g_on) return;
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
                } else if (float mx = 0.f; (it->second.ttk != 1.f || it->second.applied != 1.f) && Rd(u + 0x18D4, &mx) &&
                           mx > 0.f && std::fabs(mx - (std::max)(1.f, it->second.baseMax * it->second.ttk * it->second.applied)) > 0.5f) {
                    // Tough 2026-11-24: the class set its life again (uAk0B at its group's wake: 24 / 24 after our 18):
                    // that is the new class value; scale it again (life fraction kept)
                    it->second.baseMax = mx;
                    float lf = 0.f;
                    if (LifeGet(u, &lf) && lf > 0.f) { Apply(u, it->second, g_coop, true); g_reapplied++; }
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
    // Tough 2026-11-24: weak points as LP1 ([Weak] in lpc\lp1_toughness.ini; the class virtual slot 174 of the Akrid
    // classes LP1 stages use: uAk09, uAk00, uAk0B override it, the others use uCharacterBase's)
    if (g_on && GetPrivateProfileIntW(L"LP1Test", L"ToughWeak", 1, ini.c_str())) {
        HookCode((void*)0x00A26F70, (void*)hkV174Ak09, (void**)&oV174Ak09, "uAk09::vfunc_174 0x00A26F70 (LP1 weak points, Tough)");
        HookCode((void*)0x009F1B20, (void*)hkV174Ak00, (void**)&oV174Ak00, "uAk00::vfunc_174 0x009F1B20 (LP1 weak points, Tough)");
        HookCode((void*)0x00A37590, (void*)hkV174Ak0B, (void**)&oV174Ak0B, "uAk0B::vfunc_174 0x00A37590 (LP1 weak points, Tough)");
        HookCode((void*)0x00A63590, (void*)hkV174Base, (void**)&oV174Base, "uCharacterBase::vfunc_174 0x00A63590 (LP1 weak points, Tough)");
    }
    Log("lp1 tough: [LP1Test] Toughness=%d (LP1 stages only: lpc\\lp1_toughness.ini + co-op health per unit)", g_on);
}

namespace door {
Json ToughCommand(const std::vector<std::string>& args, const std::string&) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    // Tough 2026-11-24 test tools: hitlog on|off|clear, hits [since N], pin <addr> x y z | pin off
    if (args.size() > 1 && args[1] == "hitlog") {
        std::string v = args.size() > 2 ? args[2] : "";
        if (v == "on") { g_hitLog = true; g_lastLife.clear(); }
        else if (v == "off") g_hitLog = false;
        else if (v == "clear") g_hits.clear();
        Json j = Json::Object(); j["ok"] = true; j["on"] = g_hitLog; j["next"] = (double)g_hitSeq; return j;
    }
    if (args.size() > 1 && args[1] == "dmglog") {   // the slot-174 calls on tracked LP1-stage enemies
        std::string v = args.size() > 2 ? args[2] : "";
        if (v == "on") g_dmgLog = true; else if (v == "off") g_dmgLog = false; else if (v == "clear") g_dmg.clear();
        Json j = Json::Object(); j["ok"] = true; j["on"] = g_dmgLog; j["next"] = (double)g_dmgSeq; return j;
    }
    if (args.size() > 1 && args[1] == "dmg") {
        unsigned since = args.size() > 3 && args[2] == "since" ? (unsigned)strtoul(args[3].c_str(), nullptr, 0) : 0;
        Json j = Json::Object(), a = Json::Array();
        for (auto& d : g_dmg) {
            if (d.seq < since) continue;
            Json x = Json::Object();
            char ad[16]; sprintf_s(ad, "0x%08X", (unsigned)(uintptr_t)d.u);
            x["seq"] = (double)d.seq; x["unit"] = std::string(ad); x["class"] = d.cls; x["in"] = d.in; x["out"] = d.out;
            x["shape"] = (double)(d.shape & 0xFF); x["flags"] = (double)d.flags;
            a.push(x);
        }
        j["ok"] = true; j["next"] = (double)g_dmgSeq; j["calls"] = a; return j;
    }
    if (args.size() > 1 && args[1] == "hits") {
        unsigned since = args.size() > 3 && args[2] == "since" ? (unsigned)strtoul(args[3].c_str(), nullptr, 0) : 0;
        Json j = Json::Object(), a = Json::Array();
        for (auto& h : g_hits) {
            if (h.seq < since) continue;
            Json x = Json::Object();
            char ad[16]; sprintf_s(ad, "0x%08X", (unsigned)(uintptr_t)h.u);
            x["seq"] = (double)h.seq; x["t"] = h.t; x["unit"] = std::string(ad); x["class"] = h.cls;
            x["was"] = h.was; x["life"] = h.life; x["d"] = h.was - h.life; x["you"] = h.you;
            if (!h.nearCls.empty()) { x["near"] = h.nearCls; x["near_act"] = (double)h.act; x["near_dist"] = h.dist; }
            a.push(x);
        }
        j["ok"] = true; j["next"] = (double)g_hitSeq; j["hits"] = a; return j;
    }
    if (args.size() > 1 && args[1] == "pin") {
        Json j = Json::Object(); j["ok"] = true;
        if (args.size() > 2 && args[2] == "off") { g_pin = nullptr; j["pinned"] = false; return j; }
        if (args.size() < 6) { j["ok"] = false; j["error"] = "mission tough pin <unit addr> x y z [yaw] | pin off"; return j; }
        g_pin = (u8*)(uintptr_t)strtoul(args[2].c_str(), nullptr, 0);
        for (int i = 0; i < 3; i++) g_pinPos[i] = (float)atof(args[3 + i].c_str());
        g_pinYaw = args.size() > 6;   // optional yaw (deg, 0 = +Z): the facing written too
        if (g_pinYaw) { float h = (float)atof(args[6].c_str()) * 0.5f * 0.01745329f; g_pinQuat[0] = 0.f; g_pinQuat[1] = std::sin(h); g_pinQuat[2] = 0.f; g_pinQuat[3] = std::cos(h); }
        j["pinned"] = true; return j;
    }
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
    j["reapplied"] = (double)g_reapplied;
    Json t = Json::Object();
    for (auto& kv : g_ttk) t[kv.first] = kv.second;
    j["ttk"] = t;
    Json w = Json::Object();
    for (auto& kv : g_weak) {
        std::string sh;
        for (int x : kv.second.shapes) sh += (sh.empty() ? "" : ",") + std::to_string(x);
        w[kv.first] = std::to_string(kv.second.scale) + ":" + sh;
    }
    j["weak"] = w;
    j["weak_hits"] = (double)g_weakHits;
    return j;
}
}  // namespace door
