// Menu themes (MenuTheme2 2026-12-03; design notes\menu-theme-lp.md, header ui_theme.h).
// Theme data is a small ini-like text: [Theme] Name / Skin / Base, [Colours] Token=RRGGBBAA, [Numbers] Key=float.
// The built-in files (themes\*.theme) are compiled in as raw strings; a file of the same name under
// <game>\nativePC\lpc\ui\themes\ replaces the built-in text (for tuning without a rebuild). Halo loads first, then the
// selected theme on top of it, so a theme lists only what it changes.
#include "ui_internal.h"
#include "../lp1/mission.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace ui {

ImU32 g_tok[TokCount];
float g_num[NumCount];

namespace {

const char kHalo[] =
#include "themes/halo.theme"
    ;
const char kLp[] =
#include "themes/lp.theme"
    ;

struct ThemeDef { const char* id; const char* name; const char* text; Skin skin; };
const ThemeDef kThemes[] = {{"halo", "Halo", kHalo, Skin::Halo}, {"lp", "Lost Planet", kLp, Skin::LostPlanet}};
const int kThemeN = (int)(sizeof(kThemes) / sizeof(kThemes[0]));

const char* kTokName[TokCount] = {
    "Orange", "OrangeText", "Ice", "IceDim", "Muted", "Steel", "SteelEdge",
    "OrangeLit", "Veil", "Shade", "PauseVeil", "InterVeil", "BackdropBase", "RowFill", "RowFillDark",
    "Outline", "Stripe", "Grid", "Danger", "DangerDot", "DangerText", "DangerGauge", "DangerReport",
    "Squad", "MapTint", "MapTintTab", "FailTint", "FailGrid", "FailGlow", "FailLine", "FailTitle",
    "RadioIce", "RadioSteel",
    "ThermalCore", "ThermalDeep", "Ember", "Glow", "SteelTop", "SteelBot", "EdgeHi", "Acc2Lp1", "Acc2Lp2",
    "Ok", "SelText", "Heading", "HeadingDim",
    "ConSpawn", "ConWeapon", "ConVs", "ConObject", "ConSpawner", "ConLocked", "ConPiece", "ConZone", "ConTeleport",
    "ConHeat", "ConCold",
    "Acc2",
};
const char* kNumName[NumCount] = {
    "FontTitle", "FontItem", "FontBody", "FontSmall", "PanelTickW", "PanelTickH", "AccentH", "BarSpeed",
    "Chamfer", "Brackets", "Bands", "GridCell", "GridAlpha", "ScanGap", "ScanAlpha", "Vignette",
    "OrbitX", "OrbitY", "OrbitR", "RingSmall", "RingBig",
    "Breathe", "Arrows", "Shimmer", "RingSpin", "Ripple", "Slide", "Press", "TypeIn", "Enter", "Hover",
    "Glow",
};

int g_theme;              // index into kThemes
int g_game = 2;           // the game the second accent follows (1 LP1, 2 LP2)
float g_clock;            // ThemeTime
int g_reduceMotion = -1;  // [UI] ReduceMotion, read once (the settings row writes it through ThemeSetReduceMotion)
int g_loads;              // door ui.themeReload counts
ImU32 s_tok[TokCount];    // Load builds here, then copies in one go (the door switches themes from another thread)
int s_alias[TokCount];    // Token=@Other: this token follows Other (resolved after the second accent); -1 none
float s_num[NumCount];

std::string Trim(std::string s) {
    size_t c = s.find(';');
    if (c != std::string::npos) s.resize(c);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.pop_back();
    size_t b = 0;
    while (b < s.size() && (s[b] == ' ' || s[b] == '\t')) b++;
    return s.substr(b);
}

// the override file's text, "" when there is none
std::string OverrideText(const char* id) {
    std::wstring p = g_gameDir + L"\\nativePC\\lpc\\ui\\themes\\";
    wchar_t wid[32];
    MultiByteToWideChar(CP_UTF8, 0, id, -1, wid, 32);
    p += wid;
    p += L".theme";
    FILE* f = _wfopen(p.c_str(), L"rb");
    if (!f) return std::string();
    std::string s;
    char buf[4096];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) s.append(buf, n);
    fclose(f);
    Log("ui: theme %s from %ls", id, p.c_str());
    return s;
}

// apply one theme text on top of the current values; returns the number of keys read
int Apply(const char* text) {
    int keys = 0;
    std::string sec;
    const char* p = text;
    while (*p) {
        const char* e = strchr(p, '\n');
        std::string line = e ? std::string(p, e - p) : std::string(p);
        p = e ? e + 1 : p + strlen(p);
        if (!line.compare(0, 2, "R\"") || !line.compare(0, 6, ")THEME")) continue;  // the raw-string wrapper lines
        line = Trim(line);
        if (line.empty() || line[0] == '#') continue;
        if (line[0] == '[') { sec = line.substr(1, line.find(']') - 1); continue; }
        size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string k = Trim(line.substr(0, eq)), v = Trim(line.substr(eq + 1));
        if (!_stricmp(sec.c_str(), "Colours") || !_stricmp(sec.c_str(), "Colors")) {
            for (int i = 0; i < TokAcc2; i++)
                if (!_stricmp(k.c_str(), kTokName[i])) {
                    s_alias[i] = -1;
                    if (v[0] == '@') {
                        for (int j = 0; j < TokCount; j++)
                            if (!_stricmp(v.c_str() + 1, kTokName[j])) s_alias[i] = j;
                        keys++;
                        break;
                    }
                    unsigned long rgba = strtoul(v.c_str(), nullptr, 16);
                    if (v.size() == 6) rgba = (rgba << 8) | 0xFF;
                    s_tok[i] = IM_COL32((rgba >> 24) & 255, (rgba >> 16) & 255, (rgba >> 8) & 255, rgba & 255);
                    keys++;
                    break;
                }
        } else if (!_stricmp(sec.c_str(), "Numbers")) {
            for (int i = 0; i < NumCount; i++)
                if (!_stricmp(k.c_str(), kNumName[i])) { s_num[i] = (float)atof(v.c_str()); keys++; break; }
        }
    }
    return keys;
}

void Resolve(ImU32* t) {
    t[TokAcc2] = t[g_game == 1 ? TokAcc2Lp1 : TokAcc2Lp2];
    for (int i = 0; i < TokCount; i++)
        if (s_alias[i] >= 0) t[i] = t[s_alias[i]];
}
void ResolveAccent() { Resolve(g_tok); }

void Load() {
    memset(s_tok, 0, sizeof(s_tok));
    memset(s_num, 0, sizeof(s_num));
    for (int i = 0; i < TokCount; i++) s_alias[i] = -1;
    std::string o = OverrideText(kThemes[0].id);
    int n = Apply(o.empty() ? kThemes[0].text : o.c_str());
    if (g_theme > 0) {
        o = OverrideText(kThemes[g_theme].id);
        n += Apply(o.empty() ? kThemes[g_theme].text : o.c_str());
    }
    Resolve(s_tok);
    memcpy(g_num, s_num, sizeof(g_num));
    memcpy(g_tok, s_tok, sizeof(g_tok));
    g_loads++;
    Log("ui: theme %s (%d values)", kThemes[g_theme].name, n);
}

int IndexOf(const std::string& s) {
    for (int i = 0; i < kThemeN; i++)
        if (!_stricmp(s.c_str(), kThemes[i].id) || !_stricmp(s.c_str(), kThemes[i].name)) return i;
    if (!_stricmp(s.c_str(), "LostPlanet")) return 1;
    return 0;
}

}  // namespace

void ThemeEnsureLoaded() { if (g_loads == 0) Load(); }
Skin ThemeSkin() { return kThemes[g_theme].skin; }
int ThemeIndex() { return g_theme; }
int ThemeCount() { return kThemeN; }
const char* ThemeName(int i) { return i >= 0 && i < kThemeN ? kThemes[i].name : "?"; }

void ThemeSelect(int i, bool save) {
    if (i < 0 || i >= kThemeN) i = 0;
    if (i != g_theme || g_loads == 0) {
        g_theme = i;
        Load();
    }
    if (save) IniWrite(L"UI", L"Theme", i == 1 ? "LostPlanet" : "Halo");
}

void ThemeInit() {
    std::string s = IniStr(L"UI", L"Theme", "");
    if (s.empty()) IniWrite(L"UI", L"Theme", "Halo");  // make the switch visible in LPC.ini
    g_theme = IndexOf(s);
    Load();
}

void ThemeFrame(float dt) {
    if (g_loads == 0) Load();
    g_clock += dt;
    if (g_clock > 3600.f) g_clock -= 3600.f;  // the periods divide an hour closely enough; keeps float precision
    int game = InTitle() ? MenuGameNow() : (!Lp1MissionStage().empty() ? 1 : 2);
    if (game != g_game) { g_game = game; ResolveAccent(); }
}

float ThemeTime() { return g_clock; }
int ThemeGame() { return g_game; }

bool ReduceMotion() {
    if (g_reduceMotion < 0) g_reduceMotion = IniInt(L"UI", L"ReduceMotion", 0) != 0;
    return g_reduceMotion != 0;
}
void ThemeSetReduceMotion(bool on) {
    g_reduceMotion = on;
    IniWrite(L"UI", L"ReduceMotion", on ? "1" : "0");
}

extern unsigned g_drawHash;  // ui_main.cpp
extern int g_drawVerts;

bool ThemeDoorGet(const char* w, double* v) {
    if (!strcmp(w, "drawHash")) { *v = (double)g_drawHash; return true; }
    if (!strcmp(w, "drawVerts")) { *v = g_drawVerts; return true; }
    if (!strcmp(w, "theme")) { *v = g_theme; return true; }
    if (!strcmp(w, "themeReload")) { *v = g_loads; return true; }
    if (!strcmp(w, "themeGame")) { *v = g_game; return true; }
    if (ThemeFontDoorGet(w, v)) return true;
    return ThemeSoundDoorGet(w, v);
}
bool ThemeDoorSet(const char* w, double v) {
    if (!strcmp(w, "theme")) { ThemeSelect((int)v, false); return true; }
    if (!strcmp(w, "themeReload")) { Load(); return true; }
    return false;
}

}  // namespace ui
