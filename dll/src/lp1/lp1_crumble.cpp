// LP1 break / collapse sequences (Crumble, 2026-11-24; WP-Q). Header: lp1_crumble.h. Data: work\lp1-port\lp1_crumble.py.
// Notes: notes\lp1-missions.md "Break and collapse sequences as LP1 (Crumble, 2026-11-24)", notes\engine\lp1.md
// "Break sequences (Crumble)".
//
// LP1 breaks its uOm86XX objects with Havok pieces; our stand-ins are scenery uScr units with world-space models that
// can't take a transform (lp1_doors.cpp), and lp1_break.cpp hid them at once. Now a break with a sequence in
// lpc\<stage>\crumble.txt plays a flipbook on the door's own uScr: frame k = the object skinned by the joint matrices
// real LP1 had k / fps seconds after the break (recorded in game\LP1o with the LP1 door's `rec`), so the pieces fly as
// they flew in LP1. The object takes no push-out while it plays; at the end it is hidden as before (LP1 removes it).
// LP1's own effects (lpc\crumble\*.efl, converted LP1 sets) go off at the break where LP2's stand-in effect went.
//   uOm863f s223 glass hatch: 261 frames / 30 fps (8.67 s), effects sh0100 (glass) + s22302 (steam).
//   uOm8604 s223 NEVEC structures: 45 frames / 10 fps (the collapse 0..4.4 s, LP1 hides it at 4.42 s), om860401/02.
//   uOm8653 s104 warehouse panels: tips over away from the shooter (computed, LP1's one Havok body), lies 200 frames,
//           LP1 then fades it over 50 frames (we hide it at the fade's middle), effect om865300.
// Also two LP1 entrance details LP2's ported unit code lost:
//   * s104 mound uAk00 (LP1 uAk00::state05 0x00734500, LP2 0x00A03210): on coming out of the snow LP1 plays effect
//     0x04000043 = sl_AK\ak0013 (material 0, snow: the snow slab bursting into chunks) at the unit; LP2 plays its own
//     material effect. We add LP1's set (step 0 -> 1 of LP2's state).
//   * s104 roof Akrid's landing: LP1 breaks the group-0 uOm8601 at (-13081, -17254, -11037) 2.3 s after 13/1 (game\LP1o:
//     unit_killed, then its pieces; removed 5.1 s later). Our LP2 uOm8601 there gets LP2's own death (life 0 -> its
//     break, the same class code), CrumbleRoofPieceDelay after 13/1.
// Switches ([LP1Test]): Crumble=1 (0 = lp1_break's old instant hide), CrumbleFx=1, CrumbleMound=1, CrumbleRoofPiece=1,
// CrumbleRoofPieceDelay=2300 (ms). Door: `mission crumble` (read).
#include "../lpc.h"
#include "../door/door_internal.h"
#include "../door/json.h"
#include "mission.h"
#include "lp1_crumble.h"
#include "../lp2_locks.h"   // Hang 2026-11-25: Lp2LockSnap / Lp2LockFault
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <vector>

void* Lp1DoorUnit(int n, std::string* model);   // lp1_doors.cpp (Crumble 2026-11-24)
void Lp1DoorSetLoose(int n, bool loose);        // lp1_doors.cpp
bool Lp1DoorCommandNow(int n, const std::string& what, std::string* result, std::string* why);

using door::Json;

extern "C" bool LpcClockField(const char* name, double* v);   // door\clock.cpp (time.* fields; Break4)
void Lp1FxWindUnit(void* unit);   // lp1_fx.cpp (Break4): LP1's zone wind on an effect unit

namespace {

typedef unsigned char u8;
constexpr DWORD kPlanetResource = 0x018D0CCC, kPlanetUnit = 0x018D0CD0, kEffectMgr = 0x018DE7F0;
u8* const kModelDti = (u8*)0x018E16D0;
constexpr uintptr_t kGetResource = 0x0049FE10, kRelease = 0x0049E4A0, kSpawn = 0x008424A0;
constexpr uintptr_t kEflGetDTI = 0x0067FA10, kTexGetDTI = 0x00544790, kEanGetDTI = 0x00756080, kModelGetDTI = 0x00545A60;
constexpr uintptr_t kAk00Emerge = 0x00A03210;     // LP2 uAk00 state 5 (LP1 uAk00::state05 0x00734500): out of the snow
constexpr int kObjLine = 26, kAkLine = 13;
using GetResource_t = void*(__fastcall*)(void* self, void* edx, void* dti, const char* path, uint32_t flags);
using Release_t = void(__fastcall*)(void* self, void* edx, void* res);
using SetModel_t = void(__fastcall*)(void* self, void* edx, void* model);
using Spawn_t = u8*(__thiscall*)(void* mgr, void* efl, const float* pos, const float* rot, uint32_t p4, float loopFrame);
using Emerge_t = void(__fastcall*)(u8* self);
using Kill_t = void(__thiscall*)(void* unit);
constexpr int kEffectLine = 0x30;

template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
template <class T> bool Wr(void* p, const T& v) {
    __try { *(T*)p = v; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
u8* Ptr(DWORD a) { u8* p = nullptr; Rd((void*)a, &p); return p; }

struct Seq {
    int n = 0, nframes = 0, dir = 0;
    std::string cls, frames;
    float fps = 30.f, hold = 0.f, fade = 0.f;
    std::vector<std::string> fx;
    std::vector<void*> models;   // our references, nullptr = not loaded yet
    int next = 0;
    bool lm = false;              // the frames' light map asked for (Look9)
};
struct Play {
    int n = 0;
    Seq* seq = nullptr;
    double t0 = 0;
    int shown = -1;
    float pos[3] = {}, yaw = 0;
    std::string model;           // the door's own model (restored on reset)
};
struct Fx { std::string name, path; void* res = nullptr; };
struct Live { u8* unit; double until; };
std::vector<Live> g_live;   // our effect units: LP1 sets are one-shot, the converted emitters loop: killed after the set's time

std::recursive_mutex g_lock;
std::string g_stage;
std::vector<Seq> g_seqs;
std::vector<Play> g_plays;
std::vector<Fx> g_fx;
std::vector<void*> g_held;
std::vector<std::string> g_events;
bool g_fxLoaded = false;
int g_on = -1, g_fxOn = 1, g_moundOn = 1, g_roofOn = 1, g_roofDelayMs = 2300, g_preload = 4;
double g_now = 0, g_roofAt = -1;
bool g_roofDone = false;
u8* g_roofUnit = nullptr;   // Crumble2 2026-11-26: the broken piece, until its life is set to 0 (in its act 3)
double g_roofUnitAt = 0;
std::vector<int> g_hideNext;   // Crumble2: doors whose live break started: stand-in hidden (no collision) next frame
int g_swaps = 0, g_fxSpawned = 0, g_fxFailed = 0, g_mounds = 0;

void Event(const char* fmt, ...) {
    char b[512];
    va_list ap;
    va_start(ap, fmt);
    _vsnprintf_s(b, _TRUNCATE, fmt, ap);
    va_end(ap);
    Log("lp1 crumble: %s", b);
    Lp1MissionLog("crumble: %s", b);
    g_events.push_back(b);
    if (g_events.size() > 40) g_events.erase(g_events.begin());
}

void ReadIni() {
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    g_on = GetPrivateProfileIntW(L"LP1Test", L"Crumble", 1, ini.c_str());
    g_fxOn = GetPrivateProfileIntW(L"LP1Test", L"CrumbleFx", 1, ini.c_str());
    g_moundOn = GetPrivateProfileIntW(L"LP1Test", L"CrumbleMound", 1, ini.c_str());
    g_roofOn = GetPrivateProfileIntW(L"LP1Test", L"CrumbleRoofPiece", 1, ini.c_str());
    g_roofDelayMs = GetPrivateProfileIntW(L"LP1Test", L"CrumbleRoofPieceDelay", 2300, ini.c_str());
    g_preload = GetPrivateProfileIntW(L"LP1Test", L"CrumblePreload", 4, ini.c_str());
}

// ---------------------------------------------------------------- resources
void* DtiFrom(uintptr_t getDti) {
    __try { const u8* p = (const u8*)getDti; return p[0] == 0xB8 ? *(void**)(p + 1) : nullptr; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return nullptr; }
}
bool FileThere(const std::string& rel, const wchar_t* ext) {
    std::wstring w = g_gameDir + L"\\nativePC\\" + std::wstring(rel.begin(), rel.end()) + ext;
    return GetFileAttributesW(w.c_str()) != INVALID_FILE_ATTRIBUTES;
}
void* GetRes(void* dti, const std::string& path) {
    u8* mgr = Ptr(kPlanetResource);
    if (!dti || !mgr) return nullptr;
    Lp2LockSnap lp2snap136;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try { return ((GetResource_t)kGetResource)(mgr, nullptr, dti, path.c_str(), 1); }
    __except (Lp2LockFault(GetExceptionCode(), lp2snap136, "lp1_crumble.cpp:136")) { return nullptr; }
}
void Release(void* res) {
    u8* mgr = Ptr(kPlanetResource);
    if (!mgr || !res) return;
    Lp2LockSnap lp2snap142;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try { ((Release_t)kRelease)(mgr, nullptr, res); } __except (Lp2LockFault(GetExceptionCode(), lp2snap142, "lp1_crumble.cpp:142")) {}
}
bool SetModel(u8* u, void* m) {
    Lp2LockSnap lp2snap145;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try { ((SetModel_t)(*(void***)u)[0x44 / 4])(u, nullptr, m); return true; } __except (Lp2LockFault(GetExceptionCode(), lp2snap145, "lp1_crumble.cpp:145")) { return false; }
}
std::string FramePath(const Seq& s, int k) {
    char b[300];
    _snprintf_s(b, _TRUNCATE, s.frames.c_str(), k);
    return b;
}
bool LoadFrame(Seq& s, int k) {
    if (k < 0 || k >= s.nframes) return false;
    if (s.models[k]) return true;
    std::string p = FramePath(s, k);
    if (!FileThere(p, L".mod")) return false;
    if (!s.lm && s.cls.size() > 1) {   // Look9 2026-12-23: the frames ask for the flat light map from the cache only, and a door
        s.lm = true;                   // with LP1's own light (uOm8653) uses lpc_door_LMramp_<stage> instead: nothing else loads it
        std::string t = "lpc\\doors\\" + s.cls.substr(1) + "\\lpc_door_LM";
        for (size_t i = 10; i < t.size() && t[i] != '\\'; i++) t[i] = (char)tolower((unsigned char)t[i]);
        if (FileThere(t, L".tex"))
            if (void* r = GetRes(DtiFrom(kTexGetDTI), t)) g_held.push_back(r);
    }
    s.models[k] = GetRes(kModelDti, p);
    return s.models[k] != nullptr;
}
void LoadFx() {
    g_fxLoaded = true;
    g_fx.clear();
    std::wstring w = g_gameDir + L"\\nativePC\\lpc\\crumble\\fx.txt";
    FILE* f = _wfopen(w.c_str(), L"rb");
    if (!f) return;
    char line[512];
    int res = 0, ok = 0;
    while (fgets(line, sizeof line, f)) {
        char a[64] = {}, b[400] = {};
        if (sscanf_s(line, "res %63s %399s", a, (unsigned)sizeof a, b, (unsigned)sizeof b) == 2) {
            res++;
            bool tex = !strcmp(a, "rTexture"), mod = !strcmp(a, "rModel");   // rModel: Puff's type-5 model particles
            if (!FileThere(b, tex ? L".tex" : mod ? L".mod" : L".ean")) continue;
            void* r = GetRes(DtiFrom(tex ? kTexGetDTI : mod ? kModelGetDTI : kEanGetDTI), b);
            if (r) { g_held.push_back(r); ok++; }
        } else if (sscanf_s(line, "set %399s", b, (unsigned)sizeof b) == 1) {
            Fx x; x.path = b;
            const char* s = strrchr(b, '\\');
            x.name = s ? s + 1 : b;
            if (FileThere(x.path, L".efl")) x.res = GetRes(DtiFrom(kEflGetDTI), x.path);
            g_fx.push_back(x);
        }
    }
    fclose(f);
    int sets = 0;
    for (auto& x : g_fx) sets += x.res != nullptr;
    Event("%d / %zu LP1 break effect sets, %d / %d textures + anims (lpc\\crumble\\fx.txt)", sets, g_fx.size(), ok, res);
}
// seconds a converted set may run (its LP1 elements' own life; the LP2 emitters would loop): measured against LP1 shots
double FxLife(const std::string& name) {
    // Break4 2026-12-10 (s223-WC02): 2.0 cut the burst's long smoke (element 6: 12 grey puffs, delay 3 + fade 6 + hold
    // 0..20 + out 0..100 ticks = up to 3.97 s; LP1's room is still hazy at +2 / +3 s, clear at +5). Every sh0100
    // element emits once (LP1 loops 1, kept by the converter), so the cap only has to outlast the longest particle.
    if (name == "sh0100") return 4.0;                       // the glass burst (sparks / glints / smoke)
    if (name == "s22302") return 8.7;                       // the hatch steam: until LP1 removes the hatch
    if (name == "ak0013") return 4.0;                       // snow burst
    return 4.0;                                             // om8604 dust, om8653 sparks, om8601 contact
}
bool UnitOnLine(u8* unit, int line) {
    if (!unit) return false;
    __try {
        u8* su = *(u8**)kPlanetUnit;
        if (!su) return false;
        for (u8* u = *(u8**)(su + 0x20 + line * 0x18 + 0xC); u; u = *(u8**)(u + 0xC)) if (u == unit) return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    return false;
}
// Break4 2026-12-22: effect lives count game time where the door's game clock runs (time.gameSeconds: frozen while
// the game is paused, e.g. the door's `time pause` of a same-moment capture, which cut sh0100's smoke at +1.5 s game
// time); otherwise (no door) the mission clock as before.
double FxClock() {
    double v = 0;
    if (LpcClockField("gameSeconds", &v) && v > 0) return v;
    return g_now;
}
void KillFx(u8* unit) {
    if (!UnitOnLine(unit, kEffectLine)) return;
    Lp2LockSnap lp2snap207;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try { ((Kill_t)(*(void***)unit)[12])(unit); } __except (Lp2LockFault(GetExceptionCode(), lp2snap207, "lp1_crumble.cpp:207")) {}
}
void StepFx() {
    for (size_t i = 0; i < g_live.size();) {
        if (FxClock() >= g_live[i].until) { KillFx(g_live[i].unit); g_live.erase(g_live.begin() + i); }
        else { if (UnitOnLine(g_live[i].unit, kEffectLine)) Lp1FxWindUnit(g_live[i].unit); i++; }   // Break4: LP1's zone wind
    }
}
bool PlayFx(const std::string& name, const float pos[3], float yawRad) {
    if (!g_fxOn) return false;
    if (!g_fxLoaded) LoadFx();
    for (auto& x : g_fx) {
        if (x.name != name) continue;
        u8* mgr = Ptr(kEffectMgr);
        u8* u = nullptr;
        if (x.res && mgr) {
            float p[4] = {pos[0], pos[1], pos[2], 0}, r[4] = {0, yawRad, 0, 0};
            Lp2LockSnap lp2snap224;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
            __try { u = ((Spawn_t)kSpawn)(mgr, x.res, p, r, 0, 0.f); } __except (Lp2LockFault(GetExceptionCode(), lp2snap224, "lp1_crumble.cpp:224")) { u = nullptr; }
        }
        if (u) { g_fxSpawned++; g_live.push_back({u, FxClock() + FxLife(name)}); } else g_fxFailed++;
        if (pos[0] == 0.f && pos[1] == 0.f && pos[2] == 0.f)   // Crumble2: a stage set (s22302): its elements are world-placed
            Event("LP1 effect %s (world-placed stage set, spawned at the origin as LP1 does; its elements carry LP1's world positions): %s",
                  name.c_str(), u ? "spawned" : "FAILED");
        else
            Event("LP1 effect %s at %.0f %.0f %.0f: %s", name.c_str(), pos[0], pos[1], pos[2], u ? "spawned" : "FAILED");
        return u != nullptr;
    }
    Event("LP1 effect %s: not converted (lpc\\crumble\\fx.txt)", name.c_str());
    return false;
}

// ---------------------------------------------------------------- table
void LoadTable(const std::string& stage) {
    g_seqs.clear();
    std::wstring file = g_gameDir + L"\\nativePC\\lpc\\" + std::wstring(stage.begin(), stage.end()) + L"\\crumble.txt";
    FILE* f = _wfopen(file.c_str(), L"rb");
    if (!f) return;
    char line[1024];
    while (fgets(line, sizeof(line), f)) {
        std::string s(line);
        while (!s.empty() && (s.back() == '\r' || s.back() == '\n')) s.pop_back();
        if (s.compare(0, 4, "seq ")) continue;
        Seq q;
        q.n = atoi(s.c_str() + 4);
        size_t a = 4;
        while (a < s.size()) {
            size_t b = s.find(' ', a);
            if (b == std::string::npos) b = s.size();
            std::string tok = s.substr(a, b - a);
            a = b + 1;
            size_t eq = tok.find('=');
            if (eq == std::string::npos) continue;
            std::string k = tok.substr(0, eq), v = tok.substr(eq + 1);
            if (k == "cls") q.cls = v;
            else if (k == "frames") q.frames = v;
            else if (k == "nframes") q.nframes = atoi(v.c_str());
            else if (k == "fps") q.fps = (float)atof(v.c_str());
            else if (k == "hold") q.hold = (float)atof(v.c_str());
            else if (k == "fade") q.fade = (float)atof(v.c_str());
            else if (k == "dir") q.dir = atoi(v.c_str());
            else if (k == "fx") {
                size_t c = 0;
                while (c < v.size()) { size_t e = v.find(',', c); if (e == std::string::npos) e = v.size(); if (e > c) q.fx.push_back(v.substr(c, e - c)); c = e + 1; }
            }
        }
        size_t pc = q.frames.find('%');
        bool fmtOk = pc != std::string::npos && q.frames.compare(pc, 4, "%03d") == 0 && q.frames.find('%', pc + 1) == std::string::npos;
        if (q.n > 0 && fmtOk && q.nframes > 0 && q.nframes <= 1000 && q.fps > 0) {
            q.models.assign(q.nframes, nullptr);
            g_seqs.push_back(q);
        }
    }
    fclose(f);
    if (!g_seqs.empty()) Event("%s: %zu LP1 break sequences (lpc\\%s\\crumble.txt)", stage.c_str(), g_seqs.size(), stage.c_str());
}
void ReleaseAll() {
    for (auto& q : g_seqs) { q.lm = false; for (auto& m : q.models) { if (m) Release(m); m = nullptr; } }
    for (void* r : g_held) Release(r);
    g_held.clear();
    g_fx.clear();
    g_fxLoaded = false;
}

// ---------------------------------------------------------------- plays
void Finish(Play& p, const char* why) {
    std::string res, err;
    bool hidden = Lp1DoorCommandNow(p.n, "open", &res, &err);
    Lp1DoorSetLoose(p.n, false);
    Event("door %d (%s): sequence ends (%s): %s", p.n, p.seq ? p.seq->cls.c_str() : "?", why, hidden ? "hidden" : err.c_str());
}
void StepPlays() {
    for (size_t i = 0; i < g_plays.size();) {
        Play& p = g_plays[i];
        Seq& q = *p.seq;
        double t = g_now - p.t0;
        int k = (int)floor(t * q.fps);
        double end = (q.nframes - 1) / q.fps + q.hold + q.fade * 0.5;
        if (t >= end) { Finish(p, "LP1's removal time"); g_plays.erase(g_plays.begin() + i); continue; }
        if (k > q.nframes - 1) k = q.nframes - 1;
        // frames not loaded yet (a structure that broke right after the load): load what this frame needs now
        if (!q.models[k]) LoadFrame(q, k);
        if (k != p.shown && q.models[k]) {
            std::string model;
            u8* u = (u8*)Lp1DoorUnit(p.n, &model);
            if (u && SetModel(u, q.models[k])) { p.shown = k; g_swaps++; }
        }
        i++;
    }
}
void Preload() {
    int budget = g_preload;
    for (auto& q : g_seqs) {
        while (budget > 0 && q.next < q.nframes) { LoadFrame(q, q.next++); budget--; }
        if (budget <= 0) return;
    }
}

// ---------------------------------------------------------------- s104 mound uAk00 (LP2 state 5 step 0 -> 1)
struct Emerge { u8* unit; float pos[3]; float yaw; };
SRWLOCK g_qLock = SRWLOCK_INIT;
std::vector<Emerge> g_emerge;
Emerge_t oEmerge;
}  // namespace
void Lp1AkSoundBurst(void* unit);   // lp1_aksound.cpp (Sound14)
namespace {
void __fastcall hkEmerge(u8* self) {
    u8 s0 = 0xFF, s1 = 0xFF;
    Rd(self + 0x1B, &s0);
    oEmerge(self);
    Rd(self + 0x1B, &s1);
    if (s0 == 0 && s1 == 1) Lp1AkSoundBurst(self);   // Sound14 2026-12-22: LP1's AK_0000 0x9B in this step
    if (s0 != 0 || s1 != 1 || g_moundOn <= 0) return;
    Emerge e{self, {0, 0, 0}, 0};
    for (int i = 0; i < 3; i++) Rd(self + 0x30 + i * 4, &e.pos[i]);
    float q[4] = {0, 0, 0, 1};
    for (int i = 0; i < 4; i++) Rd(self + 0x40 + i * 4, &q[i]);
    e.yaw = atan2f(2.f * (q[3] * q[1] + q[0] * q[2]), 1.f - 2.f * (q[1] * q[1] + q[0] * q[0]));
    AcquireSRWLockExclusive(&g_qLock);
    if (g_emerge.size() < 16) g_emerge.push_back(e);
    ReleaseSRWLockExclusive(&g_qLock);
}

// ---------------------------------------------------------------- s104 roof landing: the group-0 uOm8601
void RoofPiece() {
    if (g_roofUnit) {   // Crumble2 2026-11-26: once LP2 runs its act 3 (rno byte 1 = 3), life 0 as LP1 (a kill)
        u8* u = g_roofUnit;
        DWORD f = 0, typ = 0;
        u8 act = 0;
        bool alive = Rd(u + 4, &f) && ((f & 7) == 1 || (f & 7) == 2) && Rd(u + 0x1C, &typ) && (typ & 0xFFFFFF00u) == 0x06860100u;
        if (!alive || g_now - g_roofUnitAt > 3.0) { g_roofUnit = nullptr; Event("s104 roof: piece %p %s before its act 3: life left", u, alive ? "never got" : "gone"); }
        else if (Rd(u + 0x19, &act) && act == 3) {
            u8* med = Ptr(0x01852850);
            DWORD key = 0, zero = 0;
            bool dead = med && Rd(med + 0x1F58, &key) && Wr(u + 0x18D8, zero ^ key);
            Event("s104 roof: piece %p in its act 3 after %.2f s: life 0 %s (LP1 kills it there)", u, g_now - g_roofUnitAt, dead ? "set" : "NOT set");
            g_roofUnit = nullptr;
        }
    }
    if (g_roofDone || !g_roofOn || g_stage != "s104") return;
    if (g_roofAt < 0) {
        if (Lp1MissionTest(13, 1)) { g_roofAt = g_now + g_roofDelayMs / 1000.0; Event("s104 13/1: the group-0 uOm8601 breaks in %.1f s (LP1)", g_roofDelayMs / 1000.0); }
        return;
    }
    if (g_now < g_roofAt) return;
    g_roofDone = true;
    const float want[3] = {-13081.f, -17254.f, -11037.f};
    u8* su = Ptr(kPlanetUnit);
    u8* u = nullptr;
    if (su) Rd(su + 0x20 + kObjLine * 0x18 + 0xC, &u);
    u8* best = nullptr;
    float bd = 1e30f;
    for (int guard = 0; u && guard < 8192; guard++) {
        DWORD type = 0; float p[3];
        if (Rd(u + 0x1C, &type) && (type & 0xFFFFFF00u) == 0x06860100u && Rd(u + 0x30, &p[0]) && Rd(u + 0x34, &p[1]) && Rd(u + 0x38, &p[2])) {
            float d = sqrtf((p[0] - want[0]) * (p[0] - want[0]) + (p[1] - want[1]) * (p[1] - want[1]) + (p[2] - want[2]) * (p[2] - want[2]));
            if (d < bd) { bd = d; best = u; }
        }
        if (!Rd(u + 0xC, &u)) break;
    }
    if (!best || bd > 150.f) { Event("s104 roof: no uOm8601 within 1.5 m of LP1's (nearest %.0f cm)", bd); return; }
    // LP1's killed uOm8601 goes to act (3, x) (rno 0x00010301, game\LP1o), the act LP1 / LP2 also request for the
    // falling roof pieces (uOm8601 vfunc_92 0x00D2CBD0: vtable +0xE8 setActionRequest(3, 0)): its Havok fall / break
    using ReqAct_t = void(__thiscall*)(void*, int, int);
    bool ok = true;
    // Crumble7 2026-12-02: the cause of crumble_s104_roof's "never got before its act 3" flake. The piece's brain
    // (cThinkOm8601::vfunc_07 0x00D2C8C0) requests act (0, 0) every frame unless mStatus (+0xCC0) has 0x100; when it ran
    // after our request and before the act switch, our (3, 0) was overwritten (memwatch on +0xB7C: the brain's (0, 0)
    // write, rno stayed 1; seen in 2 of 3 runs after a warp from s111, where the unit order differs). LP2's own
    // vfunc_92 sets mStatus 0x100 before its (3, 0) for the same reason: do as it does.
    DWORD status = 0;
    if (Rd(best + 0xCC0, &status)) Wr(best + 0xCC0, status | 0x100u);
    Lp2LockSnap lp2snap373;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try { ((ReqAct_t)(*(void***)best)[0xE8 / 4])(best, 3, 0); } __except (Lp2LockFault(GetExceptionCode(), lp2snap373, "lp1_crumble.cpp:373")) { ok = false; }
    // Crumble2 2026-11-26: LP1 kills it there (life 100 -> 0, unit_killed in every tour, then rno 0x00010301): its life
    // to 0 too (uCharacterBase mLife +0x18D8, XOR the net-rule key *(0x01852850) +0x1F58), but only once LP2 runs the act:
    // set in the same frame as the request, LP2's own life check sometimes kept the piece standing (crumble_s104_roof)
    if (ok) { g_roofUnit = best; g_roofUnitAt = g_now; }
    Event("s104 roof: LP2 uOm8601 %p (%.0f cm from LP1's) act (3, 0) %s (LP1 breaks it 2.3 s after 13/1)", best, bd, ok ? "requested" : "FAILED");
}

void OnLoad(const char* stage) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    if (g_on < 0) ReadIni();
    ReleaseAll();
    g_plays.clear();
    g_hideNext.clear();
    g_stage = stage ? stage : "";
    g_roofAt = -1;
    g_roofDone = false;
    g_roofUnit = nullptr;
    if (!g_on) { g_seqs.clear(); return; }
    LoadTable(g_stage);
}
void OnFrame(const char* stage, double now, float) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    if (!g_on || g_stage != (stage ? stage : "")) return;
    g_now = now;
    if (!g_fxLoaded && (!g_seqs.empty() || g_stage == "s104" || g_stage == "s223")) LoadFx();
    for (int n : g_hideNext) {
        std::string res, err;
        bool hidden = Lp1DoorCommandNow(n, "open", &res, &err);
        Event("door %d: stand-in %s (live break: the pieces are LP1's own Havok bodies now)", n, hidden ? "hidden, no collision" : err.c_str());
    }
    g_hideNext.clear();
    Preload();
    StepPlays();
    StepFx();
    RoofPiece();
    std::vector<Emerge> q;
    AcquireSRWLockExclusive(&g_qLock); q.swap(g_emerge); ReleaseSRWLockExclusive(&g_qLock);
    for (auto& e : q) {
        g_mounds++;
        Event("uAk00 %p comes out of the snow at %.0f %.0f %.0f (LP1 uAk00::state05: effect 0x04000043 ak0013)", e.unit, e.pos[0], e.pos[1], e.pos[2]);
        PlayFx("ak0013", e.pos, e.yaw);
    }
}
void OnUnload(const char*) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    g_plays.clear();
    g_live.clear();
    ReleaseAll();
    g_seqs.clear();
    g_stage.clear();
}
const Lp1StageHook kHook = {"crumble", nullptr, OnLoad, OnFrame, nullptr, OnUnload};

}  // namespace

// LP1's break effects of a class (the seq's fx list; the same names when the break runs live)
static void PlayBreakFx(const std::vector<std::string>& fx, const float pos[3], float yawDeg) {
    for (auto& f : fx) {
        if (f == "om8604side") {   // LP1 0x008A4530: 0xCB (om860402) when the structure's x <= the player's, else 0xCA
            u8* me = (u8*)Lp1MissionPlayer();
            float px = 0;
            bool have = me && Rd(me + 0x30, &px);
            PlayFx(have && pos[0] <= px ? "om860402" : "om860401", pos, yawDeg * 3.14159265f / 180.f);
        } else if (f == "s22302") {
            // a world-placed stage set: LP1 uOm863f::update spawns 0x050001A9 at (0, 0, 0) too (FUN_0067C1C0 with a zero
            // vector); its one element sits at LP1's world position under the hatch (17447 1397 -53744, posMode 2 =
            // scenery) in the converted lpc\crumble\s22302.efl, so the steam shows at the hatch
            const float o[3] = {0, 0, 0};
            PlayFx(f, o, 0.f);
        } else {
            PlayFx(f, pos, yawDeg * 3.14159265f / 180.f);
        }
    }
}

// Break1 2026-12-09: lp1_crumble_live's LP1 effects during a break (uOm8604's 0xCC om860403 at timer 215 / 95)
bool Lp1CrumblePlayFx(const char* name, const float pos[3], float yawDeg) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    if (g_on <= 0) return false;
    return PlayFx(name, pos, yawDeg * 3.14159265f / 180.f);
}

bool Lp1CrumbleBreak(int n, const char* cls, const float pos[3], float yawDeg, bool quiet) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    if (g_on <= 0 || quiet) return false;
    // Break1 2026-12-09: LP1 uOm8604::vfunc_08 0x008AC390 case 3 (s223 door 3, userData[1] 19): vfunc_63's effect +
    // SE, then removed at once (slot 0xE4): no pieces, no flipbook
    if (!strcmp(cls, "uOm8604") && Lp1CrumbleLiveOn() && Lp1CrumbleVariant(n) == 3) {
        static const std::vector<std::string> kNevecFx = {"om8604side"};
        g_hideNext.push_back(n);
        PlayBreakFx(kNevecFx, pos, yawDeg);
        Event("door %d (uOm8604) breaks: LP1 variant 3, removed at once (vfunc_08 case 3)", n);
        return true;
    }
    // Crumble2 2026-11-24: LP1's own pieces in LP2's Havok (lp1_crumble_live.cpp); the stand-in is hidden (no
    // collision) on the next frame, the host draws the pieces from now on
    if (Lp1CrumbleLiveOn() && (!strcmp(cls, "uOm863f") || !strcmp(cls, "uOm8604") || !strcmp(cls, "uOm8637") ||
                               !strcmp(cls, "uOm8653"))) {   // Crumble5: + bridges; Break1: + s104 panels (one body)
        std::string why;
        if (Lp1CrumbleLiveBreak(n, cls, pos, yawDeg, &why)) {
            g_hideNext.push_back(n);
            static const std::vector<std::string> kHatchFx = {"sh0100", "s22302"}, kNevecFx = {"om8604side"}, kPanelFx = {"om865300"};
            if (strcmp(cls, "uOm8637"))   // (LP1's om863700: not converted); Break1: uOm8653 LP1 0x124 om865300
                PlayBreakFx(!strcmp(cls, "uOm863f") ? kHatchFx : !strcmp(cls, "uOm8653") ? kPanelFx : kNevecFx, pos, yawDeg);
            return true;
        }
        Event("door %d (%s): no live break (%s): LP1's recorded / approximate sequence instead", n, cls, why.c_str());
    }
    // the panel falls away from the shooter (= you): two baked directions, local +z / -z of the panel
    Seq* pick = nullptr;
    int nseq = 0;
    for (auto& q : g_seqs) {
        if (q.n != n) continue;
        nseq++;
        if (!pick) pick = &q;
        if (q.dir) {
            u8* me = (u8*)Lp1MissionPlayer();
            float p[3];
            if (me && Rd(me + 0x30, &p[0]) && Rd(me + 0x34, &p[1]) && Rd(me + 0x38, &p[2])) {
                float y = yawDeg * 3.14159265f / 180.f;
                float lz = (p[0] - pos[0]) * sinf(y) + (p[2] - pos[2]) * cosf(y);   // the player's local z (row 2 of the matrix)
                int away = lz > 0 ? -1 : +1;
                if (q.dir == away) pick = &q;
            }
        }
    }
    if (!pick) return false;
    std::string model;
    if (!Lp1DoorUnit(n, &model)) return false;
    for (auto& p : g_plays) if (p.n == n) return true;
    Play p;
    p.n = n;
    p.seq = pick;
    p.t0 = g_now;
    p.model = model;
    memcpy(p.pos, pos, 12);
    p.yaw = yawDeg;
    Lp1DoorSetLoose(n, true);
    LoadFrame(*pick, 0);
    g_plays.push_back(p);
    int loaded = 0;
    for (auto* m : pick->models) loaded += m != nullptr;
    Event("door %d (%s) breaks: LP1's sequence %s (%d frames at %g fps, %d loaded%s)", n, cls, pick->frames.c_str(), pick->nframes,
          pick->fps, loaded, pick->dir ? (pick->dir > 0 ? ", falls to +z" : ", falls to -z") : "");
    PlayBreakFx(pick->fx, pos, yawDeg);
    return true;
}

void Lp1CrumbleReset(int n) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    Lp1CrumbleLiveReset(n);
    for (size_t i = 0; i < g_plays.size(); i++) if (g_plays[i].n == n) { g_plays.erase(g_plays.begin() + i); break; }
    std::string model;
    u8* u = (u8*)Lp1DoorUnit(n, &model);
    if (!u || model.empty()) return;
    void* m = GetRes(kModelDti, model);
    if (m) { SetModel(u, m); Release(m); }   // the uScr took its own reference
    Lp1DoorSetLoose(n, false);
}

void Lp1CrumbleInstall() {
    static bool done;
    if (done) return;
    done = true;
    ReadIni();
    Lp1MissionAddHook(&kHook);
    Lp1CrumbleLiveInstall();   // Crumble2 2026-11-24
    if (g_on > 0 && g_moundOn > 0) HookCode((void*)kAk00Emerge, (void*)hkEmerge, (void**)&oEmerge, "uAk00 out of the snow 0x00A03210 (LP1 state05 effect, Crumble)");
    Log("lp1 crumble: %s ([LP1Test] Crumble=%d CrumbleFx=%d CrumbleMound=%d CrumbleRoofPiece=%d; door 'mission crumble')",
        g_on > 0 ? "on" : "off", g_on, g_fxOn, g_moundOn, g_roofOn);
}

namespace door {
Json CrumbleCommand(const std::vector<std::string>&, const std::string&) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    Json j = Json::Object();
    j["ok"] = true;
    j["on"] = g_on > 0;
    j["stage"] = g_stage;
    j["swaps"] = g_swaps; j["fx_spawned"] = g_fxSpawned; j["fx_failed"] = g_fxFailed; j["mounds"] = g_mounds;
    j["roof_piece"] = g_roofDone ? "done" : g_roofAt >= 0 ? "armed" : "-";
    Json a = Json::Array();
    for (auto& q : g_seqs) {
        Json e = Json::Object();
        int loaded = 0;
        for (auto* m : q.models) loaded += m != nullptr;
        e["n"] = q.n; e["cls"] = q.cls; e["frames"] = q.nframes; e["loaded"] = loaded; e["fps"] = q.fps; e["dir"] = q.dir;
        a.push(e);
    }
    j["sequences"] = a;
    Json p = Json::Array();
    for (auto& x : g_plays) {
        Json e = Json::Object();
        e["n"] = x.n; e["t"] = g_now - x.t0; e["frame"] = x.shown;
        p.push(e);
    }
    j["playing"] = p;
    Json ev = Json::Array();
    for (auto& s : g_events) ev.push(Json(s));
    j["events"] = ev;
    j["fx"] = (double)g_fx.size();
    Lp1CrumbleLiveJson(j);   // Crumble2 2026-11-24
    return j;
}
}  // namespace door
