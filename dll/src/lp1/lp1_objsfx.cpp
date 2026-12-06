// LP1 object sounds LP2's ported object code leaves out (Sound, 2026-11-24; parity s104-AU06).
//
// s104's 4 roof pieces (uOm8601, group 42, LP1 type 06 86 01 xx): when the roof Akrid breaks the warehouse skylight
// they drop. LP1 plays, at each piece, its bank OM\OM_8601 (LP1 SE "at a position", 0x0047D070): request 12 as they
// start to fall, 13 when they land. LP2's uOm8601 plays nothing (and doesn't move them where we can watch it); the
// moments are LP1's (OnFrame), played with sSound 0x00577060 (positional request, lpc\voice\sound\OM_8601P from
// work\lp1-port\lp1_se3d.py).
// Switch: [LP1Test] ObjectSfx=1 (0 = off). Door command: none (LPC.log "lp1 objsfx:" lines; door event cue_se).
#include "../lpc.h"
#include "mission.h"
#include "../lp2_locks.h"   // Hang 2026-11-25: Lp2LockSnap / Lp2LockFault
#include <cmath>
#include <cstdint>
#include <cstring>
#include <array>
#include <map>
#include <vector>
#include <string>

namespace {

typedef unsigned char u8;
BYTE** const kSound = (BYTE**)0x0185289C;            // sPlanet2Sound*
BYTE** const kPlanetResource = (BYTE**)0x018D0CCC;   // g_sPlanetResource
BYTE* const kSreqDti = (BYTE*)0x018E19F0;            // rSoundRequest::DTI
BYTE* const kSpacDti = (BYTE*)0x018E241C;            // rSoundPackage::DTI
constexpr DWORD kPlanetUnit = 0x018D0CD0;
using GetResource_t = BYTE*(__fastcall*)(BYTE* self, void* edx, BYTE* dti, const char* path, uint32_t flags);
using SePlayAt_t = void(__fastcall*)(BYTE* snd, void* edx, BYTE* res, int req, int owner, const float* pos, int a5, int a6);
const GetResource_t GetResource = (GetResource_t)0x0049FE10;
const SePlayAt_t SePlayAt = (SePlayAt_t)0x00577060;   // sSound: SE request at a position (RET 0x18)

bool g_on = true;
volatile bool g_s104Up = false;   // s104 loaded (Lp1ObjSfxSubst)
volatile bool g_s111Up = false;   // s111 loaded
BYTE* g_nest = nullptr;           // lpc\voice\sound\OM_860FP
BYTE* g_bank = nullptr;
bool g_tried = false;
struct Piece { float y = 0, y0 = 0; bool seen = false, falling = false; int still = 0; double t = 0; };
std::map<u8*, Piece> g_pieces;
unsigned g_falls, g_lands;

template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool NativeFile(const std::string& rel) {
    std::wstring w(rel.begin(), rel.end());
    DWORD a = GetFileAttributesW((g_gameDir + L"\\nativePC\\" + w).c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}
BYTE* RawGet(BYTE* dti, const char* path) {
    Lp2LockSnap lp2snap51;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try { BYTE* sr = *kPlanetResource; return sr ? GetResource(sr, nullptr, dti, path, 1) : nullptr; }
    __except (Lp2LockFault(GetExceptionCode(), lp2snap51, "lp1_objsfx.cpp:51")) { return nullptr; }
}
BYTE* Bank() {
    if (!g_tried) {
        g_tried = true;
        const char* path = "lpc\\voice\\sound\\OM_8601P";
        if (NativeFile(std::string(path) + ".spc") && NativeFile(std::string(path) + ".srq") && RawGet(kSpacDti, path))
            g_bank = RawGet(kSreqDti, path);
        Log("lp1 objsfx: bank %s %s", path, g_bank ? "ok" : "missing (work\\lp1-port\\lp1_se3d.py; relink the copy)");
    }
    return g_bank;
}
bool PlayAt(int req, const float* p) {
    BYTE* r = Bank();
    Lp2LockSnap lp2snap66;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try { BYTE* s = *kSound; if (!s || !r) return false; float q[4] = {p[0], p[1], p[2], 0.f}; SePlayAt(s, nullptr, r, req, -1, q, 0, 0); return true; }
    __except (Lp2LockFault(GetExceptionCode(), lp2snap66, "lp1_objsfx.cpp:66")) { return false; }
}
bool CopyPath64(const BYTE* res, char* out) {
    __try { memcpy(out, res + 4, 64); out[64] = 0; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
u8* Ptr(DWORD a) { u8* p = nullptr; Rd((void*)a, &p); return p; }
template <class F> void EachUnit(F f) {   // sPlanetUnit move lines (as lp1_voice.cpp)
    u8* su = Ptr(kPlanetUnit);
    if (!su) return;
    for (int line = 0; line < 48; line++) {
        u8* u = nullptr;
        Rd(su + 0x20 + line * 0x18 + 0xC, &u);
        for (int n = 0; u && n < 8192; n++) {
            f(u);
            u8* next = nullptr;
            if (!Rd(u + 0xC, &next)) break;
            u = next;
        }
    }
}

bool g_flag = false;
struct Pending { double at; int req; float pos[3]; };
std::vector<Pending> g_pending;
// Sound10 2026-11-29 (s104-AU06, Retour2's run4 tours): LP1's s104 props uOm860e (drums) sound by their state, not by
// LP2's requests: knocked (routine 3, rno 0x0103xx) = OM_860E request 12 at the prop (LP1 tour: in the frame the 8
// warehouse props go to 0x00010301); destroyed (routine 4: uOm860e::vfunc_63 0x008B7140 step 0) = WP_COMMON_00
// request 12 at the prop (playSeByNameAt, owner the prop), with the blast effect. LP2's port asks its own OM_860E
// request 1 / 2 at the kill instead (and nothing at the knock): those are dropped (Lp1ObjSfxSubst), these play.
struct Prop { u8 routine = 0; bool seen = false; unsigned tick = 0; };
std::map<u8*, Prop> g_props;
unsigned g_propTick, g_propKnocks, g_propBlasts;
BYTE* g_knockBank = nullptr;   // lpc\voice\sound\OM_860EP for the state-driven knock
bool g_knockBankTried = false;
BYTE* Bank3d(const char* path, BYTE** slot, bool* tried);    // below
bool PlayRaw(BYTE* r, int req, const float* p);              // below
}  // namespace
void Lp1ObjSfxDrumFlush();     // Sound11 2026-11-30 (below): queued drum contacts
void Lp1ObjSfxDrumLog();
namespace {
void PropFrame() {
    g_propTick++;
    Lp1ObjSfxDrumFlush();
    EachUnit([&](u8* u) {
        DWORD t = 0, rno = 0;
        if (!Rd(u + 0x1C, &t) || (t & 0xFFFFFF00) != 0x06860E00) return;   // uOm860e (LP1 type 06 86 0E xx)
        if (!Rd(u + 0x18, &rno)) return;                                     // cUnit +0x18: 01, routine, step, -
        u8 r = (u8)(rno >> 8);
        Prop& P = g_props[u];
        P.tick = g_propTick;
        if (!P.seen) { P.seen = true; P.routine = r; return; }
        if (r == P.routine) return;
        P.routine = r;
        float p[4] = {0, 0, 0, 0};
        if (!Rd(u + 0x30, &p[0]) || !Rd(u + 0x34, &p[1]) || !Rd(u + 0x38, &p[2])) return;
        if (r == 3) {
            BYTE* b = Bank3d("lpc\\voice\\sound\\OM_860EP", &g_knockBank, &g_knockBankTried);
            if (b && PlayRaw(b, 12, p)) g_propKnocks++;
        } else if (r == 4) {
            bool Lp1UnitSfxPlayBank(const char* name, int req, const float* pos);   // lp1_unitsfx.cpp (Sound10)
            bool ok = Lp1UnitSfxPlayBank("WP_COMMON_00", 12, p);
            if (ok) g_propBlasts++;
            Log("lp1 objsfx: s104 uOm860e %p destroyed at %.0f %.0f %.0f: WP_COMMON_00 request 12 (LP1 0x008B7140) %s", u, p[0], p[1], p[2],
                ok ? "played" : "NOT played (no lpc\\s104\\sound\\unit\\WP_COMMON_00: work\\lp1-port\\lp1_unitsfx.py)");
        }
    });
    for (auto it = g_props.begin(); it != g_props.end();) it = it->second.tick == g_propTick ? std::next(it) : g_props.erase(it);
}
void OnLoad(const char*) { g_pieces.clear(); g_pending.clear(); g_props.clear(); g_flag = Lp1MissionTest(13, 1); g_s104Up = true; }
// LP2's uOm8601 doesn't move the pieces where we can see it (they are drawn at the break, removed later), so the
// sounds follow LP1's moments (LP1k s104 run3): the roof breaks = mission 13/1 (uAk00 state10 step 5, with SE
// EF_AK00_TOJO 6): request 12 at each of group 42's pieces (all four in the same frame); they land 2.4 / 2.8 s later
// (request 13 x2 on the floor under them; LP1 also knocks a floor piece then: request 12 once more at 2.3 s).
void OnFrame(const char* stage, double now, float) {
    if (!g_on || !stage || strcmp(stage, "s104")) return;
    PropFrame();   // Sound10 2026-11-29
    bool f = Lp1MissionTest(13, 1);
    if (f && !g_flag) {
        std::vector<std::array<float, 3>> roof;
        EachUnit([&](u8* u) {
            DWORD t = 0;
            float p[3];
            if (!Rd(u + 0x1C, &t) || (t & 0xFFFFFF00) != 0x06860100) return;   // uOm8601 (LP1 type 06 86 01 xx)
            if (!Rd(u + 0x30, &p[0]) || !Rd(u + 0x34, &p[1]) || !Rd(u + 0x38, &p[2])) return;
            unsigned char g = 0xFF;
            Rd(u + 0xCD1, &g);   // ObjSet group (as lp1_voice.cpp)
            if (g == 42) roof.push_back({p[0], p[1], p[2]});   // group 42: the skylight pieces (y -15100..-15180)
        });
        for (auto& r : roof) { PlayAt(12, r.data()); g_falls++; }
        Log("lp1 objsfx: s104 roof breaks (13/1): OM_8601 request 12 at %d roof piece(s); landing in 2.4 / 2.8 s", (int)roof.size());
        const float floorY = -17140.f;
        for (size_t i = 0; i < roof.size() && i < 2; i++)
            g_pending.push_back({now + (i ? 2.77 : 2.37), 13, {roof[i][0], floorY, roof[i][2]}});
        if (!roof.empty()) g_pending.push_back({now + 2.30, 12, {roof[0][0], floorY, roof[0][2]}});
    }
    g_flag = f;
    for (size_t i = 0; i < g_pending.size();) {
        if (now >= g_pending[i].at) {
            PlayAt(g_pending[i].req, g_pending[i].pos);
            if (g_pending[i].req == 13) g_lands++;
            Log("lp1 objsfx: OM_8601 request %d at %.0f %.0f %.0f", g_pending[i].req, g_pending[i].pos[0], g_pending[i].pos[1], g_pending[i].pos[2]);
            g_pending.erase(g_pending.begin() + i);
        } else i++;
    }
}
void OnUnload(const char*) {
    if (g_propKnocks || g_propBlasts) Log("lp1 objsfx: s104 props: %u knocked (OM_860E 12), %u destroyed (WP_COMMON_00 12)", g_propKnocks, g_propBlasts);
    Lp1ObjSfxDrumLog();   // Sound11 2026-11-30
    g_pieces.clear(); g_pending.clear(); g_props.clear(); g_propKnocks = g_propBlasts = 0; g_s104Up = false;
}
const Lp1StageHook kHook = {"object sounds (Sound)", "s104", OnLoad, OnFrame, nullptr, OnUnload};

// Sound4 2026-11-26: s111's water drips (work\lp1-port\lp1_drips.py: LP1's effect s11103 has 14 drop emitters; a drop
// landing raises effect event 1 and uPlanetEffectField::vfunc_35 0x00901F90 plays EF_SUITEKI 0 at the hit point).
// LP2's effects run the drops but raise nothing, so each emitter drops here: every DripMin..DripMax s (default 2.5 ..
// 5.5: LP1's log shows >= 1 a second over the stage, capped by the logger; the per-emitter period isn't read from
// the effect yet = APPROXIMATE) at the ground under it (lp1_fx.cpp's ground.bin; 15 m down when there is none),
// lpc\voice\sound\EF_SUITEKIP request 0 (lp1_se3d.py). Switch [LP1Test] HiveDrips=1.
bool PlayRaw(BYTE* r, int req, const float* p);              // below
BYTE* Bank3d(const char* path, BYTE** slot, bool* tried);    // below
}  // namespace
float Lp1FxGroundAt(float x, float z);   // lp1_fx.cpp
namespace {
struct Drip { float p[4]; double next; };
std::vector<Drip> g_drips;
bool g_dripsOn = true;
float g_dripMin = 2.5f, g_dripMax = 5.5f;
BYTE* g_dripBank = nullptr;
bool g_dripTried = false;
unsigned g_dripN = 0;
unsigned g_rng = 0x5d4c3b2a;
float Rand01() { g_rng = g_rng * 1664525u + 1013904223u; return (g_rng >> 8) / 16777216.f; }
void OnLoad111(const char*) {
    g_s111Up = true;
    g_drips.clear();
    g_dripBank = nullptr; g_dripTried = false;
    if (!g_dripsOn) return;
    FILE* f = _wfopen((g_gameDir + L"\\nativePC\\lpc\\s111\\sound\\drips.txt").c_str(), L"rb");
    if (!f) { Log("lp1 objsfx: s111 drips: no lpc\\s111\\sound\\drips.txt (work\\lp1-port\\lp1_drips.py)"); return; }
    char line[256];
    while (fgets(line, sizeof line, f)) {
        Drip d{};
        if (sscanf_s(line, "drip %f %f %f", &d.p[0], &d.p[1], &d.p[2]) == 3) { d.next = -1; g_drips.push_back(d); }
    }
    fclose(f);
    Log("lp1 objsfx: s111 drips: %zu LP1 drop emitters (EF_SUITEKI 0 every %.1f..%.1f s each)", g_drips.size(), g_dripMin, g_dripMax);
}
void OnFrame111(const char* stage, double now, float) {
    if (!g_on || g_drips.empty() || !stage || strcmp(stage, "s111")) return;
    for (Drip& d : g_drips) {
        if (d.next < 0) {   // first frame: land where the drop under it would (ground.bin is loaded by now)
            float g = Lp1FxGroundAt(d.p[0], d.p[2]);
            d.p[1] = (g > -1e8f && g < d.p[1]) ? g : d.p[1] - 1500.f;
            d.next = now + g_dripMin + Rand01() * (g_dripMax - g_dripMin);
            continue;
        }
        if (now < d.next) continue;
        d.next = now + g_dripMin + Rand01() * (g_dripMax - g_dripMin);
        BYTE* r = Bank3d("lpc\\voice\\sound\\EF_SUITEKIP", &g_dripBank, &g_dripTried);
        if (r && PlayRaw(r, 0, d.p)) g_dripN++;
    }
}
const Lp1StageHook kHook111 = {"object sounds s111 (Sound)", "s111", OnLoad111, OnFrame111, nullptr,
                               [](const char*) { g_s111Up = false; g_drips.clear(); }};

}  // namespace

void Lp1ObjSfxInstall() {
    g_on = GetPrivateProfileIntW(L"LP1Test", L"ObjectSfx", 1, (g_gameDir + L"\\LPC.ini").c_str()) != 0;
    {   // Sound4 2026-11-26: s111 drips
        std::wstring ini = g_gameDir + L"\\LPC.ini";
        g_dripsOn = GetPrivateProfileIntW(L"LP1Test", L"HiveDrips", 1, ini.c_str()) != 0;
        wchar_t b[32];
        GetPrivateProfileStringW(L"LP1Test", L"DripMin", L"2.5", b, 32, ini.c_str()); g_dripMin = (float)_wtof(b);
        GetPrivateProfileStringW(L"LP1Test", L"DripMax", L"5.5", b, 32, ini.c_str()); g_dripMax = (float)_wtof(b);
        if (g_dripMin < 0.2f) g_dripMin = 0.2f;
        if (g_dripMax < g_dripMin) g_dripMax = g_dripMin;
    }
    if (g_on) { Lp1MissionAddHook(&kHook); Lp1MissionAddHook(&kHook111); }
    Log("lp1 objsfx: %s ([LP1Test] ObjectSfx: s104 roof pieces OM_8601 12 / 13, positional)", g_on ? "on" : "off");
    void Lp1ObjSfxInstallRocks();   // Sound4 2026-11-26 (below)
    Lp1ObjSfxInstallRocks();
}
// Sound 2026-11-24: door "mission audio cue se3d <bank> <request> [m]" (lp1_voice.cpp): any positional LP1 bank of
// lpc\voice\sound\ (OM_8601P, OM_8317P, ...) at your position + m metres along x, to check it is heard and fades
namespace {
bool PlayRaw(BYTE* r, int req, const float* p) {
    Lp2LockSnap lp2snap143;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try { BYTE* s = *kSound; if (!s || !r) return false; SePlayAt(s, nullptr, r, req, -1, p, 0, 0); return true; }
    __except (Lp2LockFault(GetExceptionCode(), lp2snap143, "lp1_objsfx.cpp:143")) { return false; }
}
}  // namespace
// Map223 2026-12-02 (MissionDiff: LP1 plays s223's breakables positional, ours 2D): request `req` of the positional
// bank lpcoice\sound\<name> (lp1_se3d.py, e.g. OM_8604P) at pos. Game thread. false = no such bank (caller falls back).
bool Lp1ObjSfxPlay3d(const char* name, int req, const float* pos) {
    static std::map<std::string, std::pair<BYTE*, bool>> banks;   // name -> (request resource, tried)
    if (!name || !pos) return false;
    auto& b = banks[name];
    BYTE* r = Bank3d((std::string("lpc\\voice\\sound\\") + name).c_str(), &b.first, &b.second);
    float p[4] = {pos[0], pos[1], pos[2], 0.f};
    return r && PlayRaw(r, req, p);
}
bool Lp1ObjSfxTest(const char* bank, int req, float metres) {
    std::string path = std::string("lpc\\voice\\sound\\") + bank;
    if (!NativeFile(path + ".spc") || !NativeFile(path + ".srq") || !RawGet(kSpacDti, path.c_str())) return false;
    BYTE* r = RawGet(kSreqDti, path.c_str());
    u8* me = (u8*)Lp1MissionPlayer();
    float p[4] = {0, 0, 0, 0};
    if (!r || !me || !Rd(me + 0x30, &p[0]) || !Rd(me + 0x34, &p[1]) || !Rd(me + 0x38, &p[2])) return false;
    p[0] += metres * 100.f;
    if (!PlayRaw(r, req, p)) return false;
    Log("lp1 objsfx: test %s request %d at %.1f m", path.c_str(), req, metres);
    return true;
}

// Sound 2026-11-24: LP2's own uOm8601 asks for its bank sound\se\OM\OM_8601 request 80 as a piece breaks off and
// again as it lands (s104 run5: 120.75 / 123.08 s); LP1's pieces play LP1's OM_8601 12 / 13 (above). On s104 with
// ObjectSfx on, LP2's request is dropped (lp1_cuelog.cpp's hook on 0x00577060 asks here first).
// s111: LP2's uOm860f (the hive nests) plays its own bank sound\se\OM\OM_860F request 0 where LP1's plays its
// OM_860F request 12 (LP1k run3: 4 x 12 by the nests): on s111 LP2's request becomes LP1's, at the same position.
// Returns true when LP2's request is handled here (dropped or replaced).
namespace {
BYTE* g_knock = nullptr;    // lpc\voice\sound\OM_860EP (Sound4)
BYTE* g_rock = nullptr;     // lpc\voice\sound\OM_8633P (Sound4)
bool g_knockTried = false, g_rockTried = false;
unsigned g_knocks, g_rocks;
BYTE* Bank3d(const char* path, BYTE** slot, bool* tried) {
    static SRWLOCK lk = SRWLOCK_INIT;   // Crash4 2026-12-03: hkRockBreak calls this on move workers (several at once)
    struct L { L() { AcquireSRWLockExclusive(&lk); } ~L() { ReleaseSRWLockExclusive(&lk); } } l;
    if (!*slot && !*tried) {
        *tried = true;
        if (NativeFile(std::string(path) + ".spc") && NativeFile(std::string(path) + ".srq") && RawGet(kSpacDti, path))
            *slot = RawGet(kSreqDti, path);
        Log("lp1 objsfx: bank %s %s", path, *slot ? "ok" : "missing (work\\lp1-port\\lp1_se3d.py; relink the copy)");
    }
    return *slot;
}

// Sound4 2026-11-26 (s111-AU, Retour's run6: LP1 OM_8633 12 x4 at the boss's rocks, ours none): LP1's uOm862e family
// break (uOm862e::vfunc_63 0x008DF0A0; uOm8633 = the boss's falling rock, uOm8634 its pieces, both load OM\OM_8633 as
// SE slot 0) ends with "if the stage is 0x111: SE slot 0 request 12 at the rock" (0x0068D550, positional), except for
// kinds 5..8 with userWork bit 0x40000000 and kinds > 8 (they leave before it). LP2's own break, uOm862e::vfunc_96
// 0x00D57B90 (thiscall, no args, plain RET; +0x1A set = already broken; +0xB90 = the same kind word), plays nothing.
// Hooked: after LP2's break, on s111, LP1's OM_8633 12 at the rock (lpc\voice\sound\OM_8633P, lp1_se3d.py).
using RockBreak_t = void(__fastcall*)(u8* self, void* edx);
RockBreak_t oRockBreak = nullptr;
void __fastcall hkRockBreak(u8* self, void* edx) {
    u8 done = 1;
    DWORD kind = 0;
    bool ok = g_on && g_s111Up && Rd(self + 0x1A, &done) && !done && Rd(self + 0xB90, &kind);
    oRockBreak(self, edx);
    if (!ok) return;
    DWORD k = kind & 0xFF;
    if (k > 8 || (k >= 5 && (kind & 0x40000000))) return;
    float p[4] = {0, 0, 0, 0};
    if (!Rd(self + 0x30, &p[0]) || !Rd(self + 0x34, &p[1]) || !Rd(self + 0x38, &p[2])) return;
    BYTE* r = Bank3d("lpc\\voice\\sound\\OM_8633P", &g_rock, &g_rockTried);
    if (!r) return;
    Lp2LockSnap snap;
    __try { BYTE* s = *kSound; if (s) { SePlayAt(s, nullptr, r, 12, -1, p, 0, 0); g_rocks++; } }
    __except (Lp2LockFault(GetExceptionCode(), snap, "lp1_objsfx.cpp rock")) { return; }
    Log("lp1 objsfx: s111 rock %p breaks (kind %u): OM_8633 request 12 at %.0f %.0f %.0f (%u)", self, (unsigned)k, p[0], p[1], p[2], g_rocks);
}
}  // namespace

// Sound11 2026-11-30: the s104 drums' Havok contacts (uOm860e: LP1 OM_860E 13). LP1 uOm860e::vfunc_29 0x008B6F40 (the
// contact callback, same sHavok contact buffer as Sound9's rocks: +0x18 Havok steps since the listener's last contact,
// +0x30 / +0x40 the two bodies' velocities, cm/s): when +0x18 > 4 and (act mode != 4 or the timer +0xB9C >= 20) it spawns
// the contact effect; when also +0x18 > 10 (a new contact) and |vA| + |vB| > 200 it plays slot 0 (OM_860E) request 13
// at the prop (0x0068D550, positional, owner the prop) and scales its volume by the masses (0x0068BF40). LP2's twin
// uOm860e::vfunc_35 0x00D40140 (thiscall prop, contact, sHavok +0x3C; RET 8; mode +0x19, timer +0xB80) plays nothing:
// hooked. The callback runs inside the Havok step: queued, played by PropFrame (s104, game thread).
// Sound12 2026-12-02: the volume. LP1 0x0068BF40 -> 0x0047D160 (SE parameter type 4 sub 3, the request just played by
// that owner) with s = ((1 - (mB + 1) / (mB |vB| + 1)) + (1 - (mA + 1) / (mA |vA| + 1))) / 2, mA / mB = contact +0x24 /
// +0x28, vA / vB = +0x30 / +0x40 (cm/s; a static body has mass 0, its half is 0: a drum on the floor plays at about half
// volume). Ours: the request played with the prop as owner, then LP2's SE parameter type 5 sub 2 (0x00577190: thiscall
// sSound (res, request, owner, float, byte, dB flag 0), RET 0x18; the voice's +0x78 volume x the value, applied in
// order by the SE queue, 0x0057D910) with the same s.
namespace {
using DrumContact_t = void(__fastcall*)(u8* self, void* edx, u8* c, int a2);
DrumContact_t oDrumContact = nullptr;
SRWLOCK g_drumLock = SRWLOCK_INIT;
struct DrumHit { float p[3]; int owner; float scale; };
std::vector<DrumHit> g_drumQ;
unsigned g_drumContacts, g_drumHits;
float g_drumScaleMin = 1.f, g_drumScaleMax = 0.f;
void __fastcall hkDrumContact(u8* self, void* edx, u8* c, int a2) {
    if (g_on && g_s104Up && self && c) {
        uint32_t steps = 0;
        DWORD t = 0;
        u8 mode = 0;
        float tm = 0, v[6] = {0, 0, 0, 0, 0, 0}, p[3], mA = 0, mB = 0;
        bool ok = Rd(c + 0x18, &steps) && Rd(self + 0x1C, &t) && (t & 0xFFFFFF00) == 0x06860E00 && Rd(self + 0x19, &mode) &&
                  Rd(self + 0xB80, &tm) && Rd(c + 0x24, &mA) && Rd(c + 0x28, &mB);
        for (int i = 0; ok && i < 3; i++) ok = Rd(c + 0x30 + 4 * i, &v[i]) && Rd(c + 0x40 + 4 * i, &v[3 + i]) && Rd(self + 0x30 + 4 * i, &p[i]);
        if (ok) {
            InterlockedIncrement((LONG*)&g_drumContacts);
            float sA = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]), sB = sqrtf(v[3] * v[3] + v[4] * v[4] + v[5] * v[5]);
            if (steps > 10 && (mode != 4 || tm >= 20.f) && sA + sB > 200.f && p[0] == p[0]) {
                float s = ((1.f - (mB + 1.f) / (mB * sB + 1.f)) + (1.f - (mA + 1.f) / (mA * sA + 1.f))) * 0.5f;   // Sound12
                if (!(s == s)) s = 1.f;
                s = s < 0.f ? 0.f : s > 1.f ? 1.f : s;
                AcquireSRWLockExclusive(&g_drumLock);
                if (g_drumQ.size() < 64) g_drumQ.push_back({{p[0], p[1], p[2]}, (int)(intptr_t)self, s});
                ReleaseSRWLockExclusive(&g_drumLock);
            }
        }
    }
    oDrumContact(self, edx, c, a2);
}
}  // namespace
namespace {
bool DrumPlay(BYTE* b, const float* p, int owner, float scale) {   // Sound12: request 13 with the prop as owner, then x scale
    using SeScale_t = void(__fastcall*)(BYTE* snd, void* edx, BYTE* res, int req, int owner, float v, int a5, int isDb);
    const SeScale_t SeScale = (SeScale_t)0x00577190;   // sSound SE parameter type 5 sub 2 (volume x v), RET 0x18
    Lp2LockSnap snap;
    __try {
        BYTE* s = *kSound;
        if (!s) return false;
        SePlayAt(s, nullptr, b, 13, owner, p, 0, 0);
        SeScale(s, nullptr, b, 13, owner, scale, 0, 0);
        return true;
    } __except (Lp2LockFault(GetExceptionCode(), snap, "lp1_objsfx.cpp drum contact")) { return false; }
}
}  // namespace
void Lp1ObjSfxDrumFlush() {   // PropFrame (s104, game thread)
    std::vector<DrumHit> q;
    AcquireSRWLockExclusive(&g_drumLock);
    q.swap(g_drumQ);
    ReleaseSRWLockExclusive(&g_drumLock);
    if (q.empty()) return;
    BYTE* b = Bank3d("lpc\\voice\\sound\\OM_860EP", &g_knockBank, &g_knockBankTried);
    for (auto& e : q) {
        float p[4] = {e.p[0], e.p[1], e.p[2], 0.f};
        bool played = b && DrumPlay(b, p, e.owner, e.scale);
        if (played) {
            g_drumHits++;
            if (e.scale < g_drumScaleMin) g_drumScaleMin = e.scale;
            if (e.scale > g_drumScaleMax) g_drumScaleMax = e.scale;
        }
        if (g_drumHits <= 12) Log("lp1 objsfx: s104 uOm860e Havok contact at %.0f %.0f %.0f: OM_860E request 13 x %.2f (LP1 0x008B6F40 / 0x0068BF40) %s",
                                  e.p[0], e.p[1], e.p[2], e.scale, b ? "played" : "NOT played (no lpc\\voice\\sound\\OM_860EP)");
    }
}
void Lp1ObjSfxDrumLog() {     // OnUnload (s104)
    AcquireSRWLockExclusive(&g_drumLock);
    g_drumQ.clear();
    ReleaseSRWLockExclusive(&g_drumLock);
    if (g_drumContacts || g_drumHits) Log("lp1 objsfx: s104 drum Havok contacts %u, OM_860E 13 played %u (volume x %.2f .. %.2f)", g_drumContacts, g_drumHits,
                                          g_drumHits ? g_drumScaleMin : 0.f, g_drumHits ? g_drumScaleMax : 0.f);
    g_drumContacts = g_drumHits = 0;
    g_drumScaleMin = 1.f; g_drumScaleMax = 0.f;
}

void Lp1ObjSfxInstallRocks() {
    if (!g_on) return;
    bool ok = HookCode((void*)0x00D57B90, (void*)hkRockBreak, (void**)&oRockBreak, "uOm862e::vfunc_96 0x00D57B90 (LP1 s111 rock break SE, Sound4)");
    Log("lp1 objsfx: s111 rock breaks -> LP1 OM_8633 12 %s", ok ? "on" : "NOT HOOKED");
    bool dc = HookCode((void*)0x00D40140, (void*)hkDrumContact, (void**)&oDrumContact, "uOm860e::vfunc_35 0x00D40140 (LP1 s104 drum contact SE OM_860E 13, Sound11)");
    Log("lp1 objsfx: s104 drum Havok contacts -> LP1 OM_860E 13 %s", dc ? "on" : "NOT HOOKED");
}

bool Lp1ObjSfxSubst(const BYTE* res, int req, const float* pos) {
    if (!g_on || (!g_s104Up && !g_s111Up)) return false;
    char p[65] = {0};
    if (!CopyPath64(res, p)) return false;
    if (g_s104Up && req == 80 && _stricmp(p, "sound\\se\\om\\om_8601\\om_8601") == 0) return true;
    // Sound4 2026-11-26 (s104-AU06, run6 on main): s104's knocked props uOm860e exist in ours now (LP2's class); LP2's
    // asks its bank sound\se\OM\OM_860E for request 1 (and 2 once) ~1 s before a prop goes.
    // Sound10 2026-11-29: those come at the KILL (rno 0x00010401, Retour2's tours: 1 s before the removal), not at the
    // knock (0x00010301, where LP2's port plays nothing); LP1 plays OM_860E 12 at the knock and WP_COMMON_00 12 at the
    // kill (uOm860e::vfunc_63 0x008B7140). Both are played by the prop's state now (PropFrame above); LP2's 1 / 2 go.
    if (g_s104Up && (req == 1 || req == 2) && _stricmp(p, "sound\\se\\om\\om_860e\\om_860e") == 0) {
        g_knocks++;   // (LP2 requests dropped)
        return true;
    }
    if (g_s111Up && req == 0 && _stricmp(p, "sound\\se\\om\\om_860f\\om_860f") == 0) {
        if (!g_nest) {
            // Crash4 2026-12-03: this runs inside LP2's SE request, on move workers too: one loader at a time
            static SRWLOCK lk = SRWLOCK_INIT;
            AcquireSRWLockExclusive(&lk);
            if (!g_nest) {
                const char* path = "lpc\\voice\\sound\\OM_860FP";
                if (NativeFile(std::string(path) + ".spc") && NativeFile(std::string(path) + ".srq") && RawGet(kSpacDti, path))
                    g_nest = RawGet(kSreqDti, path);
            }
            ReleaseSRWLockExclusive(&lk);
            if (!g_nest) return false;   // no LP1 bank: LP2's sound stays
        }
        float q[4] = {pos ? pos[0] : 0.f, pos ? pos[1] : 0.f, pos ? pos[2] : 0.f, 0.f};
        PlayRaw(g_nest, 12, q);
        return true;
    }
    return false;
}
