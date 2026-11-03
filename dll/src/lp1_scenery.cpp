// LP1 scripted scenery (Horizon, 2026-11-02). LP1's per-stage cScr update code shows / hides scenery models by
// setting unit flag 0x800 (= Draw; LP2's cUnit Draw setter 0x00460360 does the same) on its script-list rows, by
// mission flag (s104's warehouse roof: tenzyou / tenzyou_koware on mission [5] 0x80000000) or by the player's position
// (s204: cloud layers and the sunset band by x / height). stage_mod.py writes the rules per stage to
// nativePC\lpc\<stage>\scr_rules.txt:
//   case flag <k> <mask> | <model path>=<0|1> ...     mission word [k] & mask != 0 (src\lp1\mission.cpp's flag bank)
//   case x> <v> | ...  /  case y> <v> | ...            player position
//   case else | ...
// The first matching case applies. Our uScr units (sPlanetUnit move line 35) are found by their model: uBaseModel
// mpModel +0xE0 (accessor 0x0053AB30) -> rModel, path at +4 (cResource mPath accessor 0x0049CE50).
// [LP1Test] SceneryRules=1 (default); 0 = every model drawn as placed.
#include "lpc.h"
#include <string>
#include <vector>

namespace {
struct Set { std::string model; bool draw; };
struct Case { int kind = 0; int word = 0; unsigned mask = 0; float v = 0; std::vector<Set> sets; };  // kind 0 else, 1 flag, 2 x>, 3 y>
std::string g_table, g_stage;
std::vector<Case> g_cases;
unsigned g_words[16];
int g_enabled = -1;
unsigned g_tick;
int g_lastCase = -2;

std::string Lower(std::string s) { for (auto& c : s) c = (char)tolower((unsigned char)c); return s; }

std::string StageOf(const std::string& tables) {
    std::string t = Lower(tables);
    size_t p = t.find("redirect_env_full_s");
    if (p != std::string::npos && p + 22 <= t.size()) return t.substr(p + 18, 4);
    if (t.find("redirect_env_full.txt") != std::string::npos) return "s112";
    return "";
}

void Load(const std::string& stage) {
    g_cases.clear();
    g_lastCase = -2;
    if (stage.empty()) return;
    std::wstring file = g_gameDir + L"\\nativePC\\lpc\\" + std::wstring(stage.begin(), stage.end()) + L"\\scr_rules.txt";
    FILE* f = _wfopen(file.c_str(), L"rb");
    if (!f) return;
    char line[2048];
    while (fgets(line, sizeof(line), f)) {
        std::string s(line);
        while (!s.empty() && (s.back() == '\r' || s.back() == '\n')) s.pop_back();
        if (s.compare(0, 5, "case ")) continue;
        size_t bar = s.find('|');
        if (bar == std::string::npos) continue;
        std::string cond = s.substr(5, bar - 5), rest = s.substr(bar + 1);
        Case c;
        unsigned mask = 0; int k = 0; float v = 0;
        if (sscanf_s(cond.c_str(), "flag %d %x", &k, &mask) == 2) { c.kind = 1; c.word = k; c.mask = mask; }
        else if (sscanf_s(cond.c_str(), "x> %f", &v) == 1) { c.kind = 2; c.v = v; }
        else if (sscanf_s(cond.c_str(), "y> %f", &v) == 1) { c.kind = 3; c.v = v; }
        else c.kind = 0;
        size_t a = 0;
        while (a < rest.size()) {
            while (a < rest.size() && rest[a] == ' ') a++;
            size_t b = rest.find(' ', a);
            if (b == std::string::npos) b = rest.size();
            std::string item = rest.substr(a, b - a);
            size_t eq = item.rfind('=');
            if (eq != std::string::npos) c.sets.push_back({Lower(item.substr(0, eq)), item.substr(eq + 1) == "1"});
            a = b;
        }
        g_cases.push_back(c);
    }
    fclose(f);
    Log("lp1 scenery: %s: %zu rule cases", stage.c_str(), g_cases.size());
}

uint8_t* LineFirst(int line) {
    __try {
        uint8_t* su = *(uint8_t**)0x018D0CD0;  // g_sPlanetUnit: move lines at +0x20, 0x18 each, first unit +0xC
        return su ? *(uint8_t**)(su + 0x20 + line * 0x18 + 0xC) : nullptr;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return nullptr; }
}

bool ModelPath(uint8_t* u, char* out, size_t n) {
    __try {
        uint8_t* m = *(uint8_t**)(u + 0xE0);
        if (!m) return false;
        strncpy_s(out, n, (const char*)(m + 4), _TRUNCATE);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// sets the Draw flag of every uScr showing `model`; returns how many were changed
int SetDraw(const std::string& model, bool draw) {
    int changed = 0;
    __try {
        for (uint8_t* u = LineFirst(35); u; u = *(uint8_t**)(u + 0xC)) {
            char p[80];
            if (!ModelPath(u, p, sizeof(p)) || _stricmp(p, model.c_str())) continue;
            uint32_t& fl = *(uint32_t*)(u + 4);
            uint32_t want = draw ? (fl | 0x800u) : (fl & ~0x800u);
            if (want != fl) { fl = want; changed++; }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    return changed;
}

bool PlayerPos(float p[3]) {
    if (DevPosition(p)) return true;
    __try {
        uint8_t* cam = *(uint8_t**)0x018D0CDC;
        uint8_t* ucam = cam ? *(uint8_t**)(cam + 0x30 + 4) : nullptr;
        if (!ucam) return false;
        memcpy(p, ucam + 0x40, 12);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
}  // namespace

// src\lp1\mission.cpp (Forge's flag bank) hands over its 16 mission words every game update while a stage is loaded
void Lp1SceneryMissionWords(const unsigned* words, int n) {
    for (int i = 0; i < 16; i++) g_words[i] = i < n ? words[i] : 0;
}

void Lp1SceneryFrame() {
    if (g_enabled < 0) {
        g_enabled = GetPrivateProfileIntW(L"LP1Test", L"SceneryRules", 1, (g_gameDir + L"\\LPC.ini").c_str());
        Log("lp1 scenery: [LP1Test] SceneryRules=%d", g_enabled);
    }
    if (!g_enabled || (++g_tick & 7)) return;
    std::string tables = Lp1TablesLoaded() ? Lp1CurrentTable() : std::string();
    if (tables != g_table) {
        g_table = tables;
        std::string st = StageOf(tables);
        if (st != g_stage) memset(g_words, 0, sizeof(g_words));  // a new stage starts with clear flags
        g_stage = st;
        Load(st);
    }
    if (g_cases.empty()) return;
    const char* area = CurrentArea();
    if (!area || _stricmp(area, "aArea_1_08")) return;
    float p[3] = {};
    bool havePos = PlayerPos(p);
    for (int i = 0; i < (int)g_cases.size(); i++) {
        const Case& c = g_cases[i];
        bool hit = c.kind == 0 ||
                   (c.kind == 1 && c.word >= 0 && c.word < 16 && (g_words[c.word] & c.mask)) ||
                   (c.kind == 2 && havePos && p[0] > c.v) ||
                   (c.kind == 3 && havePos && p[1] > c.v);
        if (!hit) continue;
        int changed = 0;
        for (const Set& s : c.sets) changed += SetDraw(s.model, s.draw);
        if (i != g_lastCase || changed)
            Log("lp1 scenery: %s case %d applied (%d units changed; player %.0f %.0f %.0f)", g_stage.c_str(), i, changed, p[0], p[1], p[2]);
        g_lastCase = i;
        break;
    }
}
