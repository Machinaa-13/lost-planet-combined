// LP1's break pieces live in LP2's Havok (Crumble2, 2026-11-24; WP-Q round 2). Header: lp1_crumble.h.
// Data: work\lp1-port\lp1_crumble.py live (models + lpc\crumble\live.txt) and links (LP1's link-collision layouts).
// Notes: notes\engine\physics-havok.md "LP1's break pieces in LP2's Havok", notes\lp1-missions.md
// "Break and collapse sequences as LP1 (Crumble)" / "Live Havok breaks (Crumble2)".
//
// Round 1 played LP1's break as a flipbook recorded from real LP1. This is LP1's own break code on LP2's engine:
// LP1 builds one Havok body per piece from the piece's link-collision layout, pushes it, and each frame writes the
// piece's joint from its body. The calls map 1:1 (LP1 -> LP2): body from layout FUN_00667A40 -> 0x0080E310,
// push FUN_00660ED0 -> 0x00808880, read body FUN_006612A0 -> 0x00808C50 (all thiscall on sPlanetHavok 0x01852190).
//
// Host unit: our door stand-ins are world-space scenery uScr (no transform, no skinning). At the break the stand-in
// is hidden (no collision, as before) and a plain LP2 uPlanetModel (DTI 0x01855604, newInstance 0x008C2000) takes
// its place, drawing LP1's pieces model (skinned, own skeleton, only the groups LP1 shows after the break) at the
// object's placement. Its vtable is a copy of uPlanetModel's (0x01388C10, 24 slots) with slot 15 (joint local ->
// world, 0x008C23D0, thiscall, plain RET) replaced: the original runs, then the piece joints get their world matrix
// from their bodies (rows +0x50 / +0x60 / +0x70, translation +0x80, from 0x00808C50's quaternion + position), as LP1's
// uOm863f 0x0087CCA0 / uOm8604 0x008A7B90 do. No global hook.
//
// LP1's rules, ported (LP1 timer units = 30 fps frames, LP1 sPlanetMain +0x68 = our unit +0x14):
//   uOm863f (s223 glass hatch, uOm863f::update 0x00880040): at the break, joints 1..5 get a body (layout om863f_00N,
//     material -1 = LP1's uCharacter default, flags 0x200) at the joint, rotated as the unit; each is pushed along
//     (joint - (pos - 10 cm up)) / |..| x 1.2 at that point, force 30. Timer 260; < 20 LP1 fades it (alpha x 0.9 per
//     LP1 frame, draw off under 0.15: ~0.15 s at LP1's 119 fps); 0 removes it.
//   uOm8604 (s223 NEVEC structures, kinds 1 / 13 -> variant 4 0x008A7B90): centre C = the unit's position. State 0:
//     every odd bone 3..121 within 40 m gets a body (layout om8604_<bone id>, material 2 = LP1's table 0x00CB1EF8,
//     flags 0x200), pushed along (joint - C) / |..| x 120.53 at C, force 30; radius 40 m; timer 225. Each frame:
//     timer < 215 -> state 2 (LP1 effect 0xCC); timer < 200 -> radius 30 m; every bone = 2 (mod 4) <= 122 without
//     a body inside the radius gets one, pushed x 90.53 (LP1 hides those groups: bodies, no mesh); the rest write
//     their joint from the body. Timer 225 (7.5 s), fade under 20, removed at 0. In LP1o the structure stopped drawing
//     and moving 4.29 s after the break: d22x01 started (13/13); demos hide + freeze our host the same way.
//   Break1 2026-12-09: the other uOm8604 variants (LP1 vfunc_08 0x008AC390; s223's group-0 structures the Green Eye
//     breaks), same frame rules, each with the mesh groups LP1 leaves on (own model, lp1_crumble.py live):
//     variant 1 0x008A7260 (doors 4 / 6 / 11 / 12 / 13): state 0 gives EVERY bone (i & 3) != 0, 2..122 within 40 m a
//       body pushed x 120.53 (variant 4 only the odd ones); then as variant 4. Groups on: (i & 3) != 0, 2..122.
//     variant 0 0x008A6900 (door 9): radius 3 m round C; push = (joint - C) x 30.5203 NOT normalised; the radius grows
//       200 per frame to 1500 (later bodies pushed normalised x 25.53), at timer 200 it is 30 m and the rest get
//       a body with LINEAR velocity (C - unit pos) x 0.0025 towards C (LP1 0x00660DB0 = sHavok::setBodyLinearVelocity
//       = LP1 motion slot 0x54 = LP2 slot 0x40, LP2's wrapper 0x00808670) and no push. Groups as variant 1. Doorpush
//       2026-12-23: Break1 had this as an ANGULAR velocity (LP2 slot 0x44). LP1's recording of door 9 (work\scratch\
//       doorpush\lp1_late2.py): late pieces drift towards C at ~85 cm/s (cos 0.65); ours with 0x44 48 cm/s any way
//       (cos 0.05), with 0x40 95 cm/s (cos 0.98). Havok is in metres: 0.0025 x 363 cm = 0.91 m/s.
//     variant 2 0x008A84C0 (doors 7 / 8 / 10): bones i % 8 == 0 (8..120) only, pushed x 30.53 from C, no radius; timer
//       100, effect 0xCC under 95. Groups on: those 15.
//     variant 3 (door 3): removed at once (lp1_crumble.cpp, no host).
//     All: effect 0xCC (om860403) when the timer passes 215 (variant 2: 95); at timer 200..205 the unit tilts
//     towards C (quaternion x / z = dir.z x tilt / -dir.x x tilt, tilt x 1.12 per frame from 1e-4 to 0.06).
//   The Green Eye's contact pushes are not ported here (see notes; Break1 tried pushing from its uShellA3 volumes: the
//     burst volume over-kicks the group-50 pair at the break, dropped).
//   Break1 2026-12-09: uOm8653 (s104 warehouse panel, vfunc_63 0x008E2B20), kind 3: ONE body from the panel's layout
//     (om8653_000) at the unit, material 22, pushed along the hit's direction x 5 (blast x 8) at the hit point, force
//     30, only when lp1_break saw the hit (LP1: damage info +0x48); the unit's pose follows the body; 200 frames
//     lying, hidden at 225 (the fade's middle).
// Switches ([LP1Test]): CrumbleLive=1 (0 = round 1's flipbook / approximate bake), CrumbleLiveLine=26.
#include "../lpc.h"
#include "../door/json.h"
#include "mission.h"
#include "lp1_crumble.h"
#include "lp1_demo.h"
#include "../lp2_locks.h"   // Hang 2026-11-25: Lp2LockSnap / Lp2LockFault
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using door::Json;

bool Lp1DoorCommandNow(int n, const std::string& what, std::string* result, std::string* why);   // lp1_doors.cpp

namespace {

typedef unsigned char u8;
constexpr DWORD kPlanetResource = 0x018D0CCC, kPlanetUnit = 0x018D0CD0, kHavok = 0x01852190;
void* const kModelDti = (void*)0x018E16D0;
void* const kTexDti = (void*)0x018E16B0;
void* const kLayoutDti = (void*)0x018C6FB8;      // rHavokLinkCollisionLayout (.hlc)
void* const kPlanetModelDti = (void*)0x01855604;
constexpr uintptr_t kGetResource = 0x0049FE10, kRelease = 0x0049E4A0, kNewPlanetModel = 0x008C2000;
constexpr uintptr_t kAddUnit = 0x004A1900, kV15 = 0x008C23D0, kPlanetModelVt = 0x01388C10;
constexpr uintptr_t kBodyFromLayout = 0x0080E310, kPush = 0x00808880, kReadBody = 0x00808C50, kRemoveBody = 0x00808260;
constexpr int kVtSlots = 24, kMaxBones = 160, kMaxHosts = 6;

using GetResource_t = void*(__fastcall*)(void* self, void* edx, void* dti, const char* path, uint32_t flags);
using Release_t = void(__fastcall*)(void* self, void* edx, void* res);
using NewInstance_t = void*(__fastcall*)(void* dti, void* edx);
using AddUnit_t = int(__fastcall*)(void* su, void* edx, unsigned line, void* unit);
using SetModel_t = void(__fastcall*)(void* self, void* edx, void* model);
using V15_t = void(__fastcall*)(void* self, void* edx);
using Kill_t = void(__fastcall*)(void* self, void* edx);
// thiscall on sPlanetHavok; RET 0x28 / 0x10 / 0xC / 4 (checked)
using BodyFromLayout_t = void*(__fastcall*)(void* hk, void* edx, int material, void* layout, float m1, const float* pos,
                                            const float* euler, uint32_t flags, float a, float b, float c, float d);
using Push_t = void(__fastcall*)(void* hk, void* edx, const float* vec, const float* point, float force, void* body);
using ReadBody_t = void(__fastcall*)(void* hk, void* edx, float* pos, float* quat, void* body);
using RemoveBody_t = void(__fastcall*)(void* hk, void* edx, void** body);

template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
template <class T> bool Wr(void* p, const T& v) {
    __try { *(T*)p = v; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
u8* Ptr(DWORD a) { u8* p = nullptr; Rd((void*)a, &p); return p; }

// ---------------------------------------------------------------- data (lpc\crumble\live.txt)
struct Def {
    std::string cls, model, link;
    int first = 0, last = -1;
    void* mdl = nullptr;
    std::vector<void*> layouts;      // by bone ID / file number
    std::vector<void*> held;         // textures
    bool tried = false;
    int nLayouts = 0;
};
std::vector<Def> g_defs;

// ---------------------------------------------------------------- hosts
struct Host {
    u8* unit = nullptr;
    Def* def = nullptr;
    int n = 0, kind = 0;             // kind 0 = uOm863f, 1 = uOm8604 (variant below), 2 = uOm8637 (Crumble5), 3 = uOm8653 (Break1)
    int variant = 4;                 // Break1: uOm8604's LP1 break variant (0 / 1 / 2 / 4)
    bool fxWant = false, fxDone = false;   // Break1: LP1 effect 0xCC (om860403) due (line thread) / spawned (game thread)
    int spins = 0;                   // Break1: variant 0's late bodies given LP1's velocity (Doorpush: linear, slot 0x40)
    // Doorpush 2026-12-23: variant 0's late pieces measured 0.4 s after their body is made (door `mission crumble`)
    double lateT0[kMaxBones] = {};
    float lateP0[kMaxBones][3] = {}, lateQ0[kMaxBones][4] = {};
    float lateSpeed[kMaxBones] = {}, lateCos[kMaxBones] = {}, lateTurn[kMaxBones] = {};   // horizontal cm/s, cos(drift, C - pos), deg/s
    int nLate = 0;                   // (plain arrays: Host is assigned inside __try functions)
    bool haveHit = false, haveDir = false, blast = false;   // Break1: the breaking hit (uOm8653's push)
    float hitDir[3] = {};
    float u0[7] = {}, b0[7] = {};    // Break1: uOm8653: the unit's and the body's first pose (pos + quaternion)
    bool haveB0 = false;
    float tilt = 0;                  // uOm8637: LP1 +0xBA0 (the unit's tilt towards the break centre)
    float last[kMaxBones][7] = {};   // uOm8637: each piece's last pose (kept once LP1 has dropped the bodies)
    bool haveLast[kMaxBones] = {};
    int state = 0;                   // LP1 +0x16: 0 = bodies not made yet
    float timer = 0, radius = 0, dt = 0;
    float pos[4] = {}, euler[3] = {}, centre[4] = {};
    double t0 = 0, fadeAt = -1;
    int material = -1;
    void* bodies[kMaxBones] = {};
    int nBodies = 0, frames = 0, pushes = 0, failed = 0;
    bool finish = false, finished = false;
    unsigned exits = 0;              // Crash 2026-11-28: AreaExitCount() when the unit was taken
    uint32_t frozenBits = 0;         // move / draw bits we took away while a demo hides the world
    float firstSpeed = 0;
    float spread = 0;                // max distance of a piece from its start (cm), for the door
    float start[kMaxBones][3] = {};
};
Host g_hosts[kMaxHosts];
SRWLOCK g_lock = SRWLOCK_INIT;      // the hosts: game thread + the move line's worker (our slot 15)
void* g_vt[kVtSlots];
bool g_vtReady = false;
int g_on = -1, g_line = 26;
int g_lateSlot = 0x40;              // Doorpush: motion slot for variant 0's late pieces (0x40 linear = LP1; [LP1Test] CrumbleLateSlot=68 = Break1's spin)
std::string g_stage;
double g_now = 0;
int g_made = 0, g_removed = 0;
std::vector<std::string> g_events;
struct HitAt { float p[3]; double t; float dir[3]; bool haveDir; bool blast; };   // Break1: + direction / blast
std::vector<std::pair<int, HitAt>> g_hitAt;   // Crumble5: door n -> where its breaking hit landed

void Event(const char* fmt, ...) {
    char b[512];
    va_list ap;
    va_start(ap, fmt);
    _vsnprintf_s(b, _TRUNCATE, fmt, ap);
    va_end(ap);
    Log("lp1 crumble live: %s", b);
    Lp1MissionLog("crumble live: %s", b);
    g_events.push_back(b);
    if (g_events.size() > 40) g_events.erase(g_events.begin());
}

void ReadIni() {
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    g_on = GetPrivateProfileIntW(L"LP1Test", L"CrumbleLive", 1, ini.c_str());
    g_line = GetPrivateProfileIntW(L"LP1Test", L"CrumbleLiveLine", 26, ini.c_str());
    g_lateSlot = GetPrivateProfileIntW(L"LP1Test", L"CrumbleLateSlot", 0x40, ini.c_str()) == 0x44 ? 0x44 : 0x40;
}

bool FileThere(const std::string& rel, const wchar_t* ext) {
    std::wstring w = g_gameDir + L"\\nativePC\\" + std::wstring(rel.begin(), rel.end()) + ext;
    return GetFileAttributesW(w.c_str()) != INVALID_FILE_ATTRIBUTES;
}
void* GetRes(void* dti, const std::string& path) {
    u8* mgr = Ptr(kPlanetResource);
    if (!dti || !mgr) return nullptr;
    Lp2LockSnap lp2snap148;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try { return ((GetResource_t)kGetResource)(mgr, nullptr, dti, path.c_str(), 1); }
    __except (Lp2LockFault(GetExceptionCode(), lp2snap148, "lp1_crumble_live.cpp:148")) { return nullptr; }
}
void Release(void* res) {
    u8* mgr = Ptr(kPlanetResource);
    if (!mgr || !res) return;
    Lp2LockSnap lp2snap154;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try { ((Release_t)kRelease)(mgr, nullptr, res); } __except (Lp2LockFault(GetExceptionCode(), lp2snap154, "lp1_crumble_live.cpp:154")) {}
}
std::vector<std::string> ModelTextures(const std::string& model) {   // .mod texture list (+0x1C count, +0x2C offset)
    std::vector<std::string> out;
    std::wstring file = g_gameDir + L"\\nativePC\\" + std::wstring(model.begin(), model.end()) + L".mod";
    FILE* f = _wfopen(file.c_str(), L"rb");
    if (!f) return out;
    unsigned char h[0x80] = {};
    if (fread(h, 1, sizeof(h), f) == sizeof(h) && !memcmp(h, "MOD", 3)) {
        unsigned n = *(unsigned*)(h + 0x1C), off = *(unsigned*)(h + 0x2C);
        if (n < 64 && !fseek(f, (long)off, SEEK_SET))
            for (unsigned i = 0; i < n; i++) { char b[65] = {}; if (fread(b, 1, 64, f) != 64) break; out.push_back(b); }
    }
    fclose(f);
    return out;
}

// uOm8604's break variant: LP1 vfunc_63 0x008A4530 picks it by userData[1] (vfunc 0x14C(1)) from a byte table
// (kind 0..23 -> 1 4 1 2 2 0 2 1 0 1 1 0 0 4 0 0 0 0 0 3 1 1 1 0); variant n runs uOm8604::vfunc_08 0x008AC390 case n:
// 0 = 0x008A6900, 1 = 0x008A7260, 2 = 0x008A84C0, 3 = removed at once, 4 = 0x008A7B90
const unsigned char kVariant[24] = {1, 4, 1, 2, 2, 0, 2, 1, 0, 1, 1, 0, 0, 4, 0, 0, 0, 0, 0, 3, 1, 1, 1, 0};
std::vector<std::pair<int, int>> g_doorKind;   // door n -> LP1 userData[1] (lpc\<stage>\doors.txt ud=)
void LoadKinds(const std::string& stage) {
    g_doorKind.clear();
    std::wstring file = g_gameDir + L"\\nativePC\\lpc\\" + std::wstring(stage.begin(), stage.end()) + L"\\doors.txt";
    FILE* f = _wfopen(file.c_str(), L"rb");
    if (!f) return;
    char line[2048];
    while (fgets(line, sizeof line, f)) {
        int n = 0, a = 0, b = 0;
        const char* ud = strstr(line, " ud=");
        if (sscanf_s(line, "door %d", &n) == 1 && ud && sscanf_s(ud, " ud=%d,%d", &a, &b) == 2) g_doorKind.push_back({n, b});
    }
    fclose(f);
}
int DoorVariant(int n) {
    for (auto& k : g_doorKind) if (k.first == n) return k.second >= 0 && k.second < 24 ? kVariant[k.second] : -1;
    return -1;
}

void LoadTable() {
    g_defs.clear();
    std::wstring file = g_gameDir + L"\\nativePC\\lpc\\crumble\\live.txt";
    FILE* f = _wfopen(file.c_str(), L"rb");
    if (!f) return;
    char line[1024];
    while (fgets(line, sizeof line, f)) {
        std::string s(line);
        while (!s.empty() && (s.back() == '\r' || s.back() == '\n')) s.pop_back();
        if (s.compare(0, 5, "live ")) continue;
        Def d;
        size_t a = 5;
        while (a < s.size()) {
            size_t b = s.find(' ', a);
            if (b == std::string::npos) b = s.size();
            std::string tok = s.substr(a, b - a);
            a = b + 1;
            size_t eq = tok.find('=');
            if (eq == std::string::npos) { if (d.cls.empty()) d.cls = tok; continue; }
            std::string k = tok.substr(0, eq), v = tok.substr(eq + 1);
            if (k == "model") d.model = v;
            else if (k == "link") d.link = v;
            else if (k == "first") d.first = atoi(v.c_str());
            else if (k == "last") d.last = atoi(v.c_str());
        }
        size_t pc = d.link.find('%');
        bool fmtOk = pc != std::string::npos && d.link.compare(pc, 4, "%03d") == 0 && d.link.find('%', pc + 1) == std::string::npos;
        if (!d.cls.empty() && !d.model.empty() && fmtOk && d.first >= 0 && d.last >= d.first && d.last < kMaxBones) g_defs.push_back(d);
    }
    fclose(f);
}
bool LoadDef(Def& d) {   // game thread
    if (d.tried) return d.mdl != nullptr && d.nLayouts > 0;
    d.tried = true;
    if (!FileThere(d.model, L".mod")) { Event("%s: %s.mod missing (python work\\lp1-port\\lp1_crumble.py live)", d.cls.c_str(), d.model.c_str()); return false; }
    for (const std::string& t : ModelTextures(d.model)) { void* r = GetRes(kTexDti, t); if (r) d.held.push_back(r); }
    d.mdl = GetRes(kModelDti, d.model);
    d.layouts.assign(kMaxBones, nullptr);
    for (int i = d.first; i <= d.last; i++) {
        char p[300];
        _snprintf_s(p, _TRUNCATE, d.link.c_str(), i);
        if (!FileThere(p, L".hlc")) continue;
        d.layouts[i] = GetRes(kLayoutDti, p);
        d.nLayouts += d.layouts[i] != nullptr;
    }
    Event("%s: model %s %s, %zu textures, %d link-collision layouts (%d..%d)", d.cls.c_str(), d.model.c_str(), d.mdl ? "loaded" : "FAILED",
          d.held.size(), d.nLayouts, d.first, d.last);
    return d.mdl != nullptr && d.nLayouts > 0;
}
void ReleaseDefs() {
    for (auto& d : g_defs) {
        for (void* r : d.layouts) if (r) Release(r);
        if (d.mdl) Release(d.mdl);
        for (void* r : d.held) Release(r);
        d.layouts.clear(); d.held.clear(); d.mdl = nullptr; d.tried = false; d.nLayouts = 0;
    }
}
Def* FindDef(const char* cls) {
    for (auto& d : g_defs) if (d.cls == cls) return &d;
    return nullptr;
}
// Break1 2026-12-09: uOm8604's model by variant (the mesh groups LP1 leaves on differ): 4 = "uOm8604", 0 / 1 =
// "uOm8604v1", 2 = "uOm8604v2" (lpc\crumble\live.txt)
const char* VariantDef(int v) { return v == 4 ? "uOm8604" : v == 0 || v == 1 ? "uOm8604v1" : v == 2 ? "uOm8604v2" : nullptr; }

// ---------------------------------------------------------------- Havok glue (LP2 = LP1's, same arguments)
void* Hk() { return Ptr(kHavok); }
void* MakeBody(Host& h, int boneId, const float jointPos[3]) {
    void* hk = Hk();
    void* lay = boneId >= 0 && boneId < (int)h.def->layouts.size() ? h.def->layouts[boneId] : nullptr;
    // Crumble5: uOm8637 loads om8637_00 into all 20 of its layout slots (LP1 0x008A4B00)
    if (!lay && (h.kind == 2 || h.kind == 3) && !h.def->layouts.empty()) lay = h.def->layouts[h.def->first];
    if (!hk || !lay) return nullptr;
    float p[4] = {jointPos[0], jointPos[1], jointPos[2], 0};
    Lp2LockSnap lp2snap263;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try {
        return ((BodyFromLayout_t)kBodyFromLayout)(hk, nullptr, h.material, lay, -1.f, p, h.euler, 0x200, -1.f, -1.f, -1.f, -1.f);
    } __except (Lp2LockFault(GetExceptionCode(), lp2snap263, "lp1_crumble_live.cpp:263")) { return nullptr; }
}
void PushBody(void* body, const float v[3], const float point[3], float force) {
    void* hk = Hk();
    if (!hk || !body) return;
    float vv[4] = {v[0], v[1], v[2], 0}, pp[4] = {point[0], point[1], point[2], 0};
    Lp2LockSnap lp2snap271;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try { ((Push_t)kPush)(hk, nullptr, vv, pp, force, body); } __except (Lp2LockFault(GetExceptionCode(), lp2snap271, "lp1_crumble_live.cpp:271")) {}
}
bool ReadBody(void* body, float pos[4], float q[4]) {
    void* hk = Hk();
    if (!hk || !body) return false;
    Lp2LockSnap lp2snap276;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try { ((ReadBody_t)kReadBody)(hk, nullptr, pos, q, body); return true; } __except (Lp2LockFault(GetExceptionCode(), lp2snap276, "lp1_crumble_live.cpp:276")) { return false; }
}
void RemoveBody(void** body) {
    void* hk = Hk();
    if (!hk || !*body) { *body = nullptr; return; }
    Lp2LockSnap lp2snap281;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try { ((RemoveBody_t)kRemoveBody)(hk, nullptr, body); } __except (Lp2LockFault(GetExceptionCode(), lp2snap281, "lp1_crumble_live.cpp:281")) {}
    *body = nullptr;
}

// Break1 2026-12-09 / Doorpush 2026-12-23: LP1 0x00660DB0 (variant 0's late pieces) = sHavok::setBodyLinearVelocity:
// motion vtable slot 0x54 in LP1's Havok. sHavok's three one-vector setters sit in the same order in both exes:
// LP1 0x00660D20 / 0x00660DB0 / 0x00660E40 call 0x58 / 0x54 / 0x5C, LP2 0x008085C0 / 0x00808670 / 0x00808720 call
// 0x44 / 0x40 / 0x4C (angular velocity / LINEAR velocity / impulse; LP2's motion vtable has one slot more after the
// angular setter), so LP1 0x54 = LP2 0x40, not 0x44 as Break1 took it from the +0x10 shift of the push (LP1 0x68,
// LP2 0x58). LP1's recording agrees (lp1_late2.py: late pieces drift towards C). Vector unscaled (m/s in both).
// Same body as 0x00808670 with the slot as a parameter: sHavok's lock (+4) when +0x1C or 0x018DE3A5, +0x6911 = 1,
// hkpEntity::activate 0x01066AD0 (fastcall body), the call on body +0xE0.
constexpr uintptr_t kActivate = 0x01066AD0;
constexpr int kLinVelSlot = 0x40, kAngVelSlot = 0x44;
bool SetBodyVelocity(void* body, const float v[3], int slot) {
    u8* hk = (u8*)Hk();
    if (!hk || !body) return false;
    __declspec(align(16)) float vv[4] = {v[0], v[1], v[2], 0};
    bool lock = false, ok = false;
    Lp2LockSnap lp2snapSpin;
    __try {
        u8 g = 0;
        Rd((void*)0x018DE3A5, &g);
        lock = *(hk + 0x1C) != 0 || g != 0;
        if (lock) EnterCriticalSection((LPCRITICAL_SECTION)(hk + 4));
        *(hk + 0x6911) = 1;
        ((void(__fastcall*)(void*))kActivate)(body);
        u8* motion = (u8*)body + 0xE0;
        void* fn = (*(void***)motion)[slot / 4];
        ((void(__fastcall*)(void*, void*, const float*))fn)(motion, nullptr, vv);
        *(hk + 0x6911) = 0;
        if (lock) LeaveCriticalSection((LPCRITICAL_SECTION)(hk + 4));
        ok = true;
    } __except (Lp2LockFault(GetExceptionCode(), lp2snapSpin, "lp1_crumble_live.cpp:SetBodyVelocity")) {
        __try { *(hk + 0x6911) = 0; if (lock) LeaveCriticalSection((LPCRITICAL_SECTION)(hk + 4)); } __except (EXCEPTION_EXECUTE_HANDLER) {}
    }
    return ok;
}

// Doorpush 2026-12-23: one late piece of variant 0, 0.4 s after its body was made: horizontal speed, the drift's
// cosine with (C - unit pos), turn rate (LP1 door 9: median 85 cm/s, cos 0.65, 26 deg/s)
void LateSample(Host& h, int i, const float p[4], const float q[4]) {
    double dt = g_now - h.lateT0[i];
    h.lateT0[i] = -1;
    float dx = p[0] - h.lateP0[i][0], dz = p[2] - h.lateP0[i][2];
    float hx = h.centre[0] - h.pos[0], hz = h.centre[2] - h.pos[2];
    float hl = sqrtf(dx * dx + dz * dz), cl = sqrtf(hx * hx + hz * hz);
    float dot = fabsf(q[0] * h.lateQ0[i][0] + q[1] * h.lateQ0[i][1] + q[2] * h.lateQ0[i][2] + q[3] * h.lateQ0[i][3]);
    float turn = 2.f * acosf(dot > 1.f ? 1.f : dot) * 57.29578f;
    if (h.nLate >= kMaxBones) return;
    h.lateSpeed[h.nLate] = (float)(hl / dt);
    h.lateCos[h.nLate] = hl > 1e-3f && cl > 1e-3f ? (dx * hx + dz * hz) / (hl * cl) : 0.f;
    h.lateTurn[h.nLate++] = (float)(turn / dt);
}

// ---------------------------------------------------------------- joints (uModel +0x250 count, +0x254 array 0x90 each, +0x258 bone ID -> index)
u8* Joint(u8* unit, int boneId) {
    u8* map = nullptr; u8* arr = nullptr; int cnt = 0;
    if (!Rd(unit + 0x258, &map) || !Rd(unit + 0x254, &arr) || !Rd(unit + 0x250, &cnt) || !map || !arr) return nullptr;
    u8 idx = 0xFF;
    if (boneId < 0 || boneId > 255 || !Rd(map + boneId, &idx) || idx == 0xFF || idx >= cnt) return nullptr;
    return arr + idx * 0x90;
}
// LP1 0x0087CCA0 / 0x008A7B90 (LP2 uOm8601 0x00D2CCE0): the joint's world matrix from the body's quaternion + position
void WriteJoint(u8* j, const float p[4], const float q[4]) {
    float x = q[0], y = q[1], z = q[2], w = q[3];
    float m[16] = {1 - 2 * (y * y + z * z), 2 * (x * y + w * z), 2 * (x * z - w * y), 0,
                   2 * (x * y - w * z), 1 - 2 * (x * x + z * z), 2 * (y * z + w * x), 0,
                   2 * (x * z + w * y), 2 * (y * z - w * x), 1 - 2 * (x * x + y * y), 0,
                   p[0], p[1], p[2], 1};
    __try { memcpy(j + 0x50, m, sizeof m); } __except (EXCEPTION_EXECUTE_HANDLER) {}
}
bool JointPos(u8* j, float out[3]) {
    __try { memcpy(out, j + 0x80, 12); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
void Norm(float v[3]) {
    float l = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (l >= 1.1920929e-07f) { v[0] /= l; v[1] /= l; v[2] /= l; }
}

// one body per piece + LP1's push; returns false when the joint or its layout is missing
bool Piece(Host& h, int boneId, float scale, const float* from) {
    u8* j = Joint(h.unit, boneId);
    float jp[3];
    if (!j || !JointPos(j, jp)) return false;
    if (h.bodies[boneId]) return true;
    void* b = MakeBody(h, boneId, jp);
    if (!b) { h.failed++; return false; }
    h.bodies[boneId] = b;
    h.nBodies++;
    memcpy(h.start[boneId], jp, 12);
    if (scale <= 0.f) return true;   // Crumble5: uOm8637's first bodies get no push
    float d[3] = {jp[0] - from[0], jp[1] - from[1], jp[2] - from[2]};
    Norm(d);
    d[0] *= scale; d[1] *= scale; d[2] *= scale;
    PushBody(b, d, from, 30.f);
    h.pushes++;
    return true;
}

void Step(Host& h) {
    float dt = 1.f;
    Rd(h.unit + 0x14, &dt);
    if (!(dt >= 0.f && dt < 30.f)) dt = 1.f;
    h.dt = dt;
    h.frames++;
    if (h.kind == 0) {                                             // uOm863f::update 0x00880040 / 0x0087CCA0
        if (h.state == 0) {
            float c[3] = {h.pos[0], h.pos[1] - 10.f, h.pos[2]};
            for (int idx = 1; idx < 6; idx++) {
                u8* arr = nullptr; u8 id = 0;
                if (!Rd(h.unit + 0x254, &arr) || !arr || !Rd(arr + idx * 0x90 + 7, &id) || !id) continue;
                Piece(h, id, 1.2f, c);
            }
            h.state = 1;
            h.timer = 260.f;
            Event("door %d (uOm863f): %d piece bodies, pushed (LP1: (piece - (pos - 10 cm)) x 1.2, force 30)", h.n, h.nBodies);
            return;   // LP1 writes the joints from the bodies from the next frame on
        }
        for (int id = 0; id < kMaxBones; id++) {
            if (!h.bodies[id]) continue;
            float p[4], q[4];
            u8* j = Joint(h.unit, id);
            if (j && ReadBody(h.bodies[id], p, q)) {
                WriteJoint(j, p, q);
                float d = sqrtf((p[0] - h.start[id][0]) * (p[0] - h.start[id][0]) + (p[1] - h.start[id][1]) * (p[1] - h.start[id][1]) +
                                (p[2] - h.start[id][2]) * (p[2] - h.start[id][2]));
                if (d > h.spread) h.spread = d;
            }
        }
        h.timer -= dt;
        if (h.timer <= 0.f) h.finish = true;
        else if (h.timer < 20.f && h.fadeAt < 0) h.fadeAt = g_now;
        return;
    }
    if (h.kind == 3) {   // Break1 2026-12-09: uOm8653::vfunc_63 0x008E2B20 (s104's warehouse panels)
        if (h.state == 0) {
            // LP1: only with damage info (+0x10EC, +0x48 set): ONE body from the panel's layout at the unit, rotated as
            // it, pushed along the hit's direction x 5 (x 8 when its kind & 0x2460: blasts) at the hit point, force 30
            if (h.haveHit) {
                void* b = MakeBody(h, h.def->first, h.pos);
                if (!b) h.failed++;
                else {
                    h.bodies[0] = b; h.nBodies++; memcpy(h.start[0], h.pos, 12);
                    if (h.haveDir) {
                        float s = h.blast ? 8.f : 5.f, d[3] = {h.hitDir[0] * s, h.hitDir[1] * s, h.hitDir[2] * s};
                        PushBody(b, d, h.centre, 30.f);
                        h.pushes++;
                    }
                }
            }
            memcpy(h.u0, h.pos, 12);
            Rd(h.unit + 0x40, &h.u0[3]); Rd(h.unit + 0x44, &h.u0[4]); Rd(h.unit + 0x48, &h.u0[5]); Rd(h.unit + 0x4C, &h.u0[6]);
            h.timer = 0.f;
            h.state = 1;
            Event("door %d (uOm8653): %s", h.n, h.bodies[0] ? (h.pushes ? "one body, pushed along the hit" : "one body, no hit direction")
                                                           : "no hit info: no body (LP1 too), it stands until the fade");
            return;
        }
        // the unit follows the body: pose = body(t) * body(0)^-1 * unit(0) (whatever LP2's euler convention is)
        float p[4], q[4];
        if (h.bodies[0] && ReadBody(h.bodies[0], p, q)) {
            if (!h.haveB0) { memcpy(h.b0, p, 12); memcpy(h.b0 + 3, q, 16); h.haveB0 = true; }
            const float* qb = h.b0 + 3;
            float ci[4] = {-qb[0], -qb[1], -qb[2], qb[3]};   // conjugate of the body's first rotation
            auto mul = [](const float a[4], const float b[4], float o[4]) {   // (x, y, z, w)
                o[0] = a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1];
                o[1] = a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0];
                o[2] = a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3];
                o[3] = a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2];
            };
            float r[4], qu[4];
            mul(q, ci, r);                    // the rotation since the start
            mul(r, h.u0 + 3, qu);
            float v[3] = {h.u0[0] - h.b0[0], h.u0[1] - h.b0[1], h.u0[2] - h.b0[2]};   // unit origin from the body origin
            // rotate v by r: v + 2w (r x v) + 2 r x (r x v)
            float t[3] = {2.f * (r[1] * v[2] - r[2] * v[1]), 2.f * (r[2] * v[0] - r[0] * v[2]), 2.f * (r[0] * v[1] - r[1] * v[0])};
            float rv[3] = {v[0] + r[3] * t[0] + (r[1] * t[2] - r[2] * t[1]), v[1] + r[3] * t[1] + (r[2] * t[0] - r[0] * t[2]),
                           v[2] + r[3] * t[2] + (r[0] * t[1] - r[1] * t[0])};
            float up[4] = {p[0] + rv[0], p[1] + rv[1], p[2] + rv[2], 0};
            memcpy(h.unit + 0x30, up, 16);
            memcpy(h.unit + 0x40, qu, 16);
            float d = sqrtf((up[0] - h.u0[0]) * (up[0] - h.u0[0]) + (up[1] - h.u0[1]) * (up[1] - h.u0[1]) + (up[2] - h.u0[2]) * (up[2] - h.u0[2]));
            if (d > h.spread) h.spread = d;
        }
        // LP1: state 1 counts 200 frames (lying), state 2 fades the alpha 1 -> 0.02 by 0.02 per frame (49 frames),
        // then removes it; we hide it at the fade's middle (no alpha on our host)
        h.timer += dt;
        if (h.state == 1 && h.timer >= 200.f) { h.state = 2; Event("door %d (uOm8653): lay 200 frames, fading", h.n); }
        if (h.state == 2 && h.timer >= 225.f) h.finish = true;
        return;
    }
    if (h.kind == 2) {   // Crumble5 2026-11-28: uOm8637::vfunc_63 0x008AA1E0 (s223's catwalk bridges)
        if (h.state == 0) {
            // centre C = the hit position (LP1 damage info, else the unit), radius 3 m: bodies, no push; timer 200
            h.radius = 300.f;
            for (int id = 1; id < 0x15; id++) {
                u8* j = Joint(h.unit, id);
                float jp[3];
                if (!j || !JointPos(j, jp)) continue;
                float dx = jp[0] - h.centre[0], dy = jp[1] - h.centre[1], dz = jp[2] - h.centre[2];
                if (dx * dx + dy * dy + dz * dz < 90000.f) Piece(h, id, 0.f, h.centre);
            }
            h.timer = 200.f;
            h.tilt = 0.0001f;
            h.state = 1;
            Event("door %d (uOm8637): %d plank bodies within 3 m of the hit at %.0f %.0f %.0f", h.n, h.nBodies, h.centre[0], h.centre[1], h.centre[2]);
        }
        if (h.state == 1 && h.timer < 180.f) h.state = 2;               // LP1: its hit shapes off
        if (h.radius < 1500.f) h.radius += dt * 50.f;                     // the collapse spreads 50 cm per frame
        if (h.timer >= 150.f && h.timer < 160.f) {                       // the bridge tilts towards C
            h.tilt = h.tilt >= 0.06f ? 0.06f : h.tilt * dt * 1.12f;
            float dir[3] = {h.centre[0] - h.pos[0], h.centre[1] - h.pos[1], h.centre[2] - h.pos[2]};
            Norm(dir);
            Wr(h.unit + 0x40, dir[2] * h.tilt);
            Wr(h.unit + 0x48, -(dir[0] * h.tilt));
        }
        if (h.timer > 22.f) {
            for (int id = 1; id < 0x15; id++) {
                u8* j = Joint(h.unit, id);
                if (!j) continue;
                if (!h.bodies[id]) {
                    float jp[3];
                    if (!JointPos(j, jp)) continue;
                    float dx = h.centre[0] - jp[0], dy = h.centre[1] - jp[1], dz = h.centre[2] - jp[2];
                    if (dx * dx + dy * dy + dz * dz < h.radius * h.radius) Piece(h, id, 0.53f, h.centre);
                } else {
                    float p[4], q[4];
                    if (ReadBody(h.bodies[id], p, q)) {
                        WriteJoint(j, p, q);
                        memcpy(h.last[id], p, 12); memcpy(h.last[id] + 3, q, 16); h.haveLast[id] = true;
                        float dd = sqrtf((p[0] - h.start[id][0]) * (p[0] - h.start[id][0]) + (p[1] - h.start[id][1]) * (p[1] - h.start[id][1]) +
                                         (p[2] - h.start[id][2]) * (p[2] - h.start[id][2]));
                        if (dd > h.spread) h.spread = dd;
                    }
                }
            }
        } else {
            // LP1 drops the bodies at 20..22 and fades the rest out (+0xC44 - 0.5 per frame); the planks stay where they fell
            for (int id = 1; id < 0x15; id++) {
                if (h.bodies[id]) RemoveBody(&h.bodies[id]);
                u8* j = Joint(h.unit, id);
                if (j && h.haveLast[id]) { float p[4] = {h.last[id][0], h.last[id][1], h.last[id][2], 0}; WriteJoint(j, p, h.last[id] + 3); }
            }
        }
        h.timer -= dt;
        if (h.timer <= 0.f) h.finish = true;   // LP1: slot 57 (removed) at 0: 200 frames = 6.67 s
        return;
    }
    // uOm8604 (LP1 vfunc_08 0x008AC390): variant 0 0x008A6900, 1 0x008A7260, 2 0x008A84C0, 4 0x008A7B90 (Break1: 0 / 1 / 2)
    const int v = h.variant;
    auto within = [&](const float jp[3], float r) {
        float dx = jp[0] - h.centre[0], dy = jp[1] - h.centre[1], dz = jp[2] - h.centre[2];
        return dx * dx + dy * dy + dz * dz < r * r;
    };
    if (h.state == 0) {
        h.radius = v == 0 ? 300.f : 4000.f;
        for (int i = 2; i < 0x9F; i++) {
            bool take = v == 2 ? ((i & 7) == 0 && i < 0x7B) : v == 4 ? ((i & 1) && i <= 0x7A) : ((i & 3) && i <= 0x7A);
            if (!take) continue;
            u8* j = Joint(h.unit, i);
            float jp[3];
            if (!j || !JointPos(j, jp)) continue;
            if (v == 2) { Piece(h, i, 30.53f, h.centre); continue; }      // no radius test
            if (!within(jp, v == 0 ? h.radius : 4000.f)) continue;
            if (v == 0) {                                                  // LP1: (joint - C) x 30.5203, not normalised
                if (h.bodies[i]) continue;
                void* b = MakeBody(h, i, jp);
                if (!b) { h.failed++; continue; }
                h.bodies[i] = b; h.nBodies++; memcpy(h.start[i], jp, 12);
                float d[3] = {(jp[0] - h.centre[0]) * 30.5203f, (jp[1] - h.centre[1]) * 30.5203f, (jp[2] - h.centre[2]) * 30.5203f};
                PushBody(b, d, h.centre, 30.f);
                h.pushes++;
                continue;
            }
            Piece(h, i, 120.53f, h.centre);
        }
        h.timer = v == 2 ? 100.f : 225.f;
        h.tilt = 0.0001f;
        h.state = 1;
        Event("door %d (uOm8604 variant %d): state 0, %d bodies pushed from the centre %.0f %.0f %.0f", h.n, v, h.nBodies, h.centre[0],
              h.centre[1], h.centre[2]);
    }
    if (h.state == 1 && h.timer < (v == 2 ? 95.f : 215.f)) { h.state = 2; h.fxWant = true; }   // LP1: effect 0xCC (om860403)
    if (v == 2) {                                                  // 0x008A84C0: no more bodies, the joints follow
        for (int i = 2; i < 0x9F; i++) {
            if (!h.bodies[i]) continue;
            float p[4], q[4];
            u8* j = Joint(h.unit, i);
            if (j && ReadBody(h.bodies[i], p, q)) {
                WriteJoint(j, p, q);
                float d = sqrtf((p[0] - h.start[i][0]) * (p[0] - h.start[i][0]) + (p[1] - h.start[i][1]) * (p[1] - h.start[i][1]) +
                                (p[2] - h.start[i][2]) * (p[2] - h.start[i][2]));
                if (d > h.spread) h.spread = d;
            }
        }
    } else {
        if (h.radius < 1500.f) h.radius += 200.f * dt;
        if (h.timer >= 200.f) {
            if (h.timer < 205.f) {                                     // the unit tilts towards C
                h.tilt = h.tilt >= 0.06f ? 0.06f : h.tilt * dt * 1.12f;
                float dir[3] = {h.centre[0] - h.pos[0], h.centre[1] - h.pos[1], h.centre[2] - h.pos[2]};
                Norm(dir);
                Wr(h.unit + 0x40, dir[2] * h.tilt);
                Wr(h.unit + 0x48, -(dir[0] * h.tilt));
            }
        } else {
            h.radius = 3000.f;
        }
        for (int i = 2; i < 0x9F; i++) {
            if ((i & 3) == 0 || i > 0x7A) continue;
            if (!h.bodies[i]) {
                u8* j = Joint(h.unit, i);
                float jp[3];
                if (!j || !JointPos(j, jp) || !within(jp, h.radius)) continue;
                if (v != 0) { Piece(h, i, 90.53f, h.centre); continue; }
                if (h.timer > 200.f) { Piece(h, i, 25.53f, h.centre); continue; }
                // variant 0 at / after timer 200: a body, no push, LP1's linear velocity (C - unit pos) x 0.0025
                void* b = MakeBody(h, i, jp);
                if (!b) { h.failed++; continue; }
                h.bodies[i] = b; h.nBodies++; memcpy(h.start[i], jp, 12);
                float w[3] = {(h.centre[0] - h.pos[0]) * 0.0025f, (h.centre[1] - h.pos[1]) * 0.0025f, (h.centre[2] - h.pos[2]) * 0.0025f};
                if (SetBodyVelocity(b, w, g_lateSlot)) h.spins++;
                float p0[4], q0[4];
                if (ReadBody(b, p0, q0)) { h.lateT0[i] = g_now; memcpy(h.lateP0[i], p0, 12); memcpy(h.lateQ0[i], q0, 16); }
            } else {
                float p[4], q[4];
                u8* j = Joint(h.unit, i);
                if (j && ReadBody(h.bodies[i], p, q)) {
                    WriteJoint(j, p, q);
                    if (h.lateT0[i] > 0 && g_now - h.lateT0[i] >= 0.4) LateSample(h, i, p, q);
                    float d = sqrtf((p[0] - h.start[i][0]) * (p[0] - h.start[i][0]) + (p[1] - h.start[i][1]) * (p[1] - h.start[i][1]) +
                                    (p[2] - h.start[i][2]) * (p[2] - h.start[i][2]));
                    if (d > h.spread) h.spread = d;
                }
            }
        }
    }
    h.timer -= dt;
    if (h.timer <= 0.f) h.finish = true;
    else if (h.timer < 20.f && h.fadeAt < 0) h.fadeAt = g_now;
}

// our slot 15: LP2's joint local -> world, then the pieces from their bodies (line thread)
void __fastcall LiveV15(u8* self, void*) {
    ((V15_t)kV15)(self, nullptr);
    AcquireSRWLockExclusive(&g_lock);
    for (auto& h : g_hosts)
        if (h.unit == self && !h.finished) {
            __try { Step(h); } __except (EXCEPTION_EXECUTE_HANDLER) { h.finish = true; h.failed++; }
            break;
        }
    ReleaseSRWLockExclusive(&g_lock);
}
bool MakeVt() {
    if (g_vtReady) return true;
    __try { memcpy(g_vt, (void*)kPlanetModelVt, sizeof g_vt); } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    if (g_vt[15] != (void*)kV15) { Log("lp1 crumble live: uPlanetModel vtable slot 15 is %p, not 0x008C23D0: off", g_vt[15]); return false; }
    g_vt[15] = (void*)LiveV15;
    g_vtReady = true;
    return true;
}

bool OnLine(u8* unit) {
    if (!unit) return false;
    __try {
        u8* su = *(u8**)kPlanetUnit;
        if (!su) return false;
        for (int line = 0; line < 48; line++)
            for (u8* u = *(u8**)(su + 0x20 + line * 0x18 + 0xC); u; u = *(u8**)(u + 0xC)) if (u == unit) return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    return false;
}
// game thread, g_lock held
// bodies = false on a stage change: the area exit releases the Havok world, which frees every body it holds (a
// removeBody after a new world exists would hand it a stale pointer: physics-havok.md "Area exit order")
void Remove(Host& h, const char* why, bool bodies_too = true) {
    if (h.finished) return;
    h.finished = true;
    int bodies = 0;
    for (auto& b : h.bodies) if (b) { if (bodies_too) RemoveBody(&b); else b = nullptr; bodies++; }
    bool killed = false;
    // Crash 2026-11-28: after a stage change (onUnload runs in the new stage) the address may hold a NEW unit
    if (h.exits == AreaExitCount() && OnLine(h.unit)) { Lp2LockSnap lp2snap445; __try { ((Kill_t)(*(void***)h.unit)[12])(h.unit, nullptr); killed = true; } __except (Lp2LockFault(GetExceptionCode(), lp2snap445, "lp1_crumble_live.cpp:445")) {} }
    g_removed++;
    Event("door %d (%s): removed at %.2f s (%s): %d bodies %s, unit %s; %d frames, max piece travel %.0f cm",
          h.n, h.def ? h.def->cls.c_str() : "?", g_now - h.t0, why, bodies, bodies_too ? "freed" : "left to the world release", killed ? "killed" : "already gone", h.frames, h.spread);
    h.unit = nullptr;
}

void OnLoad(const char* stage) {
    if (g_on < 0) ReadIni();
    AcquireSRWLockExclusive(&g_lock);
    for (auto& h : g_hosts) { if (h.unit && !h.finished) Remove(h, "stage reload", false); h = Host(); }
    ReleaseSRWLockExclusive(&g_lock);
    ReleaseDefs();
    g_stage = stage ? stage : "";
    if (g_on > 0) { LoadTable(); LoadKinds(g_stage); }
}
void OnFrame(const char* stage, double now, float) {
    g_now = now;
    if (g_on <= 0 || g_stage != (stage ? stage : "")) return;
    // preload: s223 places the hatch / structures / bridges, s104 the panels (Break1)
    if (g_stage == "s223" || g_stage == "s104")
        for (auto& d : g_defs) if (!d.tried && (d.cls == "uOm8653") == (g_stage == "s104")) LoadDef(d);
    struct Fx { int n; float pos[3]; float yaw; double t; };
    std::vector<Fx> fx;
    AcquireSRWLockExclusive(&g_lock);
    for (auto& h : g_hosts) {
        if (!h.unit || h.finished) continue;
        if (h.frames == 0 && !h.frozenBits && now - h.t0 > 2.0) { Remove(h, "the host unit never moved (not on a running line?)"); continue; }
        // LP1's fade (alpha x 0.9 per LP1 frame below timer 20, draw off under 0.15: 18 LP1 frames = 0.15 s at its 119 fps)
        if (h.fadeAt >= 0 && now - h.fadeAt >= 0.15) { Remove(h, "LP1's fade-out (timer < 20)"); continue; }
        // a demo hides and stops the world (LP1 cEventExecPuppetDemo; ours lp1_demo.cpp: cUnit +4 move 0x400 / draw
        // 0x800 off on its lines): the pieces go with it, LP1's timer waits. In LP1o the group-50 pair stopped drawing
        // and moving 4.29 s after the break: d22x01, which 13/13 (the Green Eye's lunge end) starts.
        // Break4 2026-12-22: 13/13 comes 3.4 s after the break in both games; LP1 keeps drawing the pieces through the
        // demo's fade-out / load (~0.9 s) and stops them when its scene starts. Ours hid them at the request (+3.39 s):
        // the Green Eye's kick (+2.8 s) showed for 0.5 s instead of LP1's 1.5 s. Now at the scene's start.
        bool demo = Lp1DemoScenePlaying();
        uint32_t f = 0;
        if (Rd(h.unit + 4, &f)) {
            if (demo && !h.frozenBits && (f & 0xC00)) {
                h.frozenBits = f & 0xC00;
                Wr(h.unit + 4, f & ~0xC00u);
                Event("door %d: demo: pieces hidden + frozen at %.2f s (LP1's timer %.0f)", h.n, now - h.t0, h.timer);
            } else if (!demo && h.frozenBits) {
                Wr(h.unit + 4, f | h.frozenBits);
                h.frozenBits = 0;
                Event("door %d: demo over: pieces back at %.2f s", h.n, now - h.t0);
            }
        }
        if (h.fxWant && !h.fxDone) {   // Break1: LP1 0x0067DFB0(0xCC, .., unit): om860403 on the structure
            h.fxDone = true;
            Fx f; f.n = h.n; memcpy(f.pos, h.pos, 12); f.yaw = h.euler[1] * 180.f / 3.14159265f; f.t = now - h.t0;
            fx.push_back(f);
        }
        if (h.finish) Remove(h, h.failed ? "fault in the step (caught)" : "LP1's timer ran out");
    }
    ReleaseSRWLockExclusive(&g_lock);
    for (auto& f : fx) {
        bool ok = Lp1CrumblePlayFx("om860403", f.pos, f.yaw);
        Event("door %d: LP1 effect 0xCC om860403 at %.2f s: %s", f.n, f.t, ok ? "spawned" : "not spawned (python lp1-port/lp1_crumble.py fx)");
    }
}
void OnUnload(const char*) {
    AcquireSRWLockExclusive(&g_lock);
    for (auto& h : g_hosts) { if (h.unit && !h.finished) Remove(h, "stage unload", false); h = Host(); }
    ReleaseSRWLockExclusive(&g_lock);
    ReleaseDefs();
    g_defs.clear();
    g_stage.clear();
}
const Lp1StageHook kHook = {"crumble live", nullptr, OnLoad, OnFrame, nullptr, OnUnload};

}  // namespace

bool Lp1CrumbleLiveOn() { if (g_on < 0) ReadIni(); return g_on > 0; }

bool Lp1CrumbleLiveBreak(int n, const char* cls, const float pos[3], float yawDeg, std::string* why) {
    if (g_on <= 0) { *why = "CrumbleLive=0"; return false; }
    int kind = !strcmp(cls, "uOm863f") ? 0 : !strcmp(cls, "uOm8637") ? 2 : !strcmp(cls, "uOm8653") ? 3 : 1;
    int variant = 4;
    const char* defName = cls;
    if (kind == 1) {   // Break1 2026-12-09: LP1's variants 0 / 1 / 2 / 4 (3 = removed at once, lp1_crumble.cpp)
        variant = DoorVariant(n);
        defName = VariantDef(variant);
        if (!defName) { char b[96]; _snprintf_s(b, _TRUNCATE, "uOm8604 break variant %d (no live port)", variant); *why = b; return false; }
    }
    Def* d = FindDef(defName);
    if (!d) {
        char b[160];
        _snprintf_s(b, _TRUNCATE, "no live entry %s (lpc\\crumble\\live.txt: python lp1-port/lp1_crumble.py live)", defName);
        *why = b;
        return false;
    }
    if (!LoadDef(*d)) { *why = "resources missing"; return false; }
    if (!MakeVt()) { *why = "vtable"; return false; }
    AcquireSRWLockExclusive(&g_lock);
    Host* slot = nullptr;
    for (auto& h : g_hosts) {
        if (h.unit && !h.finished && h.n == n) { ReleaseSRWLockExclusive(&g_lock); return true; }
        if (!slot && (!h.unit || h.finished)) slot = &h;
    }
    if (!slot) { ReleaseSRWLockExclusive(&g_lock); *why = "all live slots busy"; return false; }
    *slot = Host();
    Host& h = *slot;
    h.def = d; h.n = n; h.kind = kind; h.t0 = g_now; h.variant = variant;
    h.material = kind == 0 ? -1 : kind == 2 || kind == 3 ? 22 : 2;   // LP1 +0xB70: uOm8604 table 0x00CB1EF8 -> 2, uOm8637 0x00CB2208 / uOm8653 0x00CB2420 -> 22
    memcpy(h.pos, pos, 12);
    memcpy(h.centre, pos, 12);
    // C = where the breaking hit landed (LP1 +0x10EC, +0x48 set: its +0x10), else the unit. Break1 2026-12-09, LP1o
    // (work\scratch\break1\centre.py): door 6's pieces fly from 0.4 m above the floor under its centre (the Green Eye's
    // foot), door 9's first pieces leave from its +x wall 1.3..6.3 m up: the hit shape's point, as ours passes it.
    for (auto& hp : g_hitAt)
        if (hp.first == n) {
            if (g_now - hp.second.t < 1.0) {
                memcpy(h.centre, hp.second.p, 12);
                h.haveHit = true; h.blast = hp.second.blast;
                if (hp.second.haveDir) { memcpy(h.hitDir, hp.second.dir, 12); h.haveDir = true; }
            }
            hp.first = -1;
        }
    h.euler[1] = yawDeg * 3.14159265f / 180.f;
    u8* u = nullptr;
    bool ok = false;
    Lp2LockSnap lp2snap532;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try {
        u = (u8*)((NewInstance_t)kNewPlanetModel)(kPlanetModelDti, nullptr);
        if (u) {
            *(void**)u = g_vt;
            float p[4] = {pos[0], pos[1], pos[2], 0}, q[4] = {0, sinf(h.euler[1] * 0.5f), 0, cosf(h.euler[1] * 0.5f)}, s[4] = {1, 1, 1, 0};
            memcpy(u + 0x30, p, 16); memcpy(u + 0x40, q, 16); memcpy(u + 0x50, s, 16);
            // a bare uPlanetModel has light group 1 / attr 0: no stage light reaches it on LP1 stages (drawn black,
            // tested); LP2's objects there use group 0x2000, attr 6 (uOm7115 / uOm7119 / uOm7100, door `units --kind O`)
            *(uint32_t*)(u + 0x14C) = 0x2000; *(uint32_t*)(u + 0x150) = 6;
            ((SetModel_t)g_vt[17])(u, nullptr, d->mdl);
            u8* su = Ptr(kPlanetUnit);
            ok = su && ((AddUnit_t)kAddUnit)(su, nullptr, (unsigned)g_line, u);
        }
    } __except (Lp2LockFault(GetExceptionCode(), lp2snap532, "lp1_crumble_live.cpp:532")) { ok = false; }
    if (!ok) { ReleaseSRWLockExclusive(&g_lock); *why = u ? "addUnitToLine failed" : "uPlanetModel newInstance failed"; return false; }
    h.unit = u;
    h.exits = AreaExitCount();
    g_made++;
    ReleaseSRWLockExclusive(&g_lock);
    Event("door %d (%s) breaks LIVE: uPlanetModel %p on line %d with %s, %s at %.0f %.0f %.0f yaw %.0f", n, cls, u, g_line,
          d->model.c_str(), kind == 0 ? "LP1 uOm863f::update" : kind == 2 ? "LP1 uOm8637::vfunc_63" : kind == 3 ? "LP1 uOm8653::vfunc_63" :
          variant == 0 ? "LP1 uOm8604 variant 0" : variant == 1 ? "LP1 uOm8604 variant 1" : variant == 2 ? "LP1 uOm8604 variant 2" : "LP1 uOm8604 variant 4",
          pos[0], pos[1], pos[2], yawDeg);
    return true;
}

int Lp1CrumbleVariant(int n) {   // Break1 2026-12-09
    if (g_on < 0) ReadIni();
    if (g_doorKind.empty() && !g_stage.empty()) LoadKinds(g_stage);
    return DoorVariant(n);
}

void Lp1CrumbleHitAt(int n, const float p[3], const float* dir, bool blast) {   // Crumble5 2026-11-28 (game thread)
    HitAt h = {};
    memcpy(h.p, p, 12); h.t = g_now; h.blast = blast;
    if (dir) { memcpy(h.dir, dir, 12); h.haveDir = true; }
    for (auto& hp : g_hitAt) if (hp.first == n || hp.first < 0) { hp.first = n; hp.second = h; return; }
    g_hitAt.push_back({n, h});
}

void Lp1CrumbleLiveReset(int n) {
    AcquireSRWLockExclusive(&g_lock);
    for (auto& h : g_hosts) if (h.unit && !h.finished && h.n == n) Remove(h, "reset");
    ReleaseSRWLockExclusive(&g_lock);
}

void Lp1CrumbleLiveInstall() {
    static bool done;
    if (done) return;
    done = true;
    ReadIni();
    Lp1MissionAddHook(&kHook);
    Log("lp1 crumble live: [LP1Test] CrumbleLive=%d (LP1's break pieces in LP2's Havok), line %d, CrumbleLateSlot=0x%X", g_on, g_line, g_lateSlot);
}

void Lp1CrumbleLiveJson(Json& j) {
    AcquireSRWLockShared(&g_lock);
    Json L = Json::Object();
    L["on"] = g_on > 0;
    L["made"] = g_made; L["removed"] = g_removed;
    Json defs = Json::Array();
    for (auto& d : g_defs) {
        Json e = Json::Object();
        e["cls"] = d.cls; e["model"] = d.model; e["loaded"] = d.mdl != nullptr; e["layouts"] = d.nLayouts;
        defs.push(e);
    }
    L["defs"] = defs;
    Json hs = Json::Array();
    for (auto& h : g_hosts) {
        if (!h.def) continue;
        Json e = Json::Object();
        char b[32];
        _snprintf_s(b, _TRUNCATE, "%p", h.unit);
        e["n"] = h.n; e["cls"] = h.def->cls; e["unit"] = std::string(b); e["state"] = h.state; e["timer"] = h.timer;
        e["t"] = g_now - h.t0; e["frames"] = h.frames; e["bodies"] = h.nBodies; e["pushes"] = h.pushes; e["failed"] = h.failed;
        e["dt"] = h.dt; e["spread_cm"] = h.spread; e["finished"] = h.finished;
        if (h.kind == 1) { e["variant"] = h.variant; e["spins"] = h.spins; e["fx_cc"] = h.fxDone; }
        if (h.kind == 1 && h.variant == 0) {   // Doorpush: the late pieces' motion (medians)
            auto med = [&h](const float* a) { if (!h.nLate) return 0.0; std::vector<float> v(a, a + h.nLate); std::sort(v.begin(), v.end()); return (double)v[v.size() / 2]; };
            Json lt = Json::Object();
            lt["slot"] = g_lateSlot; lt["n"] = h.nLate;
            lt["speed_cm_s"] = med(h.lateSpeed); lt["cos_to_c"] = med(h.lateCos); lt["turn_deg_s"] = med(h.lateTurn);
            e["late"] = lt;
        }
        Json pcs = Json::Array();
        if (!h.finished && h.unit)
            for (int id = 0; id < kMaxBones; id++) {
                if (!h.bodies[id]) continue;
                u8* jt = Joint(h.unit, id);
                float p[3] = {};
                if (jt) JointPos(jt, p);
                Json pc = Json::Array();
                pc.push(Json((double)id)); pc.push(Json((double)p[0])); pc.push(Json((double)p[1])); pc.push(Json((double)p[2]));
                for (int k = 0; k < 3; k++) pc.push(Json((double)h.start[id][k]));
                pcs.push(pc);
            }
        e["pieces"] = pcs;
        hs.push(e);
    }
    L["hosts"] = hs;
    Json ev = Json::Array();
    for (auto& s : g_events) ev.push(Json(s));
    L["events"] = ev;
    ReleaseSRWLockShared(&g_lock);
    j["live"] = L;
}
