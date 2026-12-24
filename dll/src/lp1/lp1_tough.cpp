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
#include "lp1_difficulty.h"   // Diff1 2026-12-10: Green Eye part lives x0.8 on Easy
#include "../lpc.h"
#include "../door/json.h"
#include "mission.h"
#include "lp1_teng.h"
#include "../ui/enemy_names.h"
#include "../dev/freecam.h"
#include "../lp2_locks.h"   // Hang 2026-11-25: Lp2LockSnap / Lp2LockFault
#include "lp1_guns.h"       // Guns1 2026-12-23: Lp1GunsOn (the VS gatling's LP1 rate)
#include "lp1_greeneye.h"   // GreenEye 2026-11-28: break / stage effects, SE, glow, shapes
#include "lp1_enemylife.h"   // EnemyLife 2026-12-23: LP1's level factor for lives set outside unit setup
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
bool LifeGet(u8* u, float* v) { Lp2LockSnap lp2snap48; __try { *v = ((GetLife_t)0x009B6F80)(u); return true; } __except (Lp2LockFault(GetExceptionCode(), lp2snap48, "lp1_tough.cpp:48")) { return false; } }
bool LifeSet(u8* u, float v) { Lp2LockSnap lp2snap49; __try { ((SetLife_t)0x009B6FA0)(u, v); return true; } __except (Lp2LockFault(GetExceptionCode(), lp2snap49, "lp1_tough.cpp:49")) { return false; } }

struct Tracked { float baseMax = 0.f, ttk = 1.f, applied = 1.f, lf = 1.f; DWORD type = 0; };   // lf: EnemyLife level factor taken here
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
// 0x009D4210 at 0x009D487F); LP1 may use another multiplier (uAk09: x6 in both, Guns1 2026-12-23; Tough's one x5 sample was hit from 11 m). On LP1 stages only, for a tracked
// enemy, a hit on a listed shape gets damage x scale before LP2's multiplier: lpc\lp1_toughness.ini
//   [Weak] <class>=<scale>:<shape>[,<shape>...]      e.g. uAk09=1:0:6
// The hooks run the original first and return its value unchanged for every other unit (LP2 chapters included).
struct WeakRule { float scale = 1.f; std::vector<int> shapes; float lp2mult = 0.f; };   // lp2mult: [Weak] ...:<shapes>:<LP2 x>
std::map<std::string, WeakRule> g_weak;
// Tough2 2026-11-25: [Blast] <what hit>@<LP2 damage>=<damage>: a hit from that shell with that LP2 damage on a tracked
// LP1-stage enemy takes LP1's flat blast value instead (LP1's hand grenade: 1300 in every blast hit -> ours 130; LP2's
// uWp15 blast is uShellA3 with a flat 120, x6 on a Dongo's back). LP2's weak multiplier is taken back out ([Weak]'s
// third field) so the blast stays flat.
// [Melee] <what hit>=<factor>: a hit from it on a human (you, partners) on an LP1 stage is scaled (LP1 Akrid attacks).
std::map<std::string, float> g_blast, g_melee;
long g_blastHits, g_meleeHits;
// Tough5 2026-11-26: distance falloff as LP1's. Both damage cores scale a shot fired by a human / VS beyond 10 m by
// max(0, 1 - k x d x 0.001) (d = the shell's start -> the target's hit point, cm): LP2 0x009D49F8..0x009D4A80 after slot
// 174 with k = shell +0xD54 data +0x2C, LP1 0x00716C4C with k = the shot data +0x24 (uShellEffect +0x128 / uShellModel
// +0x1128; LP1's table 0x00CB5018, 0x40 per shot type: MG 0.15, shotgun pellets 0.15, VS gatling 0.05, grenade blast 0).
// [Falloff] <what hit>@<LP2 damage>=<LP1 k> (the [Blast] key form): on a tracked LP1-stage enemy, for that one call the
// shell's +0xD54 points at a copy of its data with LP1's k, so LP2's own distance code (its exact hit point) gives LP1's
// curve. Put back as soon as the core returns (slot-151 wrapper). [LP1Test] Falloff=1; door `mission tough falloff`.
std::map<std::string, float> g_falloff;
bool g_falloffOn = true;
// Map104 2026-12-02: LP1's Akrid bite numbers on objects too ([LP1Test] ObjMelee). Real LP1 (LP1t, s104 parking lot,
// hitlog): a uAk0B bite does 120 to a drum (life 200: two bites, then its 700 blast). Ours: LP2's bite 45 on our /10
// lives (drum 20, car 40) broke a drum or a car with one bite. Objects (category 6) now get the [Melee] factor of the
// attacker as humans do (uAk0B 0.26667: 45 -> 12 = LP1's 120 / 10).
bool g_objMelee = true;
long g_objMeleeHits;
bool g_vsHit = true;   // Vs9: [LP1Test] VsHitLp1
long g_vsMeleeHits, g_vsWeakHits;   // Vs9: hits on your side's VSs with [Melee] rules / LP1's weak-spot factor
long g_falloffHits;
std::map<std::pair<uintptr_t, float>, u8*> g_falloffData;   // (LP2 data, LP1 k) -> our copy (kept for the session)
thread_local u8* t_foShell;       // the shell whose +0xD54 was swapped in this core call (0 = none)
thread_local uintptr_t t_foOrig;  // its own data pointer
// Tough4 2026-11-26: [Melee] keys may name the attacker's act: <class>@<mode>.<step> (decimal) wins over <class>; an
// LP2 class with several attacks gets LP1's damage per attack (uAk00 / uAk40 hit you with different LP1 entries).
// Green Eye weak points as LP1 (uAk10::damageFilter 0x00774390 -> part life 0x00701D00 / 0x00701D30): hit shapes
// 0x30..0x37 -> parts 0..7, 0x38..0x3B -> parts 11..8, damage capped by the part's life (a broken part takes nothing),
// 0x3C / 0x3D whole damage, every other shape 0 (armour). LP1 MG on a weak point: 130 (Guns1 2026-12-23: x1.3, [PartWeak]);
// part lives (LP1 0x1124 +0x38): 2200 2000 1800 1600 2200 2000 1800 1600 1400 1400 1400 1400 (/10 here).
//   [Parts] <class>=<life>,<life>,...          [PartShapes] <class>=<shape>:<part|-1 whole>,...  (shapes not listed: 0)
struct PartRule { std::vector<float> lives; std::map<int, int> shapes; float weak = 1.f; };   // weak: [PartWeak] <class>=<x> (Guns1)
std::map<std::string, PartRule> g_parts;
// Tough5 2026-11-26: the Green Eye's look and weak-point gating as LP1 (uAk10, LP1h measured + LostPlanetDX10.exe).
// - Model group draw bits (LP1 unit +0x12C, LP2 uBaseModel +0x158, one bit per mesh group; ours' ak10.mod keeps LP1's
//   group ids): uAk10::setup 0x0077D990 keeps 0x0403FFFF / 0xFFFFFC00 (groups 0..17 and 26: intact body and sacs;
//   18..25 / 37..40 = the broken sacs, 27..31 the shell-opening frames, 32..36 the inner sacs, 41 the core: hidden).
//   lp1_ak10.cpp used to draw every group (broken sacs, opening frames and core on top of the intact body).
// - A part's break (0x00781460, record 0x00CA6C00 + part x 0x20: part, shape, wait, group off, group on, ...): its
//   shape is switched off and, `wait` LP1 frames (1/30 s) later, the intact group hidden and the broken one shown
//   (LP1h: part 0 0x0403FFFF -> 0x0443BFFF 0.41-0.60 s after its break flag).
// - Stages (uAk10::vfunc_53 0x0077EB10, +0x1CC0): shapes 0x30..0x37 (parts 0..7) only at first; 0x38..0x3B and the
//   core 0x3C / 0x3D are off (setup). All 8 broken -> stage 1: the shell opens (0x007744F0: groups 26..31 one after
//   the other, 2 LP1 frames each), then each unbroken part 11..8 shows group 36..33 and its shape 0x38..0x3B goes on.
//   Parts 8..11 broken -> stage 2: group 9 hidden, 41 (core) shown, shapes 0x3C / 0x3D on.
// Not ported (no LP1 ak10 effects / SE in ours yet): the break effects (records +0x18 / +0x1C: 0x82.., 0x92..), the
// stage effects 0x5000064..68 / 0x89 and the break SE 0x35. lpc\lp1_toughness.ini [PartBreak] / [PartMask];
// [LP1Test] GreenEyeLook=1 (0 = every group drawn, every weak shape live from the start).
struct BreakRec { int part = 0, shape = 0, wait = 0, off = -1, on = -1; };
std::map<std::string, std::vector<BreakRec>> g_breaks;
std::map<std::string, std::pair<DWORD, DWORD>> g_partMask;
struct GeLook { DWORD w[2] = {~0u, ~0u}; int stage = 0; int openCtr = 0; float openAcc = 0.f; bool broken[16] = {};
                bool shapeOn[64] = {}; struct Due { double t; int off, on; }; std::vector<Due> due; double last = -1; };
std::unordered_map<u8*, GeLook> g_ge;
bool g_geLookOn = true;
long g_geSwaps, g_geGated, g_geStage1, g_geStage2;
std::unordered_map<u8*, std::vector<float>> g_partLeft;   // per unit: life left in each part (LP2 scale)
std::unordered_map<u8*, float> g_partLife;   // per unit: the life it should have (only part-capped hits lower it)
long g_partHeld;   // frames where LP2 had taken more life than the parts allow (given back)
long g_partHits, g_partBroken, g_armourHits, g_meleeBlocked;
struct DmgRec { unsigned seq; double t; u8* u; std::string cls; float in, out; int shape; DWORD flags; std::string att;
               int attAct = -1; float attDist = -1.f; std::string words; std::string rule; float drop = -1.f; int crit = 0;   // Tough4: + act / distance / hit words / rule
               float vsWeak = 0.f;   // Vs9: weak-spot factor used on your VS
               float k2 = -1.f, k1 = -1.f, shotDist = -1.f; };   // Tough5: LP2's / LP1's falloff k, shell start -> target root
std::vector<DmgRec> g_dmg;
unsigned g_dmgSeq = 1;
bool g_dmgLog, g_dmgWords;   // Tough4: `dmglog on words` also keeps the hit record's words
double g_frameNow;            // Tough4: the mission time of the last frame (dmglog "t", same clock as hitlog's)
double Lp1Now() { return g_frameNow; }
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
        size_t colon2 = kv.find(':', colon + 1);
        if (colon2 != std::string::npos) { r.lp2mult = (float)atof(kv.c_str() + colon2 + 1); kv.resize(colon2); }
        for (size_t i = colon + 1; i < kv.size();) {
            r.shapes.push_back(atoi(kv.c_str() + i));
            size_t c = kv.find(',', i);
            if (c == std::string::npos) break;
            i = c + 1;
        }
        if (r.scale > 0.01f && r.scale < 100.f && !r.shapes.empty()) g_weak[kv.substr(0, eq)] = r;
    }
    g_parts.clear();   // Tough4
    for (int sec = 0; sec < 2; sec++) {
        n = GetPrivateProfileSectionW(sec ? L"PartShapes" : L"Parts", buf, 8192, p.c_str());
        for (wchar_t* k = buf; k < buf + n && *k; k += wcslen(k) + 1) {
            std::string kv;
            for (wchar_t* c = k; *c; c++) kv += (char)*c;
            size_t eq = kv.find('=');
            if (eq == std::string::npos) continue;
            PartRule& r = g_parts[kv.substr(0, eq)];
            for (size_t i = eq + 1; i < kv.size();) {
                if (sec == 0) r.lives.push_back((float)atof(kv.c_str() + i));
                else { int sh = (int)strtol(kv.c_str() + i, nullptr, 0); size_t c = kv.find(':', i);
                       if (c != std::string::npos) r.shapes[sh] = atoi(kv.c_str() + c + 1); }
                size_t c = kv.find(',', i);
                if (c == std::string::npos) break;
                i = c + 1;
            }
        }
    }
    n = GetPrivateProfileSectionW(L"PartWeak", buf, 8192, p.c_str());   // Guns1: <class>=<LP1 weak-spot factor of its parts>
    for (wchar_t* k = buf; k < buf + n && *k; k += wcslen(k) + 1) {
        std::string kv;
        for (wchar_t* c = k; *c; c++) kv += (char)*c;
        size_t eq = kv.find('=');
        float v = eq == std::string::npos ? 0.f : (float)atof(kv.c_str() + eq + 1);
        if (v > 0.01f && v < 100.f) g_parts[kv.substr(0, eq)].weak = v;
    }
    for (auto it = g_parts.begin(); it != g_parts.end();) it = it->second.lives.empty() ? g_parts.erase(it) : std::next(it);
    // Tough5: [PartBreak] <class>=<part>:<shape>:<wait>:<off>:<on>,...   [PartMask] <class>=<word0>,<word1>
    g_breaks.clear();
    g_partMask.clear();
    for (int sec = 0; sec < 2; sec++) {
        n = GetPrivateProfileSectionW(sec ? L"PartMask" : L"PartBreak", buf, 8192, p.c_str());
        for (wchar_t* k = buf; k < buf + n && *k; k += wcslen(k) + 1) {
            std::string kv;
            for (wchar_t* c = k; *c; c++) kv += (char)*c;
            size_t eq = kv.find('=');
            if (eq == std::string::npos) continue;
            std::string cls = kv.substr(0, eq);
            if (sec == 1) {
                char* e = nullptr;
                DWORD a = strtoul(kv.c_str() + eq + 1, &e, 0);
                DWORD b = (e && *e == ',') ? strtoul(e + 1, nullptr, 0) : ~0u;
                g_partMask[cls] = {a, b};
                continue;
            }
            for (size_t i = eq + 1; i < kv.size();) {
                BreakRec r;
                if (sscanf_s(kv.c_str() + i, "%d:%i:%d:%d:%d", &r.part, &r.shape, &r.wait, &r.off, &r.on) == 5) g_breaks[cls].push_back(r);
                size_t c = kv.find(',', i);
                if (c == std::string::npos) break;
                i = c + 1;
            }
        }
    }
    g_blast.clear();
    g_melee.clear();
    g_falloff.clear();   // Tough5
    for (int sec = 0; sec < 3; sec++) {
        n = GetPrivateProfileSectionW(sec == 2 ? L"Falloff" : sec ? L"Melee" : L"Blast", buf, 8192, p.c_str());
        for (wchar_t* k = buf; k < buf + n && *k; k += wcslen(k) + 1) {
            std::string kv;
            for (wchar_t* c = k; *c; c++) kv += (char)*c;
            size_t eq = kv.find('=');
            if (eq == std::string::npos) continue;
            float f = (float)atof(kv.c_str() + eq + 1);
            if (sec == 0 && f > 0.f && f < 100000.f) g_blast[kv.substr(0, eq)] = f;
            if (sec == 1 && f >= -1.f && f < 100.f) g_melee[kv.substr(0, eq)] = f;   // Tough4: -1 = no hit at all
            if (sec == 2 && f >= 0.f && f <= 1.f) g_falloff[kv.substr(0, eq)] = f;   // Tough5: LP1's k
        }
    }
}

// an MT object's class name, only for pointers whose vtable lies in the exe's data and whose getDTI in its code
std::string ObjClass(u8* p) {
    uintptr_t vt = 0, f = 0;
    if (!p || !Rd(p, &vt) || vt < 0x01300000 || vt > 0x01900000 || !Rd((u8*)vt + 0x10, &f) || f < 0x00401000 || f > 0x01300000)
        return "";
    return ClassName(p);
}
// Tough2 2026-11-25: what hit. Slot 174 gets no attacker, so slot 151 (+0x25C, the damage entry: the core 0x009D4210
// for Akrid, uHuman's jump 0x00C52E90 for humans; __thiscall(this; a, hit, attacker, c) RET 0x10; the attacker is the
// shell, weapon or unit, hit +0x180 its cAtckParam) is wrapped in each class vtable we meet on an LP1 stage (vtables, not code: the core and
// the uHuman jump are already code-hooked by feeleloadcancel.cpp and lp1_odds.cpp). The wrapper only remembers the
// attacker for the slot-174 hooks below and calls the slot's previous value.
using V151_t = float(__fastcall*)(u8* self, void* edx, void* a, u8* hit, void* b, void* c);
// Tough4 2026-11-26: [Melee] <class>@<mode>.<step>=-1: that act's hits on a human (you, partners, squad) are dropped
// before LP2's damage entry runs (no damage, no knock), on LP1 stages only. LP1h, s104 group 41: uAk00 circles you in
// act (1, 9) at ~4 m for minutes and never hits; LP2's same act hit for 80 (at 3.6 m) with a knock-down.
bool MeleeBlocked(u8* self, u8* att) {
    if (!g_lp1Stage || !att) return false;
    u8 cs = 0, ca = 0, m = 0, st = 0;
    if (!Rd(self + 0x1F, &cs) || cs != 1 || !Rd(att + 0x1F, &ca) || ca < 1 || ca > 3) return false;
    if (!Rd(att + 0xB78, &m) || !Rd(att + 0xB79, &st)) return false;
    std::lock_guard<std::recursive_mutex> l(g_lock);
    char k[96];
    sprintf_s(k, "%s@%d.%d", ObjClass(att).c_str(), m, st);
    auto it = g_melee.find(k);
    if (it == g_melee.end() || it->second >= 0.f) return false;
    g_meleeBlocked++;
    return true;
}
std::map<uintptr_t, V151_t> g_orig151;   // vtable -> previous slot 151
std::recursive_mutex g_vtLock;
thread_local u8* t_att151;
thread_local u8* t_hit151;   // Tough4: the hit record of the same call (+0x180 = the attacking unit)
thread_local int t_partNo = -1;      // Guns1: the part that hit is charged to (hk151, after LP2's distance falloff)
thread_local float t_partCap = -1.f;   // Tough4: the part-capped damage slot 174 gave this hit (< 0 = no part rule)
bool PartUnit(u8* u);
void PartCharge(u8* u, int part, float d);   // Guns1: below, after GeBreak
// Tough4 2026-11-26 (Retour item 3: the first lunge killed the leader + 3-5 squad soldiers in ours, none in LP1).
// LP1 uHm41's slot 146 (0x0082ABB0, the human damage filter): a uHm41 on team 2 (+0xD86, the squad) takes 0 damage
// while mission [5] (KIND 13) bit 0x200000 = 13/10 is clear; uHm04 (the leader) uses uHuman's (no such rule). LP1h:
// squad pinned where ours died (Retour runs a-d) during group 10's lunge: the 3 uHm41 got Green Eye's contact hits
// (data +0x18 0x10000020) with damage 0, the leader 9999 (dead). 13/10 comes with group 100 (whose contact kills 2
// soldiers in LP1). Ours: the same rule on LP1 stages for an allied uHm41 (control status +0xCD0 != 3): life given back
// after the hit (the hit itself, its knock, stays). [LP1Test] SquadGuard=1.
bool g_squadGuard = true;
long g_squadGuarded;
// Squad10 2026-11-29 (parity s223-EN14, Retour2 item 9): a unit whose group the stage script deleted is gone in LP1 at
// once (LP1 "cleared" 0.0-0.1 s after 13/10), ours fades out for 1 s (uCharacterBase mIsDeleteUnitReq +0x1938, LP2
// 0x009BBBD0) and could still be hit: at 13/10 group 50 / 90 (the old squad) are deleted, group 100's Green Eye wakes
// next to them and its body contact killed 1-3 of the fading soldiers in 2 of 4 Retour2 runs (uHm41 deaths 5 / 3, LP1 2).
// A leaving unit takes no damage. [LP1Test] LeavingGuard=1.
bool g_leavingGuard = true;
long g_leavingGuarded;
bool Leaving(u8* self) {
    u8 req = 0, cat = 0;
    return g_lp1Stage && g_leavingGuard && Rd(self + 0x1F, &cat) && cat >= 1 && cat <= 3 && Rd(self + 0x1938, &req) && req;
}
bool SquadGuarded(u8* self) {
    if (Leaving(self)) { g_leavingGuarded++; return true; }
    if (!g_lp1Stage || !g_squadGuard) return false;
    u8 cat = 0, cs = 0;
    if (!Rd(self + 0x1F, &cat) || cat != 1 || !Rd(self + 0xCD0, &cs) || cs == 3) return false;
    if (ClassName(self) != "uHm41") return false;
    return !Lp1MissionTest(13, 10);
}
float __fastcall hk151(u8* self, void* edx, void* a, u8* hit, void* b, void* c) {
    V151_t o = nullptr;
    {
        std::lock_guard<std::recursive_mutex> l(g_vtLock);
        auto it = g_orig151.find(*(uintptr_t*)self);
        if (it != g_orig151.end()) o = it->second;
    }
    if (!o) return 0.f;   // never: only patched vtables reach here
    if (MeleeBlocked(self, (u8*)b)) return 0.f;   // Tough4: an attack LP1 never lands (e.g. uAk00's circling act (1, 9))
    u8* prev = t_att151; u8* prevHit = t_hit151;
    t_att151 = (u8*)b; t_hit151 = hit;
    float before = -1.f, after = -1.f;
    unsigned seq0 = g_dmgSeq;
    bool guard = SquadGuarded(self);
    bool watch = g_lp1Stage && (g_dmgLog || guard || PartUnit(self));
    if (watch) LifeGet(self, &before);
    t_partCap = -1.f;
    t_partNo = -1;
    u8* foPrev = t_foShell;
    t_foShell = nullptr;
    float r = o(self, edx, a, hit, b, c);
    if (t_foShell) { Wr<uintptr_t>(t_foShell + 0xD54, t_foOrig); }   // Tough5: the shell's own data back (LP1 k used once)
    t_foShell = foPrev;
    float cap = t_partCap;
    t_partCap = -1.f;
    const int partNo = t_partNo;
    t_partNo = -1;
    t_att151 = prev; t_hit151 = prevHit;
    if (watch && LifeGet(self, &after) && guard && before > 0.f && after < before) {
        LifeSet(self, before);   // Tough4: LP1's squad uHm41 takes no damage before 13/10
        after = before;
        g_squadGuarded++;
    }
    if (watch && LifeGet(self, &after)) {
        // Tough4: a Green Eye hit: the life lost is the part-capped value (LP2's distance falloff after slot 174 kept)
        if (cap >= 0.f && before > 0.f) {
            float d = before - after;
            if (d > cap + 0.01f) { after = before - cap; LifeSet(self, after); d = cap; }
            if (d < 0.f) d = 0.f;
            std::lock_guard<std::recursive_mutex> l(g_lock);
            auto it = g_partLife.find(self);
            if (it != g_partLife.end()) it->second -= d;
            if (partNo >= 0 && d > 0.f) PartCharge(self, partNo, d);   // Guns1
        }
        if (g_dmgLog) {
            std::lock_guard<std::recursive_mutex> l(g_lock);
            for (auto it = g_dmg.rbegin(); it != g_dmg.rend() && it->seq >= seq0; ++it)
                if (it->u == self) { it->drop = before - after; break; }
        }
    }
    return r;
}
void Wrap151(u8* u) {   // game thread
    uintptr_t vt = 0, cur = 0;
    if (!Rd(u, &vt) || vt < 0x01300000 || vt > 0x01900000) return;
    std::lock_guard<std::recursive_mutex> l(g_vtLock);
    if (g_orig151.count(vt)) return;
    uintptr_t* slot = (uintptr_t*)(vt + 0x25C);
    if (!Rd(slot, &cur) || (cur != 0x009D4210 && cur != 0x00C52E90)) { g_orig151[vt] = nullptr; return; }   // unknown: leave
    DWORD old = 0, o2 = 0;
    if (!VirtualProtect(slot, 4, PAGE_READWRITE, &old)) { g_orig151[vt] = nullptr; return; }
    g_orig151[vt] = (V151_t)cur;
    *slot = (uintptr_t)hk151;
    VirtualProtect(slot, 4, old, &o2);
    Log("lp1 tough: %s vtable %08X slot 151 wrapped (was %08X; attacker for [Blast] / [Melee])", ClassName(u).c_str(),
        (unsigned)vt, (unsigned)cur);
}

bool PartUnit(u8* u) {   // Tough4: a tracked LP1-stage enemy whose class has [Parts] (the Green Eye)
    std::lock_guard<std::recursive_mutex> l(g_lock);
    return !g_parts.empty() && g_units.count(u) && g_parts.count(ClassName(u));
}
// Tough5: the Green Eye's LP1 look / weak-shape stages (see g_breaks). Caller holds g_lock.
GeLook* GeGet(u8* u) {
    if (!g_geLookOn || !g_lp1Stage) return nullptr;
    std::string cls = ClassName(u);
    auto mk = g_partMask.find(cls);
    if (mk == g_partMask.end() || !g_breaks.count(cls)) return nullptr;
    auto it = g_ge.find(u);
    if (it != g_ge.end()) return &it->second;
    GeLook& g = g_ge[u];
    g.w[0] = mk->second.first; g.w[1] = mk->second.second;
    for (auto& r : g_breaks[cls]) if (r.part < 8 && r.shape >= 0 && r.shape < 64) g.shapeOn[r.shape] = true;   // 0x30..0x37 (setup)
    return &g;
}
void GeBit(GeLook& g, int grp, bool on) {
    if (grp < 0 || grp >= 64) return;
    DWORD& w = g.w[grp >> 5];
    DWORD b = 1u << (grp & 31);
    w = on ? (w | b) : (w & ~b);
}
void GeBreak(u8* u, int part, double now) {   // a part's life reached 0 (LP1 0x00781460)
    GeLook* g = GeGet(u);
    if (!g || part < 0 || part >= 16 || g->broken[part]) return;
    g->broken[part] = true;
    for (auto& r : g_breaks[ClassName(u)]) {
        if (r.part != part) continue;
        if (r.shape >= 0 && r.shape < 64) g->shapeOn[r.shape] = false;
        g->due.push_back({now + r.wait / 30.0, r.off, r.on});
    }
    Lp1GreenEyeOnBreak(u, part);   // GreenEye 2026-11-28: LP1's break SE + effects
}
void PartCharge(u8* u, int part, float d) {   // Guns1: the part loses what its unit lost; at 0 it breaks. Caller holds g_lock
    auto it = g_partLeft.find(u);
    if (it == g_partLeft.end() || part >= (int)it->second.size() || it->second[part] <= 0.f) return;
    float& left = it->second[part];
    left -= d;
    if (left > 0.01f) return;
    left = 0.f;
    g_partBroken++;
    Lp1MissionLog("tough: %s %p part %d broken", ClassName(u).c_str(), u, part);
    GeBreak(u, part, g_frameNow);
}
bool GeShapeLive(u8* u, int shape) {   // false: LP1 has this hit shape switched off now (the hit takes nothing)
    GeLook* g = GeGet(u);
    if (!g || shape < 0x30 || shape > 0x3D) return true;
    if (shape >= 0x3C) return g->stage >= 2;
    return g->shapeOn[shape];
}
void GeFrame(u8* u, double now) {
    GeLook* g = GeGet(u);
    if (!g) return;
    double dt = g->last < 0 ? 0.0 : now - g->last;
    if (dt < 0 || dt > 1.0) dt = 0.0;
    g->last = now;
    for (size_t i = 0; i < g->due.size();) {
        if (now >= g->due[i].t) { GeBit(*g, g->due[i].off, false); GeBit(*g, g->due[i].on, true); g_geSwaps++; g->due.erase(g->due.begin() + i); }
        else i++;
    }
    if (g->stage == 0) {
        bool all = true;
        for (int i = 0; i < 8; i++) all = all && g->broken[i];
        if (all) { g->stage = 1; g->openCtr = 0; g->openAcc = 0.f; g_geStage1++; Lp1MissionLog("tough: Green Eye %p: legs' weak points all broken -> stage 1 (shell opens)", u); Lp1GreenEyeOnStage(u, 1); }
    } else if (g->stage == 1) {
        bool all = true;
        for (int i = 8; i < 12; i++) all = all && g->broken[i];
        if (all) {   // LP1 0x0077EB10: stage 2, the core
            g->stage = 2; g_geStage2++;
            GeBit(*g, 9, false); GeBit(*g, 41, true);
            Lp1MissionLog("tough: Green Eye %p: inner weak points all broken -> stage 2 (core open)", u);
            Lp1GreenEyeOnStage(u, 2);   // GreenEye 2026-11-28
        } else {   // LP1 0x007744F0: groups 26..31 one by one, 2 LP1 frames each, then the inner sacs of unbroken parts
            g->openAcc += (float)(dt * 30.0);
            if (g->openAcc >= 2.f) { g->openCtr = (std::min)(g->openCtr + 1, 6); g->openAcc = 0.f; }
            for (int grp = 26; grp <= 32; grp++) GeBit(*g, grp, false);
            if (g->openCtr != 6) GeBit(*g, 26 + g->openCtr, true);
            else for (int p = 8; p < 12; p++)
                if (!g->broken[p]) { GeBit(*g, 33 + (p - 8), true); g->shapeOn[0x3B - (p - 8)] = true; }   // part 8 -> 33 / 0x3B .. 11 -> 36 / 0x38
        }
    }
}
using V174_t = float(__fastcall*)(u8* self, void* edx, float dmg, int shape, u8* hit);
V174_t oV174Ak09, oV174Ak00, oV174Ak0B, oV174Base, oV174Vs;
bool Enemy(u8* u);
float WeakAdjust(u8* self, float in, float out, int shape, u8* hit) {
    if (!g_lp1Stage) return out;
    std::lock_guard<std::recursive_mutex> l(g_lock);
    bool tracked = g_units.find(self) != g_units.end();   // an LP1-stage enemy we track
    u8 cat = 0;
    bool human = !tracked && Rd(self + 0x1F, &cat) && cat == 1;   // you / partners / squad (LP1 Akrid attacks)
    bool object = !tracked && !human && g_objMelee && cat == 6;   // Map104: drums, cars, roof pieces ... (melee rules only)
    // Vs9 2026-12-22: a VS on your side (you in it, a partner, the squad): LP1's one attack record hits a VS and a human
    // alike (VS factor 1 in the campaign, 0x007C25B0), so the same [Melee] factors and enemy damage per level apply
    u8 cs = 0;
    bool vs = !tracked && !human && !object && g_vsHit && cat == 2 && Rd(self + 0xCD0, &cs) && cs != 3;
    if (!tracked && !human && !object && !vs) return out;
    u8* a = t_att151;   // what hit (shell / weapon / unit), from the slot-151 wrapper
    std::string att = ObjClass(a);
    u8* root = a;   // a shell's owner (+0xCFC mpHitParent) / a weapon's holder (+0x24), as lp1_odds resolves it
    for (int i = 0; root && i < 3; i++) {
        u8 c = 0;
        if (!Rd(root + 0x1F, &c)) { root = nullptr; break; }
        u8* nx = nullptr;
        if (c == 5) Rd(root + 0xCFC, &nx); else if (c == 4) Rd(root + 0x24, &nx); else break;
        root = nx;
    }
    std::string rootCls = root && root != a ? ObjClass(root) : "";
    std::string cls = human && self == Me() ? "you" : ClassName(self);
    // Tough4: the attacking unit (the resolved owner / attacker if a unit, else the hit record's +0x180) and its act
    u8* au = nullptr;
    {
        u8 c = 0;
        if (root && Rd(root + 0x1F, &c) && c >= 1 && c <= 3) au = root;
        else if (a && Rd(a + 0x1F, &c) && c >= 1 && c <= 3) au = a;
        else if (t_hit151 && Rd(t_hit151 + 0x180, &au) && au && (au == self || !Rd(au + 0x1F, &c) || c < 1 || c > 3)) au = nullptr;
    }
    int attAct = -1;
    { u8 m = 0, st = 0; if (au && Rd(au + 0xB78, &m) && Rd(au + 0xB79, &st)) attAct = m * 256 + st; }
    std::string rule;
    float res = out;
    if (tracked) {
        char key[96];
        sprintf_s(key, "%s@%d", att.c_str(), (int)(in + 0.5f));
        auto b = in > 0.f ? g_blast.find(key) : g_blast.end();
        auto pr = g_parts.find(cls);
        if (b != g_blast.end()) {
            res = b->second;
            g_blastHits++;
            rule = "blast";
            auto it = g_weak.find(cls);
            if (it != g_weak.end() && it->second.lp2mult > 0.f)
                for (int s : it->second.shapes)
                    if (s == (shape & 0xFF)) { res = (res + 0.01f) / it->second.lp2mult; break; }   // LP2 truncates
        } else if (pr != g_parts.end()) {   // Tough4: LP1 part lives (Green Eye)
            auto sh = pr->second.shapes.find(shape & 0xFF);
            if (sh != pr->second.shapes.end() && !GeShapeLive(self, shape & 0xFF)) {   // Tough5: LP1 has it switched off now
                res = 0.f; g_geGated++; rule = "shape off (LP1 stage)"; t_partCap = 0.f;
            } else if (sh == pr->second.shapes.end()) { res = 0.f; g_armourHits++; rule = "armour"; t_partCap = 0.f; }
            else if (sh->second < 0) { res = in * pr->second.weak; rule = "whole"; t_partCap = res; }
            else {
                auto& left = g_partLeft[self];
                if (left.empty()) {
                    float k = g_units[self].applied;
                    for (float v : pr->second.lives) left.push_back(v * (k > 0.f ? k : 1.f) * Lp1DifficultyPartLifeScale());   // Diff1: LP1 Easy x0.8
                }
                int part = sh->second;
                float cap = part < (int)left.size() ? left[part] : 0.f;
                // Guns1: LP1 scales the hit by the unit's weak-spot factor (130 %), then by the distance, then caps it by the
                // part's life; the part and the unit lose that. LP2's distance code runs after this call, so the part is
                // charged in hk151 (PartCharge) with the life the unit really lost.
                res = cap > 0.f ? in * pr->second.weak : 0.f;
                t_partNo = part < (int)left.size() ? part : -1;
                g_partHits++;
                char r[32]; sprintf_s(r, "part %d", part); rule = r;
                t_partCap = cap > 0.f ? cap : 0.f;
            }
        } else {
            auto it = g_weak.find(cls);
            if (it != g_weak.end())
                for (int s : it->second.shapes)
                    if (s == (shape & 0xFF)) { res = out * it->second.scale; g_weakHits++; rule = "weak"; break; }
        }
    } else {
        // Tough4: <class>@<mode>.<step> first (the attacker's act), then <class>
        auto m = g_melee.end();
        if (attAct >= 0) {
            char k[96];
            sprintf_s(k, "%s@%d.%d", att.c_str(), attAct >> 8, attAct & 0xFF);
            m = g_melee.find(k);
            if (m == g_melee.end() && !rootCls.empty()) { sprintf_s(k, "%s@%d.%d", rootCls.c_str(), attAct >> 8, attAct & 0xFF); m = g_melee.find(k); }
        }
        if (m == g_melee.end()) m = g_melee.find(att);
        if (m == g_melee.end() && !rootCls.empty()) m = g_melee.find(rootCls);
        if (m != g_melee.end()) { res = m->second < 0.f ? 0.f : out * m->second; g_meleeHits++; rule = "melee " + m->first; if (object) g_objMeleeHits++; if (vs) g_vsMeleeHits++; }
        if (SquadGuarded(self)) { res = 0.f; g_squadGuarded++; rule = "squad guard (13/10 clear)"; }   // Tough4
        // LP1's enemy damage per level is no rule of ours any more: 0x00F73F90 does it (Vs9, lp1_difficulty.cpp)
    }
    // Tough5: LP1's distance falloff k for this shot (see g_falloff); LP2's own falloff runs after this virtual returns
    float k2 = -1.f, k1 = -1.f, shotDist = -1.f;
    {
        u8 ca = 0; uintptr_t dp = 0;
        if (a && Rd(a + 0x1F, &ca) && ca == 5 && Rd(a + 0xD54, &dp) && dp) {
            Rd((u8*)dp + 0x2C, &k2);
            float sp[3] = {};
            for (int i = 0; i < 3; i++) Rd(a + 0x13E0 + 4 * i, &sp[i]);
            float dx = sp[0] - Pos(self, 0), dy = sp[1] - Pos(self, 1), dz = sp[2] - Pos(self, 2);
            shotDist = std::sqrt(dx * dx + dy * dy + dz * dz);
            char key[96];
            sprintf_s(key, "%s@%d", att.c_str(), (int)(in + 0.5f));
            auto fo = tracked && g_falloffOn && in > 0.f ? g_falloff.find(key) : g_falloff.end();
            if (fo != g_falloff.end() && fo->second != k2 && !t_foShell) {
                k1 = fo->second;
                u8*& copy = g_falloffData[{dp, k1}];
                if (!copy) {
                    copy = new u8[0x100];
                    for (int i = 0; i < 0x40; i++) { DWORD v = 0; Rd((u8*)dp + 4 * i, &v); memcpy(copy + 4 * i, &v, 4); }
                    memcpy(copy + 0x2C, &k1, 4);
                }
                if (Wr<uintptr_t>(a + 0xD54, (uintptr_t)copy)) { t_foShell = a; t_foOrig = dp; g_falloffHits++; }
            }
        }
    }
    if (g_dmgLog) {
        if (g_dmg.size() > 20000) g_dmg.erase(g_dmg.begin(), g_dmg.begin() + 5000);
        DWORD fl = 0;
        if (hit) Rd(hit + 0x58, &fl);
        DmgRec d{g_dmgSeq++, Lp1Now(), self, cls, in, res, shape, fl, rootCls.empty() ? att : att + "<" + rootCls};
        d.attAct = attAct;
        d.rule = rule;
        if (hit) { WORD c = 0; if (Rd(hit + 0x42, &c)) d.crit = (short)c; }   // Vs9: critical chance (%), x2 in both games
        d.k2 = k2; d.k1 = k1; d.shotDist = shotDist;   // Tough5
        if (au) { float dx = Pos(au, 0) - Pos(self, 0), dy = Pos(au, 1) - Pos(self, 1), dz = Pos(au, 2) - Pos(self, 2); d.attDist = std::sqrt(dx * dx + dy * dy + dz * dz); }
        if (g_dmgWords && t_hit151) {   // the hit record's first 0x190 bytes (attack data hunting)
            char w[12];
            for (int i = 0; i < 0x64; i++) { DWORD v = 0; Rd(t_hit151 + 4 * i, &v); sprintf_s(w, "%08lX ", v); d.words += w; }
        }
        g_dmg.push_back(d);
    }
    return res;
}
float __fastcall hkV174Ak09(u8* s, void* e, float d, int sh, u8* h) { return WeakAdjust(s, d, oV174Ak09(s, e, d, sh, h), sh, h); }
float __fastcall hkV174Ak00(u8* s, void* e, float d, int sh, u8* h) { return WeakAdjust(s, d, oV174Ak00(s, e, d, sh, h), sh, h); }
float __fastcall hkV174Ak0B(u8* s, void* e, float d, int sh, u8* h) { return WeakAdjust(s, d, oV174Ak0B(s, e, d, sh, h), sh, h); }
float __fastcall hkV174Vs(u8* s, void* e, float d, int sh, u8* h) { return WeakAdjust(s, d, oV174Vs(s, e, d, sh, h), sh, h); }
// Vs9: a hit on a VS's weak shapes (slot 214) goes through slot 168: LP2 x1.0 (x0.8 with the guard flag), LP1 0x007C3F80
// x1.4 (x0.9), both cut to whole points. Real LP1 Extreme, uVs05: 840 / 1470 = 600 / 1050 x 1.4. Your side's VSs only.
typedef float(__fastcall* V168_t)(u8*, void*, float, char);
V168_t oV168Vs;
float __fastcall hkV168Vs(u8* s, void* e, float d, char guard) {
    float r = oV168Vs(s, e, d, guard);
    u8 cs = 0;
    if (!g_vsHit || !g_lp1Stage || !Rd(s + 0xCD0, &cs) || cs == 3) return r;
    float k = guard ? 0.9f : 1.4f;
    r = (float)(int)(d * k);
    std::lock_guard<std::recursive_mutex> l(g_lock);
    g_vsWeakHits++;
    if (g_dmgLog && !g_dmg.empty() && g_dmg.back().u == s) g_dmg.back().vsWeak = k;
    return r;
}
float __fastcall hkV174Base(u8* s, void* e, float d, int sh, u8* h) { return WeakAdjust(s, d, oV174Base(s, e, d, sh, h), sh, h); }

// Tough3 2026-11-25: your hand grenade's throw as LP1's on LP1 stages. Measured (work\scratch\tough3\*_gren_path_*.json,
// s104 start, LP1h rig vs LP2x): LP1 throws along the camera's yaw with the camera's forward + 0.145 up
// (camera pitch 0 / +45 / -45 -> 8.3 / 50.3 / -38.6 deg; k = 0.144-0.146 in all three), at the same speed as LP2 (both
// games' shell table: 80; ~1730 cm/s measured in both). LP2 aims from the hand at the reticle point and adds more lift:
// pitch 0 -> 17.5 deg and 3 deg off the camera's yaw, so at 7 m ours flew over a Dongo (LP1 6/6 hits, ours 2/11).
// uShell01::vfunc_52 0x00DF11A0 (thiscall, no args) is the release: it builds the Havok body and gives it mSpd
// (uCharacter +0xC30) as a linear impulse (0x00808720; Doorpush: slot 0x4C, not the velocity setter), then clears mSpd. Before it runs, on LP1 stages only, a uShell01H
// thrown by you (+0xCFC = your character + 0x2000; mShellType +0x13D8 was 12) gets mSpd tilted to LP1's elevation
// (length and LP2's yaw kept: with the camera's yaw the throw passed 45 cm right of a Dongo at 4 m), and its fuse
// (mMoveTimer +0x1460, counts down in 1/30 s units; LP2 starts it at 80 = 2.67 s) set to [LP1Test] GrenadeFuse:
// LP1's 2.02 s from the body appearing to the blast (uShellEffectA3 appearing; LP2: uShellA3) = 60. 0 = keep LP2's.
// [LP1Test] GrenadeThrow=1 (0 = LP2's throw), GrenadeLift=0.145, GrenadeFuse=60.
constexpr uintptr_t kShell01HVt = 0x01613E78;
using Shell52_t = void(__fastcall*)(u8* self, void* edx);
Shell52_t oShell52;
bool g_throwOn = true;
float g_throwLift = 0.145f, g_throwFuse = 60.f;
long g_throws, g_throwsSeen;
struct ThrowRec { float spdIn[3], spdOut[3], camFwd[3], fuseIn, fuseOut; u8* owner; int type; } g_lastThrow;
void AdjustThrow(u8* self) {
    uintptr_t vt = 0;
    if (!Rd(self, &vt) || vt != kShell01HVt) return;
    g_throwsSeen++;
    u8 type = 0; u8* owner = nullptr;
    Rd(self + 0x13D8, &type);
    Rd(self + 0xCFC, &owner);
    // +0xCFC of your thrown uShell01H holds your character + 0x2000 (measured; uShellA3 holds the character itself)
    u8* me = Me();
    if (!me || !owner || owner < me || owner >= me + 0x2400) return;
    FreeCamPose cam;
    if (!FreeCamGamePose(&cam)) return;
    float f[3] = {cam.target[0] - cam.pos[0], cam.target[1] - cam.pos[1], cam.target[2] - cam.pos[2]};
    float fl = std::sqrt(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]);
    if (!(fl > 1e-3f)) return;
    for (float& x : f) x /= fl;
    float v[3] = {};
    for (int i = 0; i < 3; i++) Rd(self + 0xC30 + 4 * i, &v[i]);
    float sp = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (!(sp > 1e-3f) || sp > 1e5f) return;
    // elevation: LP1's (camera forward + lift); yaw: LP2's own (from the hand toward the reticle point: LP2's camera
    // sits over the shoulder, LP1's straight behind you, so "the camera's yaw" in LP1 = "toward the reticle" here)
    float d[3] = {f[0], f[1] + g_throwLift, f[2]};
    float dl = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    float ce = std::sqrt(d[0] * d[0] + d[2] * d[2]) / dl, se = d[1] / dl;   // cos / sin of LP1's elevation
    float hl = std::sqrt(v[0] * v[0] + v[2] * v[2]);
    float h[2] = {hl > 1e-3f ? v[0] / hl : f[0], hl > 1e-3f ? v[2] / hl : f[2]};
    if (!(hl > 1e-3f)) { float fl2 = std::sqrt(f[0] * f[0] + f[2] * f[2]); if (fl2 > 1e-3f) { h[0] /= fl2; h[1] /= fl2; } }
    float o[3] = {h[0] * ce * sp, se * sp, h[1] * ce * sp};
    ThrowRec r{};
    for (int i = 0; i < 3; i++) { r.spdIn[i] = v[i]; r.camFwd[i] = f[i]; r.spdOut[i] = o[i]; Wr<float>(self + 0xC30 + 4 * i, o[i]); }
    Rd(self + 0x1460, &r.fuseIn);
    r.fuseOut = r.fuseIn;
    if (g_throwFuse > 0.f) { Wr<float>(self + 0x1460, g_throwFuse); r.fuseOut = g_throwFuse; }
    r.owner = owner; r.type = type;
    g_lastThrow = r;
    g_throws++;
}
// Tough3 2026-11-25 (m01-PF14): the machine gun's rate as LP1's on LP1 stages. LP1 uWp01: one shot (and one case)
// every 0.109 s (28 cases in 3 s held, LP1h, s104 start: 3 units at its 120 fps); LP2's uWp30 sets mShootInterval
// (uWeapon +0x2104, counts down in 1/30 s units) to 4.0 per shot = 0.133 s (23 cases in 3 s). Every uWp30 on an LP1
// stage (you, the squad, enemy soldiers): when its interval jumps up (a new shot), it is scaled by [LP1Test] MgRateScale
// (0.818 = LP1's 0.109 s / LP2's 0.1335 s; after: 28 cases in 3 s, 0.110 s apart; 1 = LP2's). Cases stay one per
// shot (lp1_casings.cpp), as in LP1. Door `mission tough throw mg <scale>`.
float g_mgScale = 0.818f;
long g_mgShots;
std::unordered_map<u8*, float> g_mgLast;
// Regress1 2026-12-08 (m01-PF14, notes\engine\weapons.md): LP2 counts the interval down by the unit's frame step
// (+0x14, 1/30 s units) and already carries the overshoot: the new interval is 4.0 + (last - dt), last - dt <= 0. The
// plain x0.818 also scaled that overshoot, so the mean gap was 3.27 + 0.18 x dt / 2: measured 3.31 units (0.110 s) at
// step 0.25 up to 3.40 (0.113 s) at step 1.0. MgRateCarry=1: only the 4.0 is scaled (nv = v x 0.818 + 0.182 x over),
// so the mean gap is 3.27 units = 0.109 s at any frame rate. 0 = the plain scale.
int g_mgCarry = 1;
long g_mgCarried;
// the gap between shots in time units (sum of +0x14 since the last shot; LP1 3.27 = 0.109 s), frame-rate independent:
// door `mission tough` mg_gap_units (mean of the last 32 gaps), mg_gaps
struct MgAcc { float acc = 0.f; bool armed = false; };
std::unordered_map<u8*, MgAcc> g_mgAcc;
float g_mgGap[32];
long g_mgGapN;
// Guns1 2026-12-23: the Vital Suit gatling (uWp41) the same way: LP1 0.1422 s between shots (LP1b, s104 uVs05, 14 gaps;
// row interval 4), LP2 5.0 units = 0.1667 s. Your side only: LP1's enemy row is 6 (slower), LP2's enemies keep their 5.
// [LP1Test] GatlingRateScale 0.8533 (1 = LP2's); door `mission tough throw` gat_gap_units / gat_shots, `throw mgreset`.
float g_gatScale = 0.8533f;
float g_gatGap[32];
long g_gatGapN, g_gatShots;
void MgRate(u8* w, bool gat = false) {
    const float g_mgScale = gat ? ::g_gatScale : ::g_mgScale;
    float* const g_mgGap = gat ? ::g_gatGap : ::g_mgGap;
    long& g_mgGapN = gat ? ::g_gatGapN : ::g_mgGapN;
    long& g_mgShots = gat ? ::g_gatShots : ::g_mgShots;
    float v = 0.f;
    if (!Rd(w + 0x2104, &v) || !std::isfinite(v)) return;
    auto it = g_mgLast.find(w);
    float last = it == g_mgLast.end() ? v : it->second;
    float dt = 0.f;
    if (!Rd(w + 0x14, &dt) || !(dt > 0.f && dt < 8.f)) dt = 0.f;
    MgAcc& A = g_mgAcc[w];
    A.acc += dt;
    if (v > last + 1.f && v > 1.f && v < 30.f) {
        if (A.armed && A.acc < 30.f) g_mgGap[(g_mgGapN++) & 31] = A.acc;   // a shot in a burst: its gap
        A.armed = true;
        A.acc = 0.f;
        float nv = v * g_mgScale;
        if (g_mgCarry > 0 && dt > 0.f) {
            // where the countdown went on the frame it fired (<= 0): last - dt (LP2 counts down, then tests)
            const float over = last <= 0.f ? last : last - dt;
            if (over <= 0.f && over > -8.f && over > -v) { nv += (1.f - g_mgScale) * over; if (over < 0.f) g_mgCarried++; }
            if (nv < 0.01f) nv = 0.01f;
        }
        v = nv;
        Wr<float>(w + 0x2104, v);
        g_mgShots++;
    }
    if (A.acc > 30.f) A.armed = false;   // the trigger was let go: the next shot starts a new burst
    g_mgLast[w] = v;
}
void __fastcall hkShell52(u8* self, void* edx) {
    if (g_lp1Stage && g_throwOn) {
        __try { AdjustThrow(self); } __except (EXCEPTION_EXECUTE_HANDLER) {}
    }
    oShell52(self, edx);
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

// Tank 2026-12-23: a Vital Suit that isn't the enemy's (empty, yours, a partner's) with a [Life] row: LP1's life for its
// class (uVs05: LP1 5000 = 500, LP2 600). Once per suit, its share of life kept, never the co-op factor (that's enemies').
// [LP1Test] VsLifeLp1=1 (0 = LP2's).
int g_vsLife = 1;
struct VsLife { DWORD type; float base; };       // base = LP2's own class life (never scaled twice when a suit changes hands)
std::unordered_map<u8*, VsLife> g_vsDone;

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
    g_vsDone.clear();
    g_partLeft.clear();   // Tough4
    g_partLife.clear();
    g_ge.clear();   // Tough5
    g_stage = stage ? stage : "";
    g_lp1Stage = !g_stage.empty();
    LoadTable();
    g_rulesRead = -1;
}
void OnUnload(const char*) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    g_units.clear();
    g_vsDone.clear();
    g_partLeft.clear();   // Tough4
    g_partLife.clear();
    g_ge.clear();   // Tough5
    g_stage.clear();
    g_lastLife.clear();
    g_mgLast.clear();   // Tough3
    g_mgAcc.clear();   // Regress1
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
    g_frameNow = now;   // Tough4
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
            u8 cat = 0;
            if (Enemy(u) || (Rd(u + 0x1F, &cat) && (cat == 1 || (g_vsHit && cat == 2) || (g_objMelee && cat == 6)))) Wrap151(u);   // Tough2: attacker capture (Map104: objects too)
            if (g_mgScale > 0.f && g_mgScale != 1.f) { DWORD ty = 0; if (Rd(u + 0x1C, &ty) && ty == 0x04300000) MgRate(u); }   // Tough3
            if (g_gatScale > 0.f && Lp1GunsOn()) { DWORD ty = 0; u8 cs = 0; if (Rd(u + 0x1C, &ty) && ty == 0x04410000 && Rd(u + 0xCD0, &cs) && cs != 3) MgRate(u, true); }   // Guns1
            if (g_vsLife && Rd(u + 0x1F, &cat) && cat == 2 && !Enemy(u)) {   // Tank
                DWORD ty = 0, f = 0;
                auto d = g_vsDone.find(u);
                if (Rd(u + 0x1C, &ty) && Rd(u + 4, &f) && ((f & 7) == 1 || (f & 7) == 2) && (d == g_vsDone.end() || d->second.type != ty)) {
                    auto c = g_ttk.find(ClassName(u));
                    Tracked t;
                    float lf = 0.f;
                    if (c == g_ttk.end()) g_vsDone[u] = {ty, 0.f};
                    else if (Rd(u + 0x18D4, &t.baseMax) && t.baseMax > 0.f && LifeGet(u, &lf) && lf > 0.f) {
                        auto e = g_units.find(u);   // it was the enemy's: already scaled, take its own class life
                        if (e != g_units.end() && e->second.type == ty && e->second.baseMax > 0.f) t.baseMax = e->second.baseMax;
                        if (e != g_units.end()) g_units.erase(e);
                        t.ttk = c->second;
                        Apply(u, t, 1.f, true);
                        g_vsDone[u] = {ty, t.baseMax};
                        Lp1MissionLog("tough: %s life %.0f -> %.0f (LP1's)", ClassName(u).c_str(), t.baseMax, t.baseMax * t.ttk);
                    }
                }
            }
            if (Enemy(u)) {
                if (auto d = g_vsDone.find(u); d != g_vsDone.end()) {
                    // Tank: the enemy took a suit we scaled: tracked from here as it is (a new enemy would get full life
                    // back: 250 of 500 -> 500); the co-op factor follows below, its share of life kept
                    DWORD ty = 0;
                    auto c = g_ttk.find(ClassName(u));
                    if (d->second.base > 0.f && c != g_ttk.end() && Rd(u + 0x1C, &ty) && ty == d->second.type) {
                        Tracked b;
                        b.type = ty; b.baseMax = d->second.base; b.ttk = c->second;
                        g_units[u] = b;
                    }
                    g_vsDone.erase(d);
                }
                auto it = g_units.find(u);
                DWORD type = 0;
                Rd(u + 0x1C, &type);
                if (float mx = 0.f; it != g_units.end() && it->second.type != type && (it->second.type >> 8) == (type >> 8) && Rd(u + 0x18D4, &mx) &&
                    std::fabs(mx - (std::max)(1.f, it->second.baseMax * it->second.ttk * it->second.applied)) <= 0.5f)
                    it->second.type = type;   // Guns 2026-12-24: the same one, still at our max: LP2 only changed its variant byte (a waiting
                                              // pirate 0x10 -> 0 at its group's wake); as a new unit it got every factor twice (50 -> 20.8, co-op x3.06)
                if (it != g_units.end() && it->second.type != type) { g_units.erase(it); it = g_units.end(); g_partLeft.erase(u); g_partLife.erase(u); g_ge.erase(u); }   // slot reused
                if (it == g_units.end()) {
                    Tracked t;
                    t.type = type;
                    if (Rd(u + 0x18D4, &t.baseMax) && t.baseMax > 0.f) {
                        t.lf = Lp1EnemyLifeTake(u, t.baseMax);   // EnemyLife 2026-12-23: LP1's level factor once (1 if setup scaled it)
                        t.baseMax *= t.lf;
                        auto c = g_ttk.find(ClassName(u));
                        t.ttk = c != g_ttk.end() ? c->second : 1.f;
                        if (t.ttk != 1.f || g_coop != 1.f || t.lf != 1.f) { Apply(u, t, g_coop, false); g_adjusted++; }
                        g_units[u] = t;
                    }
                } else if (float mx = 0.f; (it->second.ttk != 1.f || it->second.applied != 1.f || it->second.lf != 1.f) && Rd(u + 0x18D4, &mx) &&
                           mx > 0.f && std::fabs(mx - (std::max)(1.f, it->second.baseMax * it->second.ttk * it->second.applied)) > 0.5f) {
                    // Tough 2026-11-24: the class set its life again (uAk0B at its group's wake: 24 / 24 after our 18):
                    // that is the new class value; scale it again (life fraction kept)
                    it->second.baseMax = mx * Lp1EnemyLifeTake(u, mx);   // EnemyLife 2026-12-23: LP1's level factor once (class set it itself)
                    float lf = 0.f;
                    if (LifeGet(u, &lf) && lf > 0.f) { Apply(u, it->second, g_coop, true); g_reapplied++; }
                } else if (std::fabs(it->second.applied - g_coop) > 1e-4f) {
                    Apply(u, it->second, g_coop, true);
                    g_rescaled++;
                    g_partLife.erase(u);   // Tough4: re-read below at the new max
                }
                // Tough4: a part unit (Green Eye) loses life only through part-capped hits: LP2 also takes life
                // outside slot 151's call (MG on its armour while weak points are hit: 469 lost for 188 of part
                // hits); give that back every frame
                if (!g_parts.empty() && g_parts.count(ClassName(u))) {
                    GeFrame(u, now);   // Tough5: LP1's part-break look / weak-shape stages
                    float lf = 0.f;
                    if (LifeGet(u, &lf)) {
                        auto pl = g_partLife.find(u);
                        if (pl == g_partLife.end()) g_partLife[u] = lf;
                        else if (lf > 0.f && lf < pl->second - 0.01f) { LifeSet(u, pl->second); g_partHeld++; }
                        else if (lf > pl->second) pl->second = lf;   // healed / rescaled by its class
                    }
                }
            }
            if (!Rd(u + 0xC, &u)) break;
        }
    }
}

const Lp1StageHook kHook = {"toughness (Akfix)", nullptr, OnLoad, OnFrame, nullptr, OnUnload};

}  // namespace

bool Lp1SquadGuarded(void* u) { return SquadGuarded((u8*)u); }
// Tough5: the Green Eye's model group draw bits as LP1 (lp1_ak10.cpp writes them to uBaseModel +0x158 / +0x15C every
// frame); false = no LP1 data for this unit (draw every group, as before)
bool Lp1ToughDrawMask(void* u, unsigned* w0, unsigned* w1) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    GeLook* g = GeGet((u8*)u);
    if (!g) return false;
    *w0 = g->w[0]; *w1 = g->w[1];
    return true;
}
// GreenEye 2026-11-28: the Green Eye's LP1 part state for lp1_greeneye.cpp (glow, keep masks, hit shapes)
bool Lp1ToughGeState(void* unit, Lp1GeState* out) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    u8* u = (u8*)unit;
    GeLook* g = GeGet(u);
    if (!g || !out) return false;
    out->stage = g->stage;
    auto pr = g_parts.find(ClassName(u));
    auto lf = g_partLeft.find(u);
    auto tr = g_units.find(u);
    float k = tr != g_units.end() && tr->second.applied > 0.f ? tr->second.applied : 1.f;
    for (int p = 0; p < 12; p++) {
        out->broken[p] = g->broken[p];
        float full = pr != g_parts.end() && p < (int)pr->second.lives.size() ? pr->second.lives[p] * k : 0.f;
        float left = lf != g_partLeft.end() && p < (int)lf->second.size() ? lf->second[p] : full;   // no hit yet = whole
        out->ratio[p] = g->broken[p] ? 0.f : full > 0.f ? (std::max)(0.f, (std::min)(1.f, left / full)) : 1.f;
    }
    for (int s = 0; s < 64; s++) out->shapeOn[s] = GeShapeLive(u, s);
    return true;
}   // Tough4: lp1_odds skips its lethal hit then

bool Lp1ToughWeaponHit() { u8 c = 0; return t_att151 && Rd(t_att151 + 0x1F, &c) && c == 4; }   // Vs9: lp1_difficulty.cpp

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
        HookCode((void*)0x00B209E0, (void*)hkV174Vs, (void**)&oV174Vs, "uVitalSuit::vfunc_174 0x00B209E0 (LP1 hits on your VS, Vs9)");
        HookCode((void*)0x00B3A090, (void*)hkV168Vs, (void**)&oV168Vs, "uVitalSuit::vfunc_168 0x00B3A090 (LP1 weak-spot factor on your VS, Vs9)");
    }
    // Tough3 2026-11-25: LP1's grenade throw for you on LP1 stages (hkShell52 above)
    g_throwOn = GetPrivateProfileIntW(L"LP1Test", L"GrenadeThrow", 1, ini.c_str()) != 0;
    g_squadGuard = GetPrivateProfileIntW(L"LP1Test", L"SquadGuard", 1, ini.c_str()) != 0;   // Tough4
    g_leavingGuard = GetPrivateProfileIntW(L"LP1Test", L"LeavingGuard", 1, ini.c_str()) != 0;   // Squad10
    g_falloffOn = GetPrivateProfileIntW(L"LP1Test", L"Falloff", 1, ini.c_str()) != 0;   // Tough5: LP1's distance falloff
    g_vsHit = GetPrivateProfileIntW(L"LP1Test", L"VsHitLp1", 1, ini.c_str()) != 0;   // Vs9 2026-12-22
    g_objMelee = GetPrivateProfileIntW(L"LP1Test", L"ObjMelee", 1, ini.c_str()) != 0;   // Map104 2026-12-02
    g_geLookOn = GetPrivateProfileIntW(L"LP1Test", L"GreenEyeLook", 1, ini.c_str()) != 0;   // Tough5: LP1's part-break look / stages
    {
        wchar_t b[32];
        GetPrivateProfileStringW(L"LP1Test", L"GrenadeLift", L"0.145", b, 32, ini.c_str()); g_throwLift = (float)_wtof(b);
        GetPrivateProfileStringW(L"LP1Test", L"GrenadeFuse", L"60", b, 32, ini.c_str()); g_throwFuse = (float)_wtof(b);
        GetPrivateProfileStringW(L"LP1Test", L"MgRateScale", L"0.818", b, 32, ini.c_str()); g_mgScale = (float)_wtof(b);
        g_vsLife = GetPrivateProfileIntW(L"LP1Test", L"VsLifeLp1", 1, ini.c_str());   // Tank
        GetPrivateProfileStringW(L"LP1Test", L"GatlingRateScale", L"0.8533", b, 32, ini.c_str()); g_gatScale = (float)_wtof(b);   // Guns1
        g_mgCarry = GetPrivateProfileIntW(L"LP1Test", L"MgRateCarry", 1, ini.c_str());   // Regress1 2026-12-08
    }
    if (g_throwOn) HookCode((void*)0x00DF11A0, (void*)hkShell52, (void**)&oShell52, "uShell01::vfunc_52 0x00DF11A0 (LP1 grenade throw, Tough3)");
    Log("lp1 tough: [LP1Test] Toughness=%d (LP1 stages only: lpc\\lp1_toughness.ini + co-op health per unit)", g_on);
}

long Lp1CasingsMade();   // lp1_casings.cpp (Turbo3 2026-12-23)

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
        if (v == "on") { g_dmgLog = true; g_dmgWords = args.size() > 3 && args[3] == "words"; }
        else if (v == "off") g_dmgLog = false; else if (v == "clear") g_dmg.clear();
        Json j = Json::Object(); j["ok"] = true; j["on"] = g_dmgLog; j["next"] = (double)g_dmgSeq; j["now"] = g_frameNow; return j;
    }
    if (args.size() > 1 && args[1] == "dmg") {
        unsigned since = args.size() > 3 && args[2] == "since" ? (unsigned)strtoul(args[3].c_str(), nullptr, 0) : 0;
        Json j = Json::Object(), a = Json::Array();
        for (auto& d : g_dmg) {
            if (d.seq < since) continue;
            Json x = Json::Object();
            char ad[16]; sprintf_s(ad, "0x%08X", (unsigned)(uintptr_t)d.u);
            x["seq"] = (double)d.seq; x["unit"] = std::string(ad); x["class"] = d.cls; x["in"] = d.in; x["out"] = d.out;
            x["shape"] = (double)(d.shape & 0xFF); x["flags"] = (double)d.flags; x["att"] = d.att;
            x["t"] = d.t; x["att_act"] = (double)d.attAct; x["att_dist"] = d.attDist; x["rule"] = d.rule;   // Tough4
            x["drop"] = d.drop; x["crit"] = (double)d.crit; x["vs_weak"] = d.vsWeak;   // Vs9
            x["k2"] = d.k2; x["k1"] = d.k1; x["shot_dist"] = d.shotDist;   // Tough5: falloff
            if (!d.words.empty()) x["words"] = d.words;
            a.push(x);
        }
        j["ok"] = true; j["next"] = (double)g_dmgSeq; j["calls"] = a; return j;
    }
    if (args.size() > 1 && args[1] == "falloff") {   // Tough5: falloff [on|off] (LP1's k per [Falloff] key; off = LP2's)
        if (args.size() > 2 && args[2] == "on") g_falloffOn = true;
        if (args.size() > 2 && args[2] == "off") g_falloffOn = false;
        Json j = Json::Object(), r = Json::Object();
        for (auto& kv : g_falloff) r[kv.first] = kv.second;
        j["ok"] = true; j["on"] = g_falloffOn; j["rules"] = r; j["hits"] = (double)g_falloffHits;
        j["copies"] = (double)g_falloffData.size();
        return j;
    }
    if (args.size() > 3 && args[1] == "gebreak") {   // Tough5 test: gebreak <unit addr> <part>: the part's life to 0 + LP1's break
        u8* u = (u8*)(uintptr_t)strtoul(args[2].c_str(), nullptr, 0);
        int part = atoi(args[3].c_str());
        Json j = Json::Object();
        GeLook* g = GeGet(u);
        j["ok"] = g != nullptr;
        if (!g) { j["error"] = "no Green Eye look data for that unit (LP1 stage, [PartMask] / [PartBreak], GreenEyeLook=1)"; return j; }
        auto& left = g_partLeft[u];
        auto pr = g_parts.find(ClassName(u));
        if (left.empty() && pr != g_parts.end()) {   // GreenEye2 2026-11-29: scaled like the damage path (was unscaled:
            float k = g_units[u].applied;              // the other parts' glow ratio read 1 / k after a test break)
            for (float v : pr->second.lives) left.push_back(v * (k > 0.f ? k : 1.f) * Lp1DifficultyPartLifeScale());   // Diff1: LP1 Easy x0.8
        }
        if (part >= 0 && part < (int)left.size()) left[part] = 0.f;
        GeBreak(u, part, g_frameNow);
        j["stage"] = (double)g->stage;
        return j;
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
    if (args.size() > 1 && args[1] == "throw") {   // Tough3: the LP1 grenade throw (status; `throw lift x` / `fuse x` / on|off)
        if (args.size() > 3 && args[2] == "lift") g_throwLift = (float)atof(args[3].c_str());
        if (args.size() > 3 && args[2] == "fuse") g_throwFuse = (float)atof(args[3].c_str());
        if (args.size() > 2 && args[2] == "on") g_throwOn = oShell52 != nullptr;
        if (args.size() > 2 && args[2] == "off") g_throwOn = false;
        Json j = Json::Object(), a = Json::Array(), b = Json::Array(), f = Json::Array();
        for (int i = 0; i < 3; i++) { a.push(g_lastThrow.spdIn[i]); b.push(g_lastThrow.spdOut[i]); f.push(g_lastThrow.camFwd[i]); }
        j["ok"] = true; j["on"] = g_throwOn; j["hooked"] = oShell52 != nullptr; j["lift"] = g_throwLift; j["fuse"] = g_throwFuse;
        j["throws"] = (double)g_throws; j["seen"] = (double)g_throwsSeen; j["last_in"] = a; j["last_out"] = b; j["last_cam"] = f;
        j["mg_scale"] = g_mgScale; j["mg_shots"] = (double)g_mgShots;   // Tough3: MG rate
        j["cases_made"] = (double)::Lp1CasingsMade();   // Turbo3 2026-12-23 (lp1_casings.cpp)
        j["mg_carry"] = g_mgCarry; j["mg_carried"] = (double)g_mgCarried;   // Regress1 2026-12-08
        { const long n = g_mgGapN < 32 ? g_mgGapN : 32; double sum = 0; for (long i = 0; i < n; i++) sum += g_mgGap[i];
          j["mg_gaps"] = (double)g_mgGapN; j["mg_gap_units"] = n ? sum / n : 0.0; }
        { const long n = g_gatGapN < 32 ? g_gatGapN : 32; double sum = 0; for (long i = 0; i < n; i++) sum += g_gatGap[i];   // Guns1
          j["gat_scale"] = g_gatScale; j["gat_shots"] = (double)g_gatShots; j["gat_gaps"] = (double)g_gatGapN; j["gat_gap_units"] = n ? sum / n : 0.0; }
        if (args.size() > 3 && args[2] == "mg") { g_mgScale = (float)atof(args[3].c_str()); j["mg_scale"] = g_mgScale; }
        if (args.size() > 3 && args[2] == "mgcarry") { g_mgCarry = atoi(args[3].c_str()); j["mg_carry"] = g_mgCarry; }   // Regress1
        if (args.size() > 2 && args[2] == "mgreset") { g_mgGapN = 0; g_gatGapN = 0; j["mg_gaps"] = 0.0; j["mg_gap_units"] = 0.0; }   // Regress1
        j["last_fuse_in"] = g_lastThrow.fuseIn; j["last_fuse_out"] = g_lastThrow.fuseOut; j["last_type"] = (double)g_lastThrow.type;
        return j;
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
    j["blast_hits"] = (double)g_blastHits; j["melee_hits"] = (double)g_meleeHits;   // Tough2
    j["object_melee_hits"] = (double)g_objMeleeHits; j["object_melee"] = g_objMelee; j["vs_melee_hits"] = (double)g_vsMeleeHits; j["vs_hits"] = g_vsHit; j["vs_weak_hits"] = (double)g_vsWeakHits;   // Map104
    j["blast_rules"] = (double)g_blast.size(); j["melee_rules"] = (double)g_melee.size();
    // Tough4: Green Eye parts
    j["part_rules"] = (double)g_parts.size(); j["part_hits"] = (double)g_partHits; j["parts_broken"] = (double)g_partBroken;
    j["level_hits"] = (double)Lp1DifficultyDamageHits();   // Diff2
    j["armour_hits"] = (double)g_armourHits; j["melee_blocked"] = (double)g_meleeBlocked; j["part_held"] = (double)g_partHeld;
    j["squad_guard"] = g_squadGuard; j["squad_guarded"] = (double)g_squadGuarded; j["leaving_guard"] = g_leavingGuard; j["leaving_guarded"] = (double)g_leavingGuarded;   // Squad10
    j["ge_look"] = g_geLookOn; j["ge_swaps"] = (double)g_geSwaps; j["ge_gated"] = (double)g_geGated;   // Tough5
    j["ge_stage1"] = (double)g_geStage1; j["ge_stage2"] = (double)g_geStage2;
    {
        Json ga = Json::Object();
        for (auto& kv : g_ge) {
            char ad[16], w[32]; sprintf_s(ad, "0x%08X", (unsigned)(uintptr_t)kv.first);
            sprintf_s(w, "%08lX %08lX", kv.second.w[0], kv.second.w[1]);
            Json x = Json::Object(); x["stage"] = (double)kv.second.stage; x["mask"] = std::string(w);
            x["open"] = (double)kv.second.openCtr; x["pending"] = (double)kv.second.due.size();
            ga[ad] = x;
        }
        j["ge"] = ga;
    }
    j["falloff"] = g_falloffOn; j["falloff_rules"] = (double)g_falloff.size(); j["falloff_hits"] = (double)g_falloffHits;   // Tough5
    Json pl = Json::Object();
    for (auto& kv : g_partLeft) {
        char ad[16]; sprintf_s(ad, "0x%08X", (unsigned)(uintptr_t)kv.first);
        Json v = Json::Array();
        for (float f : kv.second) v.push(f);
        pl[ad] = v;
    }
    j["parts_left"] = pl;
    return j;
}
}  // namespace door
