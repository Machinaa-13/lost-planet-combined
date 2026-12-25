// LP1's own effect sets at LP2's effect moments on LP1 stages (Fx3, 2026-12-02). Write-ups: notes\engine\effects.md
// "LP1 unit / weapon effects at LP2's provider requests (Fx3)", notes\lp1-rules\effects.md section 8.
//
// On LP1 stages LP1 creates its own sets for every unit / weapon / shell moment (sPlanetEffect::create 0x0067B140 and
// its per-kind creators; MissionDiff counted them per tour), where ours still played LP2's effect lists (efl_WP / SH /
// AK / HM ...). LP2 makes those effects in ONE place: FUN_00843c40 (thiscall effect manager; owner unit, provider table,
// index, group, info, flag; RET 0x18), reached from the provider requests 0x00847050 / 0x00847270 (1,100+ callers) and
// directly from uShell00::vfunc_93 / 94 (bullet hits), cArea::vfunc_12 and ~20 others. The provider table is the owner's
// rEffectProvider half (+0xDC: indexes < 0x40, +0xE0: 0x40..0xFF minus 0x40); its table at +0x64: +8 count, +0x14 entries; entry + 4 =
// { +4 group count, +0x10 groups }; group + 4 / + 8 = the two effect lists (rEffectList, path at +4).
// info: +0 position, +0x10 direction, +0x24 / +0x4C flags, +0x28 scale, +0x58 move line, +0x5C parent unit.
//
// Here: every request on an LP1 stage is looked up by the LP2 effect list it would make (last part of the path) and the
// owner's class in lpc\fx\twin\twin.txt (work\lp1-port\lp1_fxtwin.py, from LP1's own creators; the rules are listed
// there with their LP1 code). A matching rule makes LP1's converted set instead (lpc\fx\twin\<set>[_g<n>].efl) and LP2's
// is not made; requests without a rule run as before. Modes:
//   muzzle  on the owner (a weapon) at its muzzle joint (LP2 uWeapon mMuzzleJntNo +0x2102), group g when the holder is
//           your character, else group g2 (LP1 uWp01::vfunc_348: 0x200003E, group 0 / 50 by holder +0xD86)
//   at      a world effect at the request's position, its +Z turned to the request's direction (LP1 effects keep a
//           direction vector, default (0, 0, 1): ctor 0x004D6A60 +0x30)
//   on      on the request's parent unit (info +0x5C) or the owner, joint 0
//   drop    LP2's effect is not made and nothing replaces it (LP1 makes none at that moment)
// Every unit spawned here goes to Lp1FxDepthOffsetUnit (Crumble7: LP1's frames, no LP2 depth shift) when it exists.
// [LP1Test] FxTwin=1 (0 = LP2's effects everywhere, census still counts). Door: fxtwin [status] | census [reset] |
// reload | on | off | test <lp1 efl> (spawn at you).
#include "../door/door_internal.h"
#include "../lpc.h"
#include "mission.h"
#include "../lp2_locks.h"
#include "../liveunit.h"
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <algorithm>
#include <map>
#include <string>
#include <vector>

using door::Json;

bool Lp1FxSpawnUnit(const char* efl, const float pos[3], float yaw);   // lp1_fx.cpp
void* Lp1FxSpawnOn(const char* efl, void* parent, int joint);          // lp1_fx.cpp
bool Lp1FxLoadResList(const char* rel);                                // lp1_fx.cpp
void Lp1FxEnd(void* u);                                                // lp1_fx.cpp
void Lp1FxDepthOffsetUnit(void* unit);                                 // lp1_fx.cpp (Crumble7): no LP2 depth shift
// until Crumble7's Lp1FxDepthOffsetUnit is in the tree the linker takes this empty one (weak symbol)
void Fx3NoDepthOffset(void*) {}
#pragma comment(linker, "/alternatename:?Lp1FxDepthOffsetUnit@@YAXPAX@Z=?Fx3NoDepthOffset@@YAXPAX@Z")

namespace {

typedef unsigned char u8;
constexpr uintptr_t kReq = 0x00843C40;
constexpr int kMuzzleJnt = 0x2102;   // LP2 uWeapon mMuzzleJntNo (byte)
constexpr int kHitFlag = 0xEB8;      // LP2 uCharacter mScrAdj (+0xE00) .mHitFlag (+0xB8) = LP1 +0xFF8
constexpr int kHitPos = 0xE50;       // mScrAdj.mHitPos (+0x50) = LP1 +0xFA0
using Req_t = void(__fastcall*)(void* mgr, void* edx, u8* owner, u8* prov, unsigned idx, int sub, float* info, int flag);
Req_t oReq = nullptr;

template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
template <class T> bool Wr(void* p, T v) {
    __try { *(T*)p = v; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool RdPath(const void* res, char* b, size_t n) {   // MT resource path at +4
    __try {
        const char* s = (const char*)res + 4;
        size_t i = 0;
        for (; i + 1 < n && s[i]; i++) { if ((unsigned char)s[i] < 0x20 || (unsigned char)s[i] > 0x7E) { b[0] = 0; return false; } b[i] = s[i]; }
        b[i] = 0;
        return i > 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) { b[0] = 0; return false; }
}
const char* ClassOf(u8* obj) {   // getDTI = vtable slot 4; MtDTI name at +4
    if (!obj) return "-";
    Lp2LockSnap snap;
    __try {
        using GetDTI_t = u8*(__fastcall*)(void*, void*);
        u8* dti = ((GetDTI_t)(*(void***)obj)[4])(obj, nullptr);
        return dti ? *(const char**)(dti + 4) : "?";
    } __except (Lp2LockFault(GetExceptionCode(), snap, "lp1_fxtwin.cpp:ClassOf")) { return "?"; }
}
const std::string kTwinDir = "lpc\\fx\\twin\\";
std::string LowerS(std::string s) { for (char& c : s) c = (char)tolower((unsigned char)c); return s; }
std::string LastPart(const char* p) { const char* s = strrchr(p, '\\'); return LowerS(s ? s + 1 : p); }

// heap objects are 4-aligned user-space addresses: skip the rest without touching it (no first-chance fault)
bool Plausible(const void* p) { uintptr_t v = (uintptr_t)p; return v >= 0x10000 && v < 0x7FFF0000 && !(v & 3); }
bool IsUnit(const void* p) {   // a unit: plausible, vtable inside LP2's image
    DWORD vt = 0;
    return Plausible(p) && Rd(p, &vt) && vt >= 0x00401000 && vt < 0x01A00000;
}
// ---- the provider entry a request reads (as FUN_00843c40: FUN_00841410 / FUN_00FC7810)
// returns the effect list path of group `sub` (or the first group when sub = -1), slot A
bool ReqEfl(u8* prov, unsigned idx, int sub, char* out, size_t n, int* groups) {
    out[0] = 0;
    *groups = 0;
    unsigned i = idx & 0xFFFF;
    if (i >= 0x40) { if (i - 0x40 > 0xBF) return false; i -= 0x40; }
    unsigned cnt = 0; u8* arr = nullptr; u8* e = nullptr;
    if (!Plausible(prov)) return false;
    prov += 0x64;   // FUN_00843c40: ESI = provider + 0x64 (its "== -100" test), then FUN_00FC7810 on it
    if (!Rd(prov + 8, &cnt) || i >= cnt || !Rd(prov + 0x14, &arr) || !Plausible(arr) || !Rd(arr + 4 * i, &e) || !Plausible(e)) return false;
    u8* entry = e + 4;
    unsigned gc = 0; u8* gl = nullptr;
    if (!Rd(entry + 4, &gc) || !Rd(entry + 0x10, &gl) || !Plausible(gl) || gc > 256) return false;
    *groups = (int)gc;
    unsigned g0 = sub < 0 ? 0 : (unsigned)sub;
    for (unsigned g = g0; g < gc; g++) {
        u8* ge = nullptr; u8* res = nullptr;
        if (!Rd(gl + 4 * g, &ge) || !Plausible(ge)) { if (sub >= 0) return false; continue; }
        if (Rd(ge + 4, &res) && Plausible(res) && RdPath(res, out, n)) return true;
        if (sub >= 0) return false;
    }
    return false;
}

// ---- rules (lpc\fx\twin\twin.txt)
enum Mode { M_MUZZLE, M_AT, M_ON, M_DROP };
struct Foot { std::string cls, lp1; int g = -1, mat = 0; float settle = -1.f; int ray = 1; unsigned n = 0, none = 0, fails = 0; };   // Fx5: settle= (s, -1 = [LP1Test] FxFootSettle), ray=lp1|lp2 (landing test) | main (2: LP2's own contacts, no hk236 rule)
std::vector<Foot> g_feet;   // twin.txt "foot <class> <LP1 set> [g=<n>] [mat=<arg>]": an Akrid's foot plant
// hit=unit / hit=scene (Fx4): LP1 makes different sets for a shell hitting a unit (uShellEffect00::vfunc_42: sh0001
// group 0) and the scene (vfunc_43: sh0003 group 1, the surface's material variant, along the surface normal); LP2 asks
// the same list from both, uShell00::vfunc_93 0x00DEB4B0 (unit) and vfunc_94 0x00DEC8A0 (scene, hooked below)
struct Rule { std::string lp2, cls, lp1; Mode mode = M_AT; int g = -1, g2 = -1, mat = -1, idx = -1, gi = -1, hit = -1; float up = 0.f; bool gfloor = false, free = false, replace = false, ok = false; unsigned hits = 0, fails = 0, none = 0;
             std::vector<int> joints; unsigned jointHits = 0, jointMiss = 0; bool hold = false, lp2depth = false; };
// Fx4: contact <class> <LP1 set> g= mat=: an Akrid's ground-contact dust (LP1 uAk15::vfunc_458; see hkContactDust)
struct Contact { std::string cls, lp1; int g = 0, mat = 0; unsigned n = 0, none = 0, fails = 0; };
std::vector<Contact> g_contacts;
// Fx4: breath <LP1 set> g= joint= every=: your character's breath (LP1 uHuman::vfunc_548; see BreathFrame)
struct Breath { std::string lp1; int g = 0, joint = 11, every = 60; unsigned n = 0, fails = 0; };
std::vector<Breath> g_breath;
std::vector<Rule> g_rules;
SRWLOCK g_ruleLock = SRWLOCK_INIT;   // g_rules: rewritten by OnLoad, read here from any thread at any time
bool g_rulesRead = false, g_resLoaded = false;
int g_on = 1;
int g_earlyOn = 1;   // [LP1Test] FxTwinEarly (Hive10, KeepEarly below)
int g_offSteps = 1;   // [LP1Test] FxOffscreenSteps (below)
int g_ropeWidth = 170;   // [LP1Test] RopeWidth, percent (WidenRope)
float g_footRange = 2500.f;   // [LP1Test] FxFootRange (Fx4, below; 0 = LP2's)
int g_parentFix = 1;   // [LP1Test] FxParentFix (Fx5: SpawnOn writes the whole mParentNo)
int g_footLP1 = 1;   // [LP1Test] FxFootLP1 (Fx5: LP1's foot rule, hk236)
float g_footSettle = 0.1f;   // [LP1Test] FxFootSettle (s)
extern int g_offMask;
std::string g_stage;
DWORD g_mainThread = 0;
volatile LONG g_reqs = 0, g_twinned = 0, g_dropped = 0, g_offThread = 0;

void ReadIni() {
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    g_on = GetPrivateProfileIntW(L"LP1Test", L"FxTwin", 1, ini.c_str());
    g_earlyOn = GetPrivateProfileIntW(L"LP1Test", L"FxTwinEarly", 1, ini.c_str());
    g_offSteps = GetPrivateProfileIntW(L"LP1Test", L"FxOffscreenSteps", 1, ini.c_str());
    g_ropeWidth = GetPrivateProfileIntW(L"LP1Test", L"RopeWidth", 170, ini.c_str());
    if (g_ropeWidth < 10 || g_ropeWidth > 1000) g_ropeWidth = 170;
    wchar_t mb[32] = {};
    GetPrivateProfileStringW(L"LP1Test", L"FxOffscreenStepsMask", L"0x800", mb, 32, ini.c_str());
    g_offMask = (int)wcstol(mb, nullptr, 0) & 0x4800;
    g_footRange = (float)GetPrivateProfileIntW(L"LP1Test", L"FxFootRange", 2500, ini.c_str());
    g_footLP1 = GetPrivateProfileIntW(L"LP1Test", L"FxFootLP1", 1, ini.c_str());   // Fx5: LP1's foot rule (hk236)
    g_parentFix = GetPrivateProfileIntW(L"LP1Test", L"FxParentFix", 1, ini.c_str());   // Fx5: breath on the head joint
    wchar_t sb[32] = {};
    GetPrivateProfileStringW(L"LP1Test", L"FxFootSettle", L"0.1", sb, 32, ini.c_str());
    g_footSettle = (float)_wtof(sb);
}
void ReadRules() {
    g_rules.clear();
    g_rulesRead = true;
    FILE* f = _wfopen((g_gameDir + L"\\nativePC\\lpc\\fx\\twin\\twin.txt").c_str(), L"rb");
    if (!f) { Log("lp1 fxtwin: lpc\\fx\\twin\\twin.txt missing (python lp1-port/lp1_fxtwin.py): LP2's effects stay"); return; }
    char line[512];
    g_feet.clear();
    g_contacts.clear();
    g_breath.clear();
    while (fgets(line, sizeof line, f)) {
        char lp2[128], cls[64], mode[16], lp1[160] = "-";
        if (sscanf_s(line, "foot %63s %159s", cls, (unsigned)sizeof cls, lp1, (unsigned)sizeof lp1) == 2) {
            Foot ft; ft.cls = cls; ft.lp1 = lp1;
            if (const char* g = strstr(line, " g=")) ft.g = atoi(g + 3);
            if (const char* m = strstr(line, " mat=")) ft.mat = atoi(m + 5);
            if (const char* m = strstr(line, " settle=")) ft.settle = (float)atof(m + 8);
            if (const char* m = strstr(line, " ray=")) ft.ray = strncmp(m + 5, "lp2", 3) == 0 ? 0 : strncmp(m + 5, "main", 4) == 0 ? 2 : 1;
            g_feet.push_back(ft);
            continue;
        }
        if (sscanf_s(line, "contact %63s %159s", cls, (unsigned)sizeof cls, lp1, (unsigned)sizeof lp1) == 2) {
            Contact c; c.cls = cls; c.lp1 = lp1;
            if (const char* g = strstr(line, " g=")) c.g = atoi(g + 3);
            if (const char* m = strstr(line, " mat=")) c.mat = atoi(m + 5);
            g_contacts.push_back(c);
            continue;
        }
        if (sscanf_s(line, "breath %159s", lp1, (unsigned)sizeof lp1) == 1 && strncmp(line, "breath ", 7) == 0) {
            Breath b; b.lp1 = lp1;
            if (const char* g = strstr(line, " g=")) b.g = atoi(g + 3);
            if (const char* m = strstr(line, " joint=")) b.joint = atoi(m + 7);
            if (const char* m = strstr(line, " every=")) { int e = atoi(m + 7); b.every = e < 10 ? 10 : e; }
            g_breath.push_back(b);
            continue;
        }
        int n = sscanf_s(line, "twin %127s %63s %15s %159s", lp2, (unsigned)sizeof lp2, cls, (unsigned)sizeof cls, mode, (unsigned)sizeof mode, lp1, (unsigned)sizeof lp1);
        if (n < 3) continue;
        Rule r;
        r.lp2 = LowerS(lp2); r.cls = cls; r.lp1 = lp1;
        std::string m = mode;
        r.mode = m == "muzzle" ? M_MUZZLE : m == "on" ? M_ON : m == "drop" ? M_DROP : M_AT;
        if (const char* g = strstr(line, " g=")) r.g = atoi(g + 3);
        if (const char* g = strstr(line, " g2=")) r.g2 = atoi(g + 4);
        if (const char* m = strstr(line, " mat=")) r.mat = atoi(m + 5);
        if (const char* m = strstr(line, " idx=")) r.idx = (int)strtol(m + 5, nullptr, 0);
        if (const char* m = strstr(line, " gi=")) r.gi = (int)strtol(m + 4, nullptr, 0);
        if (const char* m = strstr(line, " hit=")) r.hit = strncmp(m + 5, "scene", 5) == 0 ? 1 : 0;
        r.gfloor = strstr(line, " gfloor") != nullptr;
        // Break5 2026-12-22: " free" (before the # comment) = a world set at the parent's position, never on it (the
        // ice shatter: the carcass is deleted 0.2-0.3 s later and a set on it would end with it)
        { const char* hash = strchr(line, '#'); const char* fr = strstr(line, " free"); r.free = fr && (!hash || fr < hash); }
        // Break5 2026-12-22: " replace" = one set of this rule per parent: a new one ends the one before (the T-ENG
        // pickup's om700005 has an endless glow element; LP2 asks Ewaiting again at every resize, ~3 per pickup, and
        // the stacked additive glows came out bigger and yellower than LP1's one red glow)
        { const char* hash = strchr(line, '#'); const char* rp = strstr(line, " replace"); r.replace = rp && (!hash || rp < hash); }
        // Break6 2026-12-23: " hold" = a kept set (LP1 keeps it while its owner's state lasts: the data post's lamp); the
        // converter holds its particles; LP2 asks for it while the stage loads, so the DLL asks again once the stage runs
        { const char* hash = strchr(line, '#'); const char* hd = strstr(line, " hold"); r.hold = hd && (!hash || hd < hash); }
        // Break8 2026-12-23: " lp2depth" = the set's units keep LP2's sprite depth offset (not on lp1_fx's no-shift
        // table, Own): the open data post's big yellow glow (LP1 depth offset -45 cm) sits on the post's axis inside
        // the core tube; with no shift the tube hid it, LP1 draws it over the tube
        { const char* hash = strchr(line, '#'); const char* ld = strstr(line, " lp2depth"); r.lp2depth = ld && (!hash || ld < hash); }
        // Break5 2026-12-22: " up=<cm>" (with " free") = that far above the parent's origin (LP1's shatter instances sit
        // on body joints; at the carcass origin the slow ice pieces started in the snow and were never seen; the
        // carcass's joint matrices are not kept up, a joint read gave (0, 0, 0))
        { const char* hash = strchr(line, '#'); const char* u = strstr(line, " up="); if (u && (!hash || u < hash)) r.up = (float)atof(u + 4); }
        // Break6 2026-12-23 (m01-VI19): " joints=<LP1 ids>" (with " free") = LP1's joint instances, one file each
        // (<set>_j<id>.efl), spawned at that joint's world position: LP1 starts its shatter pieces on the body's joints
        // (the frozen carcass keeps its joints posed until it is removed, read in LP2h on s104); joint -1 ones stay in
        // <set>.efl at the carcass + up=
        { const char* hash = strchr(line, '#'); const char* js = strstr(line, " joints=");
          if (js && (!hash || js < hash)) for (const char* q = js + 8; *q >= '0' && *q <= '9';) {
              char* e2 = nullptr; long v = strtol(q, &e2, 10); if (e2 == q) break;
              r.joints.push_back((int)v); q = e2; if (*q == ',') q++; } }
        g_rules.push_back(r);
    }
    fclose(f);
    Log("lp1 fxtwin: %zu rules (lpc\\fx\\twin\\twin.txt)", g_rules.size());
}

// ---- census (door fxtwin census): what LP2 asks for on LP1 stages, by owner class + index + group + LP2 list
struct Seen { unsigned n = 0, twinned = 0; float info[0x68 / 4] = {}; std::string parent; double last = 0;
              void* mgr = nullptr; u8* owner = nullptr; u8* prov = nullptr; int flag = 0; float lastInfo[0x68 / 4] = {}; bool hasInfo = false; };   // Dead4: the last call (fxtwin request)
std::map<std::string, Seen> g_census;
SRWLOCK g_lock = SRWLOCK_INIT;

// ---- spawning
void Quat(const float d[3], float q[4]) {   // rotation (0, 0, 1) -> d (shortest arc)
    float L = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    q[0] = q[1] = q[2] = 0.f; q[3] = 1.f;
    if (L < 1e-4f) return;
    float x = d[0] / L, y = d[1] / L, z = d[2] / L;
    if (z < -0.9999f) { q[0] = 0.f; q[1] = 1.f; q[2] = 0.f; q[3] = 0.f; return; }   // 180 degrees about y
    // axis = (0,0,1) x d = (-y, x, 0), w = 1 + z, normalised
    float qx = -y, qy = x, qw = 1.f + z, s = sqrtf(qx * qx + qy * qy + qw * qw);
    q[0] = qx / s; q[1] = qy / s; q[2] = 0.f; q[3] = qw / s;
}
bool g_lp2Depth = false;   // Break8: the spawn in progress keeps LP2's depth offset (rule " lp2depth"); game thread
void Own(void* fx) { if (fx && !g_lp2Depth) Lp1FxDepthOffsetUnit(fx); }
// Parented sets must not outlive their parent (an effect whose uCoord parent +0x24 was freed crashes at its next move:
// Cine2's frozen effects): every set spawned on a unit is kept here and ended when the parent is gone (mission frame,
// and right before each new spawn). LiveUnit: never a raw pointer across frames (Tracer).
struct Child { LiveUnit fx, parent; int rule = -1; };   // rule: a " replace" rule's index (Break5)
std::vector<Child> g_children;
volatile LONG g_orphans = 0;
void Sweep() {
    for (size_t i = 0; i < g_children.size();) {
        Child& c = g_children[i];
        u8* f = c.fx.getQuick();
        if (!f) { g_children[i] = g_children.back(); g_children.pop_back(); continue; }
        if (!c.parent.getQuick()) {
            Wr<void*>(f + 0x24, nullptr);
            Lp1FxEnd(f);
            InterlockedIncrement(&g_orphans);
            g_children[i] = g_children.back(); g_children.pop_back();
            continue;
        }
        i++;
    }
}
unsigned g_replaced = 0;   // Break5: sets ended by a " replace" rule (door fxtwin status: replaced)
// Break5: the earlier sets of a " replace" rule on this parent, and those of the same LP2 list's rules for another
// request index (the data post: LP2 asks idx 0x18 while neutral, 0x19 once when taken; LP1's neutral cyan ring and
// orange halo go when the post is taken)
bool SameListOtherIdx(int a, int b) {
    if (a < 0 || b < 0 || a >= (int)g_rules.size() || b >= (int)g_rules.size()) return false;
    const Rule& x = g_rules[a]; const Rule& y = g_rules[b];
    return x.lp2 == y.lp2 && x.idx >= 0 && y.idx >= 0 && x.idx != y.idx;
}
void EndRuleSets(u8* parent, int rule) {
    for (size_t i = 0; i < g_children.size();) {
        Child& c = g_children[i];
        if ((c.rule == rule || SameListOtherIdx(c.rule, rule)) && c.parent.is(parent)) {
            if (u8* f = c.fx.getQuick()) { Lp1FxEnd(f); g_replaced++; }
            g_children[i] = g_children.back(); g_children.pop_back();
            continue;
        }
        i++;
    }
}
void Keep(void* fx, u8* parent) {
    if (!fx || !parent) return;
    if (g_children.size() >= 1024) Sweep();
    Child c;
    c.fx.set(fx); c.parent.set(parent);
    g_children.push_back(c);
}
// Break6 2026-12-23 (s223-OB16): kept rules (" hold"). LP2 asks for the data post's lamp while the stage loads: on the
// first load before OnLoad (no twin: LP2's stars), on a later one twinned but queued and dropped at OnUnload, so the
// post had nothing. Requests of a kept rule's owner are remembered (the latest per owner) and asked again through
// hkReq once the stage has run 1 s, until a set of a kept rule is on that owner (3 tries, 1 s apart). On an LP1 stage
// (Lp1StageUp) a kept request made before OnLoad does not go to LP2 (its stars would stay next to ours).
struct KeptReq { LiveUnit owner; void* mgr = nullptr; u8* prov = nullptr; unsigned idx = 0; int sub = 0, flag = 0;
                 float info[0x68 / 4] = {}; bool hasInfo = false; int tries = 0; double next = 0; bool done = false; };
std::vector<KeptReq> g_kept;
SRWLOCK g_keptLock = SRWLOCK_INIT;
double g_loadT = 0;
unsigned g_keptAsked = 0, g_keptHeld = 0;
volatile LONG g_keptSwallowed = 0;
bool KeptStageLp1() { const char* a = CurrentArea(); return Lp1TablesLoaded() && a && strcmp(a, "aArea_1_08") == 0; }   // as lp1_boss's Lp1StageUp
bool KeptRule(const char* cls, const std::string& lp2, unsigned idx) {
    for (const Rule& r : g_rules)
        if (r.hold && r.lp2 == lp2 && _stricmp(r.cls.c_str(), cls) == 0 && (r.idx < 0 || (unsigned)r.idx == (idx & 0xFFFF))) return true;
    return false;
}
void KeepRequest(void* mgr, u8* owner, u8* prov, unsigned idx, int sub, const float* info, int flag) {
    AcquireSRWLockExclusive(&g_keptLock);
    KeptReq* k = nullptr;
    for (KeptReq& e : g_kept) if (e.owner.is(owner)) { k = &e; break; }
    if (!k) { if (g_kept.size() >= 256) g_kept.erase(g_kept.begin()); g_kept.push_back(KeptReq()); k = &g_kept.back(); }
    k->owner.set(owner); k->mgr = mgr; k->prov = prov; k->idx = idx; k->sub = sub; k->flag = flag;
    k->hasInfo = info && Rd(info, &k->info[0]);
    if (k->hasInfo) for (int i = 1; i < 0x68 / 4; i++) Rd(info + i, &k->info[i]);
    k->tries = 0; k->next = 0; k->done = false;
    ReleaseSRWLockExclusive(&g_keptLock);
}
bool KeptSetOn(u8* owner) {
    for (const Child& c : g_children)
        if (c.rule >= 0 && c.rule < (int)g_rules.size() && g_rules[c.rule].hold && c.parent.is(owner) && c.fx.getQuick()) return true;
    return false;
}
void __fastcall hkReq(void* mgr, void* edx, u8* owner, u8* prov, unsigned idx, int sub, float* info, int flag);
bool KeptBeforeLoad(void* mgr, u8* owner, u8* prov, unsigned idx, int sub, float* info, int flag) {
    // a kept rule's request while an LP1 stage loads (before OnLoad): not to LP2, asked again once the stage runs
    if (!g_stage.empty() || !prov || (idx & 0xFFFF) == 0xFFFF || g_on <= 0 || !g_rulesRead || !IsUnit(owner)) return false;
    char e0[160]; int g0 = 0;
    ReqEfl(prov, idx, sub, e0, sizeof e0, &g0);
    if (!e0[0]) return false;
    AcquireSRWLockShared(&g_ruleLock);   // OnLoad rewrites g_rules on the main thread
    bool rule = KeptRule(ClassOf(owner), LastPart(e0), idx);
    ReleaseSRWLockShared(&g_ruleLock);
    if (!rule || !KeptStageLp1()) return false;
    KeepRequest(mgr, owner, prov, idx, sub, info, flag);
    InterlockedIncrement(&g_keptSwallowed);
    return true;
}
bool AskKept(KeptReq* k, u8* o) {   // no C++ objects here (__try)
    __try { hkReq(k->mgr, nullptr, o, k->prov, k->idx, k->sub, k->hasInfo ? k->info : nullptr, k->flag); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
void KeptFrame(double now) {   // main thread, mission frame
    if (g_stage.empty() || now - g_loadT < 1.0) return;
    AcquireSRWLockShared(&g_keptLock); bool none = g_kept.empty(); ReleaseSRWLockShared(&g_keptLock);
    if (none || Lp1TableStage() != g_stage) return;   // the next stage is loading: its units' requests wait for it
    std::vector<KeptReq> ask;
    AcquireSRWLockExclusive(&g_keptLock);
    for (size_t i = 0; i < g_kept.size();) {
        KeptReq& k = g_kept[i];
        u8* o = k.owner.getQuick();
        if (!o || k.tries >= 3) { g_kept[i] = g_kept.back(); g_kept.pop_back(); continue; }
        if (!k.done && now >= k.next) {
            if (KeptSetOn(o)) { k.done = true; g_keptHeld++; }
            else { k.tries++; k.next = now + 1.0; ask.push_back(k); }
        }
        i++;
    }
    ReleaseSRWLockExclusive(&g_keptLock);
    for (KeptReq& k : ask) {
        u8* o = k.owner.getQuick();
        if (!o) continue;
        g_keptAsked++;
        if (!AskKept(&k, o)) Log("lp1 fxtwin: kept request for %s faulted", ClassOf(o));
    }
}
void* SpawnOn(const std::string& efl, u8* parent, int joint) {
    if (!g_resLoaded) { g_resLoaded = true; Lp1FxLoadResList("lpc\\fx\\twin\\twin_fx.txt"); }
    void* fx = Lp1FxSpawnOn(efl.c_str(), parent, joint);
    // Fx5: uCoord mParentNo (+0x28) is an s32 and a new effect unit has -1 there; Lp1FxSpawnOn writes only its low byte,
    // so joint 11 became 0xFFFFFF0B (-245) and LP2 put the puff at the unit's origin = your feet (Chris 2026-12-06: "the
    // snow breath ... is under his legs"). Joint 0 stays as it was (the unit itself, what the joint-0 callers expect).
    if (fx && joint > 0 && g_parentFix > 0) Wr((u8*)fx + 0x28, (int32_t)joint);
    Own(fx);
    Keep(fx, parent);
    return fx;
}
void* SpawnAt(const std::string& efl, u8* around, const float* pos, const float* dir) {
    void* fx = SpawnOn(efl, around, 0);
    if (!fx) return nullptr;
    if (!g_children.empty() && g_children.back().fx.raw() == fx) g_children.pop_back();   // a world effect: no parent
    float q[4] = {0, 0, 0, 1};
    if (dir) Quat(dir, q);
    __try {
        *(void**)((u8*)fx + 0x24) = nullptr;
        float* p = (float*)((u8*)fx + 0x30); p[0] = pos[0]; p[1] = pos[1]; p[2] = pos[2];
        float* r = (float*)((u8*)fx + 0x40); for (int i = 0; i < 4; i++) r[i] = q[i];
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    return fx;
}
// ---- LP1's floor material at a point (lpc\<stage>\sound\floormat.bin, Sound5's LP1 Havok triangles + material byte;
// the same file lp1_snowfeel / lp1_unitsfx read): the nearest triangle within 40 cm, as lp1_unitsfx's bullet hits
struct Floor { float x0 = 0, z0 = 0, cell = 1; uint32_t nx = 0, nz = 0; std::vector<float> v; std::vector<uint32_t> t, start, ref; } g_floor;
bool LoadFloor(const std::string& stage) {
    g_floor = Floor();
    FILE* f = _wfopen((g_gameDir + L"\\nativePC\\lpc\\" + std::wstring(stage.begin(), stage.end()) + L"\\sound\\floormat.bin").c_str(), L"rb");
    if (!f) return false;
    struct { char m[4]; uint32_t ver, nv, nt; float x0, z0, cell; uint32_t nx, nz; } h;
    bool ok = fread(&h, sizeof h, 1, f) == 1 && !memcmp(h.m, "LPFM", 4) && h.ver == 1 && h.nx && h.nz &&
              (uint64_t)h.nx * h.nz < 4000000 && h.nv < 4000000 && h.nt < 4000000;
    if (ok) {
        g_floor.x0 = h.x0; g_floor.z0 = h.z0; g_floor.cell = h.cell; g_floor.nx = h.nx; g_floor.nz = h.nz;
        g_floor.v.resize((size_t)h.nv * 3); g_floor.t.resize((size_t)h.nt * 4); g_floor.start.resize((size_t)h.nx * h.nz + 1);
        ok = fread(g_floor.v.data(), 4, g_floor.v.size(), f) == g_floor.v.size() &&
             fread(g_floor.t.data(), 4, g_floor.t.size(), f) == g_floor.t.size() &&
             fread(g_floor.start.data(), 4, g_floor.start.size(), f) == g_floor.start.size();
        if (ok) { g_floor.ref.resize(g_floor.start.back()); ok = fread(g_floor.ref.data(), 4, g_floor.ref.size(), f) == g_floor.ref.size(); }
        for (size_t i = 0; ok && i < g_floor.t.size(); i += 4) ok = g_floor.t[i] < h.nv && g_floor.t[i + 1] < h.nv && g_floor.t[i + 2] < h.nv;
        for (size_t i = 0; ok && i < g_floor.ref.size(); i++) ok = g_floor.ref[i] < h.nt;
    }
    fclose(f);
    if (!ok) g_floor = Floor();
    return ok;
}
float Dot3(const float* a, const float* b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
float TriDist2(const float* q, const float* A, const float* Bv, const float* C) {   // Ericson's closest point on a triangle
    float ab[3], ac[3], ap[3], bp[3], cq[3], cp[3];
    for (int c = 0; c < 3; c++) { ab[c] = Bv[c] - A[c]; ac[c] = C[c] - A[c]; ap[c] = q[c] - A[c]; bp[c] = q[c] - Bv[c]; cq[c] = q[c] - C[c]; }
    float d1 = Dot3(ab, ap), d2 = Dot3(ac, ap), d3 = Dot3(ab, bp), d4 = Dot3(ac, bp), d5 = Dot3(ab, cq), d6 = Dot3(ac, cq);
    float va = d3 * d6 - d5 * d4, vb = d5 * d2 - d1 * d6, vc = d1 * d4 - d3 * d2;
    if (d1 <= 0 && d2 <= 0) { for (int c = 0; c < 3; c++) cp[c] = A[c]; }
    else if (d3 >= 0 && d4 <= d3) { for (int c = 0; c < 3; c++) cp[c] = Bv[c]; }
    else if (vc <= 0 && d1 >= 0 && d3 <= 0) { float v = d1 / (d1 - d3); for (int c = 0; c < 3; c++) cp[c] = A[c] + v * ab[c]; }
    else if (d6 >= 0 && d5 <= d6) { for (int c = 0; c < 3; c++) cp[c] = C[c]; }
    else if (vb <= 0 && d2 >= 0 && d6 <= 0) { float w = d2 / (d2 - d6); for (int c = 0; c < 3; c++) cp[c] = A[c] + w * ac[c]; }
    else if (va <= 0 && (d4 - d3) >= 0 && (d5 - d6) >= 0) {
        float w = (d4 - d3) / ((d4 - d3) + (d5 - d6));
        for (int c = 0; c < 3; c++) cp[c] = Bv[c] + w * (C[c] - Bv[c]);
    } else {
        float den = va + vb + vc;
        if (fabsf(den) < 1e-12f) return 1e30f;
        float v = vb / den, w = vc / den;
        for (int c = 0; c < 3; c++) cp[c] = A[c] + ab[c] * v + ac[c] * w;
    }
    float e = 0;
    for (int c = 0; c < 3; c++) e += (q[c] - cp[c]) * (q[c] - cp[c]);
    return e;
}
int NearMaterial(const float* q, float maxD) {
    const Floor& F = g_floor;
    if (!F.nx) return -1;
    int gx = (int)floorf((q[0] - F.x0) / F.cell), gz = (int)floorf((q[2] - F.z0) / F.cell);
    float best = maxD * maxD;
    int mat = -1;
    for (int dz = -1; dz <= 1; dz++) for (int dx = -1; dx <= 1; dx++) {
        int x = gx + dx, z = gz + dz;
        if (x < 0 || z < 0 || x >= (int)F.nx || z >= (int)F.nz) continue;
        size_t k = (size_t)z * F.nx + x;
        for (uint32_t i = F.start[k]; i < F.start[k + 1]; i++) {
            const uint32_t* t = &F.t[(size_t)F.ref[i] * 4];
            float e = TriDist2(q, &F.v[(size_t)t[0] * 3], &F.v[(size_t)t[1] * 3], &F.v[(size_t)t[2] * 3]);
            if (e < best) { best = e; mat = (int)(t[3] & 0xFF); }
        }
    }
    return mat;
}
int MaterialVariant(int m, int arg) {   // LP1 sPlanetEffect::materialVariant 0x0067B2E0 (arg 1: material 1 -> 100)
    if (m < 0) return -1;
    if (m == 0 || m == 8) return 0;
    if (m == 1) return arg ? 100 : 0;
    if (m == 2 || m == 4 || m == 5 || m == 0xF || m == 0x11 || m == 0x12 || m == 0x1F) return 2;
    if (m == 3 || m == 0xB || m == 0xC || (m >= 0x14 && m <= 0x19) || (m >= 0x1B && m <= 0x1E) || m == 0x20 || m == 0x22 || m == 0x23) return 3;
    if (m == 6 || m == 7) return 8;
    if (m == 9 || m == 0xFF) return 5;
    if (m == 10) return 12;
    if (m == 0x13 || m == 0xFD) return 7;
    if (m == 0x1A || m == 0x21) return 6;
    if (m == 0x24) return 10;
    if (m == 0x25) return 11;
    if (m == 0x26) return 9;
    if (m == 0x27) return 4;
    return 1;
}
std::map<std::string, bool> g_files;   // lpc file there? (LP2's loader treats a missing file as fatal; no log spam)
bool EflThere(const std::string& rel) {
    auto it = g_files.find(rel);
    if (it != g_files.end()) return it->second;
    std::wstring w = g_gameDir + L"\\nativePC\\" + std::wstring(rel.begin(), rel.end()) + L".efl";
    return g_files[rel] = GetFileAttributesW(w.c_str()) != INVALID_FILE_ATTRIBUTES;
}
std::string WithGroup(const std::string& base, int g) {
    if (g < 0) return base;
    char b[16];
    _snprintf_s(b, _TRUNCATE, "_g%d", g);
    return base + b;
}
bool HeldByYou(u8* weapon) {
    u8* holder = nullptr;
    void* me = Lp1MissionPlayer();
    return me && Rd(weapon + 0x24, &holder) && holder == me;
}
// true = handled (LP2's effect is not made)
// LP2 asks for most unit / shell effects from its worker threads (the unit move jobs): only the game thread spawns
// (lp1_fx's caches and LP2's VFR create are used from the mission frame only), so a request on another thread is
// queued (LiveUnit owner / parent) and made at the next mission frame (<= one frame later; LP2's is not made).
bool Do(const Rule& r, u8* owner, u8* parent, float pos[3], float dir[3], int joint, unsigned idx);
struct Pending { int rule = -1, foot = -1, footLP1 = 0, dust = -1, contact = -1; float down = 0; unsigned idx = 0; float pos[3] = {}, dir[3] = {0, 0, 1}; int joint = -1; LiveUnit owner, parent; bool hasParent = false; double t = 0; };
std::vector<Pending> g_pending;
SRWLOCK g_pendLock = SRWLOCK_INIT;
volatile LONG g_queued = 0, g_queueLost = 0;
void Enqueue(Pending& p) {
    AcquireSRWLockExclusive(&g_pendLock);
    if (g_pending.size() < 2048) { g_pending.push_back(p); InterlockedIncrement(&g_queued); }
    else InterlockedIncrement(&g_queueLost);
    ReleaseSRWLockExclusive(&g_pendLock);
}
// Hive10 2026-12-22: requests made while the NEXT LP1 stage is still loading. A stage's units ask for their standing
// effects when they are made, the twins only switch on (OnLoad) at the stage's first frame: on some stage
// changes (s223 / s104 -> s111, 1.3 s) all the eggs kept LP2's egg light (orange halo + dark blotch). A matching "on" rule is kept here
// (LP2's effect is not made) and done at the first frame of that stage. [LP1Test] FxTwinEarly=0 = before.
struct Early { int rule = -1, joint = -1; unsigned idx = 0; std::string lp2, stage; LiveUnit owner, parent; bool hasParent = false; };
std::vector<Early> g_early;   // g_pendLock
volatile LONG g_earlyKept = 0, g_earlyDone = 0;
// The list's effect name can't be read on some loads (half of the eggs' requests: "?" in the census, LP2 still makes its
// effect): a rule with its own class and idx= matches without the name.
bool RuleFits(const Rule& r, const std::string& lp2, const char* cls, unsigned idx) {
    bool byIdx = r.idx >= 0 && (unsigned)r.idx == (idx & 0xFFFF);
    if (r.idx >= 0 && !byIdx) return false;
    if (r.cls != "*" && _stricmp(r.cls.c_str(), cls) != 0) return false;
    return lp2 == "?" ? g_earlyOn > 0 && byIdx && r.cls != "*" : r.lp2 == lp2 || r.lp2 == "*";
}
// Doors1 2026-12-23: every matching rule is kept, as hkReq makes every matching one (the data post's request has two: ring and
// core light; only the first came on a first load). A " hold" rule's request is also handed to Break6's KeptFrame.
bool KeepEarly(void* mgr, u8* owner, u8* prov, unsigned idx, int sub, float* info, int flag) {
    if (g_on <= 0 || g_earlyOn <= 0 || !g_rulesRead) return false;
    std::string next;
    if (g_stage.empty() && (next = Lp1TableStage()).empty()) return false;   // LP2's own chapters
    char efl[160];
    int groups = 0;
    ReqEfl(prov, idx, sub, efl, sizeof efl, &groups);
    std::string lp2 = efl[0] ? LastPart(efl) : std::string("?");
    const char* cls = ClassOf(owner);
    Early e;
    std::vector<std::pair<int, std::string>> fit;   // rule, its LP2 effect name
    bool hold = false;
    AcquireSRWLockShared(&g_ruleLock);
    for (size_t i = 0; i < g_rules.size(); i++) {
        const Rule& r = g_rules[i];
        if (r.mode == M_ON && r.hit < 0 && r.lp2 != "*" && RuleFits(r, lp2, cls, idx)) { fit.push_back({(int)i, r.lp2}); hold = hold || r.hold; }
    }
    ReleaseSRWLockShared(&g_ruleLock);
    if (fit.empty()) return false;
    if (next.empty()) next = Lp1TableStage();
    if (next.empty() || next == g_stage) return false;   // the stage is on: the normal way
    u8* parent = nullptr;
    if (info) {
        Rd((u8*)info + 0x5C, &parent);
        if (!IsUnit(parent)) parent = nullptr;
        uint32_t jw = 0xFFFFFFFF; Rd(info + 0xB, &jw); if (jw < 256) e.joint = (int)jw;
    }
    e.idx = idx; e.stage = next;
    e.owner.set(owner);
    if (parent) { e.parent.set(parent); e.hasParent = true; }
    AcquireSRWLockExclusive(&g_pendLock);
    if (!g_early.empty() && g_early[0].stage != next) g_early.clear();
    bool kept = g_early.size() + fit.size() <= 512;
    if (kept) for (auto& f : fit) { e.rule = f.first; e.lp2 = f.second; g_early.push_back(e); InterlockedIncrement(&g_earlyKept); }
    ReleaseSRWLockExclusive(&g_pendLock);
    if (kept && hold && IsUnit(owner)) KeepRequest(mgr, owner, prov, idx, sub, info, flag);
    return kept;
}
void DoEarly() {   // the stage's first mission frame
    if (g_early.empty()) return;
    std::vector<Early> v;
    AcquireSRWLockExclusive(&g_pendLock); v.swap(g_early); ReleaseSRWLockExclusive(&g_pendLock);
    unsigned made = 0, gone = 0;
    for (Early& e : v) {
        u8* owner = e.stage == g_stage ? e.owner.getQuick() : nullptr;
        u8* parent = e.hasParent ? e.parent.getQuick() : nullptr;
        if (!owner || (e.hasParent && !parent) || e.rule >= (int)g_rules.size() || g_rules[e.rule].lp2 != e.lp2) { gone++; continue; }
        float pos[3] = {}, dir[3] = {0, 0, 1};
        if (Do(g_rules[e.rule], owner, parent, pos, dir, e.joint, e.idx)) { made++; InterlockedIncrement(&g_earlyDone); }
    }
    Log("lp1 fxtwin: %s: %u standing effect(s) asked for while the stage loaded: %u made, %u units gone", g_stage.c_str(), (unsigned)v.size(), made, gone);
}
bool Twin(const Rule& r, u8* owner, float* info, unsigned idx, bool main, const float* normal = nullptr) {
    if (r.mode == M_DROP) {   // Dead3 2026-12-10: per rule too (fxtwin status "rules": the drop rules' counts)
        InterlockedIncrement(&g_dropped); const_cast<Rule&>(r).hits++; return true;
    }
    if (!r.ok) return false;   // its LP1 file is not installed: LP2's effect
    float pos[3] = {}, dir[3] = {0, 0, 1};
    u8* parent = nullptr;
    int joint = -1;
    if (info) {
        Rd(info + 0, &pos[0]); Rd(info + 1, &pos[1]); Rd(info + 2, &pos[2]);
        Rd(info + 4, &dir[0]); Rd(info + 5, &dir[1]); Rd(info + 6, &dir[2]);
        Rd((u8*)info + 0x5C, &parent);
        if (!IsUnit(parent)) parent = nullptr;   // info +0x5C is not always a unit
        uint32_t jw = 0xFFFFFFFF; Rd(info + 0xB, &jw); if (jw < 256) joint = (int)jw;   // info +0x2C: parent joint (-1: none)
    }
    if (normal) for (int k = 0; k < 3; k++) dir[k] = normal[k];   // a scene hit: LP1 points the set along the surface normal
    if (main) return Do(r, owner, parent, pos, dir, joint, idx);
    Pending p;
    p.rule = (int)(&r - g_rules.data()); p.idx = idx; p.joint = joint; p.t = door::Now();
    for (int k = 0; k < 3; k++) { p.pos[k] = pos[k]; p.dir[k] = dir[k]; }
    p.owner.set(owner);
    if (parent) { p.parent.set(parent); p.hasParent = true; }
    Enqueue(p);
    return true;
}
// Break6: a unit's joint world position by LP1 joint id (+0x258 id -> index map, +0x254 joints 0x90 each, +0x80)
bool FxJointPos(u8* u, int id, float out[3]) {
    u8* remap = nullptr; u8* J = nullptr; u8 ix = 0xFF; uint32_t n = 0;
    if (!Rd(u + 0x258, &remap) || !Rd(u + 0x254, &J) || !remap || !J || id < 0 || id > 255) return false;
    if (!Rd(remap + id, &ix) || ix == 0xFF || !Rd(u + 0x250, &n) || ix >= n) return false;
    return Rd(J + ix * 0x90 + 0x80, &out[0]) && Rd(J + ix * 0x90 + 0x84, &out[1]) && Rd(J + ix * 0x90 + 0x88, &out[2])
        && std::isfinite(out[0]) && std::isfinite(out[1]) && std::isfinite(out[2]);
}
bool Do(const Rule& r, u8* owner, u8* parent, float pos[3], float dir[3], int joint, unsigned idx) {
    std::string base = kTwinDir + r.lp1;
    Rule rr = r;   // gi: LP2 picks the request index by size where LP1 picks the group (T-ENG: 4 sizes each)
    if (r.gi >= 0) rr.g = rr.g2 = (int)(idx & 0xFFFF) - r.gi;
    if (r.gfloor) {   // Fx4: LP1 picks group g with mScrAdj.mHitFlag (LP2 +0xEB8) bit 0 set, g + 1 without (uAk01 fall)
        uint32_t hf = 0;
        if (Rd(owner + kHitFlag, &hf) && !(hf & 1)) { rr.g++; rr.g2++; }
    }
    float world[3] = {pos[0], pos[1], pos[2]};   // a parented request's position is local to the parent's joint
    if (parent) { Rd(parent + 0x30, &world[0]); Rd(parent + 0x34, &world[1]); Rd(parent + 0x38, &world[2]); }
    std::string vsuf;
    if (r.mat >= 0) {   // LP1 passes the hit / floor material: its variant's instances (lpc file _v<n>; none = LP1 makes nothing)
        int m = NearMaterial(world, parent ? 150.f : 40.f);
        int v = MaterialVariant(m < 0 ? 0 : m, r.mat);
        char b[16];
        _snprintf_s(b, _TRUNCATE, "_v%d", v);
        vsuf = b;
    }
    Rule& w = const_cast<Rule&>(r);
    std::string e;
    if (r.mode == M_MUZZLE) e = WithGroup(base, HeldByYou(owner) ? rr.g : (rr.g2 >= 0 ? rr.g2 : rr.g)) + vsuf;
    else e = WithGroup(base, rr.g) + vsuf;
    const bool jointSets = parent && r.free && !r.joints.empty();
    if (!jointSets && !EflThere(e)) { w.none++; return vsuf.size() > 0; }   // a variant without instances: LP1 makes nothing
    void* fx = nullptr;
    if (r.mode == M_MUZZLE) {
        u8 j = 1;
        Rd(owner + kMuzzleJnt, &j);
        fx = SpawnOn(e, owner, j);
    } else if (r.mode == M_ON) {
        u8* on = parent ? parent : owner;
        int ri = (int)(&r - g_rules.data());
        if (r.replace) EndRuleSets(on, ri);
        g_lp2Depth = r.lp2depth;
        fx = SpawnOn(e, on, joint < 0 ? 0 : joint);
        g_lp2Depth = false;
        if (fx && r.replace && !g_children.empty() && g_children.back().fx.raw() == fx) g_children.back().rule = ri;
    } else if (parent && r.free) {   // Break5: at the parent, not on it (pos is local to it: the parent's position)
        float at[3] = {world[0], world[1] + r.up, world[2]};
        if (EflThere(e)) fx = SpawnAt(e, parent, at, dir);
        for (int jid : r.joints) {   // Break6: LP1's joint instances at the joint (a bad read: the carcass + up=, as before)
            std::string ej = e + "_j" + std::to_string(jid);
            if (!EflThere(ej)) continue;
            float jp[3] = {};
            bool ok = FxJointPos(parent, jid, jp);
            float dx = jp[0] - world[0], dy = jp[1] - world[1], dz = jp[2] - world[2];
            if (!ok || !(dx * dx + dy * dy + dz * dz < 800.f * 800.f) || (jp[0] == 0.f && jp[1] == 0.f && jp[2] == 0.f)) {
                for (int k = 0; k < 3; k++) jp[k] = at[k];
                w.jointMiss++;
            } else w.jointHits++;
            void* f2 = SpawnAt(ej, parent, jp, dir);
            if (!fx) fx = f2;
        }
    } else if (parent) {   // as LP2 places its own: on the parent's joint, the position / direction local to it
        fx = SpawnOn(e, parent, joint < 0 ? 0 : joint);
        if (fx) {
            float q[4];
            Quat(dir, q);
            for (int k = 0; k < 3; k++) Wr((u8*)fx + 0x30 + 4 * k, pos[k]);
            for (int k = 0; k < 4; k++) Wr((u8*)fx + 0x40 + 4 * k, q[k]);
        }
    } else {
        if (pos[0] == 0.f && pos[1] == 0.f && pos[2] == 0.f) { Rd(owner + 0x30, &pos[0]); Rd(owner + 0x34, &pos[1]); Rd(owner + 0x38, &pos[2]); }
        fx = SpawnAt(e, owner, pos, dir);
    }
    if (fx) { w.hits++; InterlockedIncrement(&g_twinned); return true; }
    w.fails++;
    return false;   // the LP1 file is missing: LP2's effect rather than nothing
}

// Fx4: uShell00::vfunc_94 0x00DEC8A0 = a shell hits the scene (thiscall (pos, normal, attribute, material, hit record),
// RET 0x14; LP2's twin of LP1 uShellEffect00::vfunc_43, called from FUN_00e4b790 when the hit record +0x3D5 is set, else
// vfunc_93 = a unit). Its effect requests (0x00843C40 on this thread, inside the call) are the scene hits; the normal
// is kept for the LP1 set's direction.
struct SceneHit { int depth = 0; float n[3] = {0, 1, 0}; bool hasN = false; };
thread_local SceneHit t_scene;
volatile LONG g_sceneHits = 0, g_sceneNoNormal = 0;
float g_lastScene[6] = {};   // door fxtwin status: the last scene hit's position + normal
constexpr uintptr_t kShellHitScene = 0x00DEC8A0;
using ShellHitScene_t = void(__fastcall*)(u8* self, void* edx, float* pos, float* nrm, unsigned attr, unsigned mat, void* rec);
ShellHitScene_t oShellHitScene = nullptr;
void __fastcall hkShellHitScene(u8* self, void* edx, float* pos, float* nrm, unsigned attr, unsigned mat, void* rec) {
    SceneHit saved = t_scene;
    t_scene.depth = saved.depth + 1;
    float n[3];
    t_scene.hasN = nrm && Rd(nrm, &n[0]) && Rd(nrm + 1, &n[1]) && Rd(nrm + 2, &n[2]) && std::isfinite(n[0]) && std::isfinite(n[1]) && std::isfinite(n[2]);
    if (t_scene.hasN) {
        float l = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        t_scene.hasN = l > 0.5f && l < 1.5f;
        if (t_scene.hasN) for (int k = 0; k < 3; k++) t_scene.n[k] = n[k] / l;
    }
    if (!g_stage.empty()) { InterlockedIncrement(&g_sceneHits); if (!t_scene.hasN) InterlockedIncrement(&g_sceneNoNormal); }
    if (pos) { Rd(pos, &g_lastScene[0]); Rd(pos + 1, &g_lastScene[1]); Rd(pos + 2, &g_lastScene[2]); }
    for (int k = 0; k < 3; k++) g_lastScene[3 + k] = t_scene.n[k];
    oShellHitScene(self, edx, pos, nrm, attr, mat, rec);
    t_scene = saved;
}

// The grapple's rope on LP1 stages (Pirate2 2026-12-24). LP1 has it in uWp00's own model (wp00.mod mesh groups 1 / 10, a
// 3-sided tube 2.0 x 2.3 cm along 16 joints); LP2 as effect 0x40 of the gun (uWp00::playAnchorEffect 0x00C88890, model
// efm7017), which it draws 1.0-1.5 cm thick, on LP2's own maps too. The effect unit's mScale x / y is the thickness alone (z =
// along the rope): [LP1Test] RopeWidth=170 percent (100 = LP2's). LP2 maps are not touched (g_stage empty).
// 170 lies between two measurements against LP1 (from 1 m 125, from the shaft's floor 210; LP1's camera distance estimated).
volatile LONG g_ropes = 0;
void WidenRope(u8* made) {   // MtArray of the effect units the request made: +4 count, +0x10 data
    DWORD n = 0;
    u8 *list = nullptr, *fx = nullptr;
    if (g_ropeWidth == 100 || !Plausible(made) || !Rd(made + 4, &n) || !Rd(made + 0x10, &list) || n > 16 || !Plausible(list)) return;
    for (DWORD i = 0; i < n; i++) {
        if (!Rd(list + 4 * i, &fx) || !Plausible(fx)) continue;
        for (int k = 0; k < 2; k++) Wr(fx + 0x50 + 4 * k, g_ropeWidth / 100.f);
        InterlockedIncrement(&g_ropes);
    }
}

void __fastcall hkReq(void* mgr, void* edx, u8* owner, u8* prov, unsigned idx, int sub, float* info, int flag) {
    if (prov && (idx & 0xFFFF) != 0xFFFF && KeepEarly(mgr, owner, prov, idx, sub, info, flag)) return;
    if (KeptBeforeLoad(mgr, owner, prov, idx, sub, info, flag)) return;   // Break6: a kept rule's request before OnLoad
    if (g_stage.empty() || !prov || (idx & 0xFFFF) == 0xFFFF) { oReq(mgr, edx, owner, prov, idx, sub, info, flag); return; }
    InterlockedIncrement(&g_reqs);
    char efl[160];
    int groups = 0;
    ReqEfl(prov, idx, sub, efl, sizeof efl, &groups);
    const char* cls = ClassOf(owner);
    std::string lp2 = efl[0] ? LastPart(efl) : std::string("?");
    bool main = GetCurrentThreadId() == g_mainThread;
    if (!g_rulesRead && main) ReadRules();
    bool done = false;
    if (g_on > 0) {   // every matching rule (an LP1 moment can make two sets, e.g. a hit + its em__ glow)
        for (Rule& r : g_rules) {
            if (!RuleFits(r, lp2, cls, idx)) continue;
            if (r.hit >= 0 && r.hit != (t_scene.depth > 0 ? 1 : 0)) continue;
            if (!main) InterlockedIncrement(&g_offThread);
            done = Twin(r, owner, info, idx, main, r.hit == 1 && t_scene.hasN ? t_scene.n : nullptr) || done;
        }
        if (done && KeptRule(cls, lp2, idx) && IsUnit(owner)) KeepRequest(mgr, owner, prov, idx, sub, info, flag);   // Break6
    }
    {
        char key[256];
        _snprintf_s(key, _TRUNCATE, "%s|%X|%d|%s", cls, idx & 0xFFFF, sub, efl[0] ? efl : "?");
        AcquireSRWLockExclusive(&g_lock);
        Seen& s = g_census[key];
        if (s.n++ == 0 && info) { for (int i = 0; i < 0x68 / 4; i++) Rd(info + i, &s.info[i]); u8* p = nullptr; Rd((u8*)info + 0x5C, &p); s.parent = IsUnit(p) ? ClassOf(p) : "-"; }
        if (done) s.twinned++;
        s.mgr = mgr; s.owner = owner; s.prov = prov; s.flag = flag;
        s.hasInfo = info && Rd(info, &s.lastInfo[0]);
        if (s.hasInfo) for (int i = 1; i < 0x68 / 4; i++) Rd(info + i, &s.lastInfo[i]);
        s.last = door::Now();
        ReleaseSRWLockExclusive(&g_lock);
    }
    if (!done) {
        oReq(mgr, edx, owner, prov, idx, sub, info, flag);
        if ((idx & 0xFFFF) == 0x40 && cls && !strcmp(cls, "uWp00")) WidenRope((u8*)(uintptr_t)(unsigned)flag);
    }
}

// ---- Akrid foot plants. LP1: a motion's foot event -> 0x00715A80 -> effect id from the class's vfunc_225 (uAkrid
// 0x007BA8E0: 0x4000033 / 34 = ak__10 / 11; uAk00 0x007262C0: 0x400003B / 3C = ak0001; uAk09 0x00754840: 0x4000062 =
// ak0907 group 0) -> 0x0067ECE0(id, the floor's material): the set's variant materialVariant(m, 0). LP2 reports a foot
// contact through uCharacterBase::vfunc_332 (0x009B7C40, thiscall (pos, joint, material), RET 0xC; Sound5 hooks the
// function itself, lp1_snowfeel chains slot 332 of the humans' vtables): chained here per Akrid class vtable that has a
// "foot" line, so every hook in the chain still runs.
void FootNow(int fi, u8* self, float p[3]);
void DustNow(int kind, u8* self, float p[3]);
using FootSe_t = void(__fastcall*)(u8* self, void* edx, const float* pos, int joint, int material);
constexpr int kSlotFoot = 0x530;
std::map<DWORD, FootSe_t> g_footOrig;
std::map<DWORD, int> g_footRule;   // vtable -> g_feet index (-1 none)
volatile LONG g_footCalls = 0;
// Fx5 (test): every foot contact of a class with a foot line by joint / act / camera distance (door fxtwin feetlog)
bool g_footLogOn = false;   // door fxtwin feetlog on
thread_local bool t_in236 = false;   // inside uCharacterBase::vfunc_236 (LP1 footContacts' twin)
std::map<std::string, unsigned> g_footLog;
SRWLOCK g_footLogLock = SRWLOCK_INIT;
std::vector<std::string> g_footSeq;   // Fx5 test: foot transitions in order
std::map<uint64_t, double> g_footLast;   // (unit, joint) -> last transition time (door clock)
bool CameraPoint(float c[3]) {   // [0x01852070] +0x50 -> uCamera, mCameraPos +0x40
    u8* a = nullptr; u8* cam = nullptr;
    return Rd((void*)0x01852070, &a) && Plausible(a) && Rd(a + 0x50, &cam) && Plausible(cam) && Rd(cam + 0x40, &c[0]) && Rd(cam + 0x44, &c[1]) && Rd(cam + 0x48, &c[2]);
}
void FootLog(u8* self, int joint, const float* pos) {
    unsigned short act = 0;
    Rd(self + 0xB78, &act);
    float c[3], p[3];
    int d = -1;
    if (pos && CameraPoint(c) && Rd(pos, &p[0]) && Rd(pos + 1, &p[1]) && Rd(pos + 2, &p[2]))
        d = (int)(sqrtf((p[0] - c[0]) * (p[0] - c[0]) + (p[1] - c[1]) * (p[1] - c[1]) + (p[2] - c[2]) * (p[2] - c[2])) / 500.f) * 5;
    uint32_t st = 0;
    Rd(self + 0xCC0, &st);   // uCharacterBase mStatus (LP1 +0xBEC; bit 13 = LP1's Akrid foot gate)
    char k[160];
    _snprintf_s(k, _TRUNCATE, "%s j%d a%d,%d d%d s%d %s", ClassOf(self), joint, act & 0xFF, act >> 8, d, (st >> 13) & 1, t_in236 ? "fc" : "other");
    AcquireSRWLockExclusive(&g_footLogLock);
    g_footLog[k]++;
    ReleaseSRWLockExclusive(&g_footLogLock);
}
// ---- Fx5: LP1's foot rule for an Akrid with a foot line. LP2's uCharacterBase::vfunc_236 0x009D2FD0 is LP1's
// uCharacter::footContacts 0x00715A80 (same event list: count +0x19EC, joints +0x19F0, the joint flags stored at the IK
// callback +0x1A08; joints +0x254 by the id map +0x258, 0x90 each, flags +4, world translation +0x80), but:
//  - LP2's "down" bit (joint +4 bit 2, set by the IK callback uCharacterBase::vfunc_22 0x009C51E0 against the waist
//    plane) flickers: uModel::vfunc_14 0x004EAE60 moves mWaistAdjust +0x278 by mWaistAdjustSpeed (2) per frame toward a
//    target from mBasePlane, and at LP2's ~70 fps the target swaps every frame (7.3 <-> 9.3 cm), so a foot near the plane
//    lands / lifts every frame. Real LP1 (lp1_foottrace, the mound uAk00 70 s): 52 / 71 landings, 2 of them down for
//    < 0.1 s; ours: 184..271 landings, about 60 % of them down < 0.1 s. A transition counts here only after the new
//    state held [LP1Test] FxFootSettle seconds (0.1: LP1's own transitions keep 65 of 71; ours 77 of 272).
//  - LP1 plants on a landing only when its ray hits (0x0070FB00: 50 up, 15 + heel x 1.25 + 1 down; LP2 asks 150) and
//    makes the same set on a lift when the floor's raw material is 0 (0x00702660); LP2 has no lift branch.
// So with [LP1Test] FxFootLP1=1 (default) the unit's slot-332 contacts make nothing (hkFoot) and the confirmed
// transitions make LP1's plant / lift puff on our LP1 floor (FootLP1Now). The test log (door fxtwin feetlog on) counts
// the raw transitions too.
using V236_t = void(__fastcall*)(u8* self, void* edx);
V236_t o236 = nullptr;
thread_local bool t_rule236 = false;   // inside vfunc_236 of a unit under LP1's foot rule: hkFoot makes nothing
struct FootRec { bool S = false, raw = false, contact = false; double rawT = 0; float pos[3] = {}, cpos[3] = {}; };
struct Contact236 { int joint; float pos[3]; };
thread_local Contact236 t_contacts[8];   // LP2's slot-332 contacts during this vfunc_236 call (hkFoot)
thread_local int t_ncontacts = 0;
std::map<uint64_t, FootRec> g_footRec;   // (unit << 8) | joint
SRWLOCK g_footRecLock = SRWLOCK_INIT;
volatile LONG g_ftRaw = 0, g_ftLand = 0, g_ftLift = 0, g_ftMiss = 0, g_ftNot0 = 0;
bool VertHit(const float* q, float up, float down, float hit[3], int* mat) {   // our LP1 floor, straight down
    const Floor& F = g_floor;
    if (!F.nx) return false;
    int gx = (int)floorf((q[0] - F.x0) / F.cell), gz = (int)floorf((q[2] - F.z0) / F.cell);
    float top = q[1] + up, bot = q[1] - down, best = -1e30f;
    int m = -1;
    for (int dz = -1; dz <= 1; dz++) for (int dx = -1; dx <= 1; dx++) {
        int x = gx + dx, z = gz + dz;
        if (x < 0 || z < 0 || x >= (int)F.nx || z >= (int)F.nz) continue;
        size_t k = (size_t)z * F.nx + x;
        for (uint32_t i = F.start[k]; i < F.start[k + 1]; i++) {
            const uint32_t* t = &F.t[(size_t)F.ref[i] * 4];
            const float* A = &F.v[(size_t)t[0] * 3]; const float* B = &F.v[(size_t)t[1] * 3]; const float* C = &F.v[(size_t)t[2] * 3];
            float d = (B[2] - C[2]) * (A[0] - C[0]) + (C[0] - B[0]) * (A[2] - C[2]);
            if (fabsf(d) < 1e-6f) continue;   // a wall
            float l1 = ((B[2] - C[2]) * (q[0] - C[0]) + (C[0] - B[0]) * (q[2] - C[2])) / d;
            float l2 = ((C[2] - A[2]) * (q[0] - C[0]) + (A[0] - C[0]) * (q[2] - C[2])) / d;
            float l3 = 1.f - l1 - l2;
            if (l1 < -1e-4f || l2 < -1e-4f || l3 < -1e-4f) continue;
            float y = l1 * A[1] + l2 * B[1] + l3 * C[1];
            if (y <= top && y >= bot && y > best) { best = y; m = (int)(t[3] & 0xFF); }
        }
    }
    if (m < 0) return false;
    hit[0] = q[0]; hit[1] = best; hit[2] = q[2];
    *mat = m;
    return true;
}
void FootLP1Now(int fi, u8* self, const float foot[3], bool lift, float down) {
    float hit[3];
    int m = -1;
    bool ok = VertHit(foot, 50.f, down, hit, &m);
    if (g_footLogOn) {   // test log: the floor's material / how far below the foot it is
        float h2[3]; int m2 = -1;
        char k[64];
        if (VertHit(foot, 300.f, 1000.f, h2, &m2)) _snprintf_s(k, _TRUNCATE, "M %s m%d dy%d", lift ? "lift" : "land", m2, (int)floorf((foot[1] - h2[1]) / 25.f) * 25);
        else _snprintf_s(k, _TRUNCATE, "M %s nofloor", lift ? "lift" : "land");
        AcquireSRWLockExclusive(&g_footLogLock); g_footLog[k]++; ReleaseSRWLockExclusive(&g_footLogLock);
    }
    if (!ok) { InterlockedIncrement(&g_ftMiss); return; }
    if (lift && m != 0) { InterlockedIncrement(&g_ftNot0); return; }   // LP1 0x00702660: raw material 0 only
    FootNow(fi, self, hit);
}
void __fastcall hk236(u8* self, void* edx) {
    DWORD vt = 0;
    int fi = -1;
    if (Rd(self, &vt)) { auto it = g_footRule.find(vt); if (it != g_footRule.end()) fi = it->second; }
    struct Ev { uint32_t j; bool st, now; float pos[3]; };
    Ev ev[6];
    uint32_t n = 0;
    if (fi >= 0) {
        uint32_t c = 0; u8* remap = nullptr; u8* J = nullptr;
        if (Rd(self + 0x19EC, &c) && c > 0 && c <= 6 && Rd(self + 0x258, &remap) && Rd(self + 0x254, &J) && remap && J)
            for (uint32_t i = 0; i < c; i++) {
                uint32_t j = 0, st = 0; u8 idx = 0xFF, now = 0;
                if (!Rd(self + 0x19F0 + 4 * i, &j) || !Rd(self + 0x1A08 + 4 * i, &st) || !Rd(remap + (j & 0xFF), &idx) || idx == 0xFF || !Rd(J + idx * 0x90 + 4, &now)) continue;
                Ev& e = ev[n];
                e.j = j & 0xFF; e.st = (st & 2) != 0; e.now = (now & 2) != 0;
                if (!Rd(J + idx * 0x90 + 0x80, &e.pos[0]) || !Rd(J + idx * 0x90 + 0x84, &e.pos[1]) || !Rd(J + idx * 0x90 + 0x88, &e.pos[2])) continue;
                n++;
            }
    }
    bool rule = g_footLP1 > 0 && g_on > 0 && !g_stage.empty() && fi >= 0 && fi < (int)g_feet.size() && g_feet[fi].ray != 2;   // ray=main: hkFoot makes the plants as before Fx5
    t_in236 = true; t_rule236 = rule; t_ncontacts = 0;
    o236(self, edx);
    t_in236 = false; t_rule236 = false;
    if (fi < 0) return;
    uint32_t left = 1;
    bool done = n > 0 && Rd(self + 0x19EC, &left) && left == 0;   // LP2's range / jump gates passed: the events were used
    double t = door::Now();
    if (g_footLogOn && done) {
        AcquireSRWLockExclusive(&g_footLogLock);
        for (uint32_t i = 0; i < n; i++) {
            if (ev[i].st == ev[i].now) continue;
            char k[96];
            _snprintf_s(k, _TRUNCATE, "T %s j%u %s", ClassOf(self), ev[i].j, ev[i].now ? "land" : "lift");
            g_footLog[k]++;
            uint64_t key = ((uint64_t)(uintptr_t)self << 8) | ev[i].j;
            auto lt = g_footLast.find(key);
            if (lt != g_footLast.end()) {
                double dt = t - lt->second;
                const char* bin = dt < 0.1 ? "<0.1" : dt < 0.25 ? "<0.25" : dt < 0.5 ? "<0.5" : dt < 1 ? "<1" : dt < 2 ? "<2" : ">=2";
                _snprintf_s(k, _TRUNCATE, "D %s %s_after %s", ClassOf(self), ev[i].now ? "land" : "lift", bin);
                g_footLog[k]++;
            }
            g_footLast[key] = t;
            if (g_footSeq.size() < 6000) {   // (time, unit, joint, L/l, foot y - unit y, mWaistAdjust)
                float uy = 0, wa = 0;
                Rd(self + 0x34, &uy); Rd(self + 0x278, &wa);
                _snprintf_s(k, _TRUNCATE, "%.3f %p %u %s %.1f %.1f", t, self, ev[i].j, ev[i].now ? "L" : "l", ev[i].pos[1] - uy, wa);
                g_footSeq.push_back(k);
            }
        }
        ReleaseSRWLockExclusive(&g_footLogLock);
    }
    if (!rule) return;
    const Foot& ft = g_feet[fi];
    float settle = ft.settle >= 0.f ? ft.settle : g_footSettle;
    struct Out { bool lift, lp2; float pos[3]; };
    Out out[8];
    int no = 0;
    uint64_t base = (uint64_t)(uintptr_t)self << 8;
    AcquireSRWLockExclusive(&g_footRecLock);
    if (done)
        for (uint32_t i = 0; i < n; i++) {
            auto ins = g_footRec.try_emplace(base | ev[i].j);
            FootRec& r = ins.first->second;
            if (ins.second) { r.S = r.raw = ev[i].st; r.rawT = t; }
            if (ev[i].now != r.raw) {
                r.raw = ev[i].now; r.rawT = t; for (int k = 0; k < 3; k++) r.pos[k] = ev[i].pos[k]; InterlockedIncrement(&g_ftRaw);
                r.contact = false;
                for (int c = 0; c < t_ncontacts; c++)   // LP2's contact for this landing (its ray, 50 up / 150 down)
                    if (t_contacts[c].joint == (int)ev[i].j) { r.contact = true; for (int k = 0; k < 3; k++) r.cpos[k] = t_contacts[c].pos[k]; }
            }
        }
    for (auto it = g_footRec.lower_bound(base); it != g_footRec.end() && (it->first >> 8) == (uint64_t)(uintptr_t)self; ++it) {
        FootRec& r = it->second;
        if (r.raw == r.S || t - r.rawT < settle) continue;
        r.S = r.raw;
        if (no >= 8) continue;
        out[no].lift = !r.S;
        for (int k = 0; k < 3; k++) out[no].pos[k] = r.pos[k];
        if (r.S && !ft.ray) {   // ray=lp2: the plant where LP2's own landing test put the contact (none: no plant)
            if (!r.contact) { InterlockedIncrement(&g_ftMiss); continue; }
            for (int k = 0; k < 3; k++) out[no].pos[k] = r.cpos[k];
            out[no].lift = false;
            out[no].lp2 = true;
            no++;
            continue;
        }
        out[no].lp2 = false;
        // a landing: the foot where it is now (settled); LP2's raw landing comes while the foot is still coming down
        // (the waist plane swaps every frame), ~25 cm higher than LP1's at its landing frame
        u8* remap = nullptr; u8* J = nullptr; u8 idx = 0xFF;
        if (r.S && Rd(self + 0x258, &remap) && Rd(self + 0x254, &J) && remap && J && Rd(remap + (it->first & 0xFF), &idx) && idx != 0xFF) {
            float q[3];
            if (Rd(J + idx * 0x90 + 0x80, &q[0]) && Rd(J + idx * 0x90 + 0x84, &q[1]) && Rd(J + idx * 0x90 + 0x88, &q[2]))
                for (int k = 0; k < 3; k++) out[no].pos[k] = q[k];
        }
        no++;
    }
    ReleaseSRWLockExclusive(&g_footRecLock);
    if (!no) return;
    float heel = 0;
    Rd(self + 0x28C, &heel);   // uModel mHeelHeight (LP1 +0x30C): LP1's ray reaches 15 + heel x 1.25 + 1 below the foot
    float down = 15.f + heel * 1.25f + 1.f;
    for (int i = 0; i < no; i++) {
        InterlockedIncrement(out[i].lift ? &g_ftLift : &g_ftLand);
        if (out[i].lp2) {   // as hkFoot did: the contact's height snapped to the unit's when within 2 m (Fx3)
            float u[3];
            if (Rd(self + 0x30, &u[0]) && Rd(self + 0x34, &u[1]) && Rd(self + 0x38, &u[2]) && fabsf(u[1] - out[i].pos[1]) < 200.f) out[i].pos[1] = u[1];
        }
        // a lift rays from the foot as far as LP2's landing test does for ray=lp2 (150), LP1's reach for ray=lp1
        float d = out[i].lift && !ft.ray ? 150.f : down;
        if (GetCurrentThreadId() == g_mainThread) {
            if (out[i].lp2) FootNow(fi, self, out[i].pos); else FootLP1Now(fi, self, out[i].pos, out[i].lift, d);
            continue;
        }
        Pending q;
        q.foot = fi; q.footLP1 = out[i].lp2 ? 0 : out[i].lift ? 2 : 1; q.down = d; q.t = door::Now();
        for (int k = 0; k < 3; k++) q.pos[k] = out[i].pos[k];
        q.owner.set(self);
        Enqueue(q);
    }
}
// Fx5 (test, door fxtwin feetlog on): LP2's human foot contacts (uHuman::vfunc_236 0x00C76760) are a per-foot timer
// machine, not the IK event list; this counts what the event list (+0x19EC, filled by the shared IK callback) would
// give LP1's rule for the same humans: "H <class> cnt<n>" per call, "H <class> land" per down 0 -> 1 between calls.
V236_t oH236 = nullptr;
std::map<uint64_t, bool> g_hLast;
void __fastcall hkH236(u8* self, void* edx) {
    if (g_footLogOn && g_on > 0 && !g_stage.empty()) {
        uint32_t c = 0; u8* remap = nullptr; u8* J = nullptr;
        if (Rd(self + 0x19EC, &c) && Rd(self + 0x258, &remap) && Rd(self + 0x254, &J) && remap && J) {
            char k[96];
            const char* cls = ClassOf(self);
            AcquireSRWLockExclusive(&g_footLogLock);
            _snprintf_s(k, _TRUNCATE, "H %s cnt%u", cls, c > 6 ? 7 : c);
            g_footLog[k]++;
            for (uint32_t i = 0; i < c && i < 6; i++) {
                uint32_t j = 0; u8 idx = 0xFF, now = 0;
                if (!Rd(self + 0x19F0 + 4 * i, &j) || !Rd(remap + (j & 0xFF), &idx) || idx == 0xFF || !Rd(J + idx * 0x90 + 4, &now)) continue;
                uint64_t key = ((uint64_t)(uintptr_t)self << 8) | (j & 0xFF);
                bool d = (now & 2) != 0;
                auto it = g_hLast.find(key);
                if (it != g_hLast.end() && it->second != d) {
                    _snprintf_s(k, _TRUNCATE, "H %s j%u %s", cls, j & 0xFF, d ? "land" : "lift");
                    g_footLog[k]++;
                    if (d) { _snprintf_s(k, _TRUNCATE, "HU %p %s land", self, cls); g_footLog[k]++; }
                }
                g_hLast[key] = d;
            }
            ReleaseSRWLockExclusive(&g_footLogLock);
        }
    }
    oH236(self, edx);
}
void __fastcall hkFoot(u8* self, void* edx, const float* pos, int joint, int material) {
    DWORD vt = 0;
    FootSe_t orig = nullptr;
    int fi = -1;
    if (Rd(self, &vt)) {
        auto it = g_footOrig.find(vt); if (it != g_footOrig.end()) orig = it->second;
        auto jt = g_footRule.find(vt); if (jt != g_footRule.end()) fi = jt->second;
    }
    if (orig) orig(self, edx, pos, joint, material);
    InterlockedIncrement(&g_footCalls);
    if (g_footLogOn && fi >= 0) FootLog(self, joint, pos);
    if (t_rule236) {   // Fx5: LP1's foot rule makes this unit's plants (hk236); keep LP2's contact point for it
        float p[3];
        if (pos && t_ncontacts < 8 && Rd(pos, &p[0]) && Rd(pos + 1, &p[1]) && Rd(pos + 2, &p[2])) {
            t_contacts[t_ncontacts].joint = joint & 0xFF;
            for (int k = 0; k < 3; k++) t_contacts[t_ncontacts].pos[k] = p[k];
            t_ncontacts++;
        }
        return;
    }
    if (g_on <= 0 || g_stage.empty() || fi < 0 || fi >= (int)g_feet.size() || !pos) return;
    float p[3], u[3];
    if (!Rd(pos, &p[0]) || !Rd(pos + 1, &p[1]) || !Rd(pos + 2, &p[2])) return;
    if (Rd(self + 0x30, &u[0]) && Rd(self + 0x34, &u[1]) && Rd(self + 0x38, &u[2]) && fabsf(u[1] - p[1]) < 200.f) p[1] = u[1];
    if (GetCurrentThreadId() != g_mainThread) {
        Pending q;
        q.foot = fi; q.t = door::Now();
        for (int k = 0; k < 3; k++) q.pos[k] = p[k];
        q.owner.set(self);
        Enqueue(q);
        return;
    }
    FootNow(fi, self, p);
}
void FootNow(int fi, u8* self, float p[3]) {
    Foot& ft = g_feet[fi];
    int m = NearMaterial(p, 120.f);
    char b[16];
    _snprintf_s(b, _TRUNCATE, "_v%d", MaterialVariant(m < 0 ? 0 : m, ft.mat));
    std::string e = WithGroup(kTwinDir + ft.lp1, ft.g) + (ft.mat >= 0 ? b : "");   // mat=-1: the set has no variants
    if (!EflThere(e)) { ft.none++; return; }   // LP1's set has no instances for this floor: nothing
    float up[3] = {0, 1, 0};
    if (SpawnAt(e, self, p, up)) ft.n++; else ft.fails++;
}
void FootPatch(u8* u) {
    DWORD vt = 0;
    if (!Rd(u, &vt) || !vt || g_footRule.count(vt)) return;
    const char* cls = ClassOf(u);
    int fi = -1;
    for (size_t i = 0; i < g_feet.size(); i++) if (_stricmp(g_feet[i].cls.c_str(), cls) == 0) fi = (int)i;
    g_footRule[vt] = fi;
    if (fi < 0 || g_footOrig.count(vt)) return;
    FootSe_t* slot = (FootSe_t*)(vt + kSlotFoot);
    FootSe_t cur = nullptr;
    if (!Rd(slot, &cur) || !cur || cur == hkFoot) return;
    DWORD old = 0;
    if (!VirtualProtect(slot, 4, PAGE_EXECUTE_READWRITE, &old)) return;
    g_footOrig[vt] = cur;
    *slot = hkFoot;
    VirtualProtect(slot, 4, old, &old);
    Log("lp1 fxtwin: %s foot contact (vtable %08X slot 332 was %p) -> LP1 %s", cls, vt, (void*)cur, g_feet[fi].lp1.c_str());
}
// ---- Fx4: foot contacts up to LP1's range. LP1 uCharacter::footContacts 0x00715A80 skips a unit other than the local
// player farther than 2500 cm x the camera factor (player +0x164 -> +0xA24, 1) from the camera point (0x00657060).
// LP2's foot tests (uHuman::vfunc_236 0x00C76760, uCharacterBase::vfunc_236) stop at uCharacterBase mFootDispRange
// (+0x1680; +0x1684 in battle mode) from the camera: 1200 cm for uHm41 (s223 squad) — members 12..25 m away walked
// without a step (MissionDiff s223 MT_FOOT_HM41 ours 33 / 35 vs LP1 81 / 84, s223 tour). On LP1 stages every human /
// Akrid character's range is raised to [LP1Test] FxFootRange (2500; 0 = LP2's) twice a second.
std::map<DWORD, bool> g_footChar;   // vtable -> a uHm* / uAk* character (class name by getDTI, once per vtable)
volatile LONG g_footRanged = 0;
double g_footRangeAt = 0;
void FootRangeFrame(double now) {
    if (g_footRange <= 0.f || now - g_footRangeAt < 0.5) return;
    g_footRangeAt = now;
    u8* su = nullptr;
    if (!Rd((void*)0x018D0CD0, &su) || !su) return;
    for (int line = 0; line < 48; line++) {
        u8* u = nullptr;
        if (!Rd(su + 0x20 + line * 0x18 + 0xC, &u)) continue;
        for (int n = 0; u && n < 4096; n++) {
            DWORD vt = 0;
            u8 kind = 0;
            if (Rd(u, &vt) && vt && Rd(u + 0x1F, &kind) && (u8)(kind - 1) < 8) {
                auto it = g_footChar.find(vt);
                if (it == g_footChar.end()) {
                    const char* cls = ClassOf(u);
                    it = g_footChar.emplace(vt, (cls[0] == 'u' && cls[1] == 'H' && cls[2] == 'm') || (cls[0] == 'u' && cls[1] == 'A' && cls[2] == 'k')).first;
                }
                float r = 0;
                if (it->second && Rd(u + 0x1680, &r) && r < g_footRange && r >= 0.f && Wr(u + 0x1680, g_footRange)) InterlockedIncrement(&g_footRanged);
            }
            u8* next = nullptr;
            if (!Rd(u + 0xC, &next)) break;
            u = next;
        }
    }
}
void FootFrame() {   // Akrid line 23 (sPlanetUnit move lines +0x20, 0x18 each; first +0xC, next +0xC)
    if (g_feet.empty()) return;
    u8* su = nullptr; u8* u = nullptr;
    if (!Rd((void*)0x018D0CD0, &su) || !su || !Rd(su + 0x20 + 23 * 0x18 + 0xC, &u)) return;
    for (int n = 0; u && n < 4096; n++) {
        FootPatch(u);
        u8* next = nullptr;
        if (!Rd(u + 0xC, &next)) break;
        u = next;
    }
}

// ---- debris contact dust (LP1 uOm862e::vfunc_29 0x008DD790; LP2's twin uOm862e::vfunc_35 0x00D57650 keeps the rule
// but makes only a provider request for kind 0 and quakes for the rest). Called from lp1_unitsfx.cpp's hook on that
// function (Sound9: one MinHook there), before LP2's own code, from inside the Havok step: queued to the mission frame.
// Rule (both games): contact +0x18 (Havok steps since the last contact) > 4, the piece's life timer (LP1 +0xB9C, LP2
// mFTimer0 +0xB80, 60 at birth, counts down) >= 20, contact +0x14 & 3 (a static side). The piece's kind = user word
// (LP1 vfunc +0x14C(2), LP2 mUserWork_2 +0xB90) & 0xFF: 0 -> 0x40000B7 om__0030, 1..4 -> 0x40000B8 om__0031, 5..8 ->
// 0x40000B9 om__0032 (case 6: group -1, materialVariant(the static side's material, 0)); bit 0x4000000 -> 0x40000C2
// om863301 for 0..8. The static side's material: LP1's Havok triangle (floormat.bin at the contact point +0x70).
volatile LONG g_dustSeen = 0, g_dust = 0, g_dustNone = 0, g_rockSetups = 0, g_rockFx = 0;
const char* const kDust[5] = {"om__0030", "om__0031", "om__0032", "om863301", "om863300"};   // [4]: Lp1FxTwinRockSetup
void DustNow(int kind, u8* self, float p[3]) {
    if (kind < 0 || kind > 4) return;
    std::string e = kTwinDir + kDust[kind];
    if (kind < 3) {
        int m = NearMaterial(p, 60.f);
        char b[16];
        _snprintf_s(b, _TRUNCATE, "_v%d", MaterialVariant(m < 0 ? 0 : m, 0));
        e += b;
    }
    if (!EflThere(e)) { InterlockedIncrement(&g_dustNone); return; }
    float up[3] = {0, 1, 0};
    if (SpawnAt(e, self, p, up)) { InterlockedIncrement(&g_dust); if (kind == 4) InterlockedIncrement(&g_rockFx); }
}

// ---- steps of units off screen (Squad12's finding). LP2's per-frame uCharacterBase::vfunc_51 0x009D2050 runs the foot
// test (vtable +0x3B0 = slot 236, between 0x009C6CB0 / 0x009C8200) only for a live unit whose cUnit +4 has both 0x800
// (drawn) and 0x4000 (in view this frame): an Akrid or squad member off screen makes no foot contact, so no footstep
// SE (lp1_unitsfx), no step puff (lp1_snowfeel) and no foot set (above). LP1 asks every unit's steps. On LP1 stages the
// test's mask (AND EAX, 0x4800 / CMP EAX, 0x4800 at 0x009D2069 / 0x009D206E) becomes 0x800: every live, drawn unit,
// in view or not (units hidden with the draw bit stay silent). One byte each (atomic), put back when the stage goes.
// [LP1Test] FxOffscreenSteps=1 (0 = LP2's rule), FxOffscreenStepsMask=0x800 (0 = every live unit, also undrawn ones).
int g_offMask = 0x800;
u8 g_offByte = 0x48;   // the mask's second byte in the code now (0x48 = LP2's 0x4800)
bool g_offPatched = false;
bool PatchByte(uintptr_t at, u8 value) {
    u8 cur = 0;
    if (!Rd((void*)at, &cur)) return false;
    if (cur == value) return true;
    if (cur != 0x48 && cur != 0x08 && cur != 0x00) { Log("lp1 fxtwin: 0x%08X is 0x%02X (not LP2's 0x48): off-screen steps not patched", (unsigned)at, cur); return false; }
    DWORD old = 0;
    if (!VirtualProtect((void*)at, 1, PAGE_EXECUTE_READWRITE, &old)) return false;
    *(volatile u8*)at = value;
    VirtualProtect((void*)at, 1, old, &old);
    FlushInstructionCache(GetCurrentProcess(), (void*)at, 1);
    return true;
}
void OffscreenSteps(bool on) {
    u8 to = on ? (u8)((g_offMask >> 8) & 0x48) : 0x48;
    if (to == g_offByte) { g_offPatched = to != 0x48; return; }
    bool a = PatchByte(0x009D206B, to), b = a && PatchByte(0x009D2070, to);
    // Fx5: the IK callback uCharacterBase::vfunc_22 0x009C51E0 (every Akrid's and human's, uAk13 aside) records the
    // foot events only under the same test (AND / CMP EAX, 0x4800 at 0x009C5204 / 0x009C5209): with vfunc_51's alone
    // an off-view unit ran the foot test on an empty event list. Same mask here.
    bool c = b && PatchByte(0x009C5206, to), d = c && PatchByte(0x009C520B, to);
    if (c && !d) PatchByte(0x009C5206, g_offByte);
    if (b && !d) { PatchByte(0x009D206B, g_offByte); PatchByte(0x009D2070, g_offByte); }
    if (a && !b) PatchByte(0x009D206B, g_offByte);
    if (a && b && d) g_offByte = to;
    g_offPatched = g_offByte != 0x48;
    Log("lp1 fxtwin: steps of off-screen units %s (uCharacterBase::vfunc_51 / vfunc_22 mask 0x%X)", g_offPatched ? "on" : "off", (unsigned)g_offByte << 8);
}

void OnLoad(const char* stage) {
    ReadIni();
    g_stage = stage ? stage : "";
    g_mainThread = GetCurrentThreadId();
    AcquireSRWLockExclusive(&g_ruleLock); ReadRules(); ReleaseSRWLockExclusive(&g_ruleLock);
    g_loadT = door::Now();   // Break6: kept requests are asked again 1 s after this
    g_files.clear();
    OffscreenSteps(g_offSteps > 0);
    bool fl = LoadFloor(g_stage);
    AcquireSRWLockExclusive(&g_footRecLock); g_footRec.clear(); ReleaseSRWLockExclusive(&g_footRecLock);
    g_resLoaded = false;   // lp1_fx keeps loaded res lists; this only re-asks once per stage
    for (Rule& r : g_rules) {
        r.hits = r.fails = r.none = 0;
        // installed? (variant rules: a missing variant = LP1 makes nothing, so only the converter's twin.txt counts)
        int g = r.gi >= 0 ? 0 : r.g;
        r.ok = r.mode == M_DROP || r.mat >= 0 || EflThere(WithGroup(kTwinDir + r.lp1, g));
    }
    g_footRule.clear();   // re-matched against this stage's foot lines (patched slots stay chained; no line = pass through)
    Log("lp1 fxtwin: %s: LP1 unit / weapon effects %s (%zu rules, floor materials %s)", g_stage.c_str(), g_on > 0 ? "on" : "off", g_rules.size(), fl ? "floormat.bin" : "none");
}
// ---- Fx4: an Akrid's ground-contact dust. LP1 uAk15::vfunc_458 0x0079DDB0 (uAk40 = LP1 uAk15's subclass): every 5
// ticks (timer +0xBA0) while mScrAdj.mHitFlag & 0xF, 0x0067ECE0(0x4000093, material of the floor under mScrAdj.mHitPos
// (ray +-800 cm), on the unit at local 0 facing its forward axis): ak1502 group 0, variant (m, 0). LP2's twin
// uAk15::vfunc_470 0x00A6F7D0 (thiscall, no args, RET; slot 470 of uAk15 / uAk40) runs the same timer (mFTimer1 +0xB84,
// -= +0x14 the frame's ticks, reset to 5) and hit flags (& 0x800003BF) but asks its provider index 0x41 only when
// +0x13F0 is 0, which uAk40's ctor sets to 1: no request to twin. Hooked here: when it fires for a class with a
// "contact" line, LP1's set is made (queued: unit move jobs run on worker threads).
void ContactNow(int ci, u8* self, float p[3]) {
    Contact& c = g_contacts[ci];
    int m = NearMaterial(p, 150.f);
    char b[16];
    _snprintf_s(b, _TRUNCATE, "_v%d", MaterialVariant(m < 0 ? 0 : m, c.mat));
    std::string e = WithGroup(kTwinDir + c.lp1, c.g) + (c.mat >= 0 ? b : "");
    if (!EflThere(e)) { c.none++; return; }
    if (SpawnOn(e, self, 0)) c.n++; else c.fails++;
}
using Contact_t = void(__fastcall*)(u8* self, void* edx);
Contact_t oContact = nullptr;
constexpr uintptr_t kContact = 0x00A6F7D0;
volatile LONG g_contactCalls = 0;
void __fastcall hkContactDust(u8* self, void* edx) {
    int ci = -1;
    float t = 0, dt = 0;
    uint32_t hf = 0;
    bool fire = false;
    if (g_on > 0 && !g_stage.empty() && !g_contacts.empty() && self) {
        const char* cls = ClassOf(self);
        for (size_t i = 0; i < g_contacts.size(); i++) if (_stricmp(g_contacts[i].cls.c_str(), cls) == 0) { ci = (int)i; break; }
        // LP2's test, read before it runs: fires when timer - ticks <= 0 with a contact; LP1 tests mHitFlag & 0xF
        if (ci >= 0 && Rd(self + 0xB84, &t) && Rd(self + 0x14, &dt) && Rd(self + kHitFlag, &hf))
            fire = t - dt <= 0.f && (hf & 0x800003BF) && (hf & 0xF);
    }
    oContact(self, edx);
    if (!fire) return;
    InterlockedIncrement(&g_contactCalls);
    Pending q;
    q.contact = ci; q.t = door::Now();
    if (!Rd(self + kHitPos, &q.pos[0]) || !Rd(self + kHitPos + 4, &q.pos[1]) || !Rd(self + kHitPos + 8, &q.pos[2])) return;
    q.owner.set(self);
    if (GetCurrentThreadId() == g_mainThread) ContactNow(ci, self, q.pos); else Enqueue(q);
}

// ---- Fx4: breath. LP1 uHuman::vfunc_548 0x0083D160: a timer +0x1AC0 += the frame's ticks; past 60: outside the warm
// stages (0x0069DBA0: stage words 0x401..2, 0x411..3, 0x501..2), alive (slot 176 0x007039C0: not dead / dying / out) and
// +0xBEC bit 13 clear -> slot 547 (uHm00::vfunc_547 0x00823090: 0x0067C1C0(0x5000002, on Wayne) = hm0000 group 0, one
// puff on joint 10); timer back to 0. LP2 has no breath: ours runs the timer for your character on the mission frame
// (game time; the mission frame stops while you are dead or teleporting). Not in a VS (your unit hidden).
float g_breathT = 0;
bool LifeOf(u8* u, float* out) {   // 0x009B6F80 (lp1_squad's GetLife), thiscall, float
    using GetLife_t = float(__thiscall*)(u8*);
    Lp2LockSnap snap;
    __try { *out = ((GetLife_t)0x009B6F80)(u); return true; }
    __except (Lp2LockFault(GetExceptionCode(), snap, "lp1_fxtwin.cpp LifeOf")) { return false; }
}
LiveUnit g_breathFx;   // Fx5: the last breath puff, measured a few frames after its spawn (door fxtwin: breath_last)
int g_breathAge = -1;
float g_breathLast[9] = {};   // the puff's world position (mWmat +0xD0), the head joint's, the unit's
int g_breathParentNo = 0;
bool JointWorld(u8* u, int id, float out[3]) {   // a joint by its ID (id map +0x258 -> joints +0x254, 0x90 each)
    u8* remap = nullptr; u8* J = nullptr; u8 idx = 0xFF;
    return Rd(u + 0x258, &remap) && Rd(u + 0x254, &J) && remap && J && id >= 0 && id < 256 && Rd(remap + id, &idx) && idx != 0xFF &&
           Rd(J + idx * 0x90 + 0x80, &out[0]) && Rd(J + idx * 0x90 + 0x84, &out[1]) && Rd(J + idx * 0x90 + 0x88, &out[2]);
}
void BreathMeasure() {
    if (g_breathAge < 0 || ++g_breathAge < 3) return;
    g_breathAge = -1;
    u8* fx = g_breathFx.getQuick();
    u8* me = (u8*)Lp1MissionPlayer();
    if (!fx || !me || g_breath.empty()) return;
    Rd(fx + 0x28, &g_breathParentNo);
    Rd(fx + 0xD0, &g_breathLast[0]); Rd(fx + 0xD4, &g_breathLast[1]); Rd(fx + 0xD8, &g_breathLast[2]);
    JointWorld(me, g_breath[0].joint, &g_breathLast[3]);
    Rd(me + 0x30, &g_breathLast[6]); Rd(me + 0x34, &g_breathLast[7]); Rd(me + 0x38, &g_breathLast[8]);
}
void BreathFrame(float dt) {
    BreathMeasure();
    if (g_breath.empty() || g_on <= 0) return;
    g_breathT += dt * 30.f;
    Breath& b = g_breath[0];
    if (g_breathT <= (float)b.every) return;
    g_breathT = 0;
    u8* me = (u8*)Lp1MissionPlayer();
    uint32_t st = 0;
    if (!me || !Rd(me + 4, &st) || (st & 7) != 2 || !(st & 0x800)) return;   // live and drawn (hidden in a VS)
    float life = 0;
    if (!LifeOf(me, &life) || !(life > 0.f)) return;
    std::string e = WithGroup(kTwinDir + b.lp1, b.g);
    if (!EflThere(e)) return;
    if (void* fx = SpawnOn(e, me, b.joint)) { b.n++; g_breathFx.set(fx); g_breathAge = 0; } else b.fails++;
}

void Drain() {
    std::vector<Pending> v;
    AcquireSRWLockExclusive(&g_pendLock);
    v.swap(g_pending);
    ReleaseSRWLockExclusive(&g_pendLock);
    double now = door::Now();
    for (Pending& p : v) {
        if (now - p.t > 0.5) { InterlockedIncrement(&g_queueLost); continue; }   // the mission frame was paused (dead, teleport)
        u8* owner = p.owner.getQuick();
        if (!owner) continue;
        if (p.foot >= 0) {
            if (p.foot < (int)g_feet.size()) { if (p.footLP1) FootLP1Now(p.foot, owner, p.pos, p.footLP1 == 2, p.down); else FootNow(p.foot, owner, p.pos); }
            continue;
        }
        if (p.dust >= 0) { DustNow(p.dust, owner, p.pos); continue; }
        if (p.contact >= 0) { if (p.contact < (int)g_contacts.size()) ContactNow(p.contact, owner, p.pos); continue; }
        if (p.rule < 0 || p.rule >= (int)g_rules.size()) continue;
        u8* parent = nullptr;
        if (p.hasParent && !(parent = p.parent.getQuick())) continue;
        Do(g_rules[p.rule], owner, parent, p.pos, p.dir, p.joint, p.idx);
    }
}
void OnFrame(const char*, double now, float dt) { g_mainThread = GetCurrentThreadId(); Sweep(); DoEarly(); Drain(); FootFrame(); BreathFrame(dt); FootRangeFrame(now); KeptFrame(door::Now()); }
void OnUnload(const char*) {
    if (!g_stage.empty()) {
        unsigned h = 0, f = 0;
        for (Rule& r : g_rules) { h += r.hits; f += r.fails; }
        Log("lp1 fxtwin: %s unloaded: %ld requests, %ld twinned (%u ok / %u failed), %ld dropped, %ld off-thread", g_stage.c_str(), g_reqs, g_twinned, h, f, g_dropped, g_offThread);
    }
    std::string next = Lp1TableStage();
    AcquireSRWLockExclusive(&g_pendLock);   // g_early stays: the next stage's
    if (g_earlyOn > 0 && next == g_stage && !next.empty())   // the same stage again: its new units' standing effects wait here
        for (Pending& p : g_pending)
            if (p.rule >= 0 && p.rule < (int)g_rules.size() && g_rules[p.rule].mode == M_ON && g_early.size() < 512) {
                Early e; e.rule = p.rule; e.joint = p.joint; e.idx = p.idx; e.lp2 = g_rules[p.rule].lp2; e.stage = next;
                e.owner = p.owner; e.parent = p.parent; e.hasParent = p.hasParent;
                g_early.push_back(e); InterlockedIncrement(&g_earlyKept);
            }
    g_pending.clear();
    ReleaseSRWLockExclusive(&g_pendLock);
    g_stage.clear();
    OffscreenSteps(false);
    g_children.clear();   // the area frees its units itself
}
const Lp1StageHook kHook = {"effect twins (Fx3)", nullptr, OnLoad, OnFrame, nullptr, OnUnload};

}  // namespace
// Dead2 2026-12-10: the highest floor of our LP1 floor (the stage's walk mesh, LoadFloor) up to `down` cm below q
// (lp1_ak10fx.cpp: LP1's beam landing ray). false = no floor there / not loaded.
bool Lp1FloorBelow(const float q[3], float down, float hit[3]) {
    int m = -1;
    return VertHit(q, 0.f, down, hit, &m);
}

void Lp1FxTwinInstall() {
    ReadIni();
    ReadRules();   // Hive10 / Break6: LP2 asks for the first stage's standing effects during its load, before OnLoad
    Lp1MissionAddHook(&kHook);
    bool ok = HookCode((void*)kReq, (void*)hkReq, (void**)&oReq, "LP2 effect request 0x00843C40 (LP1 unit / weapon effects, Fx3)");
    bool cd = HookCode((void*)kContact, (void*)hkContactDust, (void**)&oContact, "uAk15::vfunc_470 0x00A6F7D0 (Akrid contact dust: LP1 ak1502 for uAk40, Fx4)");
    if (!cd) Log("lp1 fxtwin: contact dust NOT hooked");
    HookCode((void*)0x009D2FD0, (void*)hk236, (void**)&o236, "uCharacterBase::vfunc_236 0x009D2FD0 (foot contacts: LP1's foot rule, Fx5)");
    HookCode((void*)0x00C76760, (void*)hkH236, (void**)&oH236, "uHuman::vfunc_236 0x00C76760 (human foot contacts: Fx5 test count)");
    bool sh = HookCode((void*)kShellHitScene, (void*)hkShellHitScene, (void**)&oShellHitScene, "uShell00::vfunc_94 0x00DEC8A0 (shell hits the scene: LP1 sh0003 by material, Fx4)");
    Log("lp1 fxtwin: %s, scene hits %s ([LP1Test] FxTwin=%d)", ok ? "hooked" : "NOT hooked", sh ? "hooked" : "NOT hooked", g_on);
}

namespace door {
Json FxTwinCommand(const std::vector<std::string>& args, const std::string& agent) {
    (void)agent;
    std::string sub = args.empty() ? "status" : door::Lower(args[0]);
    Json j = Json::Object();
    j["ok"] = true;
    if (sub == "on" || sub == "off") g_on = sub == "on" ? 1 : 0;
    else if (sub == "reload") { ReadIni(); g_rulesRead = false; }
    else if (sub == "steps" && args.size() > 1) {   // steps on | off | <mask: 0x800 drawn units, 0 every live unit>
        std::string v = door::Lower(args[1]);
        if (v != "on" && v != "off" && v != "1" && v != "0") g_offMask = (int)strtol(v.c_str(), nullptr, 0) & 0x4800;
        OffscreenSteps(!g_stage.empty() && v != "off" && v != "0");
    }
    else if (sub == "census") {
        bool reset = args.size() > 1 && door::Lower(args[1]) == "reset";
        std::vector<std::pair<std::string, Seen>> v;
        AcquireSRWLockExclusive(&g_lock);
        for (auto& kv : g_census) v.push_back(kv);
        if (reset) g_census.clear();
        ReleaseSRWLockExclusive(&g_lock);
        std::sort(v.begin(), v.end(), [](const auto& a, const auto& b) { return a.second.n > b.second.n; });
        Json a = Json::Array();
        for (auto& kv : v) {
            Json e = Json::Object();
            e["key"] = Json(kv.first); e["n"] = (double)kv.second.n; e["twinned"] = (double)kv.second.twinned;
            e["parent"] = Json(kv.second.parent);
            Json in = Json::Array();
            for (int i = 0; i < 0x68 / 4; i++) {
                float f = kv.second.info[i];
                uint32_t u; memcpy(&u, &f, 4);
                char b[32];
                if (std::isfinite(f) && fabsf(f) < 1e7f && (fabsf(f) > 1e-6f || u == 0)) _snprintf_s(b, _TRUNCATE, "%.3g", f);
                else _snprintf_s(b, _TRUNCATE, "0x%08X", u);
                in.push(Json(std::string(b)));
            }
            e["info"] = in;
            a.push(e);
        }
        j["census"] = a;
        return j;
    } else if (sub == "joints") {   // Fx5: your character's joints: index, id (by the id map +0x258), height above the unit
        u8* me = (u8*)Lp1MissionPlayer();
        if (args.size() > 1) { u8* u = (u8*)(uintptr_t)strtoul(args[1].c_str(), nullptr, 16); me = IsUnit(u) ? u : nullptr; }   // Break5: any unit
        u8* remap = nullptr; u8* J = nullptr; uint32_t nj = 0;
        Json a = Json::Array();
        float uy = 0;
        if (me && Rd(me + 0x258, &remap) && Rd(me + 0x254, &J) && remap && J && Rd(me + 0x34, &uy)) {
            Rd(me + 0x250, &nj);
            j["count_250"] = (double)nj;
            for (int id = 0; id < 256; id++) {
                u8 idx = 0xFF;
                if (!Rd(remap + id, &idx) || idx == 0xFF) continue;
                float p[3];
                if (!Rd(J + idx * 0x90 + 0x80, &p[0]) || !Rd(J + idx * 0x90 + 0x84, &p[1]) || !Rd(J + idx * 0x90 + 0x88, &p[2])) continue;
                u8 b6 = 0; Rd(J + idx * 0x90 + 6, &b6);
                u8 b7 = 0; Rd(J + idx * 0x90 + 7, &b7);
                char s[96];
                _snprintf_s(s, _TRUNCATE, "id %d idx %d (+6 %d +7 %d) dy %.1f", id, idx, b6, b7, p[1] - uy);
                a.push(Json(std::string(s)));
            }
        }
        j["joints"] = a;
    } else if (sub == "feetlog") {   // Fx5: foot contacts by class / joint / act / camera distance (m, 5 m bins)
        bool reset = args.size() > 1 && door::Lower(args[1]) == "reset";
        if (args.size() > 1 && (door::Lower(args[1]) == "on" || door::Lower(args[1]) == "off")) g_footLogOn = door::Lower(args[1]) == "on";
        Json a = Json::Object();
        AcquireSRWLockExclusive(&g_footLogLock);
        for (auto& kv : g_footLog) a[kv.first] = (double)kv.second;
        Json sq = Json::Array();
        for (auto& s : g_footSeq) sq.push(Json(s));
        if (reset) { g_footLog.clear(); g_footSeq.clear(); g_footLast.clear(); }
        ReleaseSRWLockExclusive(&g_footLogLock);
        j["feetlog"] = a;
        j["seq"] = sq;
        return j;
    } else if (sub == "test" && args.size() > 1) {
        void* me = Lp1MissionPlayer();
        float p[3] = {};
        if (me) { Rd((u8*)me + 0x30, &p[0]); Rd((u8*)me + 0x34, &p[1]); Rd((u8*)me + 0x38, &p[2]); }
        float d[3] = {0, 1, 0};
        if (args.size() >= 5) for (int k = 0; k < 3; k++) p[k] = (float)atof(args[2 + k].c_str());   // Fx4: test <efl> [x y z [dx dy dz]]
        if (args.size() >= 8) for (int k = 0; k < 3; k++) d[k] = (float)atof(args[5 + k].c_str());
        j["spawned"] = me && SpawnAt("lpc\\fx\\twin\\" + args[1], (u8*)me, p, d) != nullptr;
    } else if (sub == "request" && args.size() > 2) {
        // Dead4 2026-12-22: "request <class> <efl part>": ask LP2's effect request (through our hook, as LP2 would) for the
        // first entry of a live unit of <class> whose provider list has an efl containing <efl part>. Owner, provider,
        // manager, flag and info come from that unit's last real request (census): proves a rule on a request LP2 makes
        // only sometimes (s223_dongo_nodrool: uAk09 act_ak09_gak_eye_yodare).
        std::string cls = args[1], part = door::Lower(args[2]);
        Seen pick; bool have = false;
        AcquireSRWLockShared(&g_lock);
        for (auto& kv : g_census) {
            const Seen& s = kv.second;
            if (s.owner && s.prov && s.hasInfo && IsUnit(s.owner) && _stricmp(ClassOf(s.owner), cls.c_str()) == 0 && (!have || s.last > pick.last)) { pick = s; have = true; }
        }
        ReleaseSRWLockShared(&g_lock);
        j["source"] = have;
        if (!have) { j["ok"] = false; j["error"] = "no earlier request from a live unit of that class"; return j; }
        int found = -1; char efl[160] = {};
        for (unsigned i = 0; i < 0x100 && found < 0; i++) {
            int g = 0; char e[160];
            if (ReqEfl(pick.prov, i, -1, e, sizeof e, &g) && door::Lower(e).find(part) != std::string::npos) { found = (int)i; strcpy_s(efl, e); }
        }
        j["idx"] = (double)found; j["efl"] = Json(std::string(efl));
        if (found < 0) { j["ok"] = false; j["error"] = "no such efl in that unit's provider"; return j; }
        float info[0x68 / 4];
        memcpy(info, pick.lastInfo, sizeof info);
        LONG d0 = g_dropped, t0 = g_twinned;
        hkReq(pick.mgr, nullptr, pick.owner, pick.prov, (unsigned)found, -1, info, pick.flag);
        j["requested"] = true; j["dropped_now"] = (double)(g_dropped - d0); j["twinned_now"] = (double)(g_twinned - t0);
    } else if (sub != "status") {
        j["ok"] = false; j["error"] = "fxtwin [status] | census [reset] | reload | on | off | test <lp1 efl> [x y z [dx dy dz]] | request <class> <efl part>"; return j;
    }
    j["early_kept"] = (double)g_earlyKept; j["early_made"] = (double)g_earlyDone;
    j["enabled"] = g_on; j["stage"] = Json(g_stage); j["requests"] = (double)g_reqs; j["twinned"] = (double)g_twinned;
    j["dropped"] = (double)g_dropped; j["off_thread"] = (double)g_offThread;
    j["rope_width"] = (double)g_ropeWidth; j["ropes_widened"] = (double)g_ropes;
    j["scene_hits"] = (double)g_sceneHits; j["scene_no_normal"] = (double)g_sceneNoNormal;
    { Json ls = Json::Array(); for (float v : g_lastScene) ls.push(Json((double)v)); j["scene_last"] = ls; }
    j["queued"] = (double)g_queued; j["queue_lost"] = (double)g_queueLost; j["children"] = (double)g_children.size(); j["replaced"] = (double)g_replaced; j["orphans_ended"] = (double)g_orphans;
    j["kept_asked"] = (double)g_keptAsked; j["kept_held"] = (double)g_keptHeld; j["kept_before_load"] = (double)g_keptSwallowed;   // Break6
    { AcquireSRWLockShared(&g_keptLock); j["kept_waiting"] = (double)g_kept.size(); ReleaseSRWLockShared(&g_keptLock); }
    Json rs = Json::Array();
    for (Rule& r : g_rules) {
        char b[320];
        _snprintf_s(b, _TRUNCATE, "%s %s -> %s (%u ok, %u failed, %u nothing for the variant%s)", r.lp2.c_str(), r.cls.c_str(), r.lp1.c_str(), r.hits, r.fails, r.none,
            r.joints.empty() ? "" : (", joints " + std::to_string(r.joints.size()) + ": " + std::to_string(r.jointHits) + " at the joint, " + std::to_string(r.jointMiss) + " not read").c_str());
        rs.push(Json(std::string(b)));
    }
    j["rules"] = rs;
    Json fs = Json::Array();
    for (Foot& ft : g_feet) {
        char b[200];
        _snprintf_s(b, _TRUNCATE, "foot %s -> %s (%u ok, %u failed, %u nothing for the floor) settle %.2f ray %s", ft.cls.c_str(), ft.lp1.c_str(), ft.n, ft.fails, ft.none, ft.settle >= 0.f ? ft.settle : g_footSettle, ft.ray == 2 ? "main" : ft.ray ? "lp1" : "lp2");
        fs.push(Json(std::string(b)));
    }
    for (Contact& c : g_contacts) {
        char b[200];
        _snprintf_s(b, _TRUNCATE, "contact %s -> %s (%u ok, %u failed, %u nothing for the floor)", c.cls.c_str(), c.lp1.c_str(), c.n, c.fails, c.none);
        fs.push(Json(std::string(b)));
    }
    for (Breath& br : g_breath) {
        char b[200];
        _snprintf_s(b, _TRUNCATE, "breath %s joint %d every %d (%u ok, %u failed)", br.lp1.c_str(), br.joint, br.every, br.n, br.fails);
        fs.push(Json(std::string(b)));
    }
    j["contact_fired"] = (double)g_contactCalls;
    j["foot_range"] = (double)g_footRange; j["foot_ranged"] = (double)g_footRanged;
    j["feet"] = fs; j["dust_contacts"] = (double)g_dustSeen; j["dust"] = (double)g_dust; j["dust_none"] = (double)g_dustNone; j["rock_setups"] = (double)g_rockSetups; j["rock_fx"] = (double)g_rockFx; j["offscreen_steps"] = g_offPatched; j["offscreen_mask"] = (double)((unsigned)g_offByte << 8); j["foot_calls"] = (double)g_footCalls; { Json bl = Json::Array(); for (float v : g_breathLast) bl.push(Json((double)v)); j["breath_last"] = bl; j["breath_parent_no"] = (double)g_breathParentNo; j["parent_fix"] = g_parentFix > 0; } j["foot_lp1"] = g_footLP1 > 0; j["foot_settle"] = (double)g_footSettle; j["foot_raw"] = (double)g_ftRaw; j["foot_lands"] = (double)g_ftLand; j["foot_lifts"] = (double)g_ftLift; j["foot_ray_miss"] = (double)g_ftMiss; j["foot_lift_not0"] = (double)g_ftNot0; j["foot_vtables"] = (double)g_footOrig.size();
    return j;
}
}  // namespace door

// lp1_unitsfx.cpp (Sound9's hook on LP2's uOm862e::vfunc_35): a debris piece's Havok contact (see DustNow)
extern "C" void Lp1FxTwinContact(void* unit, const void* contact) {
    if (g_on <= 0 || g_stage.empty() || !unit || !contact) return;
    const u8* c = (const u8*)contact;
    u8* u = (u8*)unit;
    uint32_t steps = 0, flags = 0, user = 0;
    float life = 0, p[3];
    if (!Rd(c + 0x18, &steps) || !Rd(c + 0x14, &flags) || !Rd(u + 0xB80, &life) || !Rd(u + 0xB90, &user)) return;
    if (steps <= 4 || !(life >= 20.f) || !(flags & 3)) return;
    if (!Rd(c + 0x70, &p[0]) || !Rd(c + 0x74, &p[1]) || !Rd(c + 0x78, &p[2])) return;
    InterlockedIncrement(&g_dustSeen);
    unsigned k = user & 0xFF;
    if (k > 8) return;
    int kind = (user & 0x4000000) ? 3 : k == 0 ? 0 : k <= 4 ? 1 : 2;
    Pending q;
    q.dust = kind; q.t = door::Now();
    for (int i = 0; i < 3; i++) q.pos[i] = p[i];
    q.owner.set(u);
    Enqueue(q);
}

// Parity6 2026-12-06: LP1 uOm862e set-up 0x008DE050 (LP2 twin uOm862e::vfunc_52 0x00D56A50, hooked by lp1_boss.cpp):
// a rock / piece whose user word (LP1 vfunc +0x14C(2), LP2 mUserWork_2 +0xB90) has 0x4000000 (s111's rain rocks
// 0x8E00000k and their pieces 0x0600000k) gets 0x0067C1C0(0x500010D = `om863300`, its position, no parent) after the
// set-up. LP2 makes nothing there (fxtwin census: no request). LP1 s111 tours: 10-13 per boss crawl; ours 0 before.
extern "C" void Lp1FxTwinRockSetup(void* unit) {
    if (g_on <= 0 || g_stage.empty() || !unit) return;
    u8* u = (u8*)unit;
    uint32_t user = 0;
    float p[3];
    if (!Rd(u + 0xB90, &user) || !(user & 0x4000000)) return;
    if (!Rd(u + 0x30, &p[0]) || !Rd(u + 0x34, &p[1]) || !Rd(u + 0x38, &p[2])) return;
    InterlockedIncrement(&g_rockSetups);
    Pending q;
    q.dust = 4; q.t = door::Now();
    for (int i = 0; i < 3; i++) q.pos[i] = p[i];
    q.owner.set(u);
    Enqueue(q);
}

// Break4 2026-12-10: a whole twin set (lp1_fxtwin.py WHOLE) at a world point, for other DLL code on the game thread
// (lp1_audit.cpp: the s104 roof uAk00's landing, LP1 uAk00::state10 step 7 vfunc_467 = 0x4000042 ak0018). Upright, no
// parent; `around` is only the spawn's owner for LP2's bookkeeping. nullptr when off, missing or refused.
extern "C" void* Lp1FxTwinSpawnAt(const char* set, void* around, const float* pos) {
    if (g_on <= 0 || g_stage.empty() || !set || !pos) return nullptr;
    std::string e = kTwinDir + set;
    if (!EflThere(e)) { Log("lp1 fxtwin: %s.efl missing (rerun lp1_fxtwin.py)", e.c_str()); return nullptr; }
    float up[3] = {0, 1, 0};
    return SpawnAt(e, (u8*)around, pos, up);
}
