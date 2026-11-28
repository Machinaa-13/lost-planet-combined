// Mirror 2026-11-06: the LP1 door. A local-only control line into real LP1 (LostPlanetDX10.exe 1.004), the same kind
// as our build's door (notes\door.md): named pipe \\.\pipe\lp1-door, one request per line (plain text or
// {"cmd":..,"args":[..]}), one JSON answer per line. Part of the LP1 reference rig (lp1ref.cpp, dinput8.dll proxy in
// game\LP1run; only ever started through lp1safe.exe). Reads are answered on the pipe thread from guarded reads or the
// main-thread unit snapshot; changes are jobs run on LP1's main thread (inside its PeekMessageA, between frames).
// Client: work\lp1ref\lp1door.py. Notes: notes\lp1-reference.md "LP1 door".
#include <windows.h>
#include <sddl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <string>
#include <vector>
#include <map>
#include <set>
#include <deque>
#include <mutex>
#include <functional>
#include <algorithm>
#include "MinHook.h"

// ------------------------------------------------------------------ from lp1ref.cpp
void RefLog(const char *f, ...);
void RefQueue(const char *lines);                 // the lp1ref.cmd command engine (key, hold, wait, jump, ...)
extern bool g_cam;
extern float g_camPos[3], g_camTgt[3], g_camFov;
extern void *g_lastCam;
extern volatile unsigned g_frame;                 // Presents so far
extern volatile unsigned g_shotSeq;               // shots written so far
extern char g_lastShot[MAX_PATH];
void RefRequestShot(const char *name);

// ------------------------------------------------------------------ LP1 addresses (1.004; names in work\function-map\lp1_names.csv)
static const DWORD A_STAGEWORD = 0x00CD3C50;      // bits 8..19 stage, 20..23 mission, 24..29 flow row, 30..31 game type
static const DWORD A_PLANETMAIN = 0x00D47AE4;     // g_sPlanetMain (flag bank)
static const DWORD A_SUNIT = 0x00D47F2C;          // g_sUnit (set in sUnit::sUnit 0x0048A4A0): 32 move lines at +0x20, 0x18 each
static const DWORD A_PLAYERS = 0x00CD29B4;        // player manager: +0x30 [16] player slots (localPlayerSlot 0x009ACBE0)
static const DWORD A_FLOWTABLE = 0x00B57D58;      // campaign flow: 57 x (name*, list*, stage word)
static const DWORD F_FLOW_NEXT = 0x0069DAD0;      // flow row + 1 (stdcall (int check), ret 4)
static const DWORD F_MISSION_UPDATE = 0x009CFE90; // cMissionBase::update (thiscall, ret)
static const DWORD F_CHAPTER_UPDATE = 0x009D1330; // cChapterSingleGame::vfunc_06 (thiscall, ret): one flow row step per frame
static const DWORD F_TARGET_INVALID = 0x006C6B60; // cThink::vfunc_19: target unit dead / not targetable -> 1 (ret 4)
// unit (cUnit / uCoord / uCharacter) fields
enum : DWORD { U_FLAGS = 4, U_NEXT = 8, U_RNO = 0x14, U_POS = 0x30, U_QUAT = 0x40, U_CAT = 0xB85, U_ID = 0xB86,
    U_TYPE = 0xB87, U_KIND = 0xB88, U_ACT = 0xB92, U_STATUS = 0xBEC, U_MUTEKI = 0xBF4, U_OLDPOS = 0xC30, U_SPD = 0xC40,
    U_TEAM = 0xD86, U_GROUP = 0xD88, U_TARGET = 0xDAC, U_LOCK = 0xDE8, U_ALLY = 0x1150, U_LIFEMAX = 0x1214,
    U_LIFE = 0x1218, U_ENERGYMAX = 0x1220, U_ENERGY = 0x1224 };
// sPlanetMain flag bank
enum : DWORD { PM_GLOBAL = 0x103F0, PM_MISSION = 0x10414, PM_ENEMYSET = 0x10454, PM_AREAHIT = 0x10474, PM_BULLET = 0x10494 };

// ------------------------------------------------------------------ guarded memory
static bool Rd(DWORD a, void *out, size_t n) { __try { memcpy(out, (void *)(UINT_PTR)a, n); return true; } __except (1) { return false; } }
static DWORD D(DWORD a) { DWORD v = 0; Rd(a, &v, 4); return v; }
static float F(DWORD a) { float v = 0; Rd(a, &v, 4); return v; }
static BYTE B(DWORD a) { BYTE v = 0; Rd(a, &v, 1); return v; }
static bool Wr(DWORD a, const void *in, size_t n) { __try { memcpy((void *)(UINT_PTR)a, in, n); return true; } __except (1) { return false; } }
static void WF(DWORD a, float v) { Wr(a, &v, 4); }
static void WD(DWORD a, DWORD v) { Wr(a, &v, 4); }
static double Now() { static LARGE_INTEGER f; LARGE_INTEGER c; if (!f.QuadPart) QueryPerformanceFrequency(&f); QueryPerformanceCounter(&c); return (double)c.QuadPart / f.QuadPart; }
static double g_t0;

// ------------------------------------------------------------------ tiny JSON writer
struct J {
    std::string s; bool first = true;
    static std::string Esc(const std::string &v) {
        std::string o; o.reserve(v.size() + 2);
        for (unsigned char c : v) {
            if (c == '"' || c == '\\') { o += '\\'; o += (char)c; }
            else if (c < 0x20) { char b[8]; _snprintf(b, 8, "\\u%04x", c); o += b; }
            else o += (char)c;
        }
        return o;
    }
    J() { s = "{"; }
    J &key(const char *k) { if (!first) s += ','; first = false; s += '"'; s += k; s += "\":"; return *this; }
    J &str(const char *k, const std::string &v) { key(k); s += '"' + Esc(v) + '"'; return *this; }
    J &num(const char *k, double v) { key(k); char b[40]; if (!_finite(v)) strcpy(b, "null"); else if (v == floor(v) && fabs(v) < 1e15) _snprintf(b, 40, "%.0f", v); else _snprintf(b, 40, "%.3f", v); s += b; return *this; }
    J &bl(const char *k, bool v) { key(k); s += v ? "true" : "false"; return *this; }
    J &raw(const char *k, const std::string &v) { key(k); s += v; return *this; }
    J &vec(const char *k, const float *v, int n = 3) { key(k); s += '['; for (int i = 0; i < n; i++) { char b[32]; _snprintf(b, 32, "%s%.1f", i ? "," : "", _finite(v[i]) ? v[i] : 0.f); s += b; } s += ']'; return *this; }
    std::string done() { return s + "}"; }
};
static std::string Hex(DWORD v) { char b[16]; _snprintf(b, 16, "0x%08X", v); return b; }
static std::string StageName(unsigned code) { char b[8]; _snprintf(b, 8, "s%03x", code & 0xFFF); return b; }
static std::string Err(const std::string &e) { J j; j.bl("ok", false).str("error", e); return j.done(); }

// ------------------------------------------------------------------ classes (MtDTI: +4 name, +0x10 parent)
struct ClassInfo { std::string name; char k = '-'; bool coord = false, chr = false; };
static std::map<DWORD, ClassInfo> g_classes;     // vtable -> class (main thread only)
static void *CallGetDti(DWORD vt) { __try { DWORD f = D(vt + 16); if (f < 0x401000 || f > 0x00B40000) return 0; typedef void *(__fastcall *G)(void *, void *); return ((G)(UINT_PTR)f)(0, 0); } __except (1) { return 0; } }
static std::string CStr(DWORD a, size_t max = 64) { char b[96] = { 0 }; if (max > 95) max = 95; for (size_t i = 0; i < max; i++) { if (!Rd(a + (DWORD)i, b + i, 1)) { b[i] = 0; break; } if (!b[i]) break; } b[max] = 0; return b; }
static const ClassInfo &ClassOf(DWORD vt)
{
    auto it = g_classes.find(vt);
    if (it != g_classes.end()) return it->second;
    ClassInfo c;
    DWORD dti = (DWORD)(UINT_PTR)CallGetDti(vt);
    if (dti) {
        c.name = CStr(D(dti + 4));
        for (DWORD p = dti, n = 0; p && n < 40; p = D(p + 0x10), n++) {
            std::string nm = CStr(D(p + 4));
            if (nm == "uCoord") c.coord = true;
            if (nm == "uCharacter") c.chr = true;
            if (nm == "MtObject") break;
        }
    }
    if (c.name.empty()) c.name = "?" + Hex(vt);
    const char *n = c.name.c_str();
    if (!strncmp(n, "uHm", 3)) c.k = 'H'; else if (!strncmp(n, "uVs", 3)) c.k = 'V'; else if (!strncmp(n, "uAk", 3)) c.k = 'A';
    else if (!strncmp(n, "uOm", 3)) c.k = 'O'; else if (!strncmp(n, "uWp", 3)) c.k = 'W'; else if (!strncmp(n, "uShell", 6)) c.k = 'S';
    else if (!strncmp(n, "uEm", 3)) c.k = 'E';
    return g_classes[vt] = c;
}

// ------------------------------------------------------------------ unit snapshot (main thread scan, read by the pipe)
struct U {
    DWORD addr = 0, vt = 0; int ref = 0; std::string cls; char k = '-'; int line = 0; unsigned state = 0;
    bool coord = false, chr = false; float pos[3] = {}, quat[4] = {}; float life = 0, lifeMax = 0, energy = 0;
    int group = -1, id = 0, type = 0, kind = 0, team = 0, act = 0; unsigned rno = 0, status = 0; DWORD target = 0;
    bool you = false;
};
static std::mutex g_snapLock;
static std::vector<U> g_snap;                     // latest scan
static DWORD g_player, g_playerHuman;             // controlled unit; last on-foot human
static unsigned g_scanFrame;
struct Known { int ref; DWORD vt; std::string cls; char k; float pos[3]; bool chr; float life; unsigned rno; double rnoT; int group; };
static std::map<DWORD, Known> g_known;            // addr -> known unit
static int g_nextRef = 1;
static std::map<int, std::pair<std::string, double>> g_gone;   // ref -> (class, time removed): stale ref answers

// ------------------------------------------------------------------ events ring (same shapes as our door's events)
struct Ev { unsigned seq; double t; unsigned f; std::string kind, body; };
static std::mutex g_evLock;
static std::deque<Ev> g_ev;
static unsigned g_evSeq = 1;
static void Event(const char *kind, J &j)
{
    std::string b = j.done();   // "{...}" of the fields
    std::lock_guard<std::mutex> l(g_evLock);
    g_ev.push_back({ g_evSeq++, Now() - g_t0, g_frame, kind, b.substr(1, b.size() - 2) });
    while (g_ev.size() > 32768) g_ev.pop_front();   // Sound 2026-11-24: was 4096 (unit / motion SE events filled it in one s223 tour)
}

// ------------------------------------------------------------------ state for cheats / time / nav
static volatile bool g_god, g_noTarget, g_energy, g_fly;
static float g_energyHold = -1;                   // T-ENG held at its value when "energy on" was given
static float g_flyPos[3];
static volatile long g_noTargetHits;
static volatile bool g_paused;
static volatile int g_stepLeft;
static std::set<int> g_pausedLines;
static volatile int g_navRow = -1;               // armed flow row for the next row advance
static DWORD g_mission;                           // last cMissionBase seen in update
static DWORD g_chapter; static volatile unsigned g_chapterFrame, g_missionFrame;   // last chapter update
static unsigned g_lastWord; static bool g_haveWord;
static unsigned g_words[24], g_enemySet[4], g_areaHit[8], g_bullet[8]; static bool g_haveFlags;

static bool Readable_(DWORD a);
static DWORD PlanetMain() { return D(A_PLANETMAIN); }
static unsigned StageWord() { return D(A_STAGEWORD); }
static DWORD FlagAddr(int kind) { DWORD pm = PlanetMain(); if (!pm) return 0; return kind < 8 ? pm + PM_GLOBAL + kind * 4 : kind < 24 ? pm + PM_MISSION + (kind - 8) * 4 : 0; }
static std::string RowName(int row) { if (row < 0 || row >= 57) return ""; return CStr(D(A_FLOWTABLE + row * 12)); }
static bool Alive(DWORD u) { DWORD f = D(u + U_FLAGS) & 7; return u && (f == 1 || f == 2); }
static DWORD PlayerUnit()
{
    DWORD pm = D(A_PLAYERS);
    if (!pm) return 0;
    for (int i = 0; i < 16; i++) {
        DWORD s = D(pm + 0x30 + i * 4);
        if (!s || !(B(s + 8) & 1)) continue;
        DWORD c = D(s + 0x160);           // playerControlledUnit 0x006545D0: slot +0x160 -> +0x30
        if (!Alive(c)) return 0;
        DWORD u = D(c + 0x30);
        return Alive(u) ? u : 0;
    }
    return 0;
}
static DWORD SUnit() { return D(A_SUNIT); }
static DWORD LineFlagsAddr(int line) { DWORD s = SUnit(); return s ? s + 0x28 + line * 0x18 : 0; }

static float YawOf(const float *q) { return (float)(atan2(2.0 * (q[3] * q[1] + q[0] * q[2]), 1.0 - 2.0 * (q[1] * q[1] + q[0] * q[0])) * 57.29577951); }

// ------------------------------------------------------------------ the main-thread scan (once per frame)
static void ReadUnit(DWORD a, int line, U &u)
{
    u.addr = a; u.vt = D(a); u.line = line; u.state = D(a + U_FLAGS) & 7;
    const ClassInfo &c = ClassOf(u.vt);
    u.cls = c.name; u.k = c.k; u.coord = c.coord; u.chr = c.chr;
    u.rno = D(a + U_RNO);
    if (c.coord) { Rd(a + U_POS, u.pos, 12); Rd(a + U_QUAT, u.quat, 16); }
    if (c.chr) {
        u.life = F(a + U_LIFE); u.lifeMax = F(a + U_LIFEMAX); u.energy = F(a + U_ENERGY);
        u.group = B(a + U_GROUP); u.id = B(a + U_ID); u.type = B(a + U_TYPE); u.kind = B(a + U_KIND); u.team = B(a + U_TEAM);
        WORD act = 0; Rd(a + U_ACT, &act, 2); u.act = act; u.status = D(a + U_STATUS); u.target = D(a + U_TARGET);
    }
}
static bool Wanted(char k) { return k == 'H' || k == 'V' || k == 'A' || k == 'O' || k == 'W'; }
static void UnitEv(const char *kind, const Known &k, DWORD addr)
{
    J j; char r[16]; _snprintf(r, 16, "u%d", k.ref);
    j.str("ref", r).str("class", k.cls).str("k", std::string(1, k.k)).vec("pos", k.pos);
    if (k.group >= 0) j.num("group", k.group);
    Event(kind, j);
}
static volatile bool g_hitLog;   // Tough 2026-11-24: `hitlog on` (unit_hit / lp1_damage events)
static void Scan()
{
    std::vector<U> out;
    DWORD s = SUnit();
    DWORD me = PlayerUnit();
    if (s) for (int line = 0; line < 32; line++) {
        DWORD a = D(s + 0x2C + line * 0x18);
        for (int n = 0; a && n < 6000; n++, a = D(a + U_NEXT)) {
            U u; ReadUnit(a, line, u);
            u.you = a == me;
            out.push_back(u);
        }
    }
    g_player = me;
    if (me) { const ClassInfo &c = ClassOf(D(me)); if (c.k == 'H') g_playerHuman = me; }
    // refs + unit events
    double now = Now();
    std::set<DWORD> seen;
    std::vector<std::pair<DWORD, Known>> added;
    for (auto &u : out) {
        seen.insert(u.addr);
        auto it = g_known.find(u.addr);
        if (it != g_known.end() && it->second.vt != u.vt) { g_gone[it->second.ref] = { it->second.cls, now }; g_known.erase(it); it = g_known.end(); }
        if (it == g_known.end()) {
            Known k = { g_nextRef++, u.vt, u.cls, u.k, { u.pos[0], u.pos[1], u.pos[2] }, u.chr, u.life, u.rno, now, u.group };
            it = g_known.emplace(u.addr, k).first;
            if (Wanted(u.k)) added.push_back(*it);
        } else {
            Known &k = it->second;
            if (k.chr && Wanted(k.k) && k.life > 0 && u.life <= 0 && u.lifeMax > 0) { memcpy(k.pos, u.pos, 12); k.group = u.group; UnitEv("unit_killed", k, u.addr); }
            if (k.k == 'O' && u.rno != k.rno && now - k.rnoT > 0.25) {
                J j; char r[16]; _snprintf(r, 16, "u%d", k.ref);
                j.str("ref", r).str("class", k.cls).num("group", u.group).str("rno", Hex(u.rno)).str("was", Hex(k.rno)).vec("pos", u.pos);
                Event("unit_state", j); k.rnoT = now; k.rno = u.rno;
            } else if (k.k == 'O') k.rno = u.rno;
            if (g_hitLog && k.chr && u.life < k.life && k.life > 0) {   // Tough 2026-11-24
                J j; char r[16]; _snprintf(r, 16, "u%d", k.ref);
                j.str("ref", r).str("class", k.cls).num("was", k.life).num("life", u.life).num("d", k.life - u.life).num("lifeMax", u.lifeMax).bl("you", u.addr == me);
                Event("unit_hit", j);
            }
            k.life = u.life; memcpy(k.pos, u.pos, 12); k.group = u.group;
        }
        u.ref = it->second.ref;
    }
    std::vector<std::pair<DWORD, Known>> removed;
    for (auto it = g_known.begin(); it != g_known.end();) {
        if (!seen.count(it->first)) { if (Wanted(it->second.k)) removed.push_back(*it); g_gone[it->second.ref] = { it->second.cls, now }; it = g_known.erase(it); }
        else ++it;
    }
    while (g_gone.size() > 20000) g_gone.erase(g_gone.begin());
    auto bulk = [&](const char *kind, std::vector<std::pair<DWORD, Known>> &v, const char *single) {
        if (v.size() > 24) {
            std::map<std::string, int> kinds; for (auto &x : v) kinds[std::string(1, x.second.k)]++;
            std::string ks; for (auto &x : kinds) { if (!ks.empty()) ks += ' '; ks += x.first + std::to_string(x.second); }
            J j; j.num("count", (double)v.size()).str("kinds", ks); Event(kind, j);
        } else for (auto &x : v) UnitEv(single, x.second, x.first);
    };
    bulk("units_appeared", added, "unit_spawned");
    bulk("units_cleared", removed, "unit_removed");
    { std::lock_guard<std::mutex> l(g_snapLock); g_snap.swap(out); g_scanFrame = g_frame; }

    // player
    static DWORD lastMe; static bool lastDead;
    if (me != lastMe) {
        J j; if (me) { auto it = g_known.find(me); char r[16]; _snprintf(r, 16, "u%d", it != g_known.end() ? it->second.ref : 0); j.str("ref", r).str("class", ClassOf(D(me)).name); }
        Event("player_unit", j); lastMe = me;
    }
    if (me && ClassOf(D(me)).chr) {
        bool dead = F(me + U_LIFE) <= 0;
        static float lastLife = -1; float lf = F(me + U_LIFE);
        if (lastLife >= 0 && lf < lastLife && me == lastMe) { J j; j.num("life", lf).num("was", lastLife); Event("player_hit", j); }
        lastLife = lf;
        if (dead != lastDead) { J j; float p[3]; Rd(me + U_POS, p, 12); j.vec("pos", p); Event(dead ? "player_died" : "player_respawned", j); lastDead = dead; }
    }

    // stage word
    unsigned w = StageWord();
    if (!g_haveWord || w != g_lastWord) {
        unsigned st = (w >> 8) & 0xFFF, ost = (g_lastWord >> 8) & 0xFFF;
        int row = (w >> 24) & 0x3F, orow = (g_lastWord >> 24) & 0x3F;
        if (g_haveWord && st != ost) { J j; j.str("stage", StageName(ost)); Event("lp1_stage_unloaded", j); }
        if (!g_haveWord || st != ost) { J j; j.str("stage", StageName(st)).num("mission", (w >> 20) & 0xF).num("row", row); Event("lp1_stage_loaded", j); }
        if (!g_haveWord || row != orow) { J j; j.num("row", row).str("name", RowName(row)).str("word", Hex(w)); Event("lp1_row", j); }
        g_lastWord = w; g_haveWord = true;
    }
    // flags
    DWORD pm = PlanetMain();
    if (pm) {
        unsigned wv[24], es[4], ah[8], bs[8];
        for (int k = 0; k < 24; k++) wv[k] = D(FlagAddr(k));
        Rd(pm + PM_ENEMYSET, es, sizeof es); Rd(pm + PM_AREAHIT, ah, sizeof ah); Rd(pm + PM_BULLET, bs, sizeof bs);
        if (g_haveFlags) {
            std::string st = StageName((w >> 8) & 0xFFF);
            std::vector<J> ch;
            for (int k = 0; k < 24; k++) {
                unsigned d = wv[k] ^ g_words[k];
                for (int no = 0; d && no < 32; no++) {
                    unsigned bit = 0x80000000u >> no;
                    if (!(d & bit)) continue;
                    J j; j.num("fkind", k).num("no", no).num("value", (wv[k] & bit) ? 1 : 0).str("stage", st);
                    ch.push_back(j);
                    if (k == 15 && no == 31 && (wv[k] & bit)) { J c; c.str("stage", st); Event("lp1_clear", c); }
                    if (k == 16 && (wv[k] & bit)) { J c; c.num("no", no).str("stage", st); Event("lp1_radio", c); }
                }
            }
            if (ch.size() > 16) { J j; j.num("count", (double)ch.size()).str("stage", st); Event("lp1_flags_changed", j); }
            else for (auto &j : ch) Event("lp1_flag", j);
            for (int i = 0; i < 4; i++) for (int b = 0; b < 32; b++) { unsigned bit = 0x80000000u >> b; if ((es[i] & bit) && !(g_enemySet[i] & bit)) { J j; j.num("group", i * 32 + b).str("stage", st); Event("lp1_group_woken", j); } }
            for (int i = 0; i < 8; i++) for (int b = 0; b < 32; b++) { unsigned bit = 0x80000000u >> b; if ((ah[i] & bit) && !(g_areaHit[i] & bit)) { J j; j.num("slot", i).num("zone", b).str("stage", st); Event("lp1_zone_fired", j); } }
            for (int i = 0; i < 8; i++) for (int b = 0; b < 32; b++) { unsigned bit = 0x80000000u >> b; if ((bs[i] & bit) && !(g_bullet[i] & bit)) { J j; j.num("no", i * 32 + b).str("stage", st); Event("lp1_oneshot", j); } }
        }
        memcpy(g_words, wv, sizeof wv); memcpy(g_enemySet, es, sizeof es); memcpy(g_areaHit, ah, sizeof ah); memcpy(g_bullet, bs, sizeof bs);
        g_haveFlags = true;
    } else g_haveFlags = false;
}

// ------------------------------------------------------------------ per-frame cheats / time (main thread)
static void SetLinesPaused(bool on)
{
    DWORD s = SUnit();
    if (!s) return;
    // the camera's own line keeps running (so freecam / the view work over the frozen world)
    std::set<int> camLines;
    { std::lock_guard<std::mutex> l(g_snapLock); for (auto &u : g_snap) if (u.cls.find("Camera") != std::string::npos) camLines.insert(u.line); }
    for (int i = 0; i < 32; i++) {
        DWORD a = s + 0x28 + i * 0x18, f = D(a);
        if (on && !camLines.count(i)) { if (!(f & 2)) { WD(a, f | 2); g_pausedLines.insert(i); } }
        else if (!on && g_pausedLines.count(i)) { WD(a, f & ~2u); }
    }
    if (!on) g_pausedLines.clear();
}
static void Cheats()
{
    DWORD me = g_player;
    if (g_god) for (DWORD u : { me, g_playerHuman }) {
        if (!Alive(u) || !ClassOf(D(u)).chr) continue;
        if (F(u + U_MUTEKI) < 30.f) WF(u + U_MUTEKI, 30.f);          // LP1's own invincibility timer (shell hits need <= 0)
        float mx = F(u + U_LIFEMAX), lf = F(u + U_LIFE);
        if (mx > 0 && lf > 0 && lf < mx) WF(u + U_LIFE, mx);
    }
    if (g_energy && Alive(me) && ClassOf(D(me)).chr) {
        DWORD h = g_playerHuman && Alive(g_playerHuman) ? g_playerHuman : me;
        if (g_energyHold < 0) g_energyHold = F(h + U_ENERGY);
        if (F(h + U_ENERGY) < g_energyHold) WF(h + U_ENERGY, g_energyHold);   // no drain; pickups still add
    }
    if (g_fly && Alive(me)) { Wr(me + U_POS, g_flyPos, 12); Wr(me + U_OLDPOS, g_flyPos, 12); float z[3] = {}; Wr(me + U_SPD, z, 12); }
    if (g_noTarget) {
        std::lock_guard<std::mutex> l(g_snapLock);
        for (auto &u : g_snap) {
            if (!u.chr || u.addr == me || u.addr == g_playerHuman) continue;
            DWORD t = D(u.addr + U_TARGET);
            if (t && (t == me || t == g_playerHuman)) { WD(u.addr + U_TARGET, 0); InterlockedIncrement(&g_noTargetHits); }
            DWORD lt = D(u.addr + U_LOCK);
            if (lt && (lt == me || lt == g_playerHuman)) WD(u.addr + U_LOCK, 0);
        }
    }
    if (g_paused) {
        if (g_stepLeft > 0) { if (!g_pausedLines.empty()) SetLinesPaused(false); g_stepLeft--; }
        else SetLinesPaused(true);
    }
}

// ------------------------------------------------------------------ hooks
typedef void(__stdcall *FlowNext_t)(int);
static FlowNext_t oFlowNext;
static void __stdcall hkFlowNext(int check)
{
    int row = g_navRow;
    if (row >= 0 && row < 57) {
        unsigned old = StageWord();
        unsigned w = D(A_FLOWTABLE + row * 12 + 8);
        WD(A_STAGEWORD, w | (old & 0xC0000000));
        g_navRow = -1;
        RefLog("door nav: row advance from %u -> row %d (%s), stage word %08X -> %08X", (old >> 24) & 0x3F, row, RowName(row).c_str(), old, StageWord());
        J j; j.num("from", (old >> 24) & 0x3F).num("row", row).str("name", RowName(row)); Event("lp1_nav", j);
        return;
    }
    oFlowNext(check);
}
typedef char(__fastcall *MissionUpdate_t)(void *, void *);
static MissionUpdate_t oMissionUpdate;
static char __fastcall hkMissionUpdate(void *self, void *edx) { g_mission = (DWORD)(UINT_PTR)self; g_missionFrame = g_frame; return oMissionUpdate(self, edx); }
typedef void(__fastcall *ChapterUpdate_t)(void *, void *);
static ChapterUpdate_t oChapterUpdate;
static void __fastcall hkChapterUpdate(void *self, void *edx) { g_chapter = (DWORD)(UINT_PTR)self; g_chapterFrame = g_frame; oChapterUpdate(self, edx); }
typedef char(__fastcall *TargetInvalid_t)(void *, void *, void *);
static TargetInvalid_t oTargetInvalid;
static char __fastcall hkTargetInvalid(void *self, void *edx, void *unit)
{
    if (g_noTarget && unit) { DWORD u = (DWORD)(UINT_PTR)unit; if (u == g_player || u == g_playerHuman) { InterlockedIncrement(&g_noTargetHits); return 1; } }
    return oTargetInvalid(self, edx, unit);
}

// Mirror 2026-11-07: sound / message events (music, zone messages = subtitles, radio voices, named SE)
typedef char(__fastcall *PlayBgm_t)(void *, void *, int, unsigned);
static PlayBgm_t oPlayBgm;
static char __fastcall hkPlayBgm(void *self, void *edx, int slot, unsigned id)   // sBgm::playBgm 0x00690FC0 (slot, id) ret 8
{
    if (id != 0xFFFFFFFF) {
        J j; char b[16]; _snprintf(b, 16, "BGM%05x", id); j.str("bgm", b).num("slot", slot);
        // Sound 2026-11-24: playBgm returns at once when the slot already plays this id and isn't fading (flags 0x600)
        DWORD me = (DWORD)(UINT_PTR)self; int s = slot == -1 ? (int)D(me + 0x3C) : slot;
        if (s >= 0 && s < 3) { DWORD fl = D(me + 0x40 + s * 0x1C); j.num("slot_used", s).bl("noop", (fl & 1) && D(me + (s + 3) * 0x1C) == id && !(fl & 0x600)); }
        Event("lp1_music", j);
    }
    return oPlayBgm(self, edx, slot, id);
}
typedef void(__fastcall *ActMessage_t)(void *, void *, void *);
static ActMessage_t oActMessage;
static void __fastcall hkActMessage(void *self, void *edx, void *zone)   // sAreaHit::actMessage 0x00656630 (zone) ret 4
{
    DWORD z = (DWORD)(UINT_PTR)zone;
    WORD no = 0; Rd(z + 0x7C, &no, 2); BYTE kind = B(z + 0x78);
    J j; char k[24]; _snprintf(k, 24, "%u:%u", kind, no); j.str("key", k).num("mkind", kind).num("no", no).str("stage", StageName((StageWord() >> 8) & 0xFFF));
    Event("lp1_msg", j);
    oActMessage(self, edx, zone);
}
typedef void(__fastcall *RadioVoice_t)(void *, void *, int, int);
static RadioVoice_t oRadioVoice;
static void __fastcall hkRadioVoice(void *self, void *edx, int msg, int flag)   // uIdMessage00::playRadioVoice 0x0095C910 ret 8
{
    J j; j.num("msg", msg).num("flag", flag); Event("lp1_radio_voice", j);
    oRadioVoice(self, edx, msg, flag);
}
typedef void(__stdcall *SeByName_t)(const char *, int, int, int, int);
static SeByName_t oSeByName;
static std::mutex g_seLock; static std::map<std::string, double> g_seLast;
static void __stdcall hkSeByName(const char *name, int req, int owner, int unit, int flag)   // playSeByName 0x0068D650 ret 0x14
{
    std::string n = name && Readable_((DWORD)(UINT_PTR)name) ? CStr((DWORD)(UINT_PTR)name, 48) : "?";
    bool ev = false;
    { std::lock_guard<std::mutex> l(g_seLock); double now = Now(); auto &t = g_seLast[n]; if (now - t > 1.0) { t = now; ev = true; } }
    if (ev) { J j; j.str("se", n).num("request", req); Event("lp1_se", j); }   // one per name per second
    oSeByName(name, req, owner, unit, flag);
}

// Sound 2026-11-24: the rest of LP1's music path and every SE request, for cue lists (work\lp1ref\cues.py).
// Seg music zones (sSeGenerator stream action 0x00697580) don't call playBgm: they pick a slot (the current one is
// faded over 30 frames and the slot toggles), stop the new slot, then 0x00691110 (slot, rSoundStream) plays the
// track, 0x006913a0 (slot, level, frames, raw) sets its level; fade zones call fadeBgm, level zones 0x00691440.
static std::string ResPath(DWORD r) { return r && Readable_(r + 4) ? CStr(r + 4, 64) : std::string(); }
typedef char(__fastcall *BgmPlayRes_t)(void *, void *, int, DWORD);
static BgmPlayRes_t oBgmPlayRes;
static char __fastcall hkBgmPlayRes(void *self, void *edx, int slot, DWORD res)   // sBgm 0x00691110 (slot, res) ret 8
{
    int s = slot == -1 ? (int)D((DWORD)(UINT_PTR)self + 0x3C) : slot;
    if (res && s >= 0 && s < 3) {
        DWORD me = (DWORD)(UINT_PTR)self; bool same = (D(me + 0x40 + s * 0x1C) & 1) && D(me + s * 0x1C + 0x44) == res;
        J j; j.str("path", ResPath(res)).num("slot", s).bl("restart", !same); Event("lp1_music_res", j);
    }
    return oBgmPlayRes(self, edx, slot, res);
}
typedef char(__fastcall *BgmSlotPlay_t)(void *, void *, int, DWORD);
static BgmSlotPlay_t oBgmSlotPlay;
static char __fastcall hkBgmSlotPlay(void *self, void *edx, int slot, DWORD res)   // sBgm 0x0068FFA0 (slot, res) ret 8: playBgm's start
{
    DWORD me = (DWORD)(UINT_PTR)self;
    if (res && slot >= 0 && slot < 3) {
        bool same = (D(me + 0x40 + slot * 0x1C) & 1) && D(me + slot * 0x1C + 0x44) == res;
        J j; j.str("path", ResPath(res)).num("slot", slot).bl("restart", !same); Event("lp1_music_slot", j);
    }
    return oBgmSlotPlay(self, edx, slot, res);
}
typedef void(__fastcall *BgmFade_t)(void *, void *, int, int, int, char);
static BgmFade_t oBgmFade;
static void __fastcall hkBgmFade(void *self, void *edx, int slot, int level, int frames, char stop)   // fadeBgm 0x00691270 ret 0x10
{
    DWORD me = (DWORD)(UINT_PTR)self; int s = slot == -1 ? (int)D(me + 0x3C) : slot;
    if (s >= 0 && s < 3 && (D(me + 0x40 + s * 0x1C) & 0x11) == 0x11) {   // only a playing slot fades (as fadeBgm)
        J j; char b[16]; _snprintf(b, 16, "BGM%05x", D(me + (s + 3) * 0x1C)); j.str("bgm", b).num("slot", s).num("level", level).num("frames", frames).num("stop", stop);
        Event("lp1_music_fade", j);
    }
    oBgmFade(self, edx, slot, level, frames, stop);
}
typedef void(__fastcall *BgmLevel_t)(void *, void *, int, int, int, int);
static BgmLevel_t oBgmLevel;
static void __fastcall hkBgmLevel(void *self, void *edx, int slot, int level, int frames, int raw)   // 0x00691440 ret 0x10 (level zones)
{
    DWORD me = (DWORD)(UINT_PTR)self; int s = slot == -1 ? (int)D(me + 0x3C) : slot;
    J j; char b[16]; _snprintf(b, 16, "BGM%05x", s >= 0 && s < 3 ? D(me + (s + 3) * 0x1C) : 0); j.str("bgm", b).num("slot", s).num("level", level).num("frames", frames);
    Event("lp1_music_level", j);
    oBgmLevel(self, edx, slot, level, frames, raw);
}
typedef void(__fastcall *SeReq_t)(void *, void *, DWORD, int, int, int, int);
static SeReq_t oSeReq;
static std::map<std::string, double> g_seReqLast;
static void __fastcall hkSeReq(void *self, void *edx, DWORD res, int req, int owner, int a, int b)   // sSound SE request 0x0047D020 ret 0x14
{
    std::string p = ResPath(res);
    char k[96]; _snprintf(k, 96, "%s#%d", p.c_str(), req);
    bool ev = false;
    { std::lock_guard<std::mutex> l(g_seLock); double now = Now(); auto &t = g_seReqLast[k]; if (now - t > 0.25) { t = now; ev = true; } }
    if (ev) { J j; j.str("path", p).num("request", req); Event("lp1_se_req", j); }   // one per (bank, request) per 0.25 s
    oSeReq(self, edx, res, req, owner, a, b);
}
// Sound 2026-11-24: the other two "play" kinds of LP1's SE queue (0x0047EB40 type 1): sub 1 = at a position
// (0x0047D070: playSeByNameAt, unit sounds 0x0068D550, motion SE 0x0068DDF0; RET 0x18), sub 2 (0x0047D0A0; RET 0x1C)
static bool SeOnce(const std::string &p, int req)
{
    char k[96]; _snprintf(k, 96, "%s#%d", p.c_str(), req);
    std::lock_guard<std::mutex> l(g_seLock); double now = Now(); auto &t = g_seReqLast[k]; if (now - t > 1.0) { t = now; return true; } return false;   // unit / motion SE: one per second
}
typedef void(__fastcall *SeReq1_t)(void *, void *, DWORD, int, int, int, int, int);
static SeReq1_t oSeReq1;
static void __fastcall hkSeReq1(void *self, void *edx, DWORD res, int req, int owner, int a, int b, int c)
{
    std::string p = ResPath(res);
    if (SeOnce(p, req)) { J j; j.str("path", p).num("request", req).num("sub", 1); Event("lp1_se_req", j); }
    oSeReq1(self, edx, res, req, owner, a, b, c);
}
typedef void(__fastcall *SeReq2_t)(void *, void *, DWORD, int, int, int, int, int, int);
static SeReq2_t oSeReq2;
static void __fastcall hkSeReq2(void *self, void *edx, DWORD res, int req, int owner, int a, int b, int c, int d)
{
    std::string p = ResPath(res);
    if (SeOnce(p, req)) { J j; j.str("path", p).num("request", req).num("sub", 2); Event("lp1_se_req", j); }
    oSeReq2(self, edx, res, req, owner, a, b, c, d);
}

// ------------------------------------------------------------------ jobs (run on the main thread)
struct Job { std::function<std::string()> fn; std::string answer; HANDLE done; };
static std::mutex g_jobLock;
static std::deque<Job *> g_jobs;
static std::string RunJob(std::function<std::string()> fn, DWORD timeoutMs = 10000)
{
    Job *j = new Job{ fn, "", CreateEventA(0, TRUE, FALSE, 0) };
    { std::lock_guard<std::mutex> l(g_jobLock); g_jobs.push_back(j); }
    if (WaitForSingleObject(j->done, timeoutMs) != WAIT_OBJECT_0) {
        // still queued? drop it; already running: leak it (answers late)
        std::lock_guard<std::mutex> l(g_jobLock);
        for (auto it = g_jobs.begin(); it != g_jobs.end(); ++it) if (*it == j) { g_jobs.erase(it); CloseHandle(j->done); delete j; return Err("not applied: LP1's main thread did not reach the safe point in time (loading?)"); }
        return Err("timeout");
    }
    std::string a = j->answer; CloseHandle(j->done); delete j; return a;
}

static void RunOne(Job *j) { j->answer = j->fn(); }
static bool SafeRun(Job *j) { __try { RunOne(j); return true; } __except (1) { return false; } }
// Crumble 2026-11-24: a per-frame recorder for break / collapse sequences (WP-Q). `rec start <name> <frames> <spec>...`
// spec = a unit address (0x...), `u<ref>`, or `class=<prefix>[@x,y,z,r]` (every matching unit each frame, new ones too:
// debris that spawns mid-event). Each frame (one per Present, from DoorMain) appends to game\<copy>\shots\rec_<name>.bin:
//   'FRM1' u32 frame, f64 t, u32 mission words [0..15], u32 n units, then per unit: u32 addr, u32 vtable, u32 flags (+4),
//   u32 rno (+0x14), f32 pos[3] (+0x30), f32 quat[4] (+0x40), f32 scale[3] (+0x50), u32 group (+0xD88 byte),
//   u32 nj (+0x2D0), nj x 16 f32 (joint +0x50: world matrix rows, translation at +0x80), 64-byte class name.
// `rec stop`, `rec status`. Python reader: work\lp1ref\crumble_rec.py.
struct RecSpec { DWORD addr = 0; std::string cls; bool nearOn = false; float c[3] = {}, r = 0; };
static struct { bool on = false; FILE *f = 0; int left = 0, frames = 0; std::vector<RecSpec> spec; std::string path; } g_rec;
static void RecFrame()
{
    if (!g_rec.on || !g_rec.f) return;
    std::vector<DWORD> units; std::set<DWORD> seen;
    for (auto &s : g_rec.spec) {
        if (s.addr) { if (!seen.count(s.addr)) { seen.insert(s.addr); units.push_back(s.addr); } continue; }
        std::lock_guard<std::mutex> l(g_snapLock);
        for (auto &u : g_snap) {
            if (u.cls.compare(0, s.cls.size(), s.cls) || seen.count(u.addr)) continue;
            if (s.nearOn) { float dx = u.pos[0] - s.c[0], dy = u.pos[1] - s.c[1], dz = u.pos[2] - s.c[2]; if (dx * dx + dy * dy + dz * dz > s.r * s.r) continue; }
            seen.insert(u.addr); units.push_back(u.addr);
        }
    }
    FILE *f = g_rec.f;
    double t = Now() - g_t0; unsigned fr = g_frame, n = (unsigned)units.size();
    fwrite("FRM1", 1, 4, f); fwrite(&fr, 4, 1, f); fwrite(&t, 8, 1, f);
    for (int k = 8; k < 24; k++) { DWORD w = D(FlagAddr(k)); fwrite(&w, 4, 1, f); }
    fwrite(&n, 4, 1, f);
    for (DWORD a : units) {
        DWORD h[4] = { a, D(a), D(a + U_FLAGS), D(a + U_RNO) }; fwrite(h, 4, 4, f);
        float v[10] = {}; Rd(a + U_POS, v, 12); Rd(a + U_QUAT, v + 3, 16); Rd(a + 0x50, v + 7, 12); fwrite(v, 4, 10, f);
        DWORD g = B(a + U_GROUP); fwrite(&g, 4, 1, f);
        DWORD nj = D(a + 0x2D0), arr = D(a + 0x2D4); if (nj > 512 || !arr) nj = 0;
        fwrite(&nj, 4, 1, f);
        for (DWORD j = 0; j < nj; j++) { float m[16] = {}; Rd(arr + j * 0x90 + 0x50, m, 64); fwrite(m, 4, 16, f); }
        char nm[64] = { 0 }; std::string c = ClassOf(D(a)).name; strncpy(nm, c.c_str(), 63); fwrite(nm, 1, 64, f);
    }
    g_rec.frames++;
    if (--g_rec.left <= 0) { fclose(f); g_rec.f = 0; g_rec.on = false; }
}

// ------------------------------------------------------------------ Tough 2026-11-24: damage log + unit pin (hits-to-kill tests)
// `hitlog on|off`: every call of LP1's damage core uCharacter::damageCore 0x00716950 (thiscall (this; a, hit, attacker,
// c), RET 0x10, returns the damage in EAX; hit +0x90 = the hit shape's attack data, +0x94 its kind) becomes an event
// `lp1_damage` (target / attacker class and ref, the returned damage, life before, the attack data words), and every
// character whose life drops between two frames an event `unit_hit` (was, life, d). `pin <uN> x y z [yaw] | pin off`:
// the unit's position (and facing) written every frame, speed zero (test targets stand still). Dev rig only.
static DWORD g_pinUnit; static float g_pinPos[3], g_pinYaw; static bool g_pinYawOn;
typedef int(__fastcall *DamageCore_t)(DWORD self, DWORD edx, DWORD a, DWORD hit, DWORD att, DWORD c);
static DamageCore_t oDamageCore;
static int RefOf(DWORD u) { auto it = g_known.find(u); return it != g_known.end() ? it->second.ref : 0; }
static int __fastcall hkDamageCore(DWORD self, DWORD edx, DWORD a, DWORD hit, DWORD att, DWORD c)
{
    float before = g_hitLog ? F(self + U_LIFE) : 0.f;
    int r = oDamageCore(self, edx, a, hit, att, c);
    if (!g_hitLog) return r;
    J j; char rf[16];
    _snprintf(rf, 16, "u%d", RefOf(self)); j.str("ref", rf).str("class", ClassOf(D(self)).name).num("life", before).num("lifeMax", F(self + U_LIFEMAX));
    j.num("damage", (double)r).num("damage_f", (double)*(float *)&r);
    if (att && Readable_(att)) { _snprintf(rf, 16, "u%d", RefOf(att)); j.str("att", rf).str("att_class", ClassOf(D(att)).name);
        DWORD par = D(att + 0x100); if (par && Readable_(par)) j.str("att_parent", ClassOf(D(par)).name);
        // Tough5 2026-11-26: the core's distance falloff inputs (0x00716C4C..0x00716CE0): a uShellEffect's start
        // +0x140 and shot data +0x128 (falloff k = data +0x24), a uShellModel's +0x1770 / +0x1128; the owner's category
        // (+0xB85: falloff only for 1 / 2); the start -> target-root distance (the core uses the hit joint).
        float sp[3] = {}, tp[3] = {}; Rd(att + 0x140, sp, 12); Rd(self + U_POS, tp, 12);
        DWORD d128 = D(att + 0x128);
        if (d128 && Readable_(d128)) j.num("k128", F(d128 + 0x24)).str("d128", Hex(d128));
        if (par && Readable_(par)) j.num("own_cat", (double)(*(unsigned char *)(par + U_CAT)));
        j.vec("s140", sp).vec("tpos", tp);
        j.num("dist140", sqrt((sp[0] - tp[0]) * (sp[0] - tp[0]) + (sp[1] - tp[1]) * (sp[1] - tp[1]) + (sp[2] - tp[2]) * (sp[2] - tp[2]))); }
    j.str("a", Hex(a)).num("c", (double)(c & 0xFF));
    DWORD sd = hit ? D(hit + 0x90) : 0;
    j.num("hit_kind", hit ? (double)D(hit + 0x94) : -1);
    if (sd && Readable_(sd)) {
        std::string w; char b[16];
        for (int i = 0; i < 24; i++) { _snprintf(b, 16, "%s%08X", i ? " " : "", D(sd + i * 4)); w += b; }
        j.str("data", Hex(sd)).str("words", w).num("w50", F(sd + 0x50));
    }
    if (hit && Readable_(hit)) {
        std::string w; char b[16];
        for (int i = 0; i < 40; i++) { _snprintf(b, 16, "%s%08X", i ? " " : "", D(hit + i * 4)); w += b; }
        j.str("hit", Hex(hit)).str("hit_words", w);
    }
    Event("lp1_damage", j);
    return r;
}
static void PinFrame()
{
    DWORD u = g_pinUnit;
    if (!u) return;
    if (!Alive(u)) { g_pinUnit = 0; return; }
    Wr(u + U_POS, g_pinPos, 12); Wr(u + U_OLDPOS, g_pinPos, 12);
    float z[3] = { 0, 0, 0 }; Wr(u + U_SPD, z, 12);
    if (g_pinYawOn) { float h = g_pinYaw * 0.5f * 0.01745329f; float q[4] = { 0, sinf(h), 0, cosf(h) }; Wr(u + U_QUAT, q, 16); }
}

// called from lp1ref.cpp's PeekMessageA hook (LP1's main thread, between frames)
static unsigned g_mainFrame = ~0u;
void DoorMain()
{
    if (g_frame != g_mainFrame) {
        g_mainFrame = g_frame;
        PinFrame();   // Tough 2026-11-24
        Scan();
        Cheats();
        RecFrame();   // Crumble 2026-11-24
    }
    for (;;) {
        Job *j = 0;
        { std::lock_guard<std::mutex> l(g_jobLock); if (!g_jobs.empty()) { j = g_jobs.front(); g_jobs.pop_front(); } }
        if (!j) break;
        if (!SafeRun(j)) j->answer = Err("exception in job");
        SetEvent(j->done);
    }
}

// ------------------------------------------------------------------ commands
static std::vector<std::string> Split(const std::string &l)
{
    std::vector<std::string> v; std::string cur; bool q = false;
    for (char c : l) { if (c == '"') { q = !q; continue; } if (!q && (c == ' ' || c == '\t' || c == '\r' || c == '\n')) { if (!cur.empty()) v.push_back(cur), cur.clear(); } else cur += c; }
    if (!cur.empty()) v.push_back(cur);
    return v;
}
// {"cmd":"x","args":["a","b"]} -> "x a b" (strings / numbers only)
static std::string FromJson(const std::string &s)
{
    std::string out;
    auto val = [&](size_t &i) -> std::string {
        while (i < s.size() && (s[i] == ' ' || s[i] == ':' || s[i] == ',')) i++;
        std::string v;
        if (i < s.size() && s[i] == '"') { i++; while (i < s.size() && s[i] != '"') { if (s[i] == '\\' && i + 1 < s.size()) i++; v += s[i++]; } i++; }
        else while (i < s.size() && s[i] != ',' && s[i] != ']' && s[i] != '}') v += s[i++];
        return v;
    };
    size_t c = s.find("\"cmd\""); if (c == std::string::npos) return "";
    size_t i = c + 5; out = val(i);
    size_t a = s.find("\"args\""); if (a != std::string::npos) {
        size_t k = s.find('[', a); if (k != std::string::npos) { k++;
            while (k < s.size() && s[k] != ']') { std::string v = val(k); if (v.find(' ') != std::string::npos) v = "\"" + v + "\""; if (!v.empty()) out += " " + v; while (k < s.size() && s[k] == ' ') k++; } }
    }
    return out;
}
static bool Match(const std::string &pat, const std::string &s)
{   // * and ? wildcard, case-insensitive
    const char *p = pat.c_str(), *t = s.c_str(), *ps = 0, *ts = 0;
    while (*t) { if (*p == '*') { ps = ++p; ts = t; continue; } if (*p == '?' || tolower(*p) == tolower(*t)) { p++; t++; continue; } if (ps) { p = ps; t = ++ts; continue; } return false; }
    while (*p == '*') p++; return !*p;
}
static std::string UnitJson(const U &u, const float *me, bool raw)
{
    J j; char r[16]; _snprintf(r, 16, "u%d", u.ref);
    j.str("ref", r).str("class", u.cls).str("k", std::string(1, u.k)).num("line", u.line);
    if (u.coord) { j.vec("pos", u.pos).num("yaw", YawOf(u.quat)); if (me) j.num("dist", sqrt((u.pos[0] - me[0]) * (u.pos[0] - me[0]) + (u.pos[1] - me[1]) * (u.pos[1] - me[1]) + (u.pos[2] - me[2]) * (u.pos[2] - me[2])) / 100.0); }
    if (u.you) j.bl("you", true);
    if (u.chr) { j.num("life", u.life).num("lifeMax", u.lifeMax).num("group", u.group).num("id", u.id).num("type", u.type).num("kind", u.kind).num("team", u.team).num("act", u.act).str("status", Hex(u.status)); if (u.status & 0x10000000) j.bl("boss", true); if (u.target) j.str("target", Hex(u.target)); }
    j.str("rno", Hex(u.rno)).num("state", u.state);
    if (raw) j.str("addr", Hex(u.addr)).str("vt", Hex(u.vt));
    return j.done();
}
static std::string Opt(const std::vector<std::string> &a, const char *name, const char *def = "")
{
    for (size_t i = 0; i + 1 < a.size(); i++) if (a[i] == name) return a[i + 1];
    return def;
}
static bool Has(const std::vector<std::string> &a, const char *name) { for (auto &x : a) if (x == name) return true; return false; }
static std::string Units(const std::vector<std::string> &a)
{
    std::string kinds = Opt(a, "--kind", "HVAOW"), cls = Opt(a, "--class"); double near_ = atof(Opt(a, "--near", "0").c_str());
    int limit = atoi(Opt(a, "--limit", "50").c_str()), line = atoi(Opt(a, "--line", "-1").c_str());
    int group = atoi(Opt(a, "--group", "-1").c_str());
    bool dead = Has(a, "--dead"), raw = Has(a, "--raw"), all = kinds == "all";
    std::vector<U> snap; unsigned fr;
    { std::lock_guard<std::mutex> l(g_snapLock); snap = g_snap; fr = g_scanFrame; }
    float me[3] = {}; bool haveMe = false;
    for (auto &u : snap) if (u.you) { memcpy(me, u.pos, 12); haveMe = true; }
    std::vector<std::pair<double, const U *>> sel;
    for (auto &u : snap) {
        if (!all && kinds.find(u.k) == std::string::npos) continue;
        if (!cls.empty() && !Match(cls, u.cls)) continue;
        if (line >= 0 && u.line != line) continue;
        if (group >= 0 && u.group != group) continue;
        if (u.chr && u.life <= 0 && u.lifeMax > 0 && !dead && !u.you) continue;
        double d = haveMe && u.coord ? sqrt((u.pos[0] - me[0]) * (u.pos[0] - me[0]) + (u.pos[1] - me[1]) * (u.pos[1] - me[1]) + (u.pos[2] - me[2]) * (u.pos[2] - me[2])) / 100.0 : 1e9;
        if (near_ > 0 && d > near_) continue;
        sel.push_back({ d, &u });
    }
    std::stable_sort(sel.begin(), sel.end(), [](auto &x, auto &y) { return x.first < y.first; });
    std::string l = "[";
    int n = 0;
    for (auto &x : sel) { if (limit > 0 && n >= limit) break; l += (n ? "," : "") + UnitJson(*x.second, haveMe ? me : 0, raw); n++; }
    l += "]";
    J j; j.bl("ok", true).num("frame", fr).num("count", (double)sel.size()).num("shown", n).raw("units", l);
    return j.done();
}
static std::string Events(const std::vector<std::string> &a)
{
    if (a.size() >= 2 && a[1] == "seq") { J j; std::lock_guard<std::mutex> l(g_evLock); j.bl("ok", true).num("seq", g_evSeq); return j.done(); }
    unsigned since = 0; bool haveSince = false;
    for (size_t i = 1; i + 1 < a.size(); i++) if (a[i] == "since") { since = strtoul(a[i + 1].c_str(), 0, 10); haveSince = true; }
    std::string kinds = Opt(a, "--kind"); int limit = atoi(Opt(a, "--limit", haveSince ? "2000" : "20").c_str());
    std::vector<std::string> ks; { std::string c; for (char ch : kinds) { if (ch == ',') { if (!c.empty()) ks.push_back(c); c.clear(); } else c += ch; } if (!c.empty()) ks.push_back(c); }
    std::vector<const Ev *> sel;
    std::lock_guard<std::mutex> l(g_evLock);
    for (auto &e : g_ev) {
        if (haveSince && e.seq < since) continue;
        if (!ks.empty()) { bool m = false; for (auto &k : ks) if (Match(k, e.kind)) m = true; if (!m) continue; }
        sel.push_back(&e);
    }
    size_t start = (limit > 0 && sel.size() > (size_t)limit) ? (haveSince ? 0 : sel.size() - limit) : 0;
    size_t end = (limit > 0 && haveSince && sel.size() > (size_t)limit) ? (size_t)limit : sel.size();
    std::string o = "[";
    for (size_t i = start; i < end; i++) {
        const Ev &e = *sel[i]; char h[96];
        _snprintf(h, 96, "{\"seq\":%u,\"t\":%.3f,\"f\":%u,\"kind\":\"%s\"", e.seq, e.t, e.f, e.kind.c_str());
        o += (i > start ? "," : "") + std::string(h) + (e.body.empty() ? "" : "," + e.body) + "}";
    }
    o += "]";
    J j; j.bl("ok", true).num("next", g_evSeq).bl("more", end < sel.size()).raw("events", o);
    return j.done();
}
static std::string Status()
{
    unsigned w = StageWord(); int row = (w >> 24) & 0x3F;
    J j; j.bl("ok", true).str("instance", "LP1").num("pid", GetCurrentProcessId()).num("frame", g_frame).num("t", Now() - g_t0)
        .str("stage", StageName((w >> 8) & 0xFFF)).num("mission", (w >> 20) & 0xF).num("row", row).str("row_name", RowName(row))
        .num("row_kind", w & 0xFF).str("word", Hex(w)).num("game_type", w >> 30);
    DWORD me = g_player;
    if (me) {
        U u; ReadUnit(me, 0, u);
        J p; p.str("class", u.cls).vec("pos", u.pos).num("yaw", YawOf(u.quat)).num("life", u.life).num("lifeMax", u.lifeMax)
            .num("energy", F((g_playerHuman ? g_playerHuman : me) + U_ENERGY)).num("energyMax", F((g_playerHuman ? g_playerHuman : me) + U_ENERGYMAX))
            .num("act", u.act).num("muteki", F(me + U_MUTEKI));
        j.raw("player", p.done());
    } else j.raw("player", "null");
    J cj0; cj0.bl("active", g_chapter && g_frame - g_chapterFrame < 30).str("addr", Hex(g_chapter)).num("step", g_chapter ? B(g_chapter + 5) : 0).num("row_done", g_chapter ? B(g_chapter + 0x40) : 0);
    j.raw("chapter", cj0.done());
    DWORD m = g_mission;
    if (m && Readable_(m) && g_frame - g_missionFrame < 30) { J ms; ms.str("addr", Hex(m)).num("phase", B(m + 4)).num("sub", B(m + 5)).num("result", D(m + 0x10)); j.raw("mission_state", ms.done()); }
    if (g_lastCam) { float *f = (float *)g_lastCam; float c[7]; if (Rd((DWORD)(UINT_PTR)f, c, 4) && Rd((DWORD)(UINT_PTR)(f + 12), c, 12) && Rd((DWORD)(UINT_PTR)(f + 20), c + 3, 12) && Rd((DWORD)(UINT_PTR)(f + 9), c + 6, 4)) { J cj; cj.vec("pos", c).vec("target", c + 3).num("fov", c[6]).bl("free", g_cam); j.raw("camera", cj.done()); } }
    J ch; ch.bl("god", g_god).bl("notarget", g_noTarget).num("notargetHits", g_noTargetHits).bl("energy", g_energy).bl("fly", g_fly);
    j.raw("cheats", ch.done());
    J t; t.bl("paused", g_paused).num("step_left", g_stepLeft).num("lines_paused", (double)g_pausedLines.size()); j.raw("time", t.done());
    j.num("nav_row", g_navRow);
    { std::lock_guard<std::mutex> l(g_snapLock); j.num("units", (double)g_snap.size()); }
    { std::lock_guard<std::mutex> l(g_evLock); j.num("events_next", g_evSeq); }
    return j.done();
}
static bool Readable_(DWORD a) { BYTE b; return Rd(a, &b, 1); }

static DWORD FindUnitByRef(int ref)
{
    for (auto &k : g_known) if (k.second.ref == ref) return k.first;
    return 0;
}
static std::string StaleRef(int ref)
{
    auto it = g_gone.find(ref);
    if (it == g_gone.end()) return Err("no unit u" + std::to_string(ref));
    char b[160]; _snprintf(b, 160, "unit ref u%d is stale: %s was removed %.1f s ago", ref, it->second.first.c_str(), Now() - it->second.second);
    return Err(b);
}

static std::string Command(const std::string &line0)
{
    std::string line = line0;
    while (!line.empty() && (line.back() == '\r' || line.back() == '\n' || line.back() == ' ')) line.pop_back();
    if (!line.empty() && line[0] == '{') line = FromJson(line);
    std::vector<std::string> a = Split(line);
    if (a.empty()) return Err("empty");
    // the client's agent (--agent X; "anon" without)
    std::string agent = "anon";
    for (size_t i = 0; i < a.size();) { if (a[i] == "--agent" && i + 1 < a.size()) { agent = a[i + 1]; a.erase(a.begin() + i, a.begin() + i + 2); } else i++; }
    if (a.empty()) return Err("empty");
    const std::string &c = a[0];
    auto arg = [&](size_t i) -> std::string { return i < a.size() ? a[i] : ""; };
    auto fl = [&](size_t i) { return (float)atof(arg(i).c_str()); };

    // Mirror 2026-11-07: one user drives LP1. `claim <agent>` (lp1door.start does it) makes every change from another
    // agent (or a client without --agent) refused; reads stay open to all. `release` (owner) ends it.
    {
        static std::mutex ownLock; static std::string owner;
        std::lock_guard<std::mutex> l(ownLock);
        if (c == "claim") { std::string who = a.size() > 1 ? a[1] : agent;
            if (!owner.empty() && owner != who && !Has(a, "--force")) return Err("LP1 is claimed by " + owner);
            owner = who; J j; j.bl("ok", true).str("owner", owner); return j.done(); }
        if (c == "release") { if (!owner.empty() && owner != agent && !Has(a, "--force")) return Err("LP1 is claimed by " + owner);
            owner.clear(); J j; j.bl("ok", true); return j.done(); }
        if (c == "owner") { J j; j.bl("ok", true).str("owner", owner); return j.done(); }
        static const char *reads[] = { "ping", "help", "status", "units", "unit", "events", "lines", "flags", "read", "peek", "time", "nav" };
        bool readOnly = false;
        for (auto r : reads) if (c == r) readOnly = true;
        if ((c == "time" || c == "nav") && a.size() > 1 && a[1] != "status") readOnly = false;
        if (!readOnly && !owner.empty() && agent != owner) return Err("LP1 is claimed by " + owner + " (you: " + agent + "): reads only");
    }

    if (c == "ping") { J j; j.bl("ok", true).str("pong", "lp1"); return j.done(); }
    if (c == "help") {
        J j; j.bl("ok", true).str("commands",
            "status | units [--kind HVAOW|all] [--near M] [--class pat] [--group N] [--line N] [--limit N] [--dead] [--raw] | "
            "unit <ref> | events [since N] [--kind a,b*] [--limit N] | events seq | lines | flags | read <addr|[ptr]+off> [n] | "
            "teleport x y z [yaw] | fly on|off | freecam on|off|pose px py pz tx ty tz [fov]|read | shot [name] | "
            "time pause|resume|step [N]|status | god on|off | notarget on|off | energy on|off | kill <uN|group N|class pat> [hard] | "
            "flag <kind> <no> [0|1|2] | nav row <R>|cancel|status | mission result <n> | jump <stage hex> x y z yaw | "
            "key <dik> [frames] [delay] | hold <dik> 0|1 | ref <lp1ref.cmd line> | poke <addr> <u32|f:x|b:x> | "
            "hitlog on|off | pin <uN> x y z [yaw]|off | mouse [dx dy] | mouse btn <left|right|middle> <down|up|click> [frames] | mouse wheel <n> | face <yaw> [reset] | camreset");
        return j.done();
    }
    if (c == "status") return Status();
    if (c == "units") return Units(a);
    if (c == "events") return Events(a);
    if (c == "unit") {
        int ref = atoi(arg(1).c_str() + (arg(1)[0] == 'u' ? 1 : 0));
        std::lock_guard<std::mutex> l(g_snapLock);
        for (auto &u : g_snap) if (u.ref == ref) { J j; j.bl("ok", true).raw("unit", UnitJson(u, 0, true)); return j.done(); }
        return StaleRef(ref);
    }
    if (c == "lines") {
        std::map<int, std::map<std::string, int>> per;
        { std::lock_guard<std::mutex> l(g_snapLock); for (auto &u : g_snap) per[u.line][u.cls]++; }
        std::string o = "[";
        DWORD s = SUnit();
        for (int i = 0; i < 32; i++) {
            DWORD f = s ? D(s + 0x28 + i * 0x18) : 0;
            std::string cl = "{"; bool first = true; int tot = 0;
            for (auto &x : per[i]) { cl += (first ? "\"" : ",\"") + x.first + "\":" + std::to_string(x.second); first = false; tot += x.second; }
            cl += "}";
            char h[96]; _snprintf(h, 96, "%s{\"line\":%d,\"flags\":\"0x%X\",\"paused\":%s,\"count\":%d,\"classes\":", i ? "," : "", i, f, (f & 2) ? "true" : "false", tot);
            o += h + cl + "}";
        }
        J j; j.bl("ok", true).raw("lines", o + "]"); return j.done();
    }
    if (c == "flags") {
        std::string g = "[", m = "[", e = "[", h = "[";
        for (int k = 0; k < 8; k++) g += (k ? ",\"" : "\"") + Hex(D(FlagAddr(k))) + "\"";
        for (int k = 8; k < 24; k++) m += (k > 8 ? ",\"" : "\"") + Hex(D(FlagAddr(k))) + "\"";
        DWORD pm = PlanetMain();
        for (int k = 0; k < 4; k++) e += (k ? ",\"" : "\"") + Hex(pm ? D(pm + PM_ENEMYSET + k * 4) : 0) + "\"";
        for (int k = 0; k < 8; k++) h += (k ? ",\"" : "\"") + Hex(pm ? D(pm + PM_AREAHIT + k * 4) : 0) + "\"";
        J j; j.bl("ok", true).raw("global", g + "]").raw("mission", m + "]").raw("enemy_set", e + "]").raw("area_hit", h + "]")
            .str("system", Hex(pm ? D(pm + 0x103B0) : 0)).str("status", Hex(pm ? D(pm + 0x103B4) : 0));
        return j.done();
    }
    if (c == "read" || c == "peek") {
        std::string s = arg(1); DWORD addr;
        if (!s.empty() && s[0] == '[') { DWORD p = strtoul(s.c_str() + 1, 0, 0); size_t plus = s.find('+'); addr = D(p); if (plus != std::string::npos) addr += strtoul(s.c_str() + plus + 1, 0, 0); }
        else addr = strtoul(s.c_str(), 0, 0);
        int n = a.size() > 2 ? atoi(arg(2).c_str()) : 1; if (n < 1) n = 1; if (n > 256) n = 256;
        std::string o = "[";
        for (int i = 0; i < n; i++) { DWORD v; if (!Rd(addr + i * 4, &v, 4)) { o += (i ? ",null" : "null"); break; } char b[64]; _snprintf(b, 64, "%s[\"0x%08X\",%g]", i ? "," : "", v, *(float *)&v); o += b; }
        J j; j.bl("ok", true).str("addr", Hex(addr)).raw("values", o + "]"); return j.done();
    }
    if (c == "rec") {   // Crumble 2026-11-24: per-frame recorder (see RecFrame)
        std::string s = arg(1);
        if (s == "status" || s.empty()) { J j; j.bl("ok", true).bl("on", g_rec.on).num("frames", g_rec.frames).num("left", g_rec.left).str("path", g_rec.path); return j.done(); }
        if (s == "stop") return RunJob([=]() { if (g_rec.f) fclose(g_rec.f); g_rec.f = 0; g_rec.on = false; J j; j.bl("ok", true).num("frames", g_rec.frames).str("path", g_rec.path); return j.done(); });
        if (s != "start" || a.size() < 5) return Err("rec start <name> <frames> <0xaddr|uREF|class=pfx[@x,y,z,r]>... | rec stop | rec status");
        std::string name = arg(2); int frames = atoi(arg(3).c_str());
        std::vector<RecSpec> spec;
        for (size_t i = 4; i < a.size(); i++) {
            std::string v = a[i]; if (v.compare(0, 2, "--") == 0) break;
            RecSpec r;
            if (v.compare(0, 6, "class=") == 0) {
                std::string c2 = v.substr(6); size_t at = c2.find('@');
                if (at != std::string::npos) { r.nearOn = sscanf(c2.c_str() + at + 1, "%f,%f,%f,%f", &r.c[0], &r.c[1], &r.c[2], &r.r) == 4; c2 = c2.substr(0, at); }
                r.cls = c2;
            } else if (v[0] == 'u') {
                int ref = atoi(v.c_str() + 1); std::lock_guard<std::mutex> l(g_snapLock);
                for (auto &u : g_snap) if (u.ref == ref) r.addr = u.addr;
                if (!r.addr) return StaleRef(ref);
            } else r.addr = strtoul(v.c_str(), 0, 0);
            spec.push_back(r);
        }
        char mod[MAX_PATH]; GetModuleFileNameA(0, mod, MAX_PATH); std::string dir(mod); dir = dir.substr(0, dir.find_last_of("\\/")) + "\\shots";
        CreateDirectoryA(dir.c_str(), 0);
        std::string path = dir + "\\rec_" + name + ".bin";
        return RunJob([=]() {
            if (g_rec.f) fclose(g_rec.f);
            g_rec.f = fopen(path.c_str(), "wb"); if (!g_rec.f) return Err("cannot write " + path);
            g_rec.spec = spec; g_rec.left = frames; g_rec.frames = 0; g_rec.path = path; g_rec.on = true;
            J j; j.bl("ok", true).str("path", path).num("frames", frames).num("specs", (double)spec.size()); return j.done();
        });
    }
    if (c == "teleport") {
        if (a.size() < 4) return Err("teleport x y z [yaw]");
        float p[3] = { fl(1), fl(2), fl(3) }; bool hasYaw = a.size() > 4; float yaw = fl(4);
        return RunJob([=]() {
            DWORD me = g_player; if (!Alive(me)) return Err("no player unit (not in gameplay)");
            float old[3]; Rd(me + U_POS, old, 12);
            Wr(me + U_POS, p, 12); Wr(me + U_OLDPOS, p, 12); float z[3] = {}; Wr(me + U_SPD, z, 12);
            if (hasYaw) { float h = yaw * 0.5f * 0.01745329f; float q[4] = { 0, sinf(h), 0, cosf(h) }; Wr(me + U_QUAT, q, 16); }
            memcpy(g_flyPos, p, 12);
            J j; j.bl("ok", true).vec("old", old).vec("new", p); J e; e.vec("pos", p).vec("from", old); Event("teleport", e); return j.done();
        });
    }
    if (c == "fly") {
        bool on = arg(1) != "off";
        return RunJob([=]() { DWORD me = g_player; if (on) { if (!Alive(me)) return Err("no player unit"); Rd(me + U_POS, g_flyPos, 12); } g_fly = on; J j; j.bl("ok", true).bl("fly", on).vec("pos", g_flyPos); return j.done(); });
    }
    if (c == "freecam") {
        std::string s = arg(1);
        if (s == "off") { g_cam = false; J j; j.bl("ok", true).bl("freecam", false); return j.done(); }
        if (s == "on" || s == "seed") {
            if (g_lastCam) { float *f = (float *)g_lastCam; Rd((DWORD)(UINT_PTR)(f + 12), g_camPos, 12); Rd((DWORD)(UINT_PTR)(f + 20), g_camTgt, 12); }
            g_camFov = 0; g_cam = true; J j; j.bl("ok", true).bl("freecam", true).vec("pos", g_camPos).vec("target", g_camTgt); return j.done();
        }
        if (s == "pose") {
            if (a.size() < 8) return Err("freecam pose px py pz tx ty tz [fov]");
            float p[3] = { fl(2), fl(3), fl(4) }, t[3] = { fl(5), fl(6), fl(7) };
            memcpy(g_camPos, p, 12); memcpy(g_camTgt, t, 12); g_camFov = a.size() > 8 ? fl(8) : 0; g_cam = true;
            J j; j.bl("ok", true).vec("pos", p).vec("target", t).num("fov", g_camFov); return j.done();
        }
        if (s == "read" || s.empty()) { J j; j.bl("ok", true).bl("freecam", g_cam).vec("pos", g_camPos).vec("target", g_camTgt).num("fov", g_camFov); return j.done(); }
        return Err("freecam on|off|pose|read");
    }
    if (c == "shot") {
        std::string name = arg(1);
        if (name.empty()) { SYSTEMTIME t; GetLocalTime(&t); char b[64]; _snprintf(b, 64, "%04d%02d%02d-%02d%02d%02d_%s", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, StageName((StageWord() >> 8) & 0xFFF).c_str()); name = b; }
        unsigned s0 = g_shotSeq;
        RefRequestShot(name.c_str());
        for (int i = 0; i < 200 && g_shotSeq == s0; i++) Sleep(50);
        if (g_shotSeq == s0) return Err("shot not taken in 10 s (window minimised? no Present)");
        J j; j.bl("ok", true).str("path", g_lastShot).str("stage", StageName((StageWord() >> 8) & 0xFFF)).bl("freecam", g_cam); return j.done();
    }
    if (c == "time") {
        std::string s = arg(1);
        if (s == "pause") return RunJob([]() { g_stepLeft = 0; g_paused = true; SetLinesPaused(true); J j; j.bl("ok", true).bl("paused", true).num("lines", (double)g_pausedLines.size()); Event("time_paused", j); return j.done(); });
        if (s == "resume") return RunJob([]() { g_paused = false; g_stepLeft = 0; SetLinesPaused(false); J j; j.bl("ok", true).bl("paused", false); Event("time_resumed", j); return j.done(); });
        if (s == "step") {
            int n = a.size() > 2 ? atoi(arg(2).c_str()) : 1; if (n < 1) n = 1; if (n > 3600) n = 3600;
            if (!g_paused) return Err("time step: only while paused (time pause first)");
            unsigned f0 = g_frame; g_stepLeft = n;
            for (int i = 0; i < 6000 && g_stepLeft > 0; i++) Sleep(5);
            Sleep(30);
            J j; j.bl("ok", true).num("steps", n).num("frames", g_frame - f0); return j.done();
        }
        J j; j.bl("ok", true).bl("paused", g_paused).num("step_left", g_stepLeft).num("frame", g_frame); return j.done();
    }
    if (c == "god" || c == "notarget" || c == "energy" || (c == "cheat" && a.size() > 1)) {
        std::string what = c == "cheat" ? arg(1) : c, v = c == "cheat" ? arg(2) : arg(1);
        bool on = v != "off" && v != "0";
        volatile bool *p = what == "god" ? &g_god : what == "notarget" ? &g_noTarget : what == "energy" ? &g_energy : 0;
        if (!p) return Err("cheat god|notarget|energy on|off");
        bool old = *p; *p = on;
        if (p == &g_energy) g_energyHold = -1;
        J j; j.bl("ok", true).str("cheat", what).bl("old", old).bl("new", on); J e; e.str("cheat", what).bl("on", on); Event("cheat", e); return j.done();
    }
    if (c == "kill") {
        std::string sel = arg(1), val = arg(2); bool hard = Has(a, "hard");
        return RunJob([=]() {
            std::vector<DWORD> t;
            if (!sel.empty() && sel[0] == 'u' && isdigit((unsigned char)sel[1])) { DWORD u = FindUnitByRef(atoi(sel.c_str() + 1)); if (!u) return StaleRef(atoi(sel.c_str() + 1)); t.push_back(u); }
            else {
                std::lock_guard<std::mutex> l(g_snapLock);
                for (auto &u : g_snap) {
                    if (u.you || u.addr == g_playerHuman || !u.chr || u.life <= 0) continue;
                    if (sel == "group" && u.group == atoi(val.c_str()) && Wanted(u.k)) t.push_back(u.addr);
                    else if (sel == "class" && Match(val, u.cls)) t.push_back(u.addr);
                    else if (sel == "enemies" && (u.k == 'A' || ((u.k == 'H' || u.k == 'V') && u.team != 0 && u.team != 1))) t.push_back(u.addr);
                }
            }
            int n = 0;
            for (DWORD u : t) { if (hard) { DWORD f = D(u + U_FLAGS); WD(u + U_FLAGS, (f & ~7u) | 3); } else WF(u + U_LIFE, 0.f); n++; }
            J j; j.bl("ok", true).num("killed", n).bl("hard", hard); return j.done();
        });
    }
    if (c == "flag") {
        int kind = atoi(arg(1).c_str()), no = atoi(arg(2).c_str()), ctrl = a.size() > 3 ? atoi(arg(3).c_str()) : 1;
        if (kind < 0 || kind > 23 || no < 0 || no > 31) return Err("flag <kind 0..23> <no 0..31> [0 clear|1 set|2 toggle]");
        return RunJob([=]() {
            DWORD ad = FlagAddr(kind); if (!ad) return Err("no sPlanetMain");
            unsigned old = D(ad), bit = 0x80000000u >> no, nw = ctrl == 0 ? old & ~bit : ctrl == 1 ? old | bit : old ^ bit;
            WD(ad, nw); J j; j.bl("ok", true).str("old", Hex(old)).str("new", Hex(nw)); return j.done();
        });
    }
    if (c == "nav") {
        std::string s = arg(1);
        if (s == "row") { int r = atoi(arg(2).c_str()); if (r < 0 || r >= 57) return Err("nav row 0..56"); g_navRow = r; J j; j.bl("ok", true).num("armed_row", r).str("name", RowName(r)); return j.done(); }
        if (s == "cancel") { g_navRow = -1; J j; j.bl("ok", true); return j.done(); }
        J j; j.bl("ok", true).num("armed_row", g_navRow); return j.done();
    }
    // Walker 2026-11-08: walking tests (work\lp1ref\walk.py). `mouse dx dy` = injected mouse counts per mouse read
    // (lp1ref.cpp; the real mouse stays ignored), `mouse` = status; `face <yaw> [reset]` = the player's facing only
    // (position untouched), with `reset` the camera behind it (as camreset)
    if (c == "mouse") {
        extern volatile int g_mouseDX, g_mouseDY; extern volatile unsigned g_mouseReads;
        extern volatile int g_mouseBtn[3]; extern volatile unsigned g_btnEvents; void MouseClick(int b, int frames, int delay);
        if (arg(1) == "wheel") {   // Tough 2026-11-24: mouse wheel <notches> (+ = away from you), one read each
            void MouseWheel(int notches); int n = a.size() > 2 ? atoi(arg(2).c_str()) : 1; MouseWheel(n);
            J j; j.bl("ok", true).num("wheel", n); return j.done();
        }
        if (arg(1) == "btn") {
            // Tough 2026-11-24: `mouse btn <left|right|middle|0..2> <down|up|click> [frames 6]` (down = held until up;
            // click = pressed for <frames> LP1 frames). Injected into LP1's own DirectInput mouse reads only (lp1ref.cpp)
            std::string w = arg(2), how = a.size() > 3 ? arg(3) : "click";
            int b = w == "left" ? 0 : w == "right" ? 1 : w == "middle" ? 2 : (w.size() == 1 && w[0] >= '0' && w[0] <= '2') ? w[0] - '0' : -1;
            if (b < 0) return Err("mouse btn <left|right|middle> <down|up|click> [frames]");
            if (how == "down" || how == "1") g_mouseBtn[b] = 1;
            else if (how == "up" || how == "0") g_mouseBtn[b] = 0;
            else if (how == "click") MouseClick(b, a.size() > 4 ? atoi(arg(4).c_str()) : 6, 0);
            else return Err("mouse btn <left|right|middle> <down|up|click> [frames]");
            J j; j.bl("ok", true).num("btn", b).str("how", how).num("held", g_mouseBtn[b]).num("events", g_btnEvents); return j.done();
        }
        if (a.size() > 2) { g_mouseDX = atoi(arg(1).c_str()); g_mouseDY = atoi(arg(2).c_str()); }
        else if (a.size() > 1) { g_mouseDX = atoi(arg(1).c_str()); g_mouseDY = 0; }
        J j; j.bl("ok", true).num("dx", g_mouseDX).num("dy", g_mouseDY).num("reads", g_mouseReads)
            .num("btn0", g_mouseBtn[0]).num("btn1", g_mouseBtn[1]).num("btn2", g_mouseBtn[2]).num("btn_events", g_btnEvents); return j.done();
    }
    if (c == "pad") {   // VsMove 2026-11-26: injected pad 0 (lp1ref.cpp): pad on | off | rx ry [lx ly [buttons]] | (status)
        extern volatile int g_padOn, g_padRX, g_padRY, g_padLX, g_padLY, g_padButtons; extern volatile unsigned g_padReads;
        if (arg(1) == "on") g_padOn = 1;
        else if (arg(1) == "off") { g_padRX = g_padRY = g_padLX = g_padLY = g_padButtons = 0; }   // stays connected
        else if (a.size() > 2) {
            g_padOn = 1;
            g_padRX = atoi(arg(1).c_str()); g_padRY = atoi(arg(2).c_str());
            if (a.size() > 4) { g_padLX = atoi(arg(3).c_str()); g_padLY = atoi(arg(4).c_str()); }
            if (a.size() > 5) g_padButtons = (int)strtol(arg(5).c_str(), nullptr, 0);
        }
        J j; j.bl("ok", true).num("on", g_padOn).num("rx", g_padRX).num("ry", g_padRY).num("lx", g_padLX).num("ly", g_padLY)
            .num("buttons", g_padButtons).num("reads", g_padReads); return j.done();
    }
    if (c == "hitlog") {   // Tough 2026-11-24: hitlog on|off (lp1_damage + unit_hit events)
        if (a.size() > 1) g_hitLog = arg(1) == "on" || arg(1) == "1";
        J j; j.bl("ok", true).bl("on", g_hitLog); return j.done();
    }
    if (c == "pin") {      // Tough 2026-11-24: pin <uN> x y z [yaw] | pin off | pin (status)
        if (arg(1) == "off") { g_pinUnit = 0; J j; j.bl("ok", true).bl("pinned", false); return j.done(); }
        if (a.size() < 5) { J j; j.bl("ok", true).str("unit", Hex(g_pinUnit)).vec("pos", g_pinPos); return j.done(); }
        int ref = atoi(arg(1).c_str() + (arg(1)[0] == 'u' ? 1 : 0));
        float p[3] = { fl(2), fl(3), fl(4) }; bool yawOn = a.size() > 5; float yaw = yawOn ? fl(5) : 0.f;
        return RunJob([=]() {
            DWORD u = FindUnitByRef(ref); if (!u || !Alive(u)) return StaleRef(ref);
            g_pinUnit = 0; memcpy(g_pinPos, p, 12); g_pinYaw = yaw; g_pinYawOn = yawOn; g_pinUnit = u; PinFrame();
            J j; j.bl("ok", true).str("unit", Hex(u)).str("class", ClassOf(D(u)).name).vec("pos", p).num("yaw", yaw); return j.done();
        });
    }
    if (c == "face") {
        if (a.size() < 2) return Err("face <yaw> [reset]");
        float yaw = fl(1); bool reset = Has(a, "reset");
        return RunJob([=]() {
            DWORD me = g_player; if (!Alive(me)) return Err("no player unit (not in gameplay)");
            float h = yaw * 0.5f * 0.01745329f; float q[4] = { 0, sinf(h), 0, cosf(h) }; Wr(me + U_QUAT, q, 16);
            if (reset) {
                DWORD pm = D(A_PLAYERS), cam = 0;
                for (int i = 0; pm && i < 16 && !cam; i++) { DWORD s = D(pm + 0x30 + i * 4); if (s && (B(s + 8) & 1)) cam = D(s + 0x164); }
                if (Alive(cam)) { typedef void(__fastcall *Reset_t)(DWORD, DWORD); ((Reset_t)0x006BBD20)(cam, 0); }
            }
            J j; j.bl("ok", true).num("yaw", yaw).bl("reset", reset); return j.done();
        });
    }
    if (c == "camreset") {
        // Mirror 2026-11-08: the game camera behind the player (uCamera::resetBehindPlayer 0x006BBD20 on the local slot's
        // camera unit +0x164, as LP1's event op 0x1E does): walks with W then go the way the player faces
        return RunJob([=]() {
            DWORD pm = D(A_PLAYERS), cam = 0;
            for (int i = 0; pm && i < 16 && !cam; i++) { DWORD s = D(pm + 0x30 + i * 4); if (s && (B(s + 8) & 1)) cam = D(s + 0x164); }
            if (!Alive(cam)) return Err("no player camera");
            typedef void(__fastcall *Reset_t)(DWORD, DWORD);
            ((Reset_t)0x006BBD20)(cam, 0);
            J j; j.bl("ok", true).str("camera", Hex(cam)); return j.done();
        });
    }
    if (c == "mission" && arg(1) == "clear") {
        // Mirror 2026-11-07: clear the mission the way LP1's own code does (boss deaths, uVitalSuit slots 494/495, ...):
        // sPlanetMain::requestMissionClear 0x006AB310 on the game-info object [0x00CD2EF4]; cInfoGame::checkMissionClear
        // 0x009A42E0 then sets mission [7] 0x1 itself and marks the clear, cMissionBase::play turns it into the result
        // (3 / 7 / 8 by the row kind) and the chapter runs the result screen and the flow on.
        return RunJob([=]() {
            DWORD gi = D(0x00CD2EF4);
            if (!gi) return Err("no game info object ([0x00CD2EF4] null): not in a mission");
            typedef void(__fastcall *Req_t)(DWORD, DWORD);
            ((Req_t)0x006AB310)(gi, 0);
            J j; j.bl("ok", true).str("info", Hex(gi)); J e; e.str("how", "requestMissionClear"); Event("lp1_clear_requested", e); return j.done();
        });
    }
    if (c == "mission" && arg(1) == "result") {
        int r = atoi(arg(2).c_str());
        return RunJob([=]() { DWORD m = g_mission; if (!m || !Readable_(m)) return Err("no cMissionBase seen"); DWORD old = D(m + 0x10); WD(m + 0x10, r); J j; j.bl("ok", true).num("old", old).num("new", r); return j.done(); });
    }
    if (c == "jump" || c == "key" || c == "hold" || c == "cam" || c == "wait" || c == "flowadv" || c == "poke") {
        std::string q; for (size_t i = 0; i < a.size(); i++) q += (i ? " " : "") + a[i];   // without --agent
        RefQueue((q + "\n").c_str());
        J j; j.bl("ok", true).str("queued", q); return j.done();
    }
    if (c == "ref") { std::string rest; for (size_t i = 1; i < a.size(); i++) rest += (i > 1 ? " " : "") + a[i]; RefQueue((rest + "\n").c_str()); J j; j.bl("ok", true).str("queued", rest); return j.done(); }
    return Err("unknown command '" + c + "' (help)");
}

// ------------------------------------------------------------------ pipe server
static DWORD WINAPI Client(LPVOID p)
{
    HANDLE h = (HANDLE)p;
    std::string buf; char b[4096]; DWORD n;
    for (;;) {
        if (!ReadFile(h, b, sizeof b, &n, 0) || !n) break;
        buf.append(b, n);
        size_t nl;
        while ((nl = buf.find('\n')) != std::string::npos) {
            std::string line = buf.substr(0, nl); buf.erase(0, nl + 1);
            std::string ans;
            try { ans = Command(line); } catch (...) { ans = Err("exception"); }
            ans += "\n";
            DWORD w; if (!WriteFile(h, ans.data(), (DWORD)ans.size(), &w, 0)) break;
        }
    }
    FlushFileBuffers(h); DisconnectNamedPipe(h); CloseHandle(h);
    return 0;
}
// Mirror 2026-11-07: FUN_009FA470 ("Steam object ready": [0x00D39924] + 0x3C) is read by the title menu
// (0x00997B70 via the log-on check) before steamInit 0x009FADA0 has made the object when the menu is driven early
// (a second LP1 copy loading at the same time: access violation at 0x009FA478). Without the object: "not ready".
typedef bool(__cdecl *SteamReady_t)(void);
static SteamReady_t oSteamReady;
static bool __cdecl hkSteamReady(void) { DWORD o = D(0x00D39924); if (!o) return false; return B(o + 0x3C) != 0; }
// Mirror 2026-11-07: one pipe per LP1 copy: \\.\pipe\lp1-door (game\LP1run) / \\.\pipe\lp1-door-<copy> (lp1inst.cpp)
const char *InstanceName();
static char g_pipe[128];
static const char *PipeName()
{
    if (!g_pipe[0]) {
        if (!_stricmp(InstanceName(), "LP1run")) strcpy(g_pipe, "\\\\.\\pipe\\lp1-door");
        else _snprintf(g_pipe, sizeof g_pipe, "\\\\.\\pipe\\lp1-door-%s", InstanceName());
    }
    return g_pipe;
}
static DWORD WINAPI PipeThread(LPVOID)
{
    PSECURITY_DESCRIPTOR sd = 0;
    ConvertStringSecurityDescriptorToSecurityDescriptorA("D:P(A;;GA;;;OW)(A;;GA;;;SY)", SDDL_REVISION_1, &sd, 0);
    SECURITY_ATTRIBUTES sa = { sizeof sa, sd, FALSE };
    for (;;) {
        HANDLE h = CreateNamedPipeA(PipeName(), PIPE_ACCESS_DUPLEX, PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
                                    PIPE_UNLIMITED_INSTANCES, 1 << 20, 1 << 16, 0, sd ? &sa : 0);
        if (h == INVALID_HANDLE_VALUE) { RefLog("door: CreateNamedPipe failed %lu", GetLastError()); Sleep(1000); continue; }
        if (ConnectNamedPipe(h, 0) || GetLastError() == ERROR_PIPE_CONNECTED) CloseHandle(CreateThread(0, 0, Client, h, 0, 0));
        else CloseHandle(h);
    }
}

void DoorInstall()
{
    g_t0 = Now();
    MH_CreateHook((void *)(UINT_PTR)F_FLOW_NEXT, (void *)hkFlowNext, (void **)&oFlowNext);
    MH_CreateHook((void *)(UINT_PTR)F_MISSION_UPDATE, (void *)hkMissionUpdate, (void **)&oMissionUpdate);
    MH_CreateHook((void *)(UINT_PTR)F_CHAPTER_UPDATE, (void *)hkChapterUpdate, (void **)&oChapterUpdate);
    MH_CreateHook((void *)(UINT_PTR)F_TARGET_INVALID, (void *)hkTargetInvalid, (void **)&oTargetInvalid);
    MH_CreateHook((void *)0x00690FC0, (void *)hkPlayBgm, (void **)&oPlayBgm);          // Mirror 2026-11-07
    MH_CreateHook((void *)0x00656630, (void *)hkActMessage, (void **)&oActMessage);
    MH_CreateHook((void *)0x0095C910, (void *)hkRadioVoice, (void **)&oRadioVoice);
    MH_CreateHook((void *)0x0068D650, (void *)hkSeByName, (void **)&oSeByName);
    MH_CreateHook((void *)0x009FA470, (void *)hkSteamReady, (void **)&oSteamReady);   // Mirror 2026-11-07
    MH_CreateHook((void *)0x00691110, (void *)hkBgmPlayRes, (void **)&oBgmPlayRes);   // Sound 2026-11-24: zone music
    MH_CreateHook((void *)0x0068FFA0, (void *)hkBgmSlotPlay, (void **)&oBgmSlotPlay);
    MH_CreateHook((void *)0x00691270, (void *)hkBgmFade, (void **)&oBgmFade);
    MH_CreateHook((void *)0x00691440, (void *)hkBgmLevel, (void **)&oBgmLevel);
    MH_CreateHook((void *)0x0047D020, (void *)hkSeReq, (void **)&oSeReq);
    MH_CreateHook((void *)0x0047D070, (void *)hkSeReq1, (void **)&oSeReq1);
    MH_CreateHook((void *)0x0047D0A0, (void *)hkSeReq2, (void **)&oSeReq2);
    MH_CreateHook((void *)0x00716950, (void *)hkDamageCore, (void **)&oDamageCore);   // Tough 2026-11-24: hitlog (RET 0x10)
    CloseHandle(CreateThread(0, 0, PipeThread, 0, 0, 0));
    RefLog("door: %s open (local only)", PipeName());
}
