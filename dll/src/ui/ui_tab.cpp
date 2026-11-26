// Hold-Tab overlay: scoreboard + map (Atrium, 2026-11-02; Chris: "maybe Tab can bring up the scoreboard/map, just
// split into two columns"). Notes: notes\ingame-menu.md "Tab: scoreboard + map". Under [UI] NewPause.
//
// Hold Tab (LPC.ini [Controls] ScoreboardKey) or the controller's Back (ScoreboardPad=Back) in gameplay: the game keeps
// running, LP2's HUD is hidden, release closes. Left: the scoreboard (the chapter, Battle Gauge, current objective, you
// and the AI partners with kills / deaths / score: ui_stats.cpp). Right: the area map with you (arrow), partners,
// data posts, enemies near the squad and Vital Suits.
// The key is ours while the overlay is on: overlay.cpp hides it from the game's DirectInput reads, ui_input.cpp the
// controller's Back (LP2 binds Tab / Back to nothing we rely on in the campaign; noted as open in the notes).
//
// Map: LP2's own radar maps, decoded offline by work\ui-assets\radar_maps.py into nativePC\lpc\ui\maps\ (+ maps.txt:
// tile -> rectangle in the radar clip's coordinates). Which map: LP2's radar table at 0x017E3D10 (0x18 per entry:
// area id ep<<8|area, scale (f32, set at start-up: read it live), scale 2, flag, movie name char*, angle deg), the same
// table uIdCockpitGFx's radar update 0x00EDD730 reads. World (cm) -> clip: (x * scale * 0.01, z * scale * 0.01)
// (checked: 1-01, the cockpit's +0x1BD0 map position = minus this, and the point lies on the map's start). Floor of
// multi-level maps: the cockpit's +0x1BE5 (cockpit = local player record +0x6BC). LP1 stages: no LP2 map; markers on
// a grid around the squad.
#include "ui_internal.h"
#include "ui_ingame.h"
#include "ui_objective.h"  // Brief 2026-11-07
#include "../feel/feel.h"  // Keys 2026-11-02: ParseKeyName for [Controls] ScoreboardKey
#include "../rebuild/rebuild.h"
#include "../lp1/mission.h"  // Doors 2026-11-25: Lp1PostAsleep
#include "../lp2_locks.h"   // Hang 2026-11-25: Lp2LockSnap / Lp2LockFault
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <map>
#include <mutex>
#include <vector>

namespace {
using namespace ui;
typedef unsigned char u8;

bool g_on;                 // [UI] NewPause
int g_vk = VK_TAB, g_dik = 0x0F;  // [Controls] ScoreboardKey
bool g_padBack = true;     // [Controls] ScoreboardPad=Back
std::atomic<bool> g_doorHeld;
std::atomic<int> g_postTest{-1};  // door ui.posttest (see TapPost)
// data post captured -> our map card (Chris: activating a post opened LP2's old map page; ours instead)
std::atomic<int> g_cardPost{-1};  // the post just captured
std::atomic<float> g_cardT;       // seconds left
float g_cardSecs = 0.f;           // [UI] PostMapSeconds (Brief 2026-11-08: default 0)
int g_postGroup[16];
bool g_postGroupInit;
int g_postTaps;
std::atomic<bool> g_visible;

struct Marker { float x, z; int kind; float fx, fz; std::string name; int post = -1, no = 0; };  // no = LP2's post number  // kind 0 you, 1 partner, 2 enemy, 3 VS, 4 post, 5 post taken
struct Snap {
    bool valid = false;
    std::string movie;     // radar movie (map key); "" = none (LP1 stage, area without radar)
    float scale = 2.f, angle = 0.f;
    int floor = 0;
    bool lp1 = false;
    int gauge = -1;        // Battle Gauge percent (-1 = not shown)
    std::vector<Marker> m;
};
std::mutex g_lock;
Snap g_snap;

template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
using GetLife_t = float(__thiscall*)(u8*);
bool Alive(u8* u) {
    Lp2LockSnap lp2snap67;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try { return ((GetLife_t)0x009B6F80)(u) > 0.f; } __except (Lp2LockFault(GetExceptionCode(), lp2snap67, "ui_tab.cpp:67")) { return false; }
}
bool WorldPos(u8* u, float* x, float* z, float* fx, float* fz) {  // world matrix: forward row +0xC0, translation +0xD0
    __try {
        float* m = (float*)(u + 0xC0);
        *fx = m[0]; *fz = m[2];
        *x = m[4]; *z = m[6];
        return std::isfinite(*x) && std::isfinite(*z);
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// the radar table entry for an area (live: the scales are written at start-up)
bool RadarEntry(int ep, int area, std::string* movie, float* scale, float* angle) {
    int id = ep << 8 | area;
    __try {
        for (int i = 0; i < 200; i++) {
            u8* e = (u8*)(0x017E3D10 + i * 0x18);
            int eid = *(int*)e;
            if (eid <= 0 || eid > 0xFFFF) break;
            if (eid != id) continue;
            const char* nm = *(const char**)(e + 0x10);
            *scale = *(float*)(e + 4);
            *angle = *(float*)(e + 0x14);
            char b[64] = {};
            for (int k = 0; nm && k < 63 && nm[k]; k++) b[k] = nm[k];
            *movie = b;
            return true;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    return false;
}

struct RecU { u8* unit; bool local; char name[32]; };
int Records(RecU* out) {
    int n = 0;
    __try {
        u8* local = *(u8**)0x01852078;
        u8* nr = *(u8**)0x01852850;
        for (int r = 0; r < 16; r++) {
            u8* rec = ((u8**)0x01852080)[r];
            if (!rec) continue;
            u8* ctrl = *(u8**)(rec + 0x480);
            if (!ctrl) continue;
            out[n].unit = *(u8**)(ctrl + 0x40);
            out[n].local = rec == local;
            out[n].name[0] = 0;
            int idx = (signed char)rec[10];
            if (nr && idx >= 0 && idx < 16) strncpy_s(out[n].name, (const char*)(nr + 0x174 + idx * 0x7C), _TRUNCATE);
            if (out[n].unit) n++;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    return n;
}
int LineUnits(int line, u8** out, int max) {
    int n = 0;
    __try {
        u8* su = *(u8**)0x018D0CD0;
        u8* u = su ? *(u8**)(su + 0x20 + line * 0x18 + 0xC) : nullptr;
        for (int g = 0; u && n < max && g < 4096; g++, u = *(u8**)(u + 0xC)) {
            u8 cat = u[0x1F];
            if (cat >= 1 && cat <= 3) out[n++] = u;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    return n;
}
struct Post { float x, z; int level, group, no; };  // no = LP2's own number (mUserWork[1] + 1)
int Posts(Post* out, int max) {  // sGameManager +0x52A0 mpDatapost[16], +0x52E0 DatapostNum; uOm7100 +0x207C / +0x20AC
    int n = 0;
    __try {
        u8* gm = *(u8**)0x018520C0;
        if (!gm) return 0;
        int num = *(int*)(gm + 0x52E0);
        for (int i = 0; i < 16 && i < num && n < max; i++) {
            u8* p = *(u8**)(gm + 0x52A0 + i * 4);
            if (!p || Lp1PostAsleep(p)) continue;   // Doors 2026-11-25: LP1 hasn't made it (s223's group-70 restart post)
            float fx, fz;
            if (!WorldPos(p, &out[n].x, &out[n].z, &fx, &fz)) continue;
            out[n].level = *(int*)(p + 0x207C);
            out[n].group = *(int*)(p + 0x20AC);
            out[n].no = *(int*)(p + 0xB8C) + 1;  // uCharacter mUserWork[1]: the number LP2's notice shows ("Data Post 3")
            n++;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    return n;
}
int CockpitFloor() {
    u8* rec = nullptr; u8* ck = nullptr; u8 f = 0;
    if (Rd((void*)0x01852078, &rec) && rec && Rd(rec + 0x6BC, &ck) && ck && Rd(ck + 0x1BE5, &f)) return f;
    return 0;
}
int GaugePercent() {  // LP2's Battle Gauge: cockpit +0x90 value, +0x94 shown; percent = value x 0x016F7C08 (notes\hud.md)
    u8* rec = nullptr; u8* ck = nullptr; u8 shown = 0; int v = 0; float k = 0.f;
    if (!Rd((void*)0x01852078, &rec) || !rec || !Rd(rec + 0x6BC, &ck) || !ck || !Rd(ck + 0x94, &shown) || !shown) return -1;
    if (!Rd(ck + 0x90, &v) || !Rd((void*)0x016F7C08, &k)) return -1;
    int p = (int)(v * k);
    return p < 0 ? 0 : p > 100 ? 100 : p;
}

// maps.txt: movie -> tiles (png, rect)
struct Tile { std::string png; float x0, y0, x1, y1; };
std::map<std::string, std::vector<Tile>> g_tiles;
bool g_tilesLoaded;
void LoadTiles() {
    if (g_tilesLoaded) return;
    g_tilesLoaded = true;
    FILE* f = _wfopen((g_gameDir + L"\\nativePC\\lpc\\ui\\maps\\maps.txt").c_str(), L"rb");
    if (!f) { Log("tab: no nativePC\\lpc\\ui\\maps\\maps.txt (run work\\ui-assets\\radar_maps.py): markers only"); return; }
    char line[512];
    int n = 0;
    while (fgets(line, sizeof(line), f)) {
        if (line[0] == '#') continue;
        char movie[96], png[160];
        Tile t;
        if (sscanf_s(line, "%95[^\t]\t%159[^\t]\t%f %f %f %f", movie, (unsigned)sizeof(movie), png, (unsigned)sizeof(png),
                     &t.x0, &t.y0, &t.x1, &t.y1) == 6) {
            t.png = png;
            g_tiles[movie].push_back(t);
            n++;
        }
    }
    fclose(f);
    Log("tab: %d map tiles for %zu radar maps", n, g_tiles.size());
}

bool Held() {
    if (g_doorHeld) return true;
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    bool kb = pid == GetCurrentProcessId() && (GetAsyncKeyState(g_vk) & 0x8000);
    return kb || (g_padBack && PadBackHeld());
}
bool InGameplay() {
    const char* s = CurrentScene();
    return s && !strncmp(s, "aArea_", 6) && rb::CameraIfFresh() != nullptr;
}

}  // namespace

// ---------------------------------------------------------------- public
void TabInstall() {
    g_on = true;
    std::string k = IniStr(L"Controls", L"ScoreboardKey", "Tab");
    if (!_stricmp(k.c_str(), "None") || k.empty()) { g_vk = 0; g_dik = 0; }
    else if (!_stricmp(k.c_str(), "Tab")) { g_vk = VK_TAB; g_dik = 0x0F; }
    else if (!_stricmp(k.c_str(), "M")) { g_vk = 'M'; g_dik = 0x32; }
    else if (!_stricmp(k.c_str(), "Backquote") || k == "`") { g_vk = VK_OEM_3; g_dik = 0x29; }
    else if (!_stricmp(k.c_str(), "CapsLock")) { g_vk = VK_CAPITAL; g_dik = 0x3A; }
    else {  // Keys 2026-11-02: any key from the settings KEYBINDS page ("G", "F3", "0x2D", ...); DIK = its scan code
        g_vk = feel::ParseKeyName(k, VK_TAB);
        UINT sc = g_vk > 6 ? MapVirtualKeyW((UINT)g_vk, MAPVK_VK_TO_VSC) : 0;
        g_dik = sc > 0 && sc < 256 ? (int)sc : 0;
    }
    g_cardSecs = (float)IniInt(L"UI", L"PostMapSeconds", 0);  // Brief 2026-11-08: off by default (Chris: nothing intrusive in gameplay; the compass glows instead)
    std::string p = IniStr(L"Controls", L"ScoreboardPad", "Back");
    g_padBack = !_stricmp(p.c_str(), "Back") || !_stricmp(p.c_str(), "View");
    Log("tab: scoreboard + map on hold %s (vk 0x%X)%s ([Controls] ScoreboardKey / ScoreboardPad)", k.c_str(), g_vk,
        g_padBack ? " and the controller's Back" : "");
}
void TabReloadKeys() { bool on = g_on; TabInstall(); g_on = on; }  // Keys 2026-11-02: settings pages changed the keys

bool TabVisible() {
    if (!g_on || !g_enabled) return false;
    bool v = Held() && InGameplay() && !IngameVisible() && !OverlayOpen();
    if (v != g_visible) { g_visible = v; Log("tab: overlay %s", v ? "up" : "down"); }
    return v;
}
int TabGameKey() { return g_on && g_enabled ? g_dik : 0; }
bool TabOwnsPadBack() { return g_on && g_enabled && g_padBack; }
bool TabDoorSet(double v) { if (!g_on) return false; g_doorHeld = v != 0; return true; }
bool TabPostTest(double v) { if (v < 0 || v > 15) return false; g_postTaps = 0; g_postTest = (int)v; return true; }

// door ui.posttest N: one "tap" per frame on data post N by the local player, through the post's own handler
// (uOm7100::vfunc_341 0x00D05630, vtable slot 341: __thiscall (player byte, player index, 1), RET 0xC), as the
// game's activate input does, until the post is captured (test of what LP2 shows after a capture)
bool TapPost(int n, int* lvl, int* grp) {
    Lp2LockSnap lp2snap242;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try {
        u8* gm = *(u8**)0x018520C0;
        u8* rec = *(u8**)0x01852078;
        if (!gm || !rec || n < 0 || n >= *(int*)(gm + 0x52E0)) return false;
        u8* p = *(u8**)(gm + 0x52A0 + n * 4);
        if (!p) return false;
        int idx = (signed char)rec[10];
        using F = int(__thiscall*)(void*, int, int, int);
        ((F)(*(void***)p)[341])(p, idx, idx, 1);
        *lvl = *(int*)(p + 0x2084);
        *grp = *(int*)(p + 0x20AC);
        return true;
    } __except (Lp2LockFault(GetExceptionCode(), lp2snap242, "ui_tab.cpp:242")) { return false; }
}
void PostTestTick() {
    int n = g_postTest;
    if (n < 0) return;
    int lvl = 0, grp = -1;
    bool ok = TapPost(n, &lvl, &grp);
    g_postTaps++;
    if (!ok || grp != -1 || g_postTaps > 400) {
        Log("tab: post test %d: %s after %d taps (dest level %d, group %d)", n, ok ? (grp != -1 ? "captured" : "gave up") : "FAILED",
            g_postTaps, lvl, grp);
        g_postTest = -1;
        g_postTaps = 0;
    }
}

int PostGroups(int* out) {  // uOm7100 mNowOccupiesGroup (+0x20AC) of each post; -1 = free
    int n = 0;
    __try {
        u8* gm = *(u8**)0x018520C0;
        if (!gm) return 0;
        int num = *(int*)(gm + 0x52E0);
        for (; n < 16 && n < num; n++) { u8* p = *(u8**)(gm + 0x52A0 + n * 4); out[n] = p ? *(int*)(p + 0x20AC) : -2; }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    return n;
}
void TabGameThread() {  // game thread, every frame; gathers while the overlay or the post card is up
    PostTestTick();
    if (!g_on) return;
    {  // a post changed from free to taken by the squad (group 0 offline): the card
        int g[16];
        int n = InGameplay() ? PostGroups(g) : 0;
        if (!n) g_postGroupInit = false;
        else {
            if (g_postGroupInit)
                for (int i = 0; i < n; i++)
                    if (g_postGroup[i] == -1 && g[i] == 0 && g_cardSecs > 0.f) {
                        g_cardPost = i;
                        g_cardT = g_cardSecs;
                        Log("tab: data post index %d captured -> map card (%.0f s)", i, g_cardSecs);
                    }
            memcpy(g_postGroup, g, sizeof(int) * n);
            g_postGroupInit = true;
        }
    }
    if (!g_visible && g_cardT <= 0.f) return;
    Snap s;
    u8* gm = nullptr;
    u8 ep = 0, area = 0;
    if (Rd((void*)0x018520C0, &gm) && gm) { Rd(gm + 0x257, &ep); Rd(gm + 0x25A, &area); }
    s.lp1 = ep == 1 && area == 8 && Lp1TablesLoaded();
    if (!s.lp1) RadarEntry(ep, area, &s.movie, &s.scale, &s.angle);
    s.floor = CockpitFloor();
    s.gauge = GaugePercent();
    RecU recs[16];
    int nr = Records(recs);
    float sx = 0, sz = 0;
    int ns = 0;
    std::vector<u8*> partyUnits;
    for (int i = 0; i < nr; i++) {
        Marker m;
        if (!WorldPos(recs[i].unit, &m.x, &m.z, &m.fx, &m.fz)) continue;
        m.kind = recs[i].local ? 0 : 1;
        m.name = recs[i].name;
        if (recs[i].local) s.m.insert(s.m.begin(), m); else s.m.push_back(m);
        sx += m.x; sz += m.z; ns++;
        partyUnits.push_back(recs[i].unit);
    }
    static u8* units[768];
    int nu = LineUnits(23, units, 768);
    for (int i = 0; i < nu; i++) {
        u8* u = units[i];
        if (std::find(partyUnits.begin(), partyUnits.end(), u) != partyUnits.end() || !Alive(u)) continue;
        Marker m;
        if (!WorldPos(u, &m.x, &m.z, &m.fx, &m.fz)) continue;
        bool close = false;  // "known": within 60 m of anyone in the squad (LP2's radar range is about that)
        for (auto& p : s.m) if ((p.kind <= 1) && (p.x - m.x) * (p.x - m.x) + (p.z - m.z) * (p.z - m.z) < 6000.f * 6000.f) close = true;
        if (!close) continue;
        m.kind = u[0x1F] == 2 ? 3 : 2;
        s.m.push_back(m);
    }
    Post posts[16];
    int np = s.lp1 ? 0 : Posts(posts, 16);  // LP1 stages: the borrowed 1-08 area's posts aren't LP1's
    for (int i = 0; i < np; i++) {
        Marker m;
        m.x = posts[i].x; m.z = posts[i].z; m.fx = 0; m.fz = 1;
        m.kind = posts[i].level > 0 ? 5 : 4;
        m.post = i;
        m.no = posts[i].no;
        s.m.push_back(m);
    }
    static ULONGLONG lastLog;
    if (GetTickCount64() - lastLog > 5000) {
        lastLog = GetTickCount64();
        Log("tab: map %s scale %.2f angle %.0f floor %d, %zu markers (%d posts%s), gauge %d", s.movie.empty() ? "-" : s.movie.c_str(),
            s.scale, s.angle, s.floor, s.m.size(), np, np ? (posts[0].level > 0 ? ", first taken" : ", first free") : "", s.gauge);
    }
    s.valid = true;
    std::lock_guard<std::mutex> l(g_lock);
    g_snap = s;
}

namespace {
void Heading(ImDrawList* dl, float x, float y, const char* t, float a) {
    Text(dl, Font::Item, ImVec2(x, y), Alpha(col::Ice, a), t, FontSize(Font::Item) * 0.08f);
    AccentLine(dl, ImVec2(x, y + FontSize(Font::Item) * 1.25f), FontSize(Font::Item) * 2.6f, a);
}
std::string Fit(Font f, std::string s, float w) {
    if (TextWidth(f, s.c_str()) <= w) return s;
    while (s.size() > 1 && TextWidth(f, (s + "...").c_str()) > w) s.pop_back();
    return s + "...";
}
void RText(ImDrawList* dl, Font f, float r, float y, ImU32 c, const char* s) { Text(dl, f, ImVec2(r - TextWidth(f, s), y), c, s); }

void ScoreColumn(ImDrawList* dl, float x, float y, float w, float bottom, float H, float a, const Snap& sn) {
    Heading(dl, x, y, "SCOREBOARD", a);
    y += H * 0.075f;
    StatsSnapshot s = StatsNow();
    std::string title = s.chapterKey.rfind("lp1 ", 0) == 0 ? "LOST PLANET  -  STAGE " + s.chapterKey.substr(4)
                      : s.chapterKey.rfind("lp2 ", 0) == 0 ? "LOST PLANET 2  -  " + s.chapterKey.substr(4) : "";
    {   // Brief 2026-11-07: LP1 stages show LP1's mission title too ("LOST PLANET  -  A WORLD OF ICE  -  s104")
        ObjectiveView ov = ObjectiveNow();
        if (ov.lp1 && ov.title.find("STAGE") == std::string::npos && s.chapterKey.rfind("lp1 ", 0) == 0)
            title = ov.title + "  -  " + s.chapterKey.substr(4);
    }
    char tm[32];
    int sec = (int)s.chapter.seconds;
    sprintf_s(tm, "%d:%02d", sec / 60, sec % 60);
    Text(dl, Font::Body, ImVec2(x, y), Alpha(col::OrangeText, a), Fit(Font::Body, title, w - TextWidth(Font::Body, tm) - H * 0.02f).c_str());
    RText(dl, Font::Body, x + w, y, Alpha(col::IceDim, a), tm);
    y += H * 0.045f;
    if (sn.gauge >= 0) {  // Battle Gauge bar
        Text(dl, Font::Small, ImVec2(x, y), Alpha(sn.gauge <= 25 ? IM_COL32(230, 70, 60, 255) : col::IceDim, a), "BATTLE GAUGE");
        float bx = x + TextWidth(Font::Small, "BATTLE GAUGE") + H * 0.015f, bw = w - (bx - x) - H * 0.06f, by = y + FontSize(Font::Small) * 0.35f;
        dl->AddRectFilled(ImVec2(bx, by), ImVec2(bx + bw, by + H * 0.008f), Alpha(col::SteelEdge, a));
        dl->AddRectFilled(ImVec2(bx, by), ImVec2(bx + bw * sn.gauge / 100.f, by + H * 0.008f), Alpha(col::Orange, a));
        char p[16];
        sprintf_s(p, "%d%%", sn.gauge);
        RText(dl, Font::Small, x + w, y, Alpha(col::Ice, a), p);
        y += H * 0.035f;
    }
    // Brief 2026-11-07: the OBJECTIVE block (LP2's own objective / LP1 step, previous struck through, "UPDATED" pulse)
    float ob = ObjectiveBlock(dl, x, y, w, H, a, false);
    if (ob > 0.f) y += ob + H * 0.018f;
    if (ob > 0.f) {  // Brief 2026-11-08: the short BRIEFING (LP1's intermission rundown); the full one is in the Start menu
        float rb = RundownBlock(dl, x, y, w, H, a, false, H * 0.2f);
        if (rb > 0.f) y += rb + H * 0.018f;
    } else {
        std::string obj = IngameObjectiveLine();
        if (!obj.empty()) {
            Text(dl, Font::Small, ImVec2(x, y), Alpha(col::Muted, a), "OBJECTIVE");
            float ox = x + TextWidth(Font::Small, "OBJECTIVE") + H * 0.015f;
            Text(dl, Font::Small, ImVec2(ox, y), Alpha(col::Ice, a), Fit(Font::Small, obj, x + w - ox).c_str());
            y += H * 0.045f;
        }
    }
    float cK = x + w * 0.50f, cD = x + w * 0.64f, cM = x + w * 0.82f, cS = x + w;
    Text(dl, Font::Small, ImVec2(x, y), Alpha(col::OrangeText, a), "PLAYER");
    RText(dl, Font::Small, cK, y, Alpha(col::OrangeText, a), "KILLS");
    RText(dl, Font::Small, cD, y, Alpha(col::OrangeText, a), "DEATHS");
    RText(dl, Font::Small, cM, y, Alpha(col::OrangeText, a), "DAMAGE");
    RText(dl, Font::Small, cS, y, Alpha(col::OrangeText, a), "SCORE");
    y += H * 0.035f;
    auto rows = s.party;
    std::stable_sort(rows.begin(), rows.end(), [](const PartyRow& p, const PartyRow& q) { return p.score > q.score; });
    float rh = H * 0.05f;
    for (auto& r : rows) {
        if (y > bottom - rh) break;
        ImVec2 p0(x - H * 0.008f, y - H * 0.006f), p1(x + w, y + rh - H * 0.012f);
        dl->AddRectFilled(p0, p1, Alpha(r.you ? IM_COL32(255, 122, 26, 55) : IM_COL32(20, 28, 38, 170), a));
        if (r.you) dl->AddRectFilled(ImVec2(p0.x - H * 0.004f, p0.y), ImVec2(p0.x, p1.y), Alpha(col::Orange, a));
        Text(dl, Font::Body, ImVec2(x, y), Alpha(r.you ? col::OrangeText : col::Ice, a), Fit(Font::Body, r.name, cK - x - w * 0.10f).c_str());
        char b[16];
        sprintf_s(b, "%d", r.kills); RText(dl, Font::Body, cK, y, Alpha(col::Ice, a), b);
        sprintf_s(b, "%d", r.deaths); RText(dl, Font::Body, cD, y, Alpha(col::Ice, a), b);
        sprintf_s(b, "%d", r.damage); RText(dl, Font::Body, cM, y, Alpha(col::Ice, a), b);
        sprintf_s(b, "%d", r.score); RText(dl, Font::Body, cS - H * 0.008f, y, Alpha(col::Ice, a), b);
        y += rh;
    }
}

void Arrow(ImDrawList* dl, ImVec2 c, float fx, float fy, float s, ImU32 col) {
    float l = sqrtf(fx * fx + fy * fy);
    if (l < 1e-4f) { fx = 0; fy = -1; l = 1; }
    fx /= l; fy /= l;
    ImVec2 tip(c.x + fx * s, c.y + fy * s), l0(c.x - fx * s * 0.6f - fy * s * 0.6f, c.y - fy * s * 0.6f + fx * s * 0.6f),
        r0(c.x - fx * s * 0.6f + fy * s * 0.6f, c.y - fy * s * 0.6f - fx * s * 0.6f);
    dl->AddTriangleFilled(tip, l0, r0, col);
    dl->AddTriangle(tip, l0, r0, IM_COL32(10, 14, 20, 230), s * 0.18f);
}

void MapColumn(ImDrawList* dl, float x, float y, float w, float bottom, float H, float a, const Snap& sn, int hiPost = -1,
               const char* title = "MAP") {
    Heading(dl, x, y, title, a);
    y += H * (strcmp(title, "MAP") ? 0.085f : 0.07f);
    LoadTiles();
    float bx0 = x, by0 = y, bw = w, bh = bottom - y - H * 0.05f;
    dl->AddRectFilled(ImVec2(bx0, by0), ImVec2(bx0 + bw, by0 + bh), Alpha(IM_COL32(4, 7, 11, 200), a));
    // bounds in clip coordinates: the map tile, or a box around the squad (LP1 stages / no map)
    const Tile* tile = nullptr;
    auto it = sn.movie.empty() ? g_tiles.end() : g_tiles.find(sn.movie);
    if (it != g_tiles.end() && !it->second.empty()) tile = &it->second[(size_t)sn.floor < it->second.size() ? sn.floor : 0];
    float cx0, cy0, cx1, cy1;
    float k = sn.scale * 0.01f;
    if (tile) { cx0 = tile->x0; cy0 = tile->y0; cx1 = tile->x1; cy1 = tile->y1; }
    else {
        cx0 = cy0 = 1e30f; cx1 = cy1 = -1e30f;
        for (auto& m : sn.m) {
            if (m.kind > 1 && m.kind < 4) continue;
            cx0 = fminf(cx0, m.x * k); cx1 = fmaxf(cx1, m.x * k); cy0 = fminf(cy0, m.z * k); cy1 = fmaxf(cy1, m.z * k);
        }
        if (cx0 > cx1) { cx0 = cy0 = -100; cx1 = cy1 = 100; }
        float pad = 120.f;  // 48 m around (scale 2.5)
        cx0 -= pad; cy0 -= pad; cx1 += pad; cy1 += pad;
    }
    float s = fminf(bw / (cx1 - cx0), bh / (cy1 - cy0));
    float ox = bx0 + (bw - (cx1 - cx0) * s) * 0.5f, oy = by0 + (bh - (cy1 - cy0) * s) * 0.5f;
    auto toScreen = [&](float wx, float wz) { return ImVec2(ox + (wx * k - cx0) * s, oy + (wz * k - cy0) * s); };
    dl->PushClipRect(ImVec2(bx0, by0), ImVec2(bx0 + bw, by0 + bh), true);
    if (tile) {
        if (ID3D11ShaderResourceView* pic = UiPicture("maps\\" + tile->png))
            dl->AddImage((ImTextureID)pic, ImVec2(ox, oy), ImVec2(ox + (cx1 - cx0) * s, oy + (cy1 - cy0) * s), ImVec2(0, 0),
                         ImVec2(1, 1), Alpha(IM_COL32(200, 215, 225, 255), a));
    } else {  // grid, 10 m
        float step = 1000.f * k * s;
        if (step > 4.f)
            for (float gx = ox; gx < ox + (cx1 - cx0) * s; gx += step) dl->AddLine(ImVec2(gx, oy), ImVec2(gx, oy + (cy1 - cy0) * s), Alpha(col::SteelEdge, a * 0.5f));
        if (step > 4.f)
            for (float gy = oy; gy < oy + (cy1 - cy0) * s; gy += step) dl->AddLine(ImVec2(ox, gy), ImVec2(ox + (cx1 - cx0) * s, gy), Alpha(col::SteelEdge, a * 0.5f));
    }
    float ms = H * 0.009f;
    for (int pass = 0; pass < 4; pass++)  // posts, enemies, the squad, you on top
        for (auto& m : sn.m) {
            ImVec2 p = toScreen(m.x, m.z);
            if (pass == 0 && m.kind >= 4) {
                ImU32 c = m.kind == 5 ? col::Orange : col::Ice;
                ImVec2 q[4] = {ImVec2(p.x, p.y - ms * 1.4f), ImVec2(p.x + ms * 1.4f, p.y), ImVec2(p.x, p.y + ms * 1.4f), ImVec2(p.x - ms * 1.4f, p.y)};
                if (m.kind == 5) dl->AddConvexPolyFilled(q, 4, Alpha(c, a));
                else dl->AddPolyline(q, 4, Alpha(c, a), ImDrawFlags_Closed, H * 0.0025f);
                if (m.no > 0 && m.post != hiPost) {
                    char nb[8];
                    sprintf_s(nb, "%d", m.no);
                    Text(dl, Font::Small, ImVec2(p.x + ms * 1.6f, p.y - FontSize(Font::Small) * 0.55f), Alpha(col::IceDim, a), nb);
                }
                if (m.post >= 0 && m.post == hiPost) {  // the post just captured: a pulsing ring and its number
                    float t = (float)fmod(GetTickCount64() / 1000.0, 1.0);
                    dl->AddCircle(p, ms * (2.2f + 2.5f * t), Alpha(col::Orange, a * (1.f - t)), 24, H * 0.003f);
                    char nb[8];
                    sprintf_s(nb, "%d", m.no);
                    Text(dl, Font::Small, ImVec2(p.x + ms * 1.8f, p.y - FontSize(Font::Small) * 0.55f), Alpha(col::OrangeText, a), nb);
                }
            } else if (pass == 1 && (m.kind == 2 || m.kind == 3)) {
                ImU32 c = IM_COL32(235, 70, 60, 255);
                if (m.kind == 3) dl->AddRectFilled(ImVec2(p.x - ms, p.y - ms), ImVec2(p.x + ms, p.y + ms), Alpha(c, a));
                else dl->AddCircleFilled(p, ms * 0.7f, Alpha(c, a));
            } else if ((pass == 2 && m.kind == 1) || (pass == 3 && m.kind == 0)) {
                if (m.kind == 0) Arrow(dl, p, m.fx, m.fz, ms * 2.2f, Alpha(col::Orange, a));
                else {
                    dl->AddCircleFilled(p, ms * 0.9f, Alpha(IM_COL32(110, 190, 255, 255), a));
                    if (!m.name.empty()) Text(dl, Font::Small, ImVec2(p.x + ms * 1.4f, p.y - FontSize(Font::Small) * 0.55f), Alpha(col::IceDim, a), m.name.c_str());
                }
            }
        }
    dl->PopClipRect();
    // north: the radar table's angle (where LP2's radar compass puts N; not checked against the sun yet)
    if (tile) {
        ImVec2 c(bx0 + bw - H * 0.04f, by0 + H * 0.045f);
        float r = H * 0.025f, an = sn.angle * 0.0174533f;
        dl->AddCircle(c, r, Alpha(col::SteelEdge, a), 24, H * 0.002f);
        ImVec2 tip(c.x + sinf(an) * r, c.y - cosf(an) * r);
        dl->AddLine(c, tip, Alpha(col::Orange, a), H * 0.003f);
        Text(dl, Font::Small, ImVec2(tip.x - FontSize(Font::Small) * 0.3f, tip.y - FontSize(Font::Small) * 1.2f), Alpha(col::Ice, a), "N");
    }
    // legend
    float ly = bottom - H * 0.035f, lx = x;
    struct L { ImU32 c; const char* t; int shape; } leg[] = {{col::Orange, "You", 0}, {IM_COL32(110, 190, 255, 255), "Squad", 1},
                                                            {col::Orange, "Data post", 2}, {IM_COL32(235, 70, 60, 255), "Enemy", 1},
                                                            {IM_COL32(235, 70, 60, 255), "VS", 3}};
    for (auto& l : leg) {
        ImVec2 p(lx + ms, ly + FontSize(Font::Small) * 0.55f);
        if (l.shape == 0) Arrow(dl, p, 0, -1, ms * 1.4f, Alpha(l.c, a));
        else if (l.shape == 1) dl->AddCircleFilled(p, ms * 0.7f, Alpha(l.c, a));
        else if (l.shape == 2) { ImVec2 q[4] = {ImVec2(p.x, p.y - ms), ImVec2(p.x + ms, p.y), ImVec2(p.x, p.y + ms), ImVec2(p.x - ms, p.y)}; dl->AddConvexPolyFilled(q, 4, Alpha(l.c, a)); }
        else dl->AddRectFilled(ImVec2(p.x - ms * 0.8f, p.y - ms * 0.8f), ImVec2(p.x + ms * 0.8f, p.y + ms * 0.8f), Alpha(l.c, a));
        float tw = Text(dl, Font::Small, ImVec2(lx + ms * 2.6f, ly), Alpha(col::IceDim, a), l.t);
        lx += ms * 2.6f + tw + H * 0.025f;
        if (lx > x + w - H * 0.05f) break;
    }
    if (!tile) Text(dl, Font::Small, ImVec2(x, by0 + H * 0.01f), Alpha(col::Muted, a),
                    sn.lp1 ? "  LP1 stage: no map picture yet (grid, 10 m)" : "  No map for this area (grid, 10 m)");
}
}  // namespace

void TabFrame(ImDrawList* dl, float W, float H, float dt) {
    static float appear;
    appear = fminf(1.f, appear + dt * 8.f);
    if (!g_visible) { appear = 0.f; return; }
    Snap sn;
    { std::lock_guard<std::mutex> l(g_lock); sn = g_snap; }
    float a = appear;
    float center = H * 16.f / 9.f, band = W > center + 2.f ? (W - center) * 0.5f : 0.f;
    float top = H * 0.10f, bottom = H * 0.90f, lx, lw, rx, rw;
    if (band >= H * 0.62f) {  // 32:9: scoreboard in the left band, map in the right band; the middle stays clear
        lx = H * 0.06f; lw = band - H * 0.10f;
        rx = W - band + H * 0.04f; rw = band - H * 0.10f;
    } else {
        float x0 = (W - fminf(W, center)) * 0.5f + H * 0.06f, ww = fminf(W, center) - H * 0.12f;
        lx = x0; lw = ww * 0.44f;
        rx = x0 + ww * 0.48f; rw = ww * 0.52f;
    }
    dl->AddRectFilled(ImVec2(0, 0), ImVec2(W, H), IM_COL32(4, 7, 11, (int)(90 * a)));
    float pad = H * 0.025f;
    Panel(dl, ImVec2(lx - pad, top - pad), ImVec2(lx + lw + pad, bottom + pad * 0.5f), a);
    Panel(dl, ImVec2(rx - pad, top - pad), ImVec2(rx + rw + pad, bottom + pad * 0.5f), a);
    ScoreColumn(dl, lx, top, lw, bottom, H, a, sn);
    MapColumn(dl, rx, top, rw, bottom, H, a, sn);
}


// ---------------------------------------------------------------- data post card (non-blocking, a few seconds)
bool TabCardVisible() { return g_on && g_enabled && g_cardT > 0.f && !IngameVisible() && !g_visible; }
bool TabCardTest(double v) { if (!g_on || v < 0 || v > 15) return false; g_cardPost = (int)v; g_cardT = g_cardSecs > 0 ? g_cardSecs : 6.f; return true; }
void TabCardFrame(ImDrawList* dl, float W, float H, float dt) {
    if (g_cardT <= 0.f) return;
    float t = g_cardT;
    g_cardT = t - dt;
    if (!TabCardVisible()) return;
    float total = g_cardSecs > 0 ? g_cardSecs : 6.f;
    float a = fminf(1.f, (total - t) * 5.f) * fminf(1.f, t * 2.f);
    Snap sn;
    { std::lock_guard<std::mutex> l(g_lock); sn = g_snap; }
    if (!sn.valid) return;
    float center = H * 16.f / 9.f, band = W > center + 2.f ? (W - center) * 0.5f : 0.f;
    float w = band >= H * 0.62f ? band - H * 0.10f : fminf(H * 0.62f, W * 0.36f);
    float x = band >= H * 0.62f ? W - band + H * 0.04f : W - w - H * 0.05f;
    x += (1.f - fminf(1.f, (total - t) * 4.f)) * H * 0.04f;  // slides in from the right
    float top = H * 0.24f, bottom = top + H * 0.56f, pad = H * 0.022f;
    Panel(dl, ImVec2(x - pad, top - pad), ImVec2(x + w + pad, bottom + pad * 0.5f), a);
    char title[48];
    int no = g_cardPost.load() + 1;
    for (auto& m : sn.m) if (m.post == g_cardPost) no = m.no;  // LP2's own number, as its notice shows
    sprintf_s(title, "DATA POST %d ACTIVATED", no);
    // the map column draws the heading; a line under it says what the post gave
    MapColumn(dl, x, top, w, bottom, H, a, sn, g_cardPost, title);
    std::string obj = IngameObjectiveLine();
    const char* gave = "Respawn point set. The area map is on your radar now.";
    Text(dl, Font::Small, ImVec2(x, top + H * 0.052f), Alpha(col::IceDim, a), Fit(Font::Small, gave, w).c_str());
    if (sn.gauge >= 0) {
        char g[32];
        sprintf_s(g, "BATTLE GAUGE %d%%", sn.gauge);
        RText(dl, Font::Small, x + w, top + H * 0.005f, Alpha(col::OrangeText, a), g);
    }
    (void)obj;
}