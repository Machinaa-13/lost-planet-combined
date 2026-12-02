// Enemy display names (Obit, 2026-11-06). API and lookup order: enemy_names.h. Notes: notes\engine\hud-flash.md
// "Who killed you (Obit, 2026-11-06)".
//
// Which LP1 / LP2 class is which Akrid (checked in LP2c s104 with door spawn + free camera, shots
// game\LP2c\shots\obit_id_*.png; LP1 Mission 1 walkthroughs name them):
//   uAk00 big long-legged spider with a glowing orange abdomen, buried until woken (life 5400) = Chryatis
//   uAk09 armoured shell, claws, glowing tail, rolls (life 2000)                              = Dongo
//   uAk0B small orange crab-like Akrid on the ground, from the nests (life 24)               = Sepia
//   uAk01 small segmented flying swarm in the s111 hive, from the nest pods (life 3)          = Trilid
//   uAk0D / uAk0E LP2 draws both with its egg-pod model ak65 (life 240 / 300; spawners)       = Akrid Nest
//   uAk40 s111's boss (LP1 Mission 1's giant armoured Dongo; LP2 draws it with ak15)          = Giant Dongo
//   uAk10 s223's Green Eye, hosted on an LP2 uAk20 body (lp1\lp1_ak10.cpp)                    = Green Eye
// Names the games' own text contains (Green Eye, Trilid, Dongo, Jungle Pirate, Snow Pirate ...) are re-read from the
// player's files into lpc\enemy_names.ini; the built-in rows below are the fallback when that file is missing.
#include "enemy_names.h"
#include "../lpc.h"
#include "../lp1/mission.h"
#include "../lp2_locks.h"   // Hang 2026-11-25: Lp2LockSnap / Lp2LockFault
#include <cstdio>
#include <cstring>
#include <map>
#include <mutex>
#include <string>

namespace {

struct Row { int ctx; const char* key; const char* name; };   // ctx 0 any, 1 LP1 stage, 2 LP2 chapter
const Row kBuiltIn[] = {
    {0, "uAk00", "Chryatis"},
    {0, "uAk09", "Dongo"},
    {0, "uAk0B", "Sepia"},
    {0, "uAk01", "Trilid"},
    {0, "uAk0D", "Akrid Nest"},
    {0, "uAk0E", "Akrid Nest"},
    {0, "uAk40", "Giant Dongo"},
    {0, "uAk10", "Green Eye"},
    {1, "uAk20", "Green Eye"},          // s223: LP1's uAk10 runs on an LP2 uAk20 body
    {1, "uOm862e", "Falling Rock"},     // s111: the boss's rock rain (uAk15 code under uAk40)
    {1, "uOm8633", "Falling Rock"},     // Fix2 2026-11-30: uOm862e's children (LP2 dti: 0x06863300 / 0x06863400): the tan
    {1, "uOm8634", "Falling Rock"},     //   rain rock and its fragments; an s111 death by a fragment read "Enemy Akrid"
    {1, "Human", "Snow Pirate"},        // LP1 Missions: the enemy humans are snow pirates (uHm43 ...)
    {2, "Human.Ep1", "Jungle Pirate"},  // LP2 Episode 1 (Amaruba jungle)
};

std::mutex g_lock;
bool g_loaded;
struct NoCase { bool operator()(const std::string& a, const std::string& b) const { return _stricmp(a.c_str(), b.c_str()) < 0; } };
std::map<std::string, std::string, NoCase> g_ini[3];   // [Any] [LP1] [LP2] from lpc\enemy_names.ini (keys any case)
char g_generic[4][64];                         // MsgBattle labels by category (1 soldier, 2 VS, 3 Akrid)
char g_dtiName[64];

void Trim(std::string& s) {
    while (!s.empty() && (s.back() == ' ' || s.back() == '\r' || s.back() == '\n' || s.back() == '\t')) s.pop_back();
    size_t i = 0;
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t')) i++;
    s.erase(0, i);
}

void Load() {  // under g_lock
    g_loaded = true;
    for (auto& m : g_ini) m.clear();
    std::wstring p = g_gameDir + L"\\nativePC\\lpc\\enemy_names.ini";
    FILE* f = _wfopen(p.c_str(), L"rb");
    if (!f) { Log("enemy names: no lpc\\enemy_names.ini (built-in names; run work\\lp1-port\\lp1_enemy_names.py)"); return; }
    char line[256];
    int sec = 0, n = 0;
    while (fgets(line, sizeof(line), f)) {
        std::string s(line);
        Trim(s);
        if (s.empty() || s[0] == ';' || s[0] == '#') continue;
        if (s[0] == '[') {
            if (!_strnicmp(s.c_str(), "[LP1]", 5)) sec = 1;
            else if (!_strnicmp(s.c_str(), "[LP2]", 5)) sec = 2;
            else sec = 0;
            continue;
        }
        size_t eq = s.find('=');
        if (eq == std::string::npos) continue;
        std::string k = s.substr(0, eq), v = s.substr(eq + 1);
        Trim(k); Trim(v);
        if (k.empty() || v.empty() || v.size() > 60) continue;
        g_ini[sec][k] = v;
        n++;
    }
    fclose(f);
    Log("enemy names: %d names from lpc\\enemy_names.ini", n);
}

const char* Find(int ctx, const std::string& key) {  // under g_lock; ini first, then built-in
    for (int c : {ctx, 0}) {
        auto it = g_ini[c].find(key);
        if (it != g_ini[c].end()) return it->second.c_str();
    }
    for (const Row& r : kBuiltIn)
        if ((r.ctx == ctx || r.ctx == 0) && !_stricmp(key.c_str(), r.key)) return r.name;
    return nullptr;
}

// LP2's own category for the generic label (0x009AAD10: some Akrid models count as VS: 0x12, 0x20-0x23, 0x26-0x29,
// 0x30, 0xC6; 0x31 as 6)
int Category(uint32_t id) {
    int cat = (int)(id >> 24), model = (int)((id >> 16) & 0xFF);
    if (cat == 3) {
        switch (model) {
            case 0x12: case 0x20: case 0x21: case 0x22: case 0x23: case 0x26: case 0x27: case 0x28: case 0x29:
            case 0x30: case 0xC6: return 2;
            case 0x31: return 6;
            default: break;
        }
    }
    return cat;
}

int Episode() {
    __try { BYTE* gm = *(BYTE**)0x018520C0; return gm ? gm[0x257] : -1; } __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
}

bool DtiName(const void* obj, char* out, int n) {
    out[0] = 0;
    if (!obj) return false;
    Lp2LockSnap lp2snap118;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try {
        using GetDTI_t = BYTE*(__fastcall*)(const void*, void*);
        BYTE* dti = ((GetDTI_t)(*(void***)obj)[4])(obj, nullptr);
        const char* s = dti ? *(const char**)(dti + 4) : nullptr;
        if (!s) return false;
        strncpy_s(out, n, s, _TRUNCATE);
        return true;
    } __except (Lp2LockFault(GetExceptionCode(), lp2snap118, "enemy_names.cpp:118")) { out[0] = 0; return false; }
}

bool ReadId(const void* unit, uint32_t* id) {
    __try { *id = *(const uint32_t*)((const BYTE*)unit + 0x1C); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

using MsgGet_t = const char*(__thiscall*)(void*, const char*, int, int);
bool MsgCopy(const char* table, int id, char* out, size_t cap) {  // LP2's message lookup 0x0077B280 (Tailor's notes)
    out[0] = 0;
    Lp2LockSnap lp2snap135;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try {
        void* fl = *(void**)0x018E0860;
        if (!fl) return false;
        const char* s = ((MsgGet_t)0x0077B280)(fl, table, id, 0x16);
        if (!s) return false;
        size_t n = 0;
        for (; s[n] && n < cap - 1; n++) out[n] = s[n];
        out[n] = 0;
        return n > 0;
    } __except (Lp2LockFault(GetExceptionCode(), lp2snap135, "enemy_names.cpp:135")) { out[0] = 0; return false; }
}

}  // namespace

bool EnemyNamesLp1Context() {
    // LP1 stages borrow aArea_1_08. Fix2 2026-11-30: Lp1MissionStage() keeps the last LP1 stage while an LP2 chapter
    // runs (the mission frame only looks at aArea_1_08, so nothing unloads it until you come back), so after s223 ->
    // LP2 1-3 a 1-3 pirate was "Killed by Snow Pirate". Only the borrowed scene counts.
    const char* sc = CurrentScene();
    if (!sc || strcmp(sc, "aArea_1_08") != 0) return false;
    return !Lp1MissionStage().empty() || (Lp1TablesLoaded() && Episode() == 1);
}

void EnemyNamesReload() {
    std::lock_guard<std::mutex> l(g_lock);
    Load();
    for (auto& g : g_generic) g[0] = 0;
}

const char* EnemyGenericLabel(int category) {
    static const int kMsg[4] = {0, 191, 190, 189};    // MsgBattle: soldier, VS, Akrid
    static const char* kEn[4] = {"Enemy", "Enemy Soldier", "Enemy VS", "Enemy Akrid"};
    if (category < 1 || category > 3) return kEn[0];
    std::lock_guard<std::mutex> l(g_lock);
    if (!g_generic[category][0]) MsgCopy("MsgBattle", kMsg[category], g_generic[category], sizeof(g_generic[category]));
    return g_generic[category][0] ? g_generic[category] : kEn[category];
}

const char* EnemyClassName(const void* unit) {
    static thread_local char buf[64];
    DtiName(unit, buf, sizeof(buf));
    return buf;
}

const char* EnemyDisplayNameById(uint32_t typeId, const char* className) {
    int ctx = EnemyNamesLp1Context() ? 1 : 2;
    int cat = Category(typeId);
    {
        std::lock_guard<std::mutex> l(g_lock);
        if (!g_loaded) Load();
        if (className && className[0])
            if (const char* n = Find(ctx, className)) return n;
        char key[16];
        // a class name from the id: the explicit-ID scheme (category letter pair + model hex): uAk0B = 0x030B0000
        static const char* kPrefix[] = {"", "uHm", "uVs", "uAk", "uOm", "uWp", "uOm"};
        int c = (int)(typeId >> 24);
        if (c >= 1 && c <= 6) {
            sprintf_s(key, "%s%02X", kPrefix[c], (typeId >> 16) & 0xFF);
            if (const char* n = Find(ctx, key)) return n;
        }
        if (cat == 1) {
            if (ctx == 2) {
                sprintf_s(key, "Human.Ep%d", Episode());
                if (const char* n = Find(ctx, key)) return n;
            }
            if (const char* n = Find(ctx, "Human")) return n;
        }
    }
    return EnemyGenericLabel(cat >= 1 && cat <= 3 ? cat : 3);
}

const char* EnemyDisplayName(const void* unit) {
    if (!unit) return "";
    uint32_t id = 0;
    if (!ReadId(unit, &id)) return "";
    char cls[64];
    DtiName(unit, cls, sizeof(cls));
    return EnemyDisplayNameById(id, cls);
}
