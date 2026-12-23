// The "LP1 breakable" (Props2, 2026-11-08). See lp1_break.h and notes\lp1-missions.md "LP1 breakables (Props2)".
//
// LP2 pieces used (LP2DX11 addresses):
//   sPlanetUnit 0x018D0CD0: move line n = su + 0x20 + n * 0x18 (+0xC first unit, unit +0xC next); line 0x2A = shells.
//   cUnit +4 low 3 bits 1 / 2 = alive; +0x1C explicit type id (0x05A30000 = uShellA3, LP2's attack volume /
//   explosion, ctor 0x00E2BB50 -> 0x00E2B110: from +0x30, to +0x1430, attack data +0xD54, radius data +0x44).
//   uCharacter mActMode +0xB78 (1 = melee), mOldPos +0xC20; uShellBase mStartPos +0x13E0; uCoord mPos +0x30, quat +0x40.
//   Effects: getResource 0x0049FE10 (rEffectList DTI from the mov in 0x0067FA10, cache only 0x80), spawn
//   sPlanetEffectVFR 0x008424A0 (thiscall (mgr *(0x018DE7F0), efl, pos, rot, 0, 0.f); Kin2's lp1_akrid.cpp).
//   uOm862e: vfunc_53 0x00D56230 breaks on mission [4] bit userData[1]: FUN_00CDF6C0 (thiscall (14.0f, {3.6, 3.5, 3.4},
//   1), RET 0xC: the shake) + state +0x208C = 2 (vfunc_92 0x00D562D0 then makes the Havok body and the pieces).
#include "../lpc.h"
#include "../door/door_internal.h"
#include "../door/json.h"
#include "mission.h"
#include "lp1_doors.h"
#include "lp1_voice.h"
#include "lp1_break.h"
#include "lp1_crumble.h"   // Crumble 2026-11-24: LP1 break sequences
#include "lp1_ak10.h"      // Crumble2 2026-11-26: Lp1Ak10DataMask (the Green Eye's volumes)
#include "../lp2_locks.h"   // Hang 2026-11-25: Lp2LockSnap / Lp2LockFault
#include <cmath>
#include <cstdio>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <vector>

using door::Json;
namespace door { void ProbeEvent(const char* kind, const Json& data); }   // door/probe.cpp (Crumble2 2026-11-26)

namespace {

typedef unsigned char u8;
constexpr DWORD kPlanetUnit = 0x018D0CD0, kPlanetResource = 0x018D0CCC, kEffectMgr = 0x018DE7F0;
constexpr int kShellLine = 0x2A, kObjLine = 26;
constexpr uintptr_t kGetResource = 0x0049FE10, kEflGetDTI = 0x0067FA10, kSpawnFx = 0x008424A0, kRockShake = 0x00CDF6C0;
constexpr DWORD kTypeA3 = 0x05A30000, kTypeRock = 0x06862E00;
using GetResource_t = void*(__fastcall*)(void* self, void* edx, void* dti, const char* path, uint32_t flags);
using SpawnFx_t = u8*(__thiscall*)(void* mgr, void* efl, const float* pos, const float* rot, uint32_t p4, float loopFrame);
using RockShake_t = void(__thiscall*)(void* unit, float timer, const float* v, int flag);

template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
template <class T> bool Wr(void* p, const T& v) {
    __try { *(T*)p = v; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
u8* Ptr(DWORD a) { u8* p = nullptr; Rd((void*)a, &p); return p; }
bool Alive(u8* u) { unsigned f = 0; return u && Rd(u + 4, &f) && ((f & 7) == 1 || (f & 7) == 2); }
bool Pos(u8* u, int off, float* p) { return Rd(u + off, &p[0]) && Rd(u + off + 4, &p[1]) && Rd(u + off + 8, &p[2]) && std::isfinite(p[0]) && std::isfinite(p[1]) && std::isfinite(p[2]); }
u8* First(int line) { u8* su = Ptr(kPlanetUnit); u8* u = nullptr; if (su) Rd(su + 0x20 + line * 0x18 + 0xC, &u); return u; }

struct Obj {
    int n = 0, grp = -1;
    std::string cls, se, fx, why;
    float pos[3] = {}, bmin[3] = {}, bmax[3] = {}, mat[16] = {};
    float life = 0, lifeMax = 0;
    int flagKind = -1, flagNo = -1;
    float yaw = 0;       // Crumble 2026-11-24: ang= y (deg)
    int walkSlot = -1;   // its own walk collision slot (lp1_doors.py WALK_FROM_OBJA: s223's catwalks)
    bool zone = false;
    bool akridOnly = false;   // Crumble4 2026-11-28: uOm8637 bridges: only an Akrid's bit-31 hit shape breaks it (LP1)
    float zx0 = 0, zx1 = 0, zz0 = 0, zz1 = 0;
    // runtime
    bool broken = false;
    int hits = 0, bullets = 0, blasts = 0, melee = 0;
    std::set<unsigned> akridKeys;   // Crumble2 2026-11-26: LP1 hit ids that already hit it (Lp1BreakShape)
    double brokeAt = -1;
};
struct ShellSeen { float last[3] = {}, step[3] = {}; DWORD type = 0; int frame = 0; std::set<int> hit; };
struct Gone { float last[3] = {}; double at = 0; std::set<int> hit; };   // a projectile that crossed objects, then ended

std::recursive_mutex g_lock;
std::string g_stage;
std::vector<Obj> g_objs;
std::map<u8*, ShellSeen> g_shells;
std::vector<Gone> g_gone;
std::map<std::string, void*> g_fxRes;
std::vector<std::string> g_events;
int g_on = -1, g_bullet = 10, g_blast = 300, g_meleeDmg = 50, g_rockNear = 1, g_log = 1, g_fxOn = 1;
int g_frames = 0, g_rocks = 0, g_totalHits = 0;
// Crumble4 / Crumble5 2026-11-28: s223's NEVEC structures take no damage from shots, grenades or melee. LP1 (game\LP1o
// hitlogs, 1300+ damage calls): a uOm8604 / uOm8606 / uOm8637 is only ever hit by attack data whose target word has
// 0x10 (0 damage) or 0x80000010 (the Green Eye's foot shapes: the damage); the squad's 100+ bullets (0x1) never
// registered on one, and LP1's grenade (uShellEffectA3 1300, target 0x4) and shotgun (0x1) carry neither bit.
// [LP1Test] BreakStructureWeapons=0 (1 = Props2's 10 per bullet / 300 per blast / 50 per melee).
int g_structWeapons = 0;
long g_knockIgnored = 0;   // Crumble6 2026-11-29: knock-only volumes (attack data damage 0) seen and ignored
int g_knockRule = 1;       // [LP1Test] BreakKnockVolumes=0 (1 = the old rule: every uShellA3 is a blast)
long g_ak10Ignored = 0, g_footHits = 0;   // Crumble2 2026-11-26: Green Eye volumes without LP1's structure bit / foot shape hits
double g_now = 0, g_loadAt = -1;
int g_meleeKey = -1;

void Event(const char* fmt, ...) {
    char b[512];
    va_list ap;
    va_start(ap, fmt);
    _vsnprintf_s(b, _TRUNCATE, fmt, ap);
    va_end(ap);
    if (g_log) Log("lp1 break: %s", b);
    Lp1MissionLog("break: %s", b);
    g_events.push_back(b);
    if (g_events.size() > 40) g_events.erase(g_events.begin());
}

void ReadIni() {
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    g_on = GetPrivateProfileIntW(L"LP1Test", L"Breakables", 1, ini.c_str());
    g_bullet = GetPrivateProfileIntW(L"LP1Test", L"BreakBullet", 10, ini.c_str());
    g_blast = GetPrivateProfileIntW(L"LP1Test", L"BreakExplosion", 300, ini.c_str());
    g_meleeDmg = GetPrivateProfileIntW(L"LP1Test", L"BreakMelee", 50, ini.c_str());
    g_rockNear = GetPrivateProfileIntW(L"LP1Test", L"BreakRockNear", 1, ini.c_str());
    g_log = GetPrivateProfileIntW(L"LP1Test", L"BreakLog", 1, ini.c_str());
    g_fxOn = GetPrivateProfileIntW(L"LP1Test", L"BreakFx", 1, ini.c_str());
    g_structWeapons = GetPrivateProfileIntW(L"LP1Test", L"BreakStructureWeapons", 0, ini.c_str());   // Crumble4 / Crumble5
    g_knockRule = GetPrivateProfileIntW(L"LP1Test", L"BreakKnockVolumes", 0, ini.c_str()) ? 0 : 1;   // Crumble6 2026-11-29
}

// ---------------------------------------------------------------- table (the doors.txt lines with breakable=1)
void LoadTable(const std::string& stage) {
    g_objs.clear();
    std::wstring file = g_gameDir + L"\\nativePC\\lpc\\" + std::wstring(stage.begin(), stage.end()) + L"\\doors.txt";
    FILE* f = _wfopen(file.c_str(), L"rb");
    if (!f) return;
    char line[2048];
    while (fgets(line, sizeof(line), f)) {
        std::string s(line);
        while (!s.empty() && (s.back() == '\r' || s.back() == '\n')) s.pop_back();
        if (s.compare(0, 5, "door ")) continue;
        Obj o;
        o.n = atoi(s.c_str() + 5);
        bool breakable = false, haveMat = false;
        size_t a = 5;
        while (a < s.size()) {
            size_t b = s.find(' ', a);
            if (b == std::string::npos) b = s.size();
            std::string tok = s.substr(a, b - a);
            a = b + 1;
            size_t eq = tok.find('=');
            if (eq == std::string::npos) continue;
            std::string k = tok.substr(0, eq), v = tok.substr(eq + 1);
            if (k == "cls") o.cls = v;
            else if (k == "breakable") breakable = atoi(v.c_str()) != 0;
            else if (k == "life") o.life = o.lifeMax = (float)atof(v.c_str());
            else if (k == "grp") o.grp = atoi(v.c_str());
            else if (k == "walkslot") o.walkSlot = atoi(v.c_str());
            else if (k == "se") o.se = v;
            else if (k == "fx") o.fx = v;
            else if (k == "breakflag") sscanf_s(v.c_str(), "%d:%d", &o.flagKind, &o.flagNo);
            else if (k == "breakzone") o.zone = sscanf_s(v.c_str(), "%f,%f,%f,%f", &o.zx0, &o.zx1, &o.zz0, &o.zz1) == 4;
            else if (k == "pos") sscanf_s(v.c_str(), "%f,%f,%f", &o.pos[0], &o.pos[1], &o.pos[2]);
            else if (k == "ang") { float t[3] = {}; if (sscanf_s(v.c_str(), "%f,%f,%f", &t[0], &t[1], &t[2]) == 3) o.yaw = t[1]; }   // Crumble 2026-11-24
            else if (k == "box") {
                float t[6];
                if (sscanf_s(v.c_str(), "%f,%f,%f,%f,%f,%f", &t[0], &t[1], &t[2], &t[3], &t[4], &t[5]) == 6) {
                    memcpy(o.bmin, t, 12); memcpy(o.bmax, t + 3, 12);
                }
            } else if (k == "mat") {
                float t[12];
                if (sscanf_s(v.c_str(), "%f,%f,%f,%f,%f,%f,%f,%f,%f,%f,%f,%f", &t[0], &t[1], &t[2], &t[3], &t[4], &t[5], &t[6],
                             &t[7], &t[8], &t[9], &t[10], &t[11]) == 12) { memcpy(o.mat, t, 48); haveMat = true; }
            }
        }
        o.mat[12] = o.pos[0]; o.mat[13] = o.pos[1]; o.mat[14] = o.pos[2]; o.mat[15] = 1.f;
        // Crumble4 2026-11-28 (Chris: "bridges aren't breaking apart when Green Eye is in contact"): LP1's uOm8637 has life 1;
        // the group-100 Green Eye's shape 0x3E (entry 8 / 6, target bit 31) kills it (game\LP1o: +64.6 / +85.1 s after its
        // wake, then action 4, sinking, removed 6.7 s later); other hits only wobble it (vfunc_62). 13/24 still collapses it.
        if (o.cls == "uOm8637") { o.akridOnly = true; if (o.lifeMax <= 0) o.life = o.lifeMax = 1.f; }
        if (o.cls == "uOm8604" && !g_structWeapons) o.akridOnly = true;   // Crumble5: weapons don't hurt them (above)
        if (breakable && haveMat && o.n > 0) g_objs.push_back(o);
    }
    fclose(f);
    if (!g_objs.empty()) Event("%s: %zu LP1 breakables (lpc\\%s\\doors.txt breakable=1)", stage.c_str(), g_objs.size(), stage.c_str());
}

// ---------------------------------------------------------------- geometry (row-vector matrices, as lp1_doors.cpp)
void ToLocal(const float* m, const float p[3], float l[3]) {
    float d[3] = {p[0] - m[12], p[1] - m[13], p[2] - m[14]};
    for (int r = 0; r < 3; r++) {
        const float* a = m + 4 * r;
        float len2 = a[0] * a[0] + a[1] * a[1] + a[2] * a[2];
        l[r] = len2 > 0 ? (d[0] * a[0] + d[1] * a[1] + d[2] * a[2]) / len2 : 0.f;
    }
}
void ToWorld(const float* m, const float l[3], float p[3]) {
    for (int c = 0; c < 3; c++) p[c] = l[0] * m[c] + l[1] * m[4 + c] + l[2] * m[8 + c] + m[12 + c];
}
// the segment p0 -> p1 (world) crosses the object's box (grown by pad cm): slab test in model space
bool SegHits(const Obj& o, const float p0[3], const float p1[3], float pad) {
    float a[3], b[3];
    ToLocal(o.mat, p0, a);
    ToLocal(o.mat, p1, b);
    float t0 = 0.f, t1 = 1.f;
    for (int i = 0; i < 3; i++) {
        float lo = o.bmin[i] - pad, hi = o.bmax[i] + pad, d = b[i] - a[i];
        if (fabsf(d) < 1e-6f) { if (a[i] < lo || a[i] > hi) return false; continue; }
        float u0 = (lo - a[i]) / d, u1 = (hi - a[i]) / d;
        if (u0 > u1) { float t = u0; u0 = u1; u1 = t; }
        if (u0 > t0) t0 = u0;
        if (u1 < t1) t1 = u1;
        if (t0 > t1) return false;
    }
    return true;
}
float BoxDist(const Obj& o, const float p[3]) {
    float l[3];
    ToLocal(o.mat, p, l);
    float s = 0.f;
    for (int i = 0; i < 3; i++) {
        float d = l[i] < o.bmin[i] ? o.bmin[i] - l[i] : l[i] > o.bmax[i] ? l[i] - o.bmax[i] : 0.f;
        s += d * d;
    }
    return sqrtf(s);
}
void Centre(const Obj& o, float w[3]) {
    float c[3] = {(o.bmin[0] + o.bmax[0]) * 0.5f, (o.bmin[1] + o.bmax[1]) * 0.5f, (o.bmin[2] + o.bmax[2]) * 0.5f};
    ToWorld(o.mat, c, w);
}

// ---------------------------------------------------------------- walk collision of an object (s223's catwalks)
// The ScrList row (mType 2, slot n) registered it; its id is g_sScrEditData (0x01852DDC) +0x1CC0 + n * 4 (-1 = none);
// sCollision 0x004C0AB0 (thiscall (id, enable), RET 8) on g_sPlanetCollision (0x018DE7E4) switches it, as
// aArea_5_04::vfunc_07 0x00890270 does with its own slots.
using SetSlot_t = unsigned(__fastcall*)(void* col, void* edx, unsigned id, int enable);
bool WalkSlot(int slot, bool on, int* idOut) {
    if (slot < 0 || slot > 15) return false;
    u8* sed = Ptr(0x01852DDC);
    u8* col = Ptr(0x018DE7E4);
    int id = -1;
    if (!sed || !col || !Rd(sed + 0x1CC0 + slot * 4, &id) || id == -1) return false;
    if (idOut) *idOut = id;
    Lp2LockSnap lp2snap213;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try { ((SetSlot_t)0x004C0AB0)(col, nullptr, (unsigned)id, on ? 1 : 0); return true; }
    __except (Lp2LockFault(GetExceptionCode(), lp2snap213, "lp1_break.cpp:213")) { return false; }
}

// ---------------------------------------------------------------- break
void* FxRes(const std::string& path) {
    auto it = g_fxRes.find(path);
    if (it != g_fxRes.end()) return it->second;
    void* dti = nullptr;
    __try { const u8* q = (const u8*)kEflGetDTI; dti = q[0] == 0xB8 ? *(void**)(q + 1) : nullptr; } __except (EXCEPTION_EXECUTE_HANDLER) { dti = nullptr; }
    u8* mgr = Ptr(kPlanetResource);
    void* r = nullptr;
    if (dti && mgr) {
        __try { r = ((GetResource_t)kGetResource)(mgr, nullptr, dti, path.c_str(), 0x80); }   // cache only: resident (aPowerOn)
        __except (EXCEPTION_EXECUTE_HANDLER) { r = nullptr; }
    }
    g_fxRes[path] = r;   // the reference stays with LP2's resident cache (as lp1_akrid.cpp's glow)
    return r;
}
bool SpawnFx(const std::string& path, const float p[3]) {
    if (path.empty()) return false;
    void* res = FxRes(path);
    u8* mgr = Ptr(kEffectMgr);
    if (!res || !mgr) return false;
    float pos[4] = {p[0], p[1], p[2], 0}, rot[4] = {0, 0, 0, 0};
    u8* fx = nullptr;
    Lp2LockSnap lp2snap239;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try { fx = ((SpawnFx_t)kSpawnFx)(mgr, res, pos, rot, 0, 0.f); } __except (Lp2LockFault(GetExceptionCode(), lp2snap239, "lp1_break.cpp:239")) { fx = nullptr; }
    return fx != nullptr;
}

void Break(Obj& o, const char* why, bool quiet = false) {
    if (o.broken) return;
    o.broken = true;
    o.brokeAt = g_now;
    float c[3];
    Centre(o, c);
    bool se = false, fx = false;
    if (!o.se.empty() && !quiet) {
        std::string bank = o.se, req = "12";
        size_t colon = bank.find(':');
        if (colon != std::string::npos) { req = bank.substr(colon + 1); bank = bank.substr(0, colon); }
        // Map223 2026-12-02: LP1 plays these at the object (OM_8604 / 863F / 8637, MissionDiff "LP1 positional, ours
        // 2D"): the positional bank of lp1_se3d.py at the object's centre; the 2D cue when that bank isn't there
        bool Lp1ObjSfxPlay3d(const char* name, int req, const float* pos);   // lp1_objsfx.cpp
        se = Lp1ObjSfxPlay3d((bank + "P").c_str(), atoi(req.c_str()), c) || Lp1AudioCue(("se " + bank + " " + req).c_str());
    }
    // Crumble 2026-11-24: LP1's own break (pieces flying as recorded in LP1, LP1's effects) when lp1_crumble has a
    // sequence for this door; it hides the door itself at LP1's removal time
    bool seq = Lp1CrumbleBreak(o.n, o.cls.c_str(), o.pos, o.yaw, quiet);
    fx = g_fxOn && !quiet && !seq ? SpawnFx(o.fx, c) : false;
    std::string res, err;
    bool hidden = seq ? false : Lp1DoorCommandNow(o.n, "open", &res, &err);
    if (seq) err = "LP1 break sequence playing (lp1_crumble)";
    if (o.walkSlot >= 0) {   // the catwalk you stood on is gone: its walk collision too
        int id = -1;
        bool w = WalkSlot(o.walkSlot, false, &id);
        Event("door %d: walk collision slot %d (id %d) %s", o.n, o.walkSlot, id, w ? "off" : "NOT switched (no id)");
    }
    // Crumble2 2026-11-26: the stand-in is not an LP2 unit of LP1's class, so the door's unit scan never sees this
    // break; LP1's door logs a breakable with a life as unit_killed (its class, its position) -> the same event here
    if (o.lifeMax > 0 && !quiet && (o.cls != "uOm8637" || o.life <= 0)) {   // a bridge's 13/24 collapse is no kill in LP1
        Json j = Json::Object();
        j["ref"] = "door" + std::to_string(o.n);
        j["class"] = o.cls;
        j["k"] = "O";
        Json p = Json::Array();
        for (int i = 0; i < 3; i++) p.push(Json(floorf(o.pos[i] * 10.f + 0.5f) / 10.f));
        j["pos"] = p;
        if (o.grp >= 0) j["group"] = o.grp;
        j["standin"] = true;
        door::ProbeEvent("unit_killed", j);
    }
    Event("door %d (%s) BROKEN: %s; life %.0f / %.0f after %d hit(s) (%d bullet, %d blast, %d melee); SE %s %s, effect %s %s; %s",
          o.n, o.cls.c_str(), why, o.life, o.lifeMax, o.hits, o.bullets, o.blasts, o.melee, o.se.empty() ? "-" : o.se.c_str(),
          se ? "played" : "not played", o.fx.empty() ? "-" : o.fx.c_str(), fx ? "spawned" : "not spawned",
          hidden ? "hidden, no collision" : ("not hidden: " + err).c_str());
}

void Damage(Obj& o, float dmg, const char* what, int kind) {
    if (o.broken || o.lifeMax <= 0) return;
    if (o.akridOnly && kind != 3) return;   // Crumble4: shots / blasts / melee only wobble a bridge in LP1
    o.hits++;
    g_totalHits++;
    if (kind == 0) o.bullets++; else if (kind == 1) o.blasts++; else o.melee++;   // 2 your melee, 3 an Akrid's hit shape
    o.life -= dmg;
    if (o.hits <= 3 || (o.hits % 25) == 0 || o.life <= 0)
        Event("door %d (%s) hit by %s: -%.0f, life %.0f / %.0f", o.n, o.cls.c_str(), what, dmg, o.life, o.lifeMax);
    if (o.life <= 0) { o.life = 0; Break(o, "its life ran out (LP1: die act -> slot 63)"); }
}

// Break1 2026-12-09: LP1's damage info for the object (+0x10EC: +0x00 direction, +0x10 position, +0x44 kind): the
// point of a..b nearest the box and the hit's direction (a -> b; a blast: from its point towards the object, flat).
// lp1_crumble_live pushes s104's panel body along it (uOm8653::vfunc_63 0x008E2B20).
void HitInfo(const Obj& o, const float a[3], const float b[3], bool blast) {
    float best[3] = {a[0], a[1], a[2]}, bd = 1e30f;
    for (int k = 0; k <= 8; k++) {
        float q[3] = {a[0] + (b[0] - a[0]) * k / 8.f, a[1] + (b[1] - a[1]) * k / 8.f, a[2] + (b[2] - a[2]) * k / 8.f};
        float dd = BoxDist(o, q);
        if (dd < bd) { bd = dd; memcpy(best, q, 12); }
    }
    float d[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]};
    if (blast) { d[0] = o.pos[0] - best[0]; d[1] = 0.f; d[2] = o.pos[2] - best[2]; }
    float l = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    if (l < 1e-3f) { Lp1CrumbleHitAt(o.n, best, nullptr, blast); return; }
    d[0] /= l; d[1] /= l; d[2] /= l;
    Lp1CrumbleHitAt(o.n, best, d, blast);
}

// ---------------------------------------------------------------- hits
void Shells() {
    for (size_t i = 0; i < g_gone.size();) { if (g_now - g_gone[i].at > 1.0) g_gone.erase(g_gone.begin() + i); else i++; }
    for (auto& kv : g_shells) kv.second.frame = -kv.second.frame - 1;   // mark unseen (negative), restored when seen
    std::vector<u8*> freshA3;
    u8* u = First(kShellLine);
    for (int guard = 0; u && guard < 4096; guard++) {
        u8* next = nullptr;
        Rd(u + 0xC, &next);
        if (Alive(u)) {
            DWORD type = 0;
            Rd(u + 0x1C, &type);
            float p[3];
            if (Pos(u, 0x30, p)) {
                bool fresh = g_shells.find(u) == g_shells.end();
                ShellSeen& s = g_shells[u];
                if (!fresh && s.type != type) { s = ShellSeen(); fresh = true; }   // the slot holds a new shell
                s.type = type;
                s.frame = g_frames;
                if ((type & 0xFFFF0000) == kTypeA3) {
                    // explosion / attack volume: once per object, anything of the box inside the radius of from..to
                    float to[3], r = 300.f;
                    u8* data = nullptr;
                    if (!Pos(u, 0x1430, to)) memcpy(to, p, 12);
                    if (Rd(u + 0xD54, &data) && data) { float rr = 0; if (Rd(data + 0x44, &rr) && rr > 1.f && rr < 5000.f) r = rr; }
                    // Crumble2 2026-11-26: the Green Eye's own volumes (body contact, lunge, stomp, catwalk hits) carry LP1's
                    // target word; LP1 gives a uOm8604 damage only from entries with bit 31 (none of these: target 1 / 0x10),
                    // its foot shapes do that (Lp1BreakShape)
                    unsigned ak10Mask = 0;
                    // Crumble6 2026-11-29: a knock-only volume (attack data damage 0: the roof Akrid's landing, r 28.6 m, the
                    // Akrids' attack volumes, LP1 target 0x10) does no damage to an object in LP1 (hitlog: uOm8653 / 860e /
                    // 8601 / 8613 got 0 from each); it only knocks them. Ours gave every uShellA3 BreakExplosion: the landing
                    // took 300 off both s104 panels, a uAk09's volume the rest (both broken in every tour, LP1 never).
                    // Shell data (+0xD54; 0x00F9E9C0 copies it into the hit's attack data): +0x00 f32 damage, +0x18 kind,
                    // +0x28 target word.
                    float admg = -1.f;
                    unsigned atgt = 0;
                    bool knock = g_knockRule && data && Rd(data, &admg) && admg == 0.f;
                    if (data) Rd(data + 0x28, &atgt);
                    if (knock) {
                        if (fresh) g_knockIgnored++;
                        memcpy(s.last, p, 12);
                        u = next;
                        continue;
                    }
                    if (data && Lp1Ak10DataMask(data, &ak10Mask) && !(ak10Mask & 0x80000000u)) {
                        if (fresh) g_ak10Ignored++;
                        memcpy(s.last, p, 12);
                        u = next;
                        continue;
                    }
                    if (fresh) freshA3.push_back(u);   // matched with projectiles that ended this frame, below
                    for (auto& o : g_objs) {
                        if (o.broken || o.lifeMax <= 0 || s.hit.count(o.n)) continue;
                        float best = 1e30f;
                        for (int k = 0; k <= 4; k++) {
                            float q[3] = {p[0] + (to[0] - p[0]) * k / 4.f, p[1] + (to[1] - p[1]) * k / 4.f, p[2] + (to[2] - p[2]) * k / 4.f};
                            float d = BoxDist(o, q);
                            if (d < best) best = d;
                        }
                        if (best <= r) {
                            s.hit.insert(o.n);
                            char w[96];
                            _snprintf_s(w, _TRUNCATE, "an explosion (uShellA3, radius %.0f cm, %.0f cm from the box; data damage %.0f, target 0x%X)", r, best, admg, atgt);
                            HitInfo(o, p, to, true);   // Break1
                            Damage(o, (float)g_blast, w, 1);
                        }
                    }
                } else {
                    float from[3];
                    if (fresh) { if (!Pos(u, 0x13E0, from)) memcpy(from, p, 12); }   // uShellBase mStartPos
                    else memcpy(from, s.last, 12);
                    float st[3] = {p[0] - from[0], p[1] - from[1], p[2] - from[2]};
                    if (st[0] * st[0] + st[1] * st[1] + st[2] * st[2] > 1.f) memcpy(s.step, st, 12);
                    for (auto& o : g_objs) {
                        if (o.broken || o.lifeMax <= 0 || s.hit.count(o.n)) continue;
                        if (SegHits(o, from, p, 5.f)) {
                            s.hit.insert(o.n);
                            char w[64];
                            _snprintf_s(w, _TRUNCATE, "a shot (shell type 0x%08lX)", type);
                            HitInfo(o, from, p, false);   // Break1
                            Damage(o, (float)g_bullet, w, 0);
                        }
                    }
                }
                memcpy(s.last, p, 12);
            }
        }
        u = next;
    }
    // shells gone since the last frame: the step they died on (a bullet hits the wall behind the door in one step)
    for (auto it = g_shells.begin(); it != g_shells.end();) {
        ShellSeen& s = it->second;
        if (s.frame >= 0) { ++it; continue; }
        if ((s.type & 0xFFFF0000) != kTypeA3) {
            float end[3] = {s.last[0] + s.step[0], s.last[1] + s.step[1], s.last[2] + s.step[2]};
            for (auto& o : g_objs) {
                if (o.broken || o.lifeMax <= 0 || s.hit.count(o.n)) continue;
                if (SegHits(o, s.last, end, 5.f)) {
                    char w[64];
                    _snprintf_s(w, _TRUNCATE, "a shot's last step (shell type 0x%08lX)", s.type);
                    HitInfo(o, s.last, end, false);   // Break1
                    Damage(o, (float)g_bullet, w, 0);
                    s.hit.insert(o.n);
                }
            }
            if (!s.hit.empty()) {
                Gone g;
                memcpy(g.last, end, 12);
                g.at = g_now;
                g.hit = s.hit;
                g_gone.push_back(g);
            }
        }
        it = g_shells.erase(it);
    }
    // a rocket / grenade that flew through an object (our stand-ins have no collision) and blew up behind it: in LP1 it
    // would have exploded on the object, so the objects it crossed take the blast
    for (u8* a3 : freshA3) {
        auto sit = g_shells.find(a3);
        if (sit == g_shells.end()) continue;
        ShellSeen& s = sit->second;
        for (auto& g : g_gone) {
            float dx = g.last[0] - s.last[0], dy = g.last[1] - s.last[1], dz = g.last[2] - s.last[2];
            if (g_now - g.at > 0.5 || dx * dx + dy * dy + dz * dz > 1500.f * 1500.f) continue;
            for (auto& o : g_objs) {
                if (o.broken || o.lifeMax <= 0 || !g.hit.count(o.n) || s.hit.count(o.n)) continue;
                s.hit.insert(o.n);
                HitInfo(o, g.last, s.last, true);   // Break1
                Damage(o, (float)g_blast, "an explosive shot that went through it (it explodes on the object in LP1)", 1);
            }
            g.hit.clear();
        }
    }
}

void Melee(u8* me) {
    u8 mode = 0, step = 0;
    if (!Rd(me + 0xB78, &mode) || !Rd(me + 0xB79, &step)) return;
    int key = mode == 1 ? step : -1;
    if (key == g_meleeKey) return;
    g_meleeKey = key;
    if (key < 0) return;
    float p[3], q[4] = {0, 0, 0, 1};
    if (!Pos(me, 0x30, p)) return;
    for (int i = 0; i < 4; i++) Rd(me + 0x40 + i * 4, &q[i]);
    float fx = 2.f * (q[0] * q[2] + q[3] * q[1]), fz = 1.f - 2.f * (q[0] * q[0] + q[1] * q[1]);
    float len = sqrtf(fx * fx + fz * fz);
    if (len < 1e-3f) return;
    float c[3] = {p[0] + fx / len * 120.f, p[1] + 100.f, p[2] + fz / len * 120.f};
    for (auto& o : g_objs) {
        if (o.broken || o.lifeMax <= 0) continue;
        if (BoxDist(o, c) <= 180.f) {
            float a[3] = {p[0], c[1], p[2]};
            HitInfo(o, a, c, false);   // Break1: along your facing
            Damage(o, (float)g_meleeDmg, "your melee", 2);
        }
    }
}

void Rules(u8* me) {
    float p[3];
    bool havePos = me && Pos(me, 0x30, p);
    for (auto& o : g_objs) {
        if (o.broken) continue;
        if (o.flagKind >= 0 && Lp1MissionTest(o.flagKind, o.flagNo)) {
            char w[96];
            // already set when the stage loads (a checkpoint after the collapse): gone at once, no sound / effect
            bool atLoad = g_now - g_loadAt < 3.0;   // LP1's stage-start event script sets it in the first frames (s223 13/24 on a restart past h31)
            _snprintf_s(w, _TRUNCATE, "its LP1 flag %d/%d is set%s", o.flagKind, o.flagNo, atLoad ? " (already at the stage load: quiet)" : "");
            Break(o, w, atLoad);
        } else if (o.zone && havePos && p[0] > o.zx0 && p[0] < o.zx1 && p[2] > o.zz0 && p[2] < o.zz1) {
            Break(o, "you stand in its LP1 zone (uOm8604 checkBreak 0x008A4490)");
        }
    }
}

// LP1 0x008DD3F0: a uOm862e still in state 0 breaks when your controlled unit is within 3 m. LP2's 0x00D56230 has only
// the flag rule; we do the rest LP2's own way (its shake call + state 2).
void Rocks(u8* me) {
    if (!g_rockNear || !me) return;
    float p[3];
    if (!Pos(me, 0x30, p)) return;
    u8* u = First(kObjLine);
    for (int guard = 0; u && guard < 4096; guard++) {
        u8* next = nullptr;
        Rd(u + 0xC, &next);
        DWORD type = 0;
        int state = -1;
        float q[3];
        if (Alive(u) && Rd(u + 0x1C, &type) && (type & 0xFFFFFF00) == kTypeRock && Rd(u + 0x208C, &state) && state == 0 && Pos(u, 0x30, q)) {
            float d = sqrtf((q[0] - p[0]) * (q[0] - p[0]) + (q[1] - p[1]) * (q[1] - p[1]) + (q[2] - p[2]) * (q[2] - p[2]));
            if (d < 300.f) {
                const float v[3] = {3.6f, 3.5f, 3.4f};
                bool ok = true;
                Lp2LockSnap lp2snap446;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
                __try { ((RockShake_t)kRockShake)(u, 14.f, v, 1); } __except (Lp2LockFault(GetExceptionCode(), lp2snap446, "lp1_break.cpp:446")) { ok = false; }
                if (ok) Wr(u + 0x208C, 2);
                g_rocks++;
                Event("uOm862e %p at %.0f %.0f %.0f: you came within 3 m (%.0f cm): breaks (LP1 0x008DD3F0)%s", u, q[0], q[1], q[2], d, ok ? "" : " - shake call faulted");
            }
        }
        u = next;
    }
}

// ---------------------------------------------------------------- hook
void OnLoad(const char* stage) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    if (g_on < 0) ReadIni();
    g_stage = stage ? stage : "";
    g_shells.clear();
    g_meleeKey = -1;
    g_loadAt = -1;
    if (!g_on) { g_objs.clear(); return; }
    LoadTable(g_stage);
}
void OnFrame(const char* stage, double now, float) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    if (!g_on || g_stage != (stage ? stage : "")) return;
    g_frames++;
    g_now = now;
    if (g_loadAt < 0) g_loadAt = now;
    u8* me = (u8*)Lp1MissionPlayer();
    if (!g_objs.empty()) {
        Shells();
        if (me) Melee(me);
        Rules(me);
    }
    if ((g_frames & 3) == 0) Rocks(me);
}
void OnUnload(const char*) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    g_objs.clear();
    g_shells.clear();
    g_gone.clear();
    g_fxRes.clear();
    g_stage.clear();
}
const Lp1StageHook kHook = {"break", nullptr, OnLoad, OnFrame, nullptr, OnUnload};

// Pipe thread. Our lock is held only while copying our own state: the game thread runs our OnFrame inside the
// mission runtime's lock, and Lp1DoorsJson takes the mission lock (Lp1MissionTest); holding ours around it deadlocked
// the game (LP2y 15:23: a 'mission break' read right after a break).
Json StatusJson() {
    Json j = Json::Object();
    std::vector<Obj> objs;
    std::vector<std::string> events;
    std::string stage;
    {
        std::lock_guard<std::recursive_mutex> l(g_lock);
        j["ok"] = true;
        j["on"] = g_on > 0;
        j["stage"] = g_stage;
        j["bullet"] = g_bullet; j["explosion"] = g_blast; j["melee"] = g_meleeDmg;
        j["hits"] = g_totalHits;
        j["rocks_broken_near"] = g_rocks;
        j["knock_volumes_ignored"] = (double)g_knockIgnored;   // Crumble6: attack data damage 0 (LP1: knocks, no damage)
        j["ak10_volumes_ignored"] = (double)g_ak10Ignored;   // Crumble2: Green Eye volumes without LP1's structure bit
        j["ak10_foot_hits"] = (double)g_footHits;          // Crumble2: its foot shapes that hit a structure
        j["shells_tracked"] = (double)g_shells.size();
        objs = g_objs;
        events = g_events;
        stage = g_stage;
    }
    // every LP1 door / prop of the stage (Hatch's table) with its LP1 class and group: compare.py counts the drawn
    // ones as LP1 units (our stand-ins are uScr units, not LP1's classes)
    std::map<int, const Obj*> mine;
    for (auto& o : objs) mine[o.n] = &o;
    // Our own read of doors.txt, not Lp1DoorsJson: that one holds the doors lock while it calls Lp1MissionTest (the
    // mission lock), and the game thread runs the doors' OnFrame (doors lock) inside the mission lock: called every
    // compare snapshot from this pipe thread it deadlocked the game (LP2y 16:20). Lp1DoorIsOpen takes the doors lock only.
    struct Line { int n = 0, grp = 0; std::string cls, kind; float pos[3] = {}; };
    std::vector<Line> rows;
    {
        std::wstring file = g_gameDir + L"\\nativePC\\lpc\\" + std::wstring(stage.begin(), stage.end()) + L"\\doors.txt";
        FILE* f = stage.empty() ? nullptr : _wfopen(file.c_str(), L"rb");
        char line[2048];
        while (f && fgets(line, sizeof(line), f)) {
            if (strncmp(line, "door ", 5)) continue;
            Line r;
            r.n = atoi(line + 5);
            char b[64] = {};
            if (const char* g = strstr(line, " grp=")) r.grp = atoi(g + 5);
            if (const char* c = strstr(line, " cls=")) { sscanf_s(c + 5, "%63s", b, (unsigned)sizeof(b)); r.cls = b; }
            if (const char* k = strstr(line, " kind=")) { sscanf_s(k + 6, "%63s", b, (unsigned)sizeof(b)); r.kind = b; }
            if (const char* q = strstr(line, " pos=")) sscanf_s(q + 5, "%f,%f,%f", &r.pos[0], &r.pos[1], &r.pos[2]);
            rows.push_back(r);
        }
        if (f) fclose(f);
    }
    Json a = Json::Array();
    {
        for (auto& r : rows) {
            Json e = Json::Object();
            int n = r.n;
            e["n"] = n;
            e["cls"] = r.cls;
            e["kind"] = r.kind;
            Json pos = Json::Array(); for (float v : r.pos) pos.push(v); e["pos"] = pos;
            e["group"] = r.grp;
            e["drawn"] = !Lp1DoorIsOpen(n);   // placed and not opened / broken (a door whose model failed counts too)
            auto it = mine.find(n);
            e["breakable"] = it != mine.end();
            // LP1 still has the unit while a door stands open; only a broken breakable is gone (compare.py counts this)
            e["present"] = it == mine.end() || !it->second->broken;
            if (it != mine.end()) {
                const Obj& o = *it->second;
                e["life"] = o.life; e["lifeMax"] = o.lifeMax; e["broken"] = o.broken; e["hits"] = o.hits;
                e["bullets"] = o.bullets; e["blasts"] = o.blasts; e["melee_hits"] = o.melee;
                if (o.flagKind >= 0) { char b[16]; _snprintf_s(b, _TRUNCATE, "%d:%d", o.flagKind, o.flagNo); e["breakflag"] = b; }
                if (o.zone) e["breakzone"] = true;
                if (o.walkSlot >= 0) e["walkslot"] = o.walkSlot;
                if (!o.se.empty()) e["se"] = o.se;
                if (!o.fx.empty()) e["fx"] = o.fx;
            }
            a.push(e);
        }
    }
    j["objects"] = a;
    Json ev = Json::Array();
    for (auto& e : events) ev.push(Json(e));
    j["events"] = ev;
    return j;
}

}  // namespace

bool Lp1WalkSlot(int slot, bool on, int* id) { return WalkSlot(slot, on, id); }   // Roar4 2026-12-22 (lp1_final.cpp: s111's dome hull)

// Props2 2026-11-08: lpc\<stage>\doors\redirect_doors.txt (lp1_doors.py: the props' own collision files, s223's catwalks) for
// Lp1MissionPrefix: in front of the stage's tables, so the pipeline's env tables can't drop it. "" = none.
std::string Lp1BreakPrefix(const std::string& stage) {
    std::string rel = "lpc\\" + stage + "\\doors\\redirect_doors.txt";
    std::wstring w(rel.begin(), rel.end());
    if (GetFileAttributesW((g_gameDir + L"\\nativePC\\" + w).c_str()) == INVALID_FILE_ATTRIBUTES) return "";
    Log("lp1 break: %s goes in front of the %s tables", rel.c_str(), stage.c_str());
    return rel;
}

// Crumble2 2026-11-26: an LP1 hit shape of an Akrid (the Green Eye's foot shapes, lp1_ak10.cpp FootShapes) armed this
// frame: capsule a..b (a == b: sphere) of radius r (cm) against every breakable's box. LP1 (uOm8604 via damageCore
// 0x00716950): damage only when the attack entry's target word has bit 31, once per hit id (key) and object. Game thread.
int Lp1BreakShape(const float* a, const float* b, float r, float dmg, unsigned mask, unsigned key, const char* what) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    if (!g_on || !(mask & 0x80000000u) || dmg <= 0.f) return 0;
    int n = 0;
    for (auto& o : g_objs) {
        if (o.broken || o.lifeMax <= 0 || o.akridKeys.count(key)) continue;
        float best = 1e30f;
        for (int k = 0; k <= 8; k++) {
            float q[3] = {a[0] + (b[0] - a[0]) * k / 8.f, a[1] + (b[1] - a[1]) * k / 8.f, a[2] + (b[2] - a[2]) * k / 8.f};
            float dd = BoxDist(o, q);
            if (dd < best) best = dd;
        }
        if (best > r) continue;
        o.akridKeys.insert(key);
        {   // Crumble5 2026-11-28: the hit point = the shape's point nearest the box (LP1: the damage info position)
            float bestq[3] = {a[0], a[1], a[2]}, bd = 1e30f;
            for (int k = 0; k <= 8; k++) {
                float q[3] = {a[0] + (b[0] - a[0]) * k / 8.f, a[1] + (b[1] - a[1]) * k / 8.f, a[2] + (b[2] - a[2]) * k / 8.f};
                float dd = BoxDist(o, q);
                if (dd < bd) { bd = dd; memcpy(bestq, q, 12); }
            }
            Lp1CrumbleHitAt(o.n, bestq);
        }
        g_footHits++;
        n++;
        char w[200];
        _snprintf_s(w, _TRUNCATE, "%s, radius %.0f cm, %.0f cm from the box", what ? what : "an Akrid hit shape", r, best);
        Damage(o, dmg, w, 3);
    }
    return n;
}

void Lp1BreakInstall() {
    static bool done;
    if (done) return;
    done = true;
    ReadIni();
    Lp1MissionAddHook(&kHook);
    void Lp1SquadLookInstall();   // lp1_squadlook.cpp (Props2): s223 squad stand-ins (audit #8)
    Lp1SquadLookInstall();
    Log("lp1 break: %s ([LP1Test] Breakables=%d BreakBullet=%d BreakExplosion=%d BreakMelee=%d BreakRockNear=%d; door 'mission break')",
        g_on ? "on" : "off", g_on, g_bullet, g_blast, g_meleeDmg, g_rockNear);
}

namespace door {

// mission break                         read
// mission break <n> hit <dmg> | break | reset    (game thread, area lp1:break)
Json BreakCommand(const std::vector<std::string>& args, const std::string& agent) {
    if (args.size() < 3) return StatusJson();
    if (Lower(args[1]) == "fx") {   // test: mission break fx <efl path>: spawn it where you stand (+1 m)
        std::string path = args[2];
        Job j;
        j.agent = agent; j.area = "lp1:break"; j.kind = "mission"; j.target = "break fx " + path;
        j.apply = [path](Applied& a, std::string* why) -> Step {
            std::lock_guard<std::recursive_mutex> l(g_lock);
            u8* me = (u8*)Lp1MissionPlayer();
            float p[3];
            if (!me || !Pos(me, 0x30, p)) { *why = "no player"; return Step::Failed; }
            p[1] += 100.f;
            bool ok = SpawnFx(path, p);
            a.oldv = "-"; a.newv = ok ? "spawned" : "not spawned (not resident?)";
            a.watchSeconds = 0;
            return ok ? Step::Done : Step::Failed;
        };
        return Submit(j);
    }
    int n = atoi(args[1].c_str());
    std::string what = Lower(args[2]);
    float dmg = args.size() > 3 ? (float)atof(args[3].c_str()) : 0.f;
    // Break1 2026-12-09: "hit <dmg> <x> <y> <z>": where the hit landed (LP1's break centre, as an Akrid hit shape's)
    bool at = args.size() > 6;
    float atp[3] = {at ? (float)atof(args[4].c_str()) : 0.f, at ? (float)atof(args[5].c_str()) : 0.f, at ? (float)atof(args[6].c_str()) : 0.f};
    if (what != "hit" && what != "break" && what != "reset") {
        Json e = Json::Object(); e["ok"] = false; e["error"] = "mission break [<n> hit <dmg> [x y z]|break|reset]"; return e;
    }
    Job j;
    j.agent = agent;
    j.area = "lp1:break";
    j.kind = "mission";
    for (size_t i = 0; i < args.size(); i++) { if (i) j.target += " "; j.target += args[i]; }
    j.apply = [n, what, dmg, at, atp](Applied& a, std::string* why) -> Step {
        std::lock_guard<std::recursive_mutex> l(g_lock);
        for (auto& o : g_objs) {
            if (o.n != n) continue;
            char b[128];
            _snprintf_s(b, _TRUNCATE, "life %.0f%s", o.life, o.broken ? " (broken)" : "");
            a.oldv = b;
            if (what == "hit" && at) {   // Break1: the direction from you to the point
                u8* me = (u8*)Lp1MissionPlayer();
                float mp[3];
                if (me && Pos(me, 0x30, mp)) { mp[1] = atp[1]; HitInfo(o, mp, atp, false); }
                else Lp1CrumbleHitAt(o.n, atp);
            }
            if (what == "hit") Damage(o, dmg > 0 ? dmg : (float)g_bullet, "a door command", 3);   // Crumble5: a test hit counts as any damage
            else if (what == "break") Break(o, "door command");
            else {
                o.broken = false; o.life = o.lifeMax; o.hits = o.bullets = o.blasts = o.melee = 0; o.akridKeys.clear();
                std::string res, err;
                Lp1CrumbleReset(o.n);   // Crumble 2026-11-24
                Lp1DoorCommandNow(o.n, "auto", &res, &err);
                if (o.walkSlot >= 0) WalkSlot(o.walkSlot, true, nullptr);
            }
            _snprintf_s(b, _TRUNCATE, "life %.0f%s", o.life, o.broken ? " (broken)" : "");
            a.newv = b;
            a.watchSeconds = 0;
            return Step::Done;
        }
        *why = "no breakable door " + std::to_string(n) + " in " + (g_stage.empty() ? std::string("this stage") : g_stage);
        return Step::Failed;
    };
    return Submit(j);
}

}  // namespace door
