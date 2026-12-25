// LP1 unit sounds on LP1 stages: footsteps and the step request, by LP1's rules and LP1's banks (Sound5, 2026-11-26;
// parity m01-AU07 / AU09, s223-AU10). Data: work\lp1-port\lp1_unitsfx.py (lpc\<stage>\sound\unitsfx.txt, unit\*,
// floormat.bin). Notes: notes\engine\sound.md "Unit sounds (Sound5)", notes\lp1-missions.md "Unit sounds (Sound5)".
//
// LP2's foot contact (uHuman::vfunc_236 0x00C76760, the same per-foot ground test as LP1's 0x00715A80) calls the
// unit's footstep SE, vtable slot 332 = uCharacterBase::vfunc_332 0x009B7C40 (thiscall unit, const float* pos, int
// joint, int material; RET 0xC; the same function in uHuman / uHm41 / uFighter). LP2's plays its own material bank
// (0x00834DD0) and the costume's leg bank (HM_2600_LEG_A ...); LP2's uHm41 (our squad) plays nothing.
// On an LP1 stage, for your character and the squad (uHm41 vtable 0x01514690), ours does LP1's 0x00690CF0 instead:
//   n = (LP1 joint 3 = LP2 joint 4 ? 1 : 0), LP1's "+ 2" (uFighter::vfunc_382 0x00718BA0: cUnit mRno == 1 / 0 / 2) left
//       out: rare in LP1, true for every walking unit in LP2 (see the hook);
//   the class's foot bank (MT_FOOT_BOOTS for you, MT_FOOT_HM41 for the squad) request n, and the stage's material bank
//   for the LP1 floor material under the foot (LP1's Havok ray from ~60 cm above to ~115 cm below the contact, the
//   material word of LP1's havsNNN = floormat.bin) request 0x10 + n; both random sets of LP1's own DNRS;
//   the class's slot-0 bank request `step` (128): LP1's walk / run motions ask for it within a frame of each
//   foot-down. It doesn't exist in HM_4100 / is kind 0 in HM_0000, so LP1 plays nothing there; ours asks the same
//   (same cue rows, same silence).
//   Units other than you farther than [LP1Test] UnitSfxCull (2500 cm, LP1's 25 m x the camera factor 1) are silent.
// LP1 plays these attached to the foot joint (sSound type 1 sub 2); ours plays them at the contact point (0x00577060,
// type 1 sub 1): a step is short, the difference is the few cm a foot moves while it sounds.
// Switch: [LP1Test] UnitSfx=1 (0 = LP2's own footsteps). LPC.log "lp1 unitsfx:" lines; door events cue_se.
#include "../feel/feel.h"
#include "../lpc.h"
#include "mission.h"
#include "../lp2_locks.h"
#include "lp1_squad.h"   // Sound8 2026-11-28: the squad's script acts (Lp1UnitSfxSquadAct)
#include <cmath>
#include <intrin.h>   // Sound8 2026-11-28: _ReturnAddress
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>

void Lp1SoundLoopHold(const void* res, int req, int owner, bool on);   // lp1_soundloop.cpp (Loop 2026-11-29)
void Lp1SoundLoopStopAll(const char* why);
bool Lp1UnitSfxSubst(const BYTE* res, int req, const float* pos);   // below (Sound10: also for attached requests)

namespace {

// Crash4 2026-12-03: the SE hooks below (footsteps, attached / positional requests, hit SEs) run on LP2's move workers
// too, several at once. What they change (BankRes's lazy load, the trace maps, hkHumHit's repeat filter) is changed
// under this lock (lp1_soundloop.cpp's g_lastReq race hung the game: notes\engine\sound.md "SE hooks run on workers").
SRWLOCK g_wkLock = SRWLOCK_INIT;
struct WkLock { WkLock() { AcquireSRWLockExclusive(&g_wkLock); } ~WkLock() { ReleaseSRWLockExclusive(&g_wkLock); } };

typedef unsigned char u8;
BYTE** const kSound = (BYTE**)0x0185289C;            // sPlanet2Sound*
BYTE** const kPlanetResource = (BYTE**)0x018D0CCC;   // g_sPlanetResource
BYTE* const kSreqDti = (BYTE*)0x018E19F0;            // rSoundRequest::DTI
BYTE* const kSpacDti = (BYTE*)0x018E241C;            // rSoundPackage::DTI
BYTE* const kSrndDti = (BYTE*)0x018E23FC;            // rSoundRandom::DTI (.srd)
constexpr DWORD kVtHm41 = 0x01514690;                // uHm41::vftable
constexpr DWORD kVtHm04 = 0x014DDE88;                // Sound8 2026-11-28: uHm04::vftable (the s223 leader: LP1's uHm04 loads
                                                     // the same HM_4100 / HM_COMMON_00 / MT_FOOT_HM41 banks, 0x008240D0)
bool IsSquadVt(DWORD vt) { return vt == kVtHm41 || vt == kVtHm04; }
using GetResource_t = BYTE*(__fastcall*)(BYTE* self, void* edx, BYTE* dti, const char* path, uint32_t flags);
using Release_t = void(__fastcall*)(BYTE* res);
using SePlayAt_t = void(__fastcall*)(BYTE* snd, void* edx, BYTE* res, int req, int owner, const float* pos, int a5, int a6);
using FootSe_t = void(__fastcall*)(u8* self, void* edx, const float* pos, int joint, int material);   // RET 0xC
const GetResource_t GetResource = (GetResource_t)0x0049FE10;
const Release_t Release = (Release_t)0x0049D2F0;
const SePlayAt_t SePlayAt = (SePlayAt_t)0x00577060;   // sSound: SE request at a position (RET 0x18)
FootSe_t oFootSe = nullptr;

bool g_on = true;
float g_cull = 2500.f;

template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool NativeFile(const std::string& rel) {
    std::wstring w(rel.begin(), rel.end());
    DWORD a = GetFileAttributesW((g_gameDir + L"\\nativePC\\" + w).c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}
BYTE* RawGet(BYTE* dti, const char* path) {
    Lp2LockSnap snap;
    __try { BYTE* sr = *kPlanetResource; return sr ? GetResource(sr, nullptr, dti, path, 1) : nullptr; }
    __except (Lp2LockFault(GetExceptionCode(), snap, "lp1_unitsfx.cpp RawGet")) { return nullptr; }
}
void RawRelease(BYTE* r) {
    if (!r) return;
    Lp2LockSnap snap;
    __try { Release(r); } __except (Lp2LockFault(GetExceptionCode(), snap, "lp1_unitsfx.cpp Release")) {}
}

// ---------------------------------------------------------------- stage data
struct Bank {
    std::string path;
    BYTE* spc = nullptr; BYTE* srd = nullptr; BYTE* srq = nullptr;
    bool tried = false;
};
struct Klass { std::string se0, foot, se3; };   // Sound8 2026-11-28: + se3 (HM_COMMON_00)
struct Floor {
    std::vector<float> v;          // xyz (cm)
    std::vector<uint32_t> t;       // a, b, c, material
    std::vector<uint32_t> start, ref;
    float x0 = 0, z0 = 0, cell = 400; uint32_t nx = 0, nz = 0;
};
std::string g_stage;
std::map<std::string, Bank> g_banks;
std::map<std::string, Klass> g_classes;
std::string g_material[256];
int g_step = -1;
// Sound6 2026-11-26: Akrid motion SEs (LP1 playMotionSe 0x0068DDF0 by LP1's motion number and frame)
struct MotEv { int frame, slot, req, joint, atpos; };
struct AkClass {
    std::string se0, se3;
    std::map<int, int> remap;                 // our motion -> LP1's (uAk0D / uAk0E: lp1_akrid.AK0D_SLOTS)
    std::map<int, std::vector<MotEv>> ev;     // LP1 motion -> events in frame order
};
std::map<int, std::string> g_akType;          // unit type word >> 16 -> class
std::map<std::string, AkClass> g_akrid;
std::vector<std::string> g_drop;              // LP2 banks LP1 classes replace here (lower case paths)
// Sound10 2026-11-29: dropprefix <path prefix>: every LP2 bank under it (LP2's player voices sound\se\pl_voice\, the
// costume foley sound\se\hm\ (HM_2600_BODY_A / LEG_A ...), LP2's human common bank sound\se\hm_common\): LP1's
// characters have their own (HM_0000 / HM_4100 / HM_COMMON_00 / MT_FOOT_*), so LP2's are dropped on LP1 stages
std::vector<std::string> g_dropPrefix;
unsigned g_droppedPrefix;
struct UnitMot { int mot = -1; float frame = 0; unsigned seen = 0; };
// Sound7 2026-11-26: Akrid deaths (LP1 uAkrid vfunc_326 when it goes down, vfunc_327 when it is gone) and LP2 SE
// requests that LP1's own replace on LP1 stages (the machine gun's WP_10)
struct Death { int slot = 3, dying = -1, dead = -1; std::vector<std::pair<int, int>> extra; };   // Sound8: + LP1's part break
std::map<std::string, Death> g_death;
struct AkLife { std::string cls; float pos[3] = {0, 0, 0}; bool down = false; unsigned seen = 0; };
std::map<u8*, AkLife> g_akLife;
struct Subst { std::string lp2; int req; std::string b1; int r1; std::string b2; int r2; };
std::vector<Subst> g_subst;
unsigned g_deaths, g_substN;
std::map<u8*, UnitMot> g_unitMot;
unsigned g_tick, g_motSe, g_dropped, g_vsSteps;
// Sound6 2026-11-26: which LP2 motions your character and the squad play (layer 0), for the LP2 -> LP1 motion map:
// per (who, motion) the number of starts; logged at the stage's end ("lp1 unitsfx: motions")
std::map<std::pair<int, int>, unsigned> g_humMot;
std::map<u8*, int> g_humLast;
Floor g_floor;
unsigned g_steps, g_squadSteps, g_noMat, g_culled, g_plays;
// Sound8 2026-11-28: human action sounds (you + the squad): LP1's motion SE events of the human banks (hm00_motion 0,
// hm00_01 1, hm04 3, hmE0 8; motion = bank << 8 | index) and the rules that say which LP1 motion an LP2 action is
struct HumEv { int frame, slot, req, joint, atpos; };
struct HumMot { int frames = 0; std::vector<HumEv> ev; };
std::map<int, HumMot> g_humSe;                // LP1 motion -> events in frame order
struct AmRule { char who; int mode, step, sub, lp2, lp1; float start; };
std::vector<AmRule> g_amot;
struct HumPlay {                              // one unit: its LP2 act / motion as last seen, the LP1 motion we sound
    int mode = -1, step = -1, sub = -1, mot = -1;
    int lp1 = -1; float frame = 0, prev = 0; bool real = false; double at = 0;
    double turnAt = -10;                      // the last script turn (LP1 never restarts a running act)
    float dropY = 0, lastY = 0; bool dropping = false;   // after a script ledge drop: wait for the landing
    bool wire = false;                        // Loop 2026-11-29: WP_0000 14 (the wire's reel loop) plays for this unit
    unsigned seen = 0;
    float sx = 0, sz = 0; double st = 0; float speed = 0;   // Sound12 round 3: horizontal speed (cm/s, smoothed)
};
// Sound12 round 3: LP1's foot plants that no LP2 footstep event gives: "hfoot <LP1 motion> <frame> <n>" rows (a foot
// request n + the floor material's 0x10 + n when that LP1 motion passes the frame); and the run variant (+2).
struct FootEv { int frame, n; };
std::map<int, std::vector<FootEv>> g_humFoot;
volatile LONG g_playerRunning = 0;            // your character moves at LP1's run speed (hkFootSe reads it: any thread)
float g_runSpeed = 250.f;                     // "runspeed <cm/s>" row
std::map<u8*, HumPlay> g_humPlay;
std::map<std::string, unsigned> g_humActs;    // census "who mode step sub mot" -> count (logged at the unload)
unsigned g_humSeN, g_humStarts, g_humFootSe, g_runSteps;
unsigned g_humHits, g_humHitNone, g_humHitLogged, g_healSe;   // Sound11 2026-11-30: HM_COMMON_00 hit / heal SEs
double g_humNow;                              // the last frame's time (mission clock)
// Sound8 2026-11-28: the grapple wire / bullet hits (below)
std::string g_anchorBank;
struct AnchorSt { int step = -2; unsigned seen = 0; };
std::map<u8*, AnchorSt> g_anchorSt;
unsigned g_wireN;
unsigned g_anchorHits, g_anchorNoMat;         // Sound10 2026-11-29: the anchor's material request 6 when it sticks
int NearMaterial(const float* q, float maxD);  // below (bullet hits)
std::string g_impactCommon;    // WP_COMMON_00
unsigned g_impacts, g_impactNoMat, g_unitHits;
double g_lastSummary;
// Sound9 2026-11-29: debris contacts (MT_HAVOK_ROCK), Akrid part hits (AK_COMMON_00 0 / 13 / 14), VS motion SEs (below)
std::string g_havokBank;
struct HkQ { std::string bank; int req; float p[3]; int owner = -1; float scale = 1.f; };   // Sound12: + owner / volume
std::vector<HkQ> g_hkQ;                       // contacts come from inside the Havok step: played at the next frame
SRWLOCK g_hkLock = SRWLOCK_INIT;
unsigned g_hkContacts, g_hkSounded, g_hkWorld, g_hkNoMat, g_hkLogged;
struct AkHitRow { int slot = 3, r0 = -1, rp = -1, rf = -1; };
std::map<std::string, AkHitRow> g_akHit;
unsigned g_akHits, g_akHitShape[4];
struct VsCls { std::string se0, lp2; std::map<int, std::pair<int, int>> frames; std::map<int, std::vector<MotEv>> ev; };
std::map<int, VsCls> g_vs;                    // our VS type word >> 16 -> LP1 class data
std::map<u8*, UnitMot> g_vsMot;
unsigned g_vsSe, g_vsDropped;
std::string g_vsVoice;                        // vsvoice <path prefix> (lower case): LP2's VS voice, dropped for VS
std::string g_vsHitBank;                      // Sound11 2026-11-30: vshit <BANK> <request> <part-break request> (LP1 VS_COMMON)
int g_vsHitPlain = -1, g_vsHitCrit = -1;
unsigned g_vsHits, g_vsHitSe;
// Sound12 2026-12-02: the rest of LP1's VS_COMMON code SEs. vshit's optional columns 4..6 = a hit that gets through
// (0x19), +0xD90 bit 4 (0x1A), bit 5 (0x1B), slot 205 (0x55); "vsdie <BANK> <death> <death loop>" (0x54 / 0x53);
// "vsarmor <BANK> <req>" (0x59, slot 585)
int g_vsHitThrough = -1, g_vsHitB4 = -1, g_vsHitB5 = -1, g_vsHitSpecial = -1;
std::string g_vsDieBank, g_vsArmorBank;
int g_vsDie = -1, g_vsDieLoop = -1, g_vsArmor = -1;
struct VsLife { int mode = -1, step = -1; double loopUntil = 0; unsigned seen = 0; };
std::map<u8*, VsLife> g_vsLife;
unsigned g_vsDieSe, g_vsArmorSe;
u8* g_turnUnit = nullptr;                     // Mods1 2026-12-24: VsTurnFrame: your suit while its turning loop plays
std::string g_turnBank;
// Sound12 2026-12-02: reloads (LP1 uWeapon::vfunc_341 0x008430A0 -> vfunc_352 0x00850390: the weapon's slot-0 bank
// request 5, 6 while its owner hangs on the wire (+0xD90 bit 29))
thread_local bool t_inReload = false, t_reloadWire = false;
unsigned g_reloads, g_reloadWire;
// Sound12 round 2: LP1's hand grenade (row "grenade", hooks below)
struct GrenadeRow { DWORD vt = 0; std::string havok, boom; int first = -1, r0 = -1, r1 = -1; };
GrenadeRow g_gren;
SRWLOCK g_grenLock = SRWLOCK_INIT;
std::map<u8*, ULONGLONG> g_grenFirst;          // shells whose first contact sounded (key only: never dereferenced)
unsigned g_grenContacts, g_grenFirstSe, g_grenBounceSe, g_grenBlasts;
bool g_actLog = false;                        // [LP1Test] ActLog=1: every act / motion change of your character (research)
std::string g_seTrace;                        // [LP1Test] SeTrace=<path part>: log who asks LP2 for it (research)
std::map<std::string, unsigned> g_traceSeen;

BYTE* BankRes(const std::string& name) {
    WkLock l;   // Crash4: a first step on two workers at once would load (and leak) the bank twice
    auto it = g_banks.find(name);
    if (it == g_banks.end()) return nullptr;
    Bank& b = it->second;
    if (!b.tried) {
        b.tried = true;
        const std::string& p = b.path;
        if (NativeFile(p + ".spc") && NativeFile(p + ".srq") && (b.spc = RawGet(kSpacDti, p.c_str())) != nullptr) {
            if (NativeFile(p + ".srd")) b.srd = RawGet(kSrndDti, p.c_str());   // before the .srq: its loader asks the cache
            b.srq = RawGet(kSreqDti, p.c_str());
        }
        Log("lp1 unitsfx: bank %s %s%s", p.c_str(), b.srq ? "ok" : "missing (work\\lp1-port\\lp1_unitsfx.py; relink the copy)",
            b.srq && !b.srd ? " (no random sets)" : "");
    }
    return b.srq;
}
// Board3 2026-11-28: banks held for Lp1UnitSfxPlayerSe's longer climb / get-off SEs: our own reference taken at the first
// play on a stage and given back 15 s after that stage unloads (a voice still playing when OnUnload's ReleaseAll freed
// the bank: two crashes at a warp right after a climb, sResource::releaseResource / a stage object's first update)
struct HeldBank { BYTE* spc; BYTE* srd; BYTE* srq; ULONGLONG until; };
std::vector<HeldBank> g_held;
bool g_heldThisStage = false;
void ReleaseHeld(bool all) {
    ULONGLONG t = GetTickCount64();
    for (size_t i = 0; i < g_held.size();) {
        HeldBank& h = g_held[i];
        if (all || (h.until && t >= h.until)) {
            RawRelease(h.srq); RawRelease(h.srd); RawRelease(h.spc);
            g_held.erase(g_held.begin() + i);
        } else {
            i++;
        }
    }
}
void ReleaseAll() {
    for (auto& kv : g_banks) {
        RawRelease(kv.second.srq); RawRelease(kv.second.srd); RawRelease(kv.second.spc);
        kv.second.srq = kv.second.srd = kv.second.spc = nullptr;
    }
}

bool LoadFloor(const std::string& stage) {
    g_floor = Floor();
    FILE* f = _wfopen((g_gameDir + L"\\nativePC\\lpc\\" + std::wstring(stage.begin(), stage.end()) + L"\\sound\\floormat.bin").c_str(), L"rb");
    if (!f) return false;
    struct { char m[4]; uint32_t ver, nv, nt; float x0, z0, cell; uint32_t nx, nz; } h;
    bool ok = fread(&h, sizeof h, 1, f) == 1 && !memcmp(h.m, "LPFM", 4) && h.ver == 1 && h.nx && h.nz &&
              (uint64_t)h.nx * h.nz < 4000000 && h.nv < 4000000 && h.nt < 4000000;
    if (ok) {
        g_floor.x0 = h.x0; g_floor.z0 = h.z0; g_floor.cell = h.cell; g_floor.nx = h.nx; g_floor.nz = h.nz;
        g_floor.v.resize((size_t)h.nv * 3);
        g_floor.t.resize((size_t)h.nt * 4);
        g_floor.start.resize((size_t)h.nx * h.nz + 1);
        ok = fread(g_floor.v.data(), 4, g_floor.v.size(), f) == g_floor.v.size() &&
             fread(g_floor.t.data(), 4, g_floor.t.size(), f) == g_floor.t.size() &&
             fread(g_floor.start.data(), 4, g_floor.start.size(), f) == g_floor.start.size();
        if (ok) {
            g_floor.ref.resize(g_floor.start.back());
            ok = fread(g_floor.ref.data(), 4, g_floor.ref.size(), f) == g_floor.ref.size();
        }
        for (size_t i = 0; ok && i < g_floor.t.size(); i += 4)
            ok = g_floor.t[i] < h.nv && g_floor.t[i + 1] < h.nv && g_floor.t[i + 2] < h.nv;
        for (size_t i = 0; ok && i < g_floor.ref.size(); i++) ok = g_floor.ref[i] < h.nt;
    }
    fclose(f);
    if (!ok) g_floor = Floor();
    return ok;
}
// LP1's material ray (0x00661760, called by 0x0070FB00): from 10 cm above its ground test's start (50 cm up from the
// foot) to 100 cm below its end (15 cm + down): about 60 cm above to 115 cm below the contact; the first triangle hit.
// (Our feet stand on the walk collision, which on s223's walkways is up to ~30 cm under LP1's Havok surface.)
int FloorMaterial(float x, float y, float z) {
    const Floor& F = g_floor;
    if (!F.nx) return -1;
    int gx = (int)floorf((x - F.x0) / F.cell), gz = (int)floorf((z - F.z0) / F.cell);
    if (gx < 0 || gz < 0 || gx >= (int)F.nx || gz >= (int)F.nz) return -1;
    size_t k = (size_t)gz * F.nx + gx;
    float top = y + 60.f, bot = y - 115.f, best = -1e30f;
    int mat = -1;
    for (uint32_t i = F.start[k]; i < F.start[k + 1]; i++) {
        const uint32_t* t = &F.t[(size_t)F.ref[i] * 4];
        const float* a = &F.v[(size_t)t[0] * 3]; const float* b = &F.v[(size_t)t[1] * 3]; const float* c = &F.v[(size_t)t[2] * 3];
        float d = (b[0] - a[0]) * (c[2] - a[2]) - (c[0] - a[0]) * (b[2] - a[2]);
        if (fabsf(d) < 1e-6f) continue;                        // vertical triangle: a vertical ray doesn't meet it
        float u = ((x - a[0]) * (c[2] - a[2]) - (c[0] - a[0]) * (z - a[2])) / d;
        float v = ((b[0] - a[0]) * (z - a[2]) - (x - a[0]) * (b[2] - a[2])) / d;
        if (u < -1e-4f || v < -1e-4f || u + v > 1.0001f) continue;
        float h = a[1] + u * (b[1] - a[1]) + v * (c[1] - a[1]);
        if (h <= top && h >= bot && h > best) { best = h; mat = (int)(t[3] & 0xFF); }
    }
    return mat;
}

bool PlayAt(const std::string& bank, int req, const float* p) {
    if (bank.empty() || bank == "-") return false;
    BYTE* r = BankRes(bank);
    if (!r) return false;
    Lp2LockSnap snap;
    __try { BYTE* s = *kSound; if (!s) return false; float q[4] = {p[0], p[1], p[2], 0.f}; SePlayAt(s, nullptr, r, req, -1, q, 0, 0); }
    __except (Lp2LockFault(GetExceptionCode(), snap, "lp1_unitsfx.cpp PlayAt")) { return false; }
    g_plays++;
    return true;
}
// Loop 2026-11-29: a looping LP1 request we must stop ourselves (LP1 stops it with 0x0068DBB0 (path, request, owner)):
// played with our own owner (the unit), so the stop takes only that voice
bool PlayOwned(const std::string& bank, int req, const float* p, int owner) {
    if (bank.empty() || bank == "-") return false;
    BYTE* r = BankRes(bank);
    if (!r) return false;
    Lp2LockSnap snap;
    __try { BYTE* s = *kSound; if (!s) return false; float q[4] = {p[0], p[1], p[2], 0.f}; SePlayAt(s, nullptr, r, req, owner, q, 0, 0); }
    __except (Lp2LockFault(GetExceptionCode(), snap, "lp1_unitsfx.cpp PlayOwned")) { return false; }
    g_plays++;
    return true;
}
using SeStop_t = void(__fastcall*)(BYTE* snd, void* edx, BYTE* res, int req, int owner, int flag);   // sSound::stopSe, RET 0x10
const SeStop_t SeStop = (SeStop_t)0x005776E0;
// Sound12 2026-12-02: a request with LP1's volume factor: played with our owner, then LP2's SE parameter type 5 sub 2
// (0x00577190, thiscall sSound (res, request, owner, float, byte, dB flag), RET 0x18: the voice's volume x v)
bool PlayScaled(const std::string& bank, int req, const float* p, int owner, float scale) {
    if (bank.empty() || bank == "-") return false;
    BYTE* r = BankRes(bank);
    if (!r) return false;
    using SeScale_t = void(__fastcall*)(BYTE* snd, void* edx, BYTE* res, int req, int owner, float v, int a5, int isDb);
    Lp2LockSnap snap;
    __try {
        BYTE* s = *kSound;
        if (!s) return false;
        float q[4] = {p[0], p[1], p[2], 0.f};
        SePlayAt(s, nullptr, r, req, owner, q, 0, 0);
        ((SeScale_t)0x00577190)(s, nullptr, r, req, owner, scale, 0, 0);
    } __except (Lp2LockFault(GetExceptionCode(), snap, "lp1_unitsfx.cpp PlayScaled")) { return false; }
    g_plays++;
    return true;
}
bool StopOwned(const std::string& bank, int req, int owner) {
    auto it = g_banks.find(bank);
    BYTE* r = it != g_banks.end() ? it->second.srq : nullptr;   // only a bank we still hold (no load from here)
    if (!r) return false;
    Lp2LockSnap snap;
    __try { BYTE* s = *kSound; if (!s) return false; SeStop(s, nullptr, r, req, owner, 1); }
    __except (Lp2LockFault(GetExceptionCode(), snap, "lp1_unitsfx.cpp StopOwned")) { return false; }
    return true;
}

void OnLoad(const char* stage) {
    ReleaseAll();
    g_banks.clear(); g_classes.clear();
    for (auto& m : g_material) m.clear();
    g_step = -1;
    g_akType.clear(); g_akrid.clear(); g_drop.clear(); g_unitMot.clear(); g_death.clear(); g_akLife.clear(); g_subst.clear();
    g_motSe = g_dropped = 0;
    g_dropPrefix.clear(); g_droppedPrefix = 0;   // Sound10
    g_humSe.clear(); g_amot.clear(); g_humFoot.clear(); g_humPlay.clear(); g_humSeN = g_humStarts = 0;   // Sound8 2026-11-28
    g_anchorBank.clear(); g_impactCommon.clear(); g_anchorSt.clear(); g_wireN = g_impacts = g_impactNoMat = g_unitHits = 0;
    {   // Sound9 2026-11-29
        AcquireSRWLockExclusive(&g_hkLock);
        g_havokBank.clear(); g_hkQ.clear();
        ReleaseSRWLockExclusive(&g_hkLock);
        g_hkContacts = g_hkSounded = g_hkWorld = g_hkNoMat = g_hkLogged = 0;
        g_akHit.clear(); g_akHits = 0; memset(g_akHitShape, 0, sizeof g_akHitShape);
        g_vs.clear(); g_vsMot.clear(); g_vsSe = g_vsDropped = 0; g_vsVoice.clear();
        g_vsHitBank.clear(); g_vsHitPlain = g_vsHitCrit = -1; g_vsHits = g_vsHitSe = 0;   // Sound11
        g_vsHitThrough = g_vsHitB4 = g_vsHitB5 = g_vsHitSpecial = -1;                    // Sound12
        g_vsDieBank.clear(); g_vsArmorBank.clear(); g_vsDie = g_vsDieLoop = g_vsArmor = -1; g_vsLife.clear(); g_turnUnit = nullptr;
        g_vsDieSe = g_vsArmorSe = g_reloads = g_reloadWire = 0;
    }
    g_stage = stage ? stage : "";
    g_steps = g_squadSteps = g_noMat = g_culled = g_plays = 0;
    g_lastSummary = 0;
    FILE* f = _wfopen((g_gameDir + L"\\nativePC\\lpc\\" + std::wstring(g_stage.begin(), g_stage.end()) + L"\\sound\\unitsfx.txt").c_str(), L"rb");
    if (!f) { Log("lp1 unitsfx: %s: no lpc\\%s\\sound\\unitsfx.txt (work\\lp1-port\\lp1_unitsfx.py): LP2's footsteps stay", g_stage.c_str(), g_stage.c_str()); g_stage.clear(); return; }
    char line[512];
    while (fgets(line, sizeof line, f)) {
        char a[64] = {0}, b[256] = {0}, c[64] = {0}, d[64] = {0}, e[64] = {0}, g[64] = {0}, h[64] = {0}, w[64] = {0};
        int n = 0, j = 0;
        if (sscanf_s(line, "bank %63s %255s", a, 64, b, 256) == 2) { g_banks[a].path = b; continue; }
        {   // Sound9 2026-11-29: havok <BANK> | akhit <cls> <slot> <shape 0> <parts> <flagged parts> |
            // vsclass <type> <BANK> <LP2 bank> | vmot <type> <motion> <LP1 frames> <LP2 frames> |
            // vmse <type> <motion> <frame> <request> <joint> <atpos>
            int t = 0, m = 0, x = 0, y = 0, z = 0, w2 = 0;
            AkHitRow H;
            if (sscanf_s(line, "havok %63s", a, 64) == 1) { g_havokBank = a; continue; }
            {   // Sound11; Sound12 2026-12-02: + optional through / bit 4 / bit 5 / slot 205 requests
                int r4 = -1, r5 = -1, r6 = -1, r7 = -1;
                if (sscanf_s(line, "vshit %63s %d %d %d %d %d %d", a, 64, &x, &y, &r4, &r5, &r6, &r7) >= 3) {
                    g_vsHitBank = a; g_vsHitPlain = x; g_vsHitCrit = y;
                    g_vsHitThrough = r4; g_vsHitB4 = r5; g_vsHitB5 = r6; g_vsHitSpecial = r7;
                    continue;
                }
                if (sscanf_s(line, "vsdie %63s %d %d", a, 64, &x, &y) == 3) { g_vsDieBank = a; g_vsDie = x; g_vsDieLoop = y; continue; }   // Sound12
                if (sscanf_s(line, "vsarmor %63s %d", a, 64, &x) == 2) { g_vsArmorBank = a; g_vsArmor = x; continue; }                    // Sound12
                {   // Sound12 round 2: grenade <vtable> <MT_HAVOK bank> <first req> <blast bank> <req> <req arg 1>
                    unsigned vt = 0;
                    int f1 = -1, q0 = -1, q1 = -1;
                    if (sscanf_s(line, "grenade %x %63s %d %63s %d %d", &vt, a, 64, &f1, c, 64, &q0, &q1) == 6) {
                        AcquireSRWLockExclusive(&g_grenLock);
                        g_gren.vt = vt; g_gren.havok = a; g_gren.first = f1; g_gren.boom = c; g_gren.r0 = q0; g_gren.r1 = q1;
                        ReleaseSRWLockExclusive(&g_grenLock);
                        continue;
                    }
                }
            }
            if (sscanf_s(line, "vsvoice %255s", b, 256) == 1) {
                g_vsVoice = b;
                for (auto& ch : g_vsVoice) ch = (char)tolower((unsigned char)ch);
                continue;
            }
            if (sscanf_s(line, "akhit %63s %d %d %d %d", a, 64, &H.slot, &H.r0, &H.rp, &H.rf) == 5) { g_akHit[a] = H; continue; }
            if (sscanf_s(line, "vsclass %x %63s %255s", &t, c, 64, b, 256) == 3) {
                VsCls& V = g_vs[t];
                V.se0 = c; V.lp2 = b;
                for (auto& ch : V.lp2) ch = (char)tolower((unsigned char)ch);
                continue;
            }
            if (sscanf_s(line, "vmot %x %d %d %d", &t, &m, &x, &y) == 4) { g_vs[t].frames[m] = {x, y}; continue; }
            if (sscanf_s(line, "vmse %x %d %d %d %d %d", &t, &m, &x, &y, &z, &w2) == 6) {
                g_vs[t].ev[m].push_back(MotEv{x, 0, y, z, w2});
                continue;
            }
        }
        if (sscanf_s(line, "class %63s %63s %63s %63s %63s %63s %63s", a, 64, w, 64, c, 64, d, 64, e, 64, g, 64, h, 64) == 7)
            { g_classes[a] = Klass{c, h, e}; continue; }   // class <who> se0 <A> se3 <B> foot <C>
        if (sscanf_s(line, "material %d %63s", &n, a, 64) == 2 && n >= 0 && n < 256) { g_material[n] = a; continue; }
        if (sscanf_s(line, "step %d %d", &n, &j) == 2) { g_step = n; continue; }
        if (sscanf_s(line, "anchor %63s", a, 64) == 1) { g_anchorBank = a; continue; }   // Sound8 2026-11-28
        if (sscanf_s(line, "impact %63s", a, 64) == 1) { g_impactCommon = a; continue; }  // Sound8 2026-11-28
        {   // akrid <cls> type <hex> se0 <A> se3 <B> [remap ours:lp1:frames,...]
            char t[16] = {0}, r[256] = {0};
            int k = sscanf_s(line, "akrid %63s type %15s se0 %63s se3 %63s remap %255s", a, 64, t, 16, c, 64, d, 64, r, 256);
            if (k >= 4) {
                AkClass& K = g_akrid[a];
                K.se0 = c; K.se3 = d;
                g_akType[(int)strtoul(t, nullptr, 16)] = a;
                for (char* q = r; k == 5 && *q;) {
                    int x = 0, y = 0, z = 0;
                    if (sscanf_s(q, "%d:%d:%d", &x, &y, &z) == 3) K.remap[x] = y;
                    char* comma = strchr(q, ',');
                    if (!comma) break;
                    q = comma + 1;
                }
                std::string lp2 = std::string("sound\\se\\ak\\") + c + "\\" + c;   // LP2's own class bank of that name
                for (auto& ch : lp2) ch = (char)tolower((unsigned char)ch);
                if (strcmp(a, "uAk10") == 0) lp2 = "sound\\se\\ak\\ak_2000\\ak_2000";       // ours: an LP2 uAk20 body
                if (strcmp(c, "-") != 0) g_drop.push_back(lp2);
                continue;
            }
            {   // death <cls> <slot> <dying> <dead>; subst <lp2 path> <req> <bank1|-> <req1> <bank2|-> <req2>
                Death D;
                if (sscanf_s(line, "death %63s %d %d %d", a, 64, &D.slot, &D.dying, &D.dead) == 4) { D.extra = g_death[a].extra; g_death[a] = D; continue; }
                {   // Sound8 2026-11-28: dsfx <cls> <slot> <req> ... (played with the dying request); drop <LP2 bank path>
                    int sl[4] = {0}, rq[4] = {0};
                    int k2 = sscanf_s(line, "dsfx %63s %d %d %d %d %d %d %d %d", a, 64, &sl[0], &rq[0], &sl[1], &rq[1], &sl[2], &rq[2], &sl[3], &rq[3]);
                    if (k2 >= 3) { for (int i = 0; i < (k2 - 1) / 2; i++) g_death[a].extra.push_back({sl[i], rq[i]}); continue; }
                    char dp[128] = {0};
                    if (sscanf_s(line, "dropprefix %127s", dp, 128) == 1) {   // Sound10 2026-11-29 (before "drop": its
                        std::string x = dp;                                      // pattern matches "dropprefix" too)
                        for (auto& ch : x) ch = (char)tolower((unsigned char)ch);
                        g_dropPrefix.push_back(x);
                        continue;
                    }
                    if (sscanf_s(line, "drop %127s", dp, 128) == 1) { std::string x = dp; for (auto& ch : x) ch = (char)tolower((unsigned char)ch); g_drop.push_back(x); continue; }
                }
                Subst S{};
                char p2[128] = {0}, x[64] = {0}, y[64] = {0};
                if (sscanf_s(line, "subst %127s %d %63s %d %63s %d", p2, 128, &S.req, x, 64, &S.r1, y, 64, &S.r2) == 6) {
                    S.lp2 = p2; S.b1 = x; S.b2 = y;
                    for (auto& ch : S.lp2) ch = (char)tolower((unsigned char)ch);
                    g_subst.push_back(S);
                    continue;
                }
            }
            {   // Sound8 2026-11-28: hmse <bank> <index> <frames> <frame> <slot> <req> <joint> <atpos>; amot <who> ...
                int bk = 0, ix = 0, fs = 0;
                HumEv h{};
                {   // Sound12 round 3
                    int fm = 0, ff = 0, fn = 0;
                    float rs = 0;
                    if (sscanf_s(line, "hfoot %d %d %d", &fm, &ff, &fn) == 3) { g_humFoot[fm].push_back({ff, fn}); continue; }
                    if (sscanf_s(line, "runspeed %f", &rs) == 1) { g_runSpeed = rs; continue; }
                }
                if (sscanf_s(line, "hmse %d %d %d %d %d %d %d %d", &bk, &ix, &fs, &h.frame, &h.slot, &h.req, &h.joint, &h.atpos) == 8) {
                    HumMot& M = g_humSe[(bk << 8) | ix];
                    M.frames = fs;
                    M.ev.push_back(h);
                    continue;
                }
                AmRule R{};
                char w[8] = {0};
                int lp1 = 0, st = 0;
                if (sscanf_s(line, "amot %7s %d %d %d %d %d %d", w, 8, &R.mode, &R.step, &R.sub, &R.lp2, &lp1, &st) == 7) {
                    R.who = w[0]; R.lp1 = lp1; R.start = (float)st;
                    g_amot.push_back(R);
                    continue;
                }
            }
            MotEv m{};
            int mot = 0;
            if (sscanf_s(line, "mse %63s %d %d %d %d %d %d", a, 64, &mot, &m.frame, &m.slot, &m.req, &m.joint, &m.atpos) == 7)
                { g_akrid[a].ev[mot].push_back(m); continue; }
        }
    }
    fclose(f);
    bool fl = LoadFloor(g_stage);
    int mats = 0;
    for (auto& m : g_material) mats += !m.empty();
    size_t nev = 0;
    for (auto& kv : g_akrid) for (auto& m : kv.second.ev) nev += m.second.size();
    Log("lp1 unitsfx: %s: %zu banks, %zu classes, %d materials, step request %d, floor %s (%zu triangles), %zu Akrid classes "
        "(%zu motion SEs), %zu LP2 banks replaced", g_stage.c_str(), g_banks.size(), g_classes.size(), mats, g_step,
        fl ? "ok" : "MISSING", g_floor.t.size() / 4, g_akrid.size(), nev, g_drop.size());
    for (const std::string& d : g_dropPrefix) Log("lp1 unitsfx: %s: LP2 banks under %s dropped (LP1's own play instead)", g_stage.c_str(), d.c_str());   // Sound10
    Log("lp1 unitsfx: %s: human action sounds: %zu LP1 motions with SE events, %zu act rules", g_stage.c_str(), g_humSe.size(), g_amot.size());
    size_t vev = 0;
    for (auto& kv : g_vs) for (auto& m : kv.second.ev) vev += m.second.size();
    Log("lp1 unitsfx: %s: debris contacts %s, Akrid part hits %zu classes, VS motion SEs %zu classes (%zu events)",   // Sound9
        g_stage.c_str(), g_havokBank.empty() ? "-" : g_havokBank.c_str(), g_akHit.size(), g_vs.size(), vev);
}
void WireStop(u8* human, HumPlay& H, const char* why);   // below (Loop)
void OnUnload(const char*) {
    for (auto& kv : g_humPlay) WireStop(kv.first, kv.second, "stage unload");   // Loop 2026-11-29: before the banks go
    for (auto& kv : g_vsLife)   // Sound12: a VS death loop (VS_COMMON 0x53) still held
        if (kv.second.loopUntil > 0) {
            if (BYTE* r = BankRes(g_vsDieBank)) Lp1SoundLoopHold(r, g_vsDieLoop, (int)(intptr_t)kv.first, false);
            StopOwned(g_vsDieBank, g_vsDieLoop, (int)(intptr_t)kv.first);
            kv.second.loopUntil = 0;
        }
    g_vsLife.clear();
    Lp1SoundLoopStopAll("stage unload");   // Loop 2026-11-29: any looping voice of our banks (old data, other modules)
    for (auto& h : g_held) if (!h.until) h.until = GetTickCount64() + 15000;   // Board3: after the stage's voices
    g_heldThisStage = false;
    if (!g_humMot.empty()) {
        std::string a[2];
        for (auto& kv : g_humMot) {
            char b[32];
            _snprintf_s(b, _TRUNCATE, " %X:%u", kv.first.second, kv.second);
            a[kv.first.first] += b;
        }
        Log("lp1 unitsfx: motions (LP2 number:starts) you:%s", a[0].c_str());
        Log("lp1 unitsfx: motions (LP2 number:starts) squad:%s", a[1].c_str());
        g_humMot.clear(); g_humLast.clear();
    }
    ReleaseAll();
    g_banks.clear(); g_classes.clear(); g_stage.clear(); g_floor = Floor();
    g_akType.clear(); g_akrid.clear(); g_drop.clear(); g_unitMot.clear(); g_death.clear(); g_akLife.clear(); g_subst.clear();
    if (!g_humActs.empty()) {   // Sound8 2026-11-28: census of the act / motion changes of you and the squad
        std::string a;
        for (auto& kv : g_humActs) { char b[64]; _snprintf_s(b, _TRUNCATE, " [%s]:%u", kv.first.c_str(), kv.second); a += b; }
        Log("lp1 unitsfx: human acts (who mode step sub LP2motion -> LP1motion):%s", a.c_str());
        g_humActs.clear();
    }
    Log("lp1 unitsfx: human action sounds: %u LP1 motions started, %u SE requests; grapple wire %u; bullet hits %u (%u without an LP1 material), on units %u",
        g_humStarts, g_humSeN, g_wireN, g_impacts, g_impactNoMat, g_unitHits);
    Log("lp1 unitsfx: foot plants of LP1 motions %u, your run steps (+2) %u", g_humFootSe, g_runSteps);   // Sound12 round 3
    g_humFootSe = g_runSteps = 0;
    Log("lp1 unitsfx: anchor hits (material request 6) %u, %u without an LP1 material within 50 cm", g_anchorHits, g_anchorNoMat);   // Sound10
    g_anchorHits = g_anchorNoMat = 0;
    Log("lp1 unitsfx: human hits HM_COMMON_00 %u (%u hits LP1's rule leaves silent), heal starts %u", g_humHits, g_humHitNone, g_healSe);   // Sound11
    g_humHits = g_humHitNone = g_humHitLogged = g_healSe = 0;
    g_humSe.clear(); g_amot.clear(); g_humFoot.clear(); g_humPlay.clear(); g_anchorBank.clear(); g_impactCommon.clear(); g_anchorSt.clear();
    Log("lp1 unitsfx: VS steps %u, Akrid deaths %u, LP2 requests replaced %u", g_vsSteps, g_deaths, g_substN);
    Log("lp1 unitsfx: debris contacts %u (%u sounded, %u on the ground, %u without an LP1 material); Akrid part hits %u "
        "(shape 0: %u, parts: %u, flagged parts: %u); VS motion SEs %u, LP2 VS motion SEs dropped %u",   // Sound9
        g_hkContacts, g_hkSounded, g_hkWorld, g_hkNoMat, g_akHits, g_akHitShape[0], g_akHitShape[1], g_akHitShape[2], g_vsSe, g_vsDropped);
    AcquireSRWLockExclusive(&g_hkLock);
    g_havokBank.clear(); g_hkQ.clear();
    ReleaseSRWLockExclusive(&g_hkLock);
    g_akHit.clear(); g_vs.clear(); g_vsMot.clear(); g_vsVoice.clear();
    Log("lp1 unitsfx: VS hits %u, LP1 VS_COMMON hit SEs %u", g_vsHits, g_vsHitSe);   // Sound11
    Log("lp1 unitsfx: VS deaths sounded %u, VS armour hits (VS_COMMON 0x59) %u; reloads %u (%u on the wire)",   // Sound12
        g_vsDieSe, g_vsArmorSe, g_reloads, g_reloadWire);
    g_vsHitBank.clear(); g_vsHits = g_vsHitSe = 0;
    g_vsDieBank.clear(); g_vsArmorBank.clear(); g_vsDieSe = g_vsArmorSe = g_reloads = g_reloadWire = 0;
    Log("lp1 unitsfx: grenade contacts %u (first %u, later %u sounded), blasts %u", g_grenContacts, g_grenFirstSe, g_grenBounceSe, g_grenBlasts);   // Sound12
    AcquireSRWLockExclusive(&g_grenLock);
    g_gren = GrenadeRow(); g_grenFirst.clear();
    ReleaseSRWLockExclusive(&g_grenLock);
    g_grenContacts = g_grenFirstSe = g_grenBounceSe = g_grenBlasts = 0;
    g_deaths = g_substN = 0;
    g_vsSteps = 0;
    Log("lp1 unitsfx: unloaded (%u steps, %u squad, %u without a material, %u culled, %u SE requests; %u Akrid motion SEs, %u LP2 SEs dropped)",
        g_steps, g_squadSteps, g_noMat, g_culled, g_plays, g_motSe, g_dropped);
    Log("lp1 unitsfx: LP2 player / human bank requests dropped %u (dropprefix rows)", g_droppedPrefix);   // Sound10
    g_dropPrefix.clear(); g_droppedPrefix = 0;
}
u8* Ptr(DWORD a) { u8* p = nullptr; Rd((void*)a, &p); return p; }
template <class F> void EachUnit(F f) {   // sPlanetUnit move lines (as lp1_objsfx.cpp)
    u8* su = Ptr(0x018D0CD0);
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
bool JointPos(u8* u, int id, float out[3]) {   // LP1 0x006A1BD0 by joint id -> LP2 +0x258 id map, +0x254 joints (0x90)
    u8* remap = nullptr; u8* J = nullptr; u8 idx = 0xFF;
    if (!Rd(u + 0x258, &remap) || !Rd(u + 0x254, &J) || !remap || !J || !Rd(remap + (id & 0xFF), &idx) || idx == 0xFF) return false;
    return Rd(J + idx * 0x90 + 0x80, &out[0]) && Rd(J + idx * 0x90 + 0x84, &out[1]) && Rd(J + idx * 0x90 + 0x88, &out[2]);
}
// One unit's layer-0 motion (+0x2A4 number, +0x2B8 frame): every LP1 event whose frame it passed since the last update
bool LifeOf(u8* u, float* out) {   // 0x009B6F80 (as lp1_squad.cpp's GetLife), thiscall, float
    using GetLife_t = float(__thiscall*)(u8*);
    Lp2LockSnap snap;
    __try { *out = ((GetLife_t)0x009B6F80)(u); return true; }
    __except (Lp2LockFault(GetExceptionCode(), snap, "lp1_unitsfx.cpp LifeOf")) { return false; }
}
bool g_firstSight = true;   // [LP1Test] AkridFirstSight
void MotionSe(u8* u, const AkClass& K) {
    unsigned short mot = 0xFFFF; float fr = 0.f;
    if (!Rd(u + 0x2A4, &mot) || !Rd(u + 0x2B8, &fr) || (mot >> 8) != 0) return;   // bank 0 only (the class's own list)
    UnitMot& st = g_unitMot[u];
    st.seen = g_tick;
    int m = mot;
    auto rm = K.remap.find(m);
    int lp1 = rm != K.remap.end() ? rm->second : m;
    float from = st.mot == m ? st.frame : -1.f;
    // Sound14 2026-12-22: a unit first seen deep in a motion (or a motion started deep in) doesn't fire the events it
    // never passed: LP1 only fires on the frame (s104's nests played AK_0D00 4 + 5 at once per tour, LP1 never)
    if (st.mot != m && g_firstSight && fr > 6.f) from = fr - 1.f;
    bool wrap = st.mot == m && fr + 0.5f < st.frame;
    st.mot = m; st.frame = fr;
    auto it = K.ev.find(lp1);
    if (it == K.ev.end()) return;
    float p0[3];
    if (!Rd(u + 0x30, &p0[0]) || !Rd(u + 0x34, &p0[1]) || !Rd(u + 0x38, &p0[2])) return;
    for (const MotEv& e : it->second) {
        float f = (float)e.frame;
        bool hit = wrap ? (f > from || f <= fr) : (f > from && f <= fr);
        if (!hit) continue;
        float p[3] = {p0[0], p0[1], p0[2]};
        float j[3];
        if (JointPos(u, e.joint, j) && fabsf(j[0] - p0[0]) + fabsf(j[1] - p0[1]) + fabsf(j[2] - p0[2]) < 6000.f)
            { p[0] = j[0]; p[1] = j[1]; p[2] = j[2]; }
        static const std::string none;
        const std::string& bank = e.slot == 0 ? K.se0 : e.slot == 3 ? K.se3 : none;
        if (PlayAt(bank, e.req, p)) g_motSe++;
    }
}

// ---------------------------------------------------------------- Sound8 2026-11-28: the grapple wire (WP_0000)
// LP1: the anchor uWp00 (every human's hand slot 6) plays its slot-0 bank WP_0000 from its own acts (mode 0 handler
// 0x0084C770): step 1 (0x0084B700) / 2 (0x0084BEE0) the shot, request 0 at the anchor; steps 3 / 4 (0x00848D00), 5
// (0x00848D70), 6 (0x008496E0) it sticks, request 10 attached; the human's pull act (0, 0x25) (0x0083EEF0) plays
// WP_0000 13 when the pull starts (motion 0x9B -> 0x9C) and 14 when it arrives (0x9D); uHuman::vfunc_265 0x00835E60
// plays 12 when the anchor comes back while it was out (ours: the anchor's step 8, its return). LP2's uWp00 is a port
// with the same steps; LP2's pull (0, 0x25) uHuman::vfunc_373 0x00C5C4C0 plays 0x4B (= LP1 0x9C, also at speed x 2)
// and 0x4C (= 0x9D).
// Loop 2026-11-29: WP_0000 14 is a looping wave (LP1 loop points 128..22273, the wire's reel). LP1 plays it attached
// with the human as owner (0x0068D830) and stops it (0x0068DBB0(path, 14, human)) in every act that leaves the wire:
// the anchor coming back (uHuman::vfunc_265 0x00835E60), vfunc_364 0x00834310, vfunc_453 0x00833060, vfunc_458
// 0x008406A0, 0x00832BF0, 0x00834230. Ours played it with no owner and never stopped it: one more reel loop for ever
// after every pull (Chris: looping audio while grappling, M0). Now it plays with the human as owner, is held while the
// human stays in the pull act (0, 0x25), and is stopped when the human leaves that act, leaves the unit lines, or the
// stage goes (WireStop).
void WireStop(u8* human, HumPlay& H, const char* why) {
    if (!H.wire) return;
    H.wire = false;
    auto it = g_banks.find(g_anchorBank);
    if (it != g_banks.end() && it->second.srq) Lp1SoundLoopHold(it->second.srq, 14, (int)(uintptr_t)human, false);
    StopOwned(g_anchorBank, 14, (int)(uintptr_t)human);
    char k[48];
    _snprintf_s(k, _TRUNCATE, "wire 14 stop (%s)", why);
    if (g_humActs.size() < 400 || g_humActs.count(k)) g_humActs[k]++;
}
void AnchorFrame(u8* human, HumPlay& H, char who, int mode, int step, int mot, bool motChanged) {
    if (g_anchorBank.empty()) return;
    float hp[3];
    if (!Rd(human + 0x30, &hp[0]) || !Rd(human + 0x34, &hp[1]) || !Rd(human + 0x38, &hp[2])) return;
    if (H.wire && !(mode == 0 && step == 0x25)) WireStop(human, H, "act left");
    if (motChanged && mode == 0 && step == 0x25 && mot == 0x4B) {
        float q[3] = {hp[0], hp[1] + 120.f, hp[2]};
        if (PlayAt(g_anchorBank, 13, q)) g_wireN++;
    }
    if (motChanged && mode == 0 && step == 0x25 && mot == 0x4C && !H.wire) {
        float q[3] = {hp[0], hp[1] + 120.f, hp[2]};
        if (PlayOwned(g_anchorBank, 14, q, (int)(uintptr_t)human)) {
            g_wireN++;
            H.wire = true;
            auto it = g_banks.find(g_anchorBank);
            if (it != g_banks.end() && it->second.srq) Lp1SoundLoopHold(it->second.srq, 14, (int)(uintptr_t)human, true);
        }
    }
    u8* w = nullptr;
    if (!Rd(human + 0x16A0, &w) || !w) return;
    u8 wm = 0xFF, ws = 0xFF;
    if (!Rd(w + 0x19, &wm) || !Rd(w + 0x1A, &ws)) return;
    AnchorSt& A = g_anchorSt[w];
    A.seen = g_tick;
    int cur = wm == 0 ? ws : -1;
    if (cur == A.step) return;
    int prev = A.step;
    A.step = cur;
    if (prev == -2) return;                                  // first look at this anchor
    float p[3];
    if (!Rd(w + 0x30, &p[0]) || !Rd(w + 0x34, &p[1]) || !Rd(w + 0x38, &p[2])) return;
    int req = -1;
    if (cur == 1 || cur == 2 || cur == 11) req = (prev == 1 && cur == 2) ? -1 : 0;   // one shot (1 goes on to 2 in flight;
                                                         // 11 = LP2's scripted shot, uHuman::vfunc_502: the squad's grapple)
    else if (cur >= 3 && cur <= 6) req = 10;
    else if (cur == 8 && prev >= 1 && prev <= 6) req = 12;
    char k[48];
    _snprintf_s(k, _TRUNCATE, "%c anchor %d -> %d (WP_0000 %d)", who, prev, cur, req);
    if (g_humActs.size() < 400 || g_humActs.count(k)) g_humActs[k]++;
    // Sound10 2026-11-29 (m01-AU07: LP1's MT_GLASS 6 in s223 is the anchor hitting the glass hatch; LP1's MT_METAL 6 x
    // ~9 per tour are anchor hits too): LP1's anchor sticking (uWp00 0x0084A600) finds the surface's material with a ray
    // +-50 cm along the shot (0x007024A0) and plays 0x0068E930(material, 0x600, 0.8, anchor): the stage's material bank
    // request 6 at the anchor (21 cm back from the hit), just before WP_0000 10. Ours: the LP1 triangle nearest to the
    // anchor (floormat.bin, within 50 cm) when it sticks after its flight.
    if (cur >= 3 && cur <= 6 && (prev == 1 || prev == 2 || prev == 11)) {
        int mat = NearMaterial(p, 50.f);
        if (mat >= 0 && mat < 256 && !g_material[mat].empty() && PlayAt(g_material[mat], 6, p)) g_anchorHits++;
        else g_anchorNoMat++;
    }
    if (req >= 0 && PlayAt(g_anchorBank, req, p)) g_wireN++;
}

// ---------------------------------------------------------------- Sound8 2026-11-28: bullet impacts by LP1's floor material
// LP1 uShellEffect00::vfunc_42 0x00908880 (a shell hits the scene) / vfunc_43 0x00908D70 plays WP_COMMON_00 0 at the hit
// and 0x0068E8B0(material, 0): the stage's material bank (table 0x00CD31B0) request 6 at the hit, the material from the
// Havok triangle the shell's ray hit. LP2's uShell00::vfunc_94 0x00DEC8A0 plays its own material bank (sPlanet2Sound
// +0x41A44[material], 0x00834DD0 thiscall (kind, request, owner, pos), RET 0x10; requests 10 / 0xF) and its common kind
// 0x43 (0x19 .. 0x1C), kind 9 for water. On LP1 stages ours plays LP1's instead: the LP1 triangle nearest to the hit
// (floormat.bin, within 40 cm) -> its material's bank request 6, and WP_COMMON_00 0 (LP1's ricochet, once per hit).
using MatSe_t = void(__fastcall*)(BYTE* snd, void* edx, unsigned kind, int req, void* owner, const float* pos);
MatSe_t oMatSe = nullptr;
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
// LP1 uShellEffect00::vfunc_43 0x00908D70 (a shell hits a unit) plays WP_COMMON_00 0 there as well; LP2's
// uShell00::vfunc_93 0x00DEB4B0 (thiscall pos, dir, unit, material; RET 0x10) plays nothing but water
using ShellHitUnit_t = void(__fastcall*)(u8* self, void* edx, float* pos, float* dir, int unit, unsigned mat);
ShellHitUnit_t oShellHitUnit = nullptr;
void __fastcall hkShellHitUnit(u8* self, void* edx, float* pos, float* dir, int unit, unsigned mat) {
    oShellHitUnit(self, edx, pos, dir, unit, mat);
    if (!g_on || g_stage.empty() || g_impactCommon.empty() || !pos) return;
    float q[3];
    if (Rd(pos, &q[0]) && Rd(pos + 1, &q[1]) && Rd(pos + 2, &q[2]) && PlayAt(g_impactCommon, 0, q)) g_unitHits++;
}
void __fastcall hkMatSe(BYTE* snd, void* edx, unsigned kind, int req, void* owner, const float* pos) {
    uintptr_t ra = (uintptr_t)_ReturnAddress();
    if (g_on && !g_stage.empty() && g_floor.nx && ra >= 0x00DEC8A0 && ra < 0x00DEDFBD && kind != 9) {
        if (kind == 0x43) return;   // LP2's common hit sound: LP1's WP_COMMON_00 0 plays with the material below
        float q[3];
        if (!pos || !Rd(pos, &q[0]) || !Rd(pos + 1, &q[1]) || !Rd(pos + 2, &q[2])) return;
        int mat = NearMaterial(q, 40.f);
        g_impacts++;
        if (!g_impactCommon.empty()) PlayAt(g_impactCommon, 0, q);
        if (mat >= 0 && mat < 256 && !g_material[mat].empty()) PlayAt(g_material[mat], 6, q);
        else if (++g_impactNoMat <= 8) Log("lp1 unitsfx: bullet hit at %.0f %.0f %.0f: no LP1 material within 40 cm (%d)", q[0], q[1], q[2], mat);
        return;
    }
    oMatSe(snd, edx, kind, req, owner, pos);
}


// ---------------------------------------------------------------- Sound8 2026-11-28: human action sounds
// LP1 plays a human's action sounds from the motion it runs (playMotionSe 0x0068DDF0, as for Akrid); ours runs LP2's
// motions, so the LP1 motion of each action comes from LP1's act code (rules from lp1_unitsfx.py HUMAN_RULES; the
// squad's mode-2 acts play the same bank-3 numbers in LP2's port; the leader's LP1 gestures (lp1_leadermot.cpp) play
// LP1's own motions on bank 0xE). We run that LP1 motion's frames on our clock (30 per second of game time) from the
// moment the action starts and play its SE events at LP1's frames, at the event's joint.
bool HumJoint(u8* u, int lp1Joint, float out[3]) {   // LP1 human joint id -> LP2's (lp1_char.py CORE: 0 -> 0, n -> n + 1)
    return JointPos(u, lp1Joint == 0 ? 0 : lp1Joint + 1, out);
}
const Klass* HumKlass(u8* u, char* who) {
    DWORD vt = 0;
    Rd(u, &vt);
    auto it = g_classes.end();
    // Sound11 2026-11-30: + any uHm22 (vtable 0x014E2B38, LP2's player class): the camera's unit (Lp1MissionPlayer) is not
    // yours while you are dead (mode 4 acts went unsounded), and in co-op every player is Wayne on LP1 stages
    if ((void*)u == Lp1MissionPlayer() || vt == 0x014E2B38) { it = g_classes.find("player"); *who = 'P'; }
    else if (IsSquadVt(vt)) { it = g_classes.find("uHm41"); *who = 'S'; }
    return it != g_classes.end() ? &it->second : nullptr;
}
void HumBegin(u8* u, HumPlay& H, int lp1, float start, bool real, double now) {
    if (H.lp1 == lp1) return;   // that LP1 motion still runs: LP1 never restarts a running act (vfunc_71 0x0070D4F0)
    if (g_humSe.find(lp1) == g_humSe.end() && g_humFoot.find(lp1) == g_humFoot.end()) return;   // no SE events in it: an LP1 motion with sounds goes on (the drop's 0x318)
    H.lp1 = lp1; H.frame = start; H.prev = start - 0.5f; H.real = real; H.at = now;
    g_humStarts++;
}
void HumFire(u8* u, const Klass& K, HumPlay& H) {
    static const HumMot kNoSe{};
    auto it0 = g_humSe.find(H.lp1);
    auto fe = g_humFoot.find(H.lp1);   // Sound12 round 3: a motion may have foot plants only
    if (it0 == g_humSe.end() && fe == g_humFoot.end()) { H.lp1 = -1; return; }
    const HumMot& M = it0 != g_humSe.end() ? it0->second : kNoSe;
    int frames = M.frames;
    if (fe != g_humFoot.end()) for (const FootEv& f : fe->second) if (f.frame + 1 > frames) frames = f.frame + 1;
    float p0[3];
    if (!Rd(u + 0x30, &p0[0]) || !Rd(u + 0x34, &p0[1]) || !Rd(u + 0x38, &p0[2])) return;
    for (const HumEv& e : M.ev) {
        float f = (float)e.frame;
        if (!(f > H.prev && f <= H.frame)) continue;
        float p[3] = {p0[0], p0[1] + 100.f, p0[2]}, j[3];
        if (HumJoint(u, e.joint, j) && fabsf(j[0] - p0[0]) + fabsf(j[1] - p0[1]) + fabsf(j[2] - p0[2]) < 1000.f)
            { p[0] = j[0]; p[1] = j[1]; p[2] = j[2]; }
        const std::string& bank = e.slot == 0 ? K.se0 : K.se3;
        if (e.slot != 0 && e.slot != 3) continue;
        if (PlayAt(bank, e.req, p)) g_humSeN++;
    }
    // Sound12 round 3: LP1's foot plants in this motion (measured: the step after a turn-in-place stop / a landing)
    if (fe != g_humFoot.end())
        for (const FootEv& f : fe->second) {
            float fr = (float)f.frame;
            if (!(fr > H.prev && fr <= H.frame)) continue;
            float q[3] = {p0[0], p0[1], p0[2]};
            PlayAt(K.foot, f.n, q);
            int mat = FloorMaterial(q[0], q[1], q[2]);
            if (mat >= 0 && !g_material[mat].empty()) PlayAt(g_material[mat], 0x10 + f.n, q);
            g_humFootSe++;
        }
    H.prev = H.frame;
    if (H.frame >= (float)frames) H.lp1 = -1;     // the LP1 motion is over
}
// a rule with an LP2 motion fires when that motion starts inside the act; one without (-1) when the act starts.
// Sound11 2026-11-30: step -1 = any step of that mode (LP2's damage / death motions 0x3NN are its own per reaction, while
// LP2 renumbered the steps: its mode-3 case 5 runs LP1's step 4 ...; such rules always name an LP2 motion)
int HumRule(char who, int mode, int step, int sub, int mot, bool actChanged, bool motChanged, float* start) {
    int best = -1;
    for (const AmRule& r : g_amot) {
        if (r.mode != mode || (r.step >= 0 && r.step != step) || (r.who != 'H' && r.who != who) || (r.sub >= 0 && r.sub != sub)) continue;
        if (r.step < 0 && r.lp2 < 0) continue;
        if (r.lp2 >= 0 && r.lp2 == mot && motChanged) { *start = r.start; return r.lp1; }
        if (r.lp2 < 0 && actChanged) { *start = r.start; best = r.lp1; }
    }
    return best;
}
void HumanFrame(double now, float dt) {
    g_humNow = now;
    if (g_humSe.empty()) return;
    EachUnit([&](u8* u) {
        char who = 0;
        const Klass* K = HumKlass(u, &who);
        if (!K) return;
        u8 rno[3] = {0, 0, 0};
        unsigned short mot = 0xFFFF;
        float fr = 0.f;
        if (!Rd(u + 0x19, &rno[0]) || !Rd(u + 0x1A, &rno[1]) || !Rd(u + 0x1B, &rno[2]) || !Rd(u + 0x2A4, &mot)) return;
        Rd(u + 0x2B8, &fr);
        HumPlay& H = g_humPlay[u];
        H.seen = g_tick;
        {   // Sound12 round 3: horizontal speed; your character's decides LP1's run variant of the footsteps
            float x = 0, z = 0;
            if (Rd(u + 0x30, &x) && Rd(u + 0x38, &z)) {
                double dt = now - H.st;
                if (H.st > 0 && dt > 0.001 && dt < 0.5) {
                    float v = sqrtf((x - H.sx) * (x - H.sx) + (z - H.sz) * (z - H.sz)) / (float)dt;
                    if (v > 2000.f) v = H.speed;   // a teleport
                    H.speed += (v - H.speed) * 0.3f;
                }
                H.sx = x; H.sz = z; H.st = now;
                if (who == 'P') InterlockedExchange(&g_playerRunning, H.speed >= g_runSpeed ? 1 : 0);
            }
        }
        bool act = H.mode != rno[0] || H.step != rno[1], sub = act || H.sub != rno[2], mc = H.mot != (int)mot;
        if (sub || mc) {
            int lp1 = -1;
            float start = 0.f;
            bool real = false;
            if ((mot >> 8) == 0xE && who == 'S') { lp1 = (mot & 0xFF) == 4 ? 4 : 0x300 | (mot & 0xFF); real = true; }   // the leader's LP1 bank
            else if ((mot >> 8) == 3 && who == 'S' && mc && rno[0] == 2) lp1 = mot;      // mode-2 port: LP1's numbers
                                                     // (Sound11: mode 2 only; bank 3 in modes 3 / 4 = LP2's damage motions)
            else lp1 = HumRule(who, rno[0], rno[1], rno[2], mot, act, mc, &start);
            // LP1's stand (0, 0) uHuman::vfunc_330 0x0082F220, local player only: when the turn in place (layer-0 motion 1 /
            // 2) stops or turns back, 0xB0 / 0xB1 (the stop). LP2's stand 0x00C41DF0 has no stop motion; its turns in
            // place are 0x103 / 0x104 (lp1_motmatch.py: the turn pair, side by pose too close to call). Ours: you, in
            // (0, 0), leaving 0x104 -> 0xB0, 0x103 -> 0xB1 (the side from the s104 tour: LP1 5 x 0xB0 / 1 x 0xB1, ours
            // 6 x 0x104 / 0 x 0x103).
            if (lp1 < 0 && who == 'P' && rno[0] == 0 && rno[1] == 0 && mc && (H.mot == 0x103 || H.mot == 0x104) && mot != 0x103 && mot != 0x104)
                lp1 = H.mot == 0x104 ? 0xB0 : 0xB1;
            char k[48];
            _snprintf_s(k, _TRUNCATE, "%c %d %X %d %X -> %X", who, rno[0], rno[1], rno[2], mot, lp1 < 0 ? 0xFFFF : lp1);
            if (g_humActs.size() < 400 || g_humActs.count(k)) g_humActs[k]++;
            if (g_actLog && who == 'P') Log("lp1 unitsfx: act %s (frame %.1f)", k, fr);   // Sound12 ([LP1Test] ActLog)
            if (lp1 >= 0) HumBegin(u, H, lp1, real ? fr : start, real, now);
            H.mode = rno[0]; H.step = rno[1]; H.sub = rno[2]; H.mot = mot;
        }
        AnchorFrame(u, H, who, rno[0], rno[1], mot, mc);   // Sound8: the grapple wire (Loop: + its reel loop's stop)
        if (H.dropping) {   // LP1: 0x318, then the fall (0, 0xA): 0x13 and on the floor 0x14 (s223 h22: all soft, LP1 tour)
            float y = 0;
            Rd(u + 0x34, &y);
            if (H.dropY - y > 200.f && fabsf(y - H.lastY) < 0.5f) {
                H.dropping = false;
                char k[48];
                _snprintf_s(k, _TRUNCATE, "S drop landing -> 14");
                g_humActs[k]++;
                HumBegin(u, H, 0x14, 0.f, false, now);
            } else if (now - H.at > 8.0) H.dropping = false;
            H.lastY = y;
        }
        if (H.lp1 < 0) return;
        // Sound11 2026-11-30: a motion played backwards (the leader's / members' 0x15 hold: 0x31C between frames 28 and 18
        // at -0.2 speed, lp1_leadermot) only moves the frame back; LP1's event bits fire on a turn-on going forwards, so
        // nothing plays then (was: every reversal re-fired 0x31C's frame-7 / 10 events: HM_4100 43 / 47 x2-3 LP1's).
        // A jump back of more than 5 frames is a new start / a loop.
        if (H.real) {
            if ((mot >> 8) != 0xE) { H.lp1 = -1; return; }
            H.frame = fr;
            if (fr + 0.5f < H.prev) { if (H.prev - fr <= 5.f) { H.prev = fr; return; } H.prev = -0.5f; }
        }
        else H.frame += dt * 30.f;
        HumFire(u, *K, H);
    });
    for (auto it = g_humPlay.begin(); it != g_humPlay.end();) {
        if (it->second.seen == g_tick) { ++it; continue; }
        WireStop(it->first, it->second, "unit gone");   // Loop 2026-11-29 (the stop names only our owner value)
        it = g_humPlay.erase(it);
    }
    for (auto it = g_anchorSt.begin(); it != g_anchorSt.end();) it = it->second.seen == g_tick ? std::next(it) : g_anchorSt.erase(it);
}

// ---------------------------------------------------------------- Sound11 2026-11-30: a human hit (HM_COMMON_00 0 / 1 / 5 / 6)
// LP1 uCharacter::vfunc_186 0x00701360 (a hit lands on a unit) calls slot 168 (hit, attacker); for humans that is
// uHuman::vfunc_168 0x00842330: with hit +0x94 == 1 and its node (+0x90; point +0x20, attribute flags +0x50), slot 3
// (HM_COMMON_00) at the hit point (0x0068D550, owner the human): request 5 / 6 (flags & 0xB00) when the attacker is a
// uCharacter of category +0xB85 == 3 (an Akrid), else 0 (flags & 1), 1 (flags & 0x10), 0 when the human's +0xD90 bit
// 5 is set, else nothing. LP2's twin caller 0x009B6930 (same guards; hit +0x184 / node +0x180, the node's words at the
// same offsets but LP1's +0x50 attribute = LP2's +0x58, as in the VS twins below) calls slot 184 uHuman::vfunc_184 0x00C53070 (thiscall hit, attacker; RET 8), which plays LP2's own
// HM_COMMON (dropped on LP1 stages, Sound10). Hooked: after it, LP1's request by LP1's rule (Akrid = type word >> 24
// == 3; the +0xD90 bit-5 case is left out: its LP2 field is unknown).
using HumHit_t = void(__fastcall*)(u8* self, void* edx, u8* hit, u8* att);
HumHit_t oHumHit = nullptr;
void __fastcall hkHumHit(u8* self, void* edx, u8* hit, u8* att) {
    oHumHit(self, edx, hit, att);
    if (!g_on || g_stage.empty() || !self || !hit || !att) return;
    char who = 0;
    const Klass* K = HumKlass(self, &who);
    if (!K || K->se3.empty() || K->se3 == "-") return;
    int st = 0;
    u8* node = nullptr;
    float p[3];
    uint32_t f = 0;
    DWORD at = 0;
    if (!Rd(hit + 0x184, &st) || st != 1 || !Rd(hit + 0x180, &node) || !node || !Rd(node + 0x20, &p[0]) || !Rd(node + 0x24, &p[1]) ||
        !Rd(node + 0x28, &p[2]) || !Rd(node + 0x58, &f) || !Rd(att + 0x1C, &at)) return;
    uint32_t f50 = 0;
    Rd(node + 0x50, &f50);
    // an attack volume / shell (type 05xxxxxx, e.g. uShellEffectA3 of a uAk09 bite or uAk10's stomp) counts as its owner
    // (LP2 +0xCFC, as LP2's own vfunc_184 reads it): LP1's tour gives the Akrid's 5 there (s223: 5 x3)
    DWORD ot = at;
    u8* own = nullptr;
    if ((at >> 24) == 5 && Rd(att + 0xCFC, &own) && own) Rd(own + 0x1C, &ot);
    // one sound per (human, attacker) per 0.5 s: LP2 reports a volume once per hit shape (3 in the same frame)
    {
        static std::map<std::pair<u8*, u8*>, double> last;
        WkLock l;   // Crash4: hits are reported on move workers too
        double t = (double)GetTickCount64() / 1000.0;
        auto key = std::make_pair(self, own ? own : att);
        auto it = last.find(key);
        if (it != last.end() && t - it->second < 0.5) return;
        if (last.size() > 256) last.clear();
        last[key] = t;
    }
    int req = (ot >> 24) == 3 ? ((f & 0xB00) ? 6 : 5) : (f & 1) ? 0 : (f & 0x10) ? 1 : -1;
    if (g_humHitLogged < 16) {
        g_humHitLogged++;
        Log("lp1 unitsfx: %c hit by type %08X (owner type %08X), node attribute +0x58 %08X (+0x50 %08X) -> HM_COMMON_00 %d at %.0f %.0f %.0f", who, (unsigned)at, (unsigned)ot, f, f50, req, p[0], p[1], p[2]);
    }
    if (req < 0) { g_humHitNone++; return; }
    if (PlayAt(K->se3, req, p)) g_humHits++;
    char k[48];
    _snprintf_s(k, _TRUNCATE, "%c hit -> HM_COMMON_00 %d", who, req);
    if (g_humActs.size() < 400 || g_humActs.count(k)) g_humActs[k]++;
}

// ---------------------------------------------------------------- Sound9 2026-11-29: debris contacts (s104 MT_HAVOK_ROCK)
// LP1 uOm862e::vfunc_29 0x008DD790 (the rock family uOm862e / uOm8633 / uOm8634: a Havok contact, every stage but 0x111)
// calls 0x006906D0(contact, unit +0xB70, 1.0). The contact (sHavok's buffer, 0x90 bytes; LP2 fills the same layout in
// 0x008068F0 / 0x00806D70): +0x10 contact points this step, +0x14 bit 0 / 1 = side A / B is the static mesh (LP1 shape
// type 0x18, LP2 10 = MOPP; that side's material 0 in LP2, the triangle's havs word in LP1), +0x18 Havok steps since
// the listener's last contact, +0x1C / +0x20 materials, +0x24 / +0x28 masses, +0x30 / +0x40 velocities (cm/s), +0x70
// the point. LP1's rule: none unless +0x18 >= 11 (a new contact: kind 1 if more than 2 points, else 0) or == 1 (a
// lasting one: kind 4), none when |vA| + |vB| < 200; request = kind * 3 + (masses < 100 ? 0 : < 300 ? 1 : 2) of the
// object's material bank (s104: material 0xF = MT_HAVOK_ROCK); the static side plays its own floor material's
// request 0 (LP1 code 2). Neither static: only the side whose material is the object's own (one sound).
// LP2's twin uOm862e::vfunc_35 0x00D57650 (thiscall unit, contact, sHavok +0x3C; RET 8; slot 35 of the three
// vtables, called by sHavok 0x00805F50 after the step) plays nothing: hooked, the sounds are queued and played at the
// next mission frame (not from inside the Havok step), the static side's material from floormat.bin at the point.
bool CopyPath(const BYTE* res, char* p);   // below
using OmContact_t = void(__fastcall*)(u8* self, void* edx, u8* c, int a2);
OmContact_t oOmContact = nullptr;
float Len3(const float* v) { return sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); }
void QueueSe(const std::string& bank, int req, const float* p) {
    AcquireSRWLockExclusive(&g_hkLock);
    if (g_hkQ.size() < 256) g_hkQ.push_back(HkQ{bank, req, {p[0], p[1], p[2]}});
    ReleaseSRWLockExclusive(&g_hkLock);
}
void HavokContact(u8* self, u8* c) {
    uint32_t cnt = 0, flags = 0, dt = 0, matA = 0, matB = 0;
    float mA = 0, mB = 0, vA[3] = {0, 0, 0}, vB[3] = {0, 0, 0}, p[3];
    void *bA = nullptr, *bB = nullptr, *own = nullptr;
    if (!Rd(c + 0x10, &cnt) || !Rd(c + 0x14, &flags) || !Rd(c + 0x18, &dt) || !Rd(c + 0x1C, &matA) || !Rd(c + 0x20, &matB) ||
        !Rd(c + 0x24, &mA) || !Rd(c + 0x28, &mB) || !Rd(c + 4, &bA) || !Rd(c + 8, &bB)) return;
    for (int i = 0; i < 3; i++) if (!Rd(c + 0x30 + 4 * i, &vA[i]) || !Rd(c + 0x40 + 4 * i, &vB[i]) || !Rd(c + 0x70 + 4 * i, &p[i])) return;
    Rd(self + 0xB50, &own);
    g_hkContacts++;
    float sA = Len3(vA), sB = Len3(vB);
    int kind = dt >= 0xB ? (cnt > 2 ? 1 : 0) : dt == 1 ? 4 : -1;
    // LP2 marks only a MOPP side as static; a fixed body without a velocity and a mass counts too (LP1's static mesh)
    bool wA = (flags & 1) || (mA == 0.f && sA == 0.f), wB = (flags & 2) || (mB == 0.f && sB == 0.f);
    if (g_hkLogged < 12) {
        g_hkLogged++;
        DWORD vt = 0;
        Rd(self, &vt);
        Log("lp1 unitsfx: contact of %p (vt %08X, body %p): A %p mat %u mass %.1f v %.0f | B %p mat %u mass %.1f v %.0f | "
            "points %u flags %X steps %u at %.0f %.0f %.0f", self, (unsigned)vt, own, bA, matA, mA, sA, bB, matB, mB, sB, cnt,
            flags, dt, p[0], p[1], p[2]);
    }
    if (kind < 0 || sA + sB < 200.f || !(p[0] == p[0])) return;
    unsigned mass = (unsigned)(mA + mB + 0.5f);
    int req = kind * 3 + (mass < 100 ? 0 : mass < 300 ? 1 : 2);
    g_hkSounded++;
    QueueSe(g_havokBank, req, p);
    if (wA || wB) {
        g_hkWorld++;
        int mat = NearMaterial(p, 100.f);
        if (mat >= 0 && mat < 256 && !g_material[mat].empty()) QueueSe(g_material[mat], 0, p);
        else g_hkNoMat++;
    }
}
extern "C" void Lp1FxTwinContact(void* unit, const void* contact);   // Fx3 2026-12-02: lp1_fxtwin.cpp
void __fastcall hkOmContact(u8* self, void* edx, u8* c, int a2) {
    if (g_on && c && self) {
        bool on = false;
        AcquireSRWLockShared(&g_hkLock);
        on = !g_havokBank.empty();
        ReleaseSRWLockShared(&g_hkLock);
        if (on) HavokContact(self, c);
    }
    if (c && self) Lp1FxTwinContact(self, c);   // Fx3 2026-12-02: LP1's debris contact dust (lp1_fxtwin.cpp)
    oOmContact(self, edx, c, a2);
}
bool PlayScaled(const std::string& bank, int req, const float* p, int owner, float scale);   // below (Sound12)
void FlushContacts() {
    std::vector<HkQ> q;
    AcquireSRWLockExclusive(&g_hkLock);
    q.swap(g_hkQ);
    ReleaseSRWLockExclusive(&g_hkLock);
    for (const HkQ& e : q) {
        if (e.scale >= 0.999f || e.owner == -1) PlayAt(e.bank, e.req, e.p);
        else if (e.scale > 0.001f) PlayScaled(e.bank, e.req, e.p, e.owner, e.scale);   // Sound12: LP1's volume factor
    }
}

// ---------------------------------------------------------------- Sound12 2026-12-02 (round 2): LP1's hand grenade
// LP1 uShellModel01H (uWp08 kind 0; model sh14, WP_0814 / WP_COMMON_00, material 0x1C = MT_HAVOK_WP_0814): its Havok
// contact uShellModel01::vfunc_29 0x0091D360: the first contact plays MT_HAVOK_WP_0814 15 at the point (0x0068D9F0, volume
// 1 - (mA + mB + 1) / (|vB| mB + |vA| mA + 1)); every later one goes to 0x00690AF0: none while the contact's steps are 1..5;
// speed class n = 0 (|vA| + |vB| < 1000), 1, 2 (>= 1500 with 2+ points); its own material bank request n and the other
// side's stage material bank request n (0x0068E930: volume 1 - (m + 1) / (m |v| + 1) per side). The explosion
// uShellModel01::vfunc_340 0x009227B0: WP_COMMON_00 10 attached (11 with its argument 1), + water / quake extras. LP1's
// grenade test (work\scratch\play\run1\lp1_weapon_test.json): throw 39 / 38 / 151 / 67 / 44, +0.87 s MT_HAVOK_WP_0814 15,
// +1.40 s MT_HAVOK_WP_0814 0 + MT_SNOW 0, WP_COMMON_00 10. Ours: LP2's grenade shell is uShell01H (vtable 0x01613E78);
// its contact is uShell01::vfunc_35 0x00DF52C0 (thiscall (contact, a2), RET 8; LP1's contact layout), its explosion
// vfunc_111 0x00DFABD0 (thiscall (char), RET 4: 0 from the timer path vfunc_109, 1 from vfunc_110). Its own SH_COMMON
// sounds are dropped (dropprefix sound\se\sh_common\). Data row: grenade <vtable> <MT_HAVOK bank> <first req> <blast
// bank> <req> <req for argument 1>. Both hooks run inside LP2's unit / Havok update: queued (g_hkQ), played next frame.
bool GrenadeOn(u8* self) {
    DWORD vt = 0;
    AcquireSRWLockShared(&g_grenLock);
    bool on = g_on && g_gren.vt && !g_gren.havok.empty() && self && Rd(self, &vt) && vt == g_gren.vt;
    ReleaseSRWLockShared(&g_grenLock);
    return on;
}
void QueueScaled(const std::string& bank, int req, const float* p, int owner, float scale) {
    AcquireSRWLockExclusive(&g_hkLock);
    if (g_hkQ.size() < 256) { HkQ e{bank, req, {p[0], p[1], p[2]}}; e.owner = owner; e.scale = scale; g_hkQ.push_back(e); }
    ReleaseSRWLockExclusive(&g_hkLock);
}
float SideVol(float m, float v) { float s = 1.f - (m + 1.f) / (m * v + 1.f); return s < 0.f ? 0.f : s > 1.f ? 1.f : s; }
void GrenadeContact(u8* self, u8* c) {
    uint32_t cnt = 0, flags = 0, steps = 0;
    float mA = 0, mB = 0, vA[3] = {0, 0, 0}, vB[3] = {0, 0, 0}, p[3];
    if (!Rd(c + 0x10, &cnt) || !Rd(c + 0x14, &flags) || !Rd(c + 0x18, &steps) || !Rd(c + 0x24, &mA) || !Rd(c + 0x28, &mB)) return;
    for (int i = 0; i < 3; i++) if (!Rd(c + 0x30 + 4 * i, &vA[i]) || !Rd(c + 0x40 + 4 * i, &vB[i]) || !Rd(c + 0x70 + 4 * i, &p[i])) return;
    if (!(p[0] == p[0])) return;
    InterlockedIncrement((LONG*)&g_grenContacts);
    float sA = Len3(vA), sB = Len3(vB);
    GrenadeRow G;
    AcquireSRWLockShared(&g_grenLock);
    G = g_gren;
    ReleaseSRWLockShared(&g_grenLock);
    int owner = (int)(intptr_t)self;
    bool first;
    AcquireSRWLockExclusive(&g_grenLock);
    first = g_grenFirst.find(self) == g_grenFirst.end();
    if (first) {
        ULONGLONG now = GetTickCount64();
        if (g_grenFirst.size() > 64)
            for (auto it = g_grenFirst.begin(); it != g_grenFirst.end();) it = now - it->second > 60000 ? g_grenFirst.erase(it) : std::next(it);
        g_grenFirst[self] = now;
    }
    ReleaseSRWLockExclusive(&g_grenLock);
    if (first) {
        float s = 1.f - (mA + mB + 1.f) / (sB * mB + sA * mA + 1.f);
        s = s < 0.f ? 0.f : s > 1.f ? 1.f : s;
        if (G.first >= 0) { QueueScaled(G.havok, G.first, p, owner, s); InterlockedIncrement((LONG*)&g_grenFirstSe); }
        return;
    }
    if (steps != 0 && steps < 6) return;
    float sum = sA + sB;
    int n = cnt < 2 ? (sum >= 1000.f ? 1 : 0) : (sum >= 1500.f ? 2 : sum >= 1000.f ? 1 : 0);
    // the shell is the side with a mass and a speed; the other side (a static floor: no mass) gets its stage material
    bool aIsShell = mA > 0.f && !(flags & 1);
    float mOwn = aIsShell ? mA : mB, vOwn = aIsShell ? sA : sB, mOther = aIsShell ? mB : mA, vOther = aIsShell ? sB : sA;
    QueueScaled(G.havok, n, p, owner, SideVol(mOwn, vOwn));
    InterlockedIncrement((LONG*)&g_grenBounceSe);
    int mat = NearMaterial(p, 100.f);
    if (mat >= 0 && mat < 256 && !g_material[mat].empty()) QueueScaled(g_material[mat], n, p, owner, SideVol(mOther, vOther));
}
using ShellContact_t = void(__fastcall*)(u8* self, void* edx, u8* c, int a2);
ShellContact_t oShellContact = nullptr;
void __fastcall hkShellContact(u8* self, void* edx, u8* c, int a2) {
    if (c && GrenadeOn(self)) GrenadeContact(self, c);
    oShellContact(self, edx, c, a2);
}
using ShellBlast_t = void(__fastcall*)(u8* self, void* edx, int arg);
ShellBlast_t oShellBlast = nullptr;
void __fastcall hkShellBlast(u8* self, void* edx, int arg) {
    bool on = GrenadeOn(self);
    float p[3] = {0, 0, 0};
    bool pos = on && Rd(self + 0x30, &p[0]) && Rd(self + 0x34, &p[1]) && Rd(self + 0x38, &p[2]);
    oShellBlast(self, edx, arg);
    if (on) {   // the next grenade may get this address again: its first contact is a first one
        AcquireSRWLockExclusive(&g_grenLock);
        g_grenFirst.erase(self);
        ReleaseSRWLockExclusive(&g_grenLock);
    }
    if (!pos) return;
    GrenadeRow G;
    AcquireSRWLockShared(&g_grenLock);
    G = g_gren;
    ReleaseSRWLockShared(&g_grenLock);
    int req = (arg & 0xFF) == 1 ? G.r1 : G.r0;
    if (req >= 0 && !G.boom.empty()) { QueueSe(G.boom, req, p); InterlockedIncrement((LONG*)&g_grenBlasts); }
}

// ---------------------------------------------------------------- Sound9 2026-11-29: Akrid part hits (AK_COMMON_00 0 / 13 / 14)
// LP1 uAk09 slot 164 0x00756480 (hit data +0x94 == 1, +0x90 the hit node): the shape's index in the unit's hit list
// (0x009B2CE0): 0 -> AK_COMMON_00 0 (with the blood effect, 0x007BB450), 1..0x14 -> 13 (0x007016A0, joint 0x73),
// 0x15..0x18 -> 14 when unit +0x1148 & 0x20, else 13; at the hit point (0x0068D550 slot 3). LP2's twin
// uAk09::vfunc_178 0x00A2A8B0 (thiscall unit, hit; RET 4): hit +0x184 == 1, node +0x180 (point at +0x20), the index from
// cHitList::shapeIndex 0x00F99140 (thiscall unit +0x10D0, hit; RET 4), the flag at +0x1138 (mMomentFlag); its own
// sounds are LP2's AK_COMMON (dropped on LP1 stages). Hooked: LP1's request by LP1's rule.
using AkHit_t = void(__fastcall*)(u8* self, void* edx, u8* hit);
AkHit_t oAkHit = nullptr;
using ShapeIndex_t = int(__fastcall*)(u8* list, void* edx, u8* hit);
int ShapeIndex(u8* self, u8* hit) {
    Lp2LockSnap snap;
    __try { return ((ShapeIndex_t)0x00F99140)(self + 0x10D0, nullptr, hit); }
    __except (Lp2LockFault(GetExceptionCode(), snap, "lp1_unitsfx.cpp ShapeIndex")) { return -1; }
}
void __fastcall hkAkHit(u8* self, void* edx, u8* hit) {
    int req = -1, cls = 0;
    float p[3] = {0, 0, 0};
    std::string bank;
    if (g_on && !g_stage.empty() && !g_akHit.empty() && self && hit) {
        DWORD ty = 0;
        int st = 0;
        u8* node = nullptr;
        auto t = Rd(self + 0x1C, &ty) ? g_akType.find((int)(ty >> 16)) : g_akType.end();
        auto h = t != g_akType.end() ? g_akHit.find(t->second) : g_akHit.end();
        auto k = t != g_akType.end() ? g_akrid.find(t->second) : g_akrid.end();
        if (h != g_akHit.end() && k != g_akrid.end() && Rd(hit + 0x184, &st) && st == 1 && Rd(hit + 0x180, &node) && node &&
            Rd(node + 0x20, &p[0]) && Rd(node + 0x24, &p[1]) && Rd(node + 0x28, &p[2])) {
            int sh = ShapeIndex(self, hit);
            uint32_t mf = 0;
            Rd(self + 0x1138, &mf);
            if (sh == 0) { req = h->second.r0; cls = 0; }
            else if (sh >= 1 && sh <= 0x14) { req = h->second.rp; cls = 1; }
            else if (sh >= 0x15 && sh <= 0x18) { bool f = (mf & 0x20) != 0; req = f ? h->second.rf : h->second.rp; cls = f ? 2 : 1; }
            bank = h->second.slot == 0 ? k->second.se0 : k->second.se3;
        }
    }
    oAkHit(self, edx, hit);
    if (req >= 0 && PlayAt(bank, req, p)) { g_akHits++; g_akHitShape[cls]++; }
}

// ---------------------------------------------------------------- Sound11 2026-11-30: VS hits (LP1 VS_COMMON 0x4B / 0x19)
// LP1 uVitalSuit::vfunc_164 0x007CB0E0 (a VS's hit reaction; vfunc_166 0x007CB320 the same for its other caller): the
// hit shape (0x009B2CE0); none when +0xBEC bit 30 is set without bit 13 or the node's attribute +0x50 has 0x2000 (effect
// kind 2); else the class's slot 196 test (attribute, shape) false = the hit doesn't get through (kind 2, "pass") ->
// +0xD90 bit 5 / bit 4 (kind 1) or slot 205 (kind 1) take the pass away; slot 310 (shape) == 1 = a part breaks (kind
// 0x1C) -> VS_COMMON 0x19 (and VS\VS07\VS_0700 0x71 by name: not loaded in M0 / M1); else a pass -> VS_COMMON 0x4B
// (FUN_007c38b0, attached to the VS). LP2's twin uVitalSuit::vfunc_178 0x00B1EC00 (thiscall hit, RET 4; hit +0x184 /
// node +0x180, attribute +0x58, status +0xCC0 for LP1's +0xBEC, mUCharFlag0 for +0xD90, slots 209 / 214 / 302) keeps
// every branch and ends in its hit effect 0x009D2AF0 (thiscall unit, shape, kind, flag; RET 0xC) with kind 0xF (pass,
// or the early case), 0x11, 0x13, a class kind from slot 177, or 0x2A after a part break. Hooked both: inside the VS
// reaction the effect's kind is captured; 0x2A -> LP1's 0x19, 0xF without the early case -> 0x4B, at the hit point.
using VsHit_t = void(__fastcall*)(u8* self, void* edx, u8* hit);
VsHit_t oVsHit = nullptr;
using HitFx_t = void(__fastcall*)(u8* self, void* edx, int shape, int kind, int flag);
HitFx_t oHitFx = nullptr;
thread_local u8* t_vsHitUnit = nullptr;
thread_local int t_vsHitKind = -1;
thread_local int t_vsHitShape = -1;
void __fastcall hkHitFx(u8* self, void* edx, int shape, int kind, int flag) {
    if (t_vsHitUnit && self == t_vsHitUnit) { t_vsHitKind = kind; t_vsHitShape = shape; }
    oHitFx(self, edx, shape, kind, flag);
}
// Sound12 2026-12-02: the whole LP1 rule (disassembly of 0x007CB0E0 / 0x007CB320; Ghidra's decompile drops the stack
// flags at +0x14..+0x17 as "unreachable", which hid 0x19 / 0x1A / 0x1B / 0x55): after the early case (no SE) and the
// slot 196 test (gets through or not), +0xD90 bit 5 -> 0x1B, else bit 4 -> 0x1A, else a hit that gets through -> 0x19;
// slot 205 true -> 0x55 instead of all of them; a part break (slot 310) -> 0x19 (0x55 with slot 205); a hit that doesn't
// get through, none of the above -> 0x4B. LP2's twin keeps the branches: kind 0x13 = bit 4 / 5 (LP2 mUCharFlag0 +0xD7C),
// 0x11 = through, 0xF = not through (or the early case), 0x2A = part; slot 214 (+0x358, LP1's 205) replaces the kind by
// the class kind of slot 177 (pure). Slot 214 itself is asked again here (its only side effect: +0x2561 = the same byte
// again for the same shape; thiscall (shape), RET 4).
bool VsSpecialShape(u8* vs, int shape) {
    if (shape < 0) return false;
    void** vt = nullptr;
    if (!Rd(vs, &vt) || !vt) return false;
    void* fn = nullptr;
    if (!Rd((u8*)vt + 0x358, &fn) || !fn || (uintptr_t)fn < 0x00401000 || (uintptr_t)fn >= 0x01300000) return false;
    char r = 0;
    Lp2LockSnap snap;
    __try { r = ((char(__fastcall*)(u8*, void*, int))fn)(vs, nullptr, shape); }
    __except (Lp2LockFault(GetExceptionCode(), snap, "lp1_unitsfx.cpp VsSpecialShape")) { return false; }
    return r != 0;
}
void __fastcall hkVsHit(u8* self, void* edx, u8* hit) {
    if (!g_on || g_stage.empty() || g_vsHitBank.empty() || !self || !hit) { oVsHit(self, edx, hit); return; }
    int st = 0;
    u8* node = nullptr;
    float p[3] = {0, 0, 0};
    uint32_t attr = 0, status = 0;
    bool have = Rd(hit + 0x184, &st) && st == 1 && Rd(hit + 0x180, &node) && node && Rd(node + 0x58, &attr) &&
                Rd(node + 0x20, &p[0]) && Rd(node + 0x24, &p[1]) && Rd(node + 0x28, &p[2]) && Rd(self + 0xCC0, &status);
    bool early = !have || (!(status & 0x2000) && (status & 0x40000000)) || (attr & 0x2000);
    u8* prevU = t_vsHitUnit;
    int prevK = t_vsHitKind, prevS = t_vsHitShape;
    t_vsHitUnit = self; t_vsHitKind = -1; t_vsHitShape = -1;
    oVsHit(self, edx, hit);
    int kind = t_vsHitKind, shape = t_vsHitShape;
    t_vsHitUnit = prevU; t_vsHitKind = prevK; t_vsHitShape = prevS;
    if (!have || kind < 0) return;
    g_vsHits++;
    int req = -1;
    if (!early) {   // Sound12 2026-12-02: LP1's whole rule (above)
        uint32_t f0 = 0;
        Rd(self + 0xD7C, &f0);   // mUCharFlag0 = LP1 +0xD90
        bool special = g_vsHitSpecial >= 0 && VsSpecialShape(self, shape);
        if (special) req = g_vsHitSpecial;
        else if (kind == 0x2A) req = g_vsHitCrit;
        else if (kind == 0x13 && (f0 & 0x20)) req = g_vsHitB5;
        else if (kind == 0x13 && (f0 & 0x10)) req = g_vsHitB4;
        else if (kind == 0x11) req = g_vsHitThrough;
        else if (kind == 0xF) req = g_vsHitPlain;
    }
    if (req >= 0 && PlayAt(g_vsHitBank, req, p)) g_vsHitSe++;
    char k[48];
    _snprintf_s(k, _TRUNCATE, "VS hit kind %X%s -> VS_COMMON %d", kind, early ? " (early)" : "", req);
    if (g_humActs.size() < 400 || g_humActs.count(k)) g_humActs[k]++;
}

// ---------------------------------------------------------------- Sound9 2026-11-29: VS motion SEs
// LP1's VS classes play their motions' SE events like every unit (playMotionSe 0x0068DDF0, slot 0 = the class bank:
// uVs00 / uVs08 VS_0000, uVs04 / uVs05 VS_0400). Our VS bodies are LP2's uVs00 / uVs04 / uVs05 running LP2's lists of
// the same numbering (frame counts equal at most indices; elsewhere LP1's event frames are scaled by LP1 / LP2
// length), or LP1's own vs00_mot motions in bank 0xD (Board2's parked / entry 0x74 / 0x75: LP1's numbers and frames).
// LP2's own VS class bank (sound\se\vs\vs_0000 ..) asked for a VS through the attached request is dropped on LP1 stages.
void VsMotionSe(u8* u, const VsCls& V) {
    unsigned short mot = 0xFFFF;
    float fr = 0.f;
    if (!Rd(u + 0x2A4, &mot) || !Rd(u + 0x2B8, &fr)) return;
    int bk = mot >> 8, ix = mot & 0xFF;
    UnitMot& st = g_vsMot[u];
    st.seen = g_tick;
    if (bk != 0 && bk != 0xD) { st.mot = -1; return; }
    float lf = fr;
    if (bk == 0) {
        auto f = V.frames.find(ix);
        if (f != V.frames.end() && f->second.first > 0 && f->second.second > 0 && f->second.first != f->second.second)
            lf = fr * (float)f->second.first / (float)f->second.second;
    }
    float from = st.mot == (int)mot ? st.frame : -1.f;
    bool wrap = st.mot == (int)mot && lf + 0.5f < st.frame;
    st.mot = mot; st.frame = lf;
    auto it = V.ev.find(ix);
    if (it == V.ev.end()) return;
    float p0[3];
    if (!Rd(u + 0x30, &p0[0]) || !Rd(u + 0x34, &p0[1]) || !Rd(u + 0x38, &p0[2])) return;
    for (const MotEv& e : it->second) {
        float f = (float)e.frame;
        if (!(wrap ? (f > from || f <= lf) : (f > from && f <= lf))) continue;
        float p[3] = {p0[0], p0[1] + 200.f, p0[2]}, j[3];
        if (JointPos(u, e.joint, j) && fabsf(j[0] - p0[0]) + fabsf(j[1] - p0[1]) + fabsf(j[2] - p0[2]) < 3000.f)
            { p[0] = j[0]; p[1] = j[1]; p[2] = j[2]; }
        if (PlayAt(V.se0, e.req, p)) g_vsSe++;
    }
}
// Sound12 2026-12-02: a VS's death acts (LP1 uVitalSuit::vfunc_63 0x007CB550, mode 4): steps 0 / 1 / 3 / 5 vfunc_494
// 0x007C0EB0 and step 2 vfunc_495 0x007C1280 play VS_COMMON 0x54 at the VS when the act starts (0x0068D550; vfunc_494
// adds 0x53 first for the VS types 0x33 / 0x41: none in M0-M2); step 0x11 vfunc_498 0x007CB630 plays 0x53 and stops it
// (0x0068C080 by slot) when its 150-frame timer runs out; steps 7 / 0xB play nothing. LP2's dispatcher uVitalSuit::vfunc_96
// 0x00B36770 renumbered the steps: 0 / 1 / 3 / 0x20 / 0x22 -> slot 644 (LP1 494), 2 -> 646 (= LP1 495, twin), 6 -> 645
// (LP1 496), 0x19 -> 651 (= LP1 498, twin); its own VS_COMMON 0x67 at the act start is dropped (dropprefix vs_common).
void VsDeathFrame(u8* u, double now) {
    if (g_vsDieBank.empty()) return;
    u8 mode = 0, step = 0;
    if (!Rd(u + 0x19, &mode) || !Rd(u + 0x1A, &step)) return;
    VsLife& L = g_vsLife[u];
    L.seen = g_tick;
    bool changed = L.mode != mode || L.step != step;
    float p[3];
    bool havePos = Rd(u + 0x30, &p[0]) && Rd(u + 0x34, &p[1]) && Rd(u + 0x38, &p[2]);
    if (changed && mode == 4 && L.mode != -1 && havePos) {
        bool die = step == 0 || step == 1 || step == 2 || step == 3 || step == 0x20 || step == 0x22;
        if (die && g_vsDie >= 0 && PlayAt(g_vsDieBank, g_vsDie, p)) g_vsDieSe++;
        if (step == 0x19 && g_vsDieLoop >= 0 && PlayOwned(g_vsDieBank, g_vsDieLoop, p, (int)(intptr_t)u)) {
            if (BYTE* r = BankRes(g_vsDieBank)) Lp1SoundLoopHold(r, g_vsDieLoop, (int)(intptr_t)u, true);
            L.loopUntil = now + 150.0 / 30.0;
            g_vsDieSe++;
        }
        char k[48];
        _snprintf_s(k, _TRUNCATE, "VS death step %X", step);
        if (g_humActs.size() < 400 || g_humActs.count(k)) g_humActs[k]++;
    }
    if (L.loopUntil > 0 && now >= L.loopUntil) {   // LP1 stops it by its 150-frame timer only (LP2o: the act moves on to mode 0xA first)
        if (BYTE* r = BankRes(g_vsDieBank)) Lp1SoundLoopHold(r, g_vsDieLoop, (int)(intptr_t)u, false);
        StopOwned(g_vsDieBank, g_vsDieLoop, (int)(intptr_t)u);
        L.loopUntil = 0;
    }
    L.mode = mode; L.step = step;
}
// Sound12 2026-12-02: LP1 uVitalSuit::vfunc_177 0x007CCF10 (a hit on a node with attribute 0x2000, mode test, the
// hit's +0x94 0 / 2) calls slot 585 0x007C41F0 = VS_COMMON 0x59 at the hit point. Its twin LP2 uVs04::vfunc_745
// 0x00B67EF0 (thiscall (point), RET 4) plays LP2's class bank request 0x7D (dropped for VS on LP1 stages): hooked.
using VsArmor_t = void(__fastcall*)(u8* self, void* edx, float* pt);
VsArmor_t oVsArmor = nullptr;
void __fastcall hkVsArmor(u8* self, void* edx, float* pt) {
    oVsArmor(self, edx, pt);
    if (!g_on || g_stage.empty() || g_vsArmorBank.empty() || g_vsArmor < 0 || !self) return;
    float p[3];
    bool ok = pt && Rd(pt, &p[0]) && Rd(pt + 1, &p[1]) && Rd(pt + 2, &p[2]) && p[0] == p[0] && fabsf(p[0]) < 1e6f && fabsf(p[1]) < 1e6f;
    float u[3];
    if (Rd(self + 0x30, &u[0]) && Rd(self + 0x34, &u[1]) && Rd(self + 0x38, &u[2])) {
        if (!ok || fabsf(p[0] - u[0]) + fabsf(p[1] - u[1]) + fabsf(p[2] - u[2]) > 3000.f) { p[0] = u[0]; p[1] = u[1] + 200.f; p[2] = u[2]; }
    } else if (!ok) return;
    if (PlayAt(g_vsArmorBank, g_vsArmor, p)) g_vsArmorSe++;
}
bool VsDrop(const BYTE* res, void* unit) {
    if (g_vs.empty() || !unit) return false;
    DWORD ty = 0;
    if (!Rd((const BYTE*)unit + 0x1C, &ty) || (ty >> 24) != 2) return false;
    auto v = g_vs.find((int)(ty >> 16));
    if (v == g_vs.end()) return false;
    char p[65] = {0};
    if (!CopyPath(res, p)) return false;
    for (char* q = p; *q; q++) *q = (char)tolower((unsigned char)*q);
    // LP2's own class bank, and LP2's VS computer voice (sound\se\VS_VOICE\..: LP1 has no VS voice bank at all)
    if (v->second.lp2 != p && (g_vsVoice.empty() || strncmp(p, g_vsVoice.c_str(), g_vsVoice.size()) != 0)) return false;
    g_vsDropped++;
    return true;
}

// ---------------------------------------------------------------- Sound9 2026-11-29: SE trace (research)
// [LP1Test] SeTrace=<part of a bank path>: every LP2 SE request on an LP1 stage whose bank path holds it is logged once per
// (path, request, callers) with the return addresses found on the stack (values in LP2's code right after a CALL):
// who asks for it, when a stack walk can't (frame-pointer-less code).
__declspec(noinline) int ScanCallers(uintptr_t* out, int max) {
    volatile uintptr_t marker = 0;
    const uintptr_t* sp = (const uintptr_t*)&marker;
    int n = 0;
    for (int i = 0; i < 600 && n < max; i++) {
        uintptr_t v = 0;
        if (!Rd(sp + i, &v)) break;
        if (v < 0x00401000 || v >= 0x01300000) continue;
        u8 b5 = 0, b6 = 0, b2 = 0, b3 = 0;
        bool call = (Rd((const u8*)v - 5, &b5) && b5 == 0xE8) || (Rd((const u8*)v - 6, &b6) && b6 == 0xFF) ||
                    (Rd((const u8*)v - 2, &b2) && b2 == 0xFF) || (Rd((const u8*)v - 3, &b3) && b3 == 0xFF);
        if (call) out[n++] = v;
    }
    return n;
}
void SeTrace(const BYTE* res, int req, void* unit, const char* via) {
    if (g_seTrace.empty() || g_stage.empty() || !res || g_traceSeen.size() > 400) return;
    char p[65] = {0};
    if (!CopyPath(res, p)) return;
    std::string lp = p;
    for (auto& ch : lp) ch = (char)tolower((unsigned char)ch);
    if (lp.find(g_seTrace) == std::string::npos || lp.compare(0, 4, "lpc\\") == 0) return;   // LP2's banks only
    uintptr_t a[10] = {};
    int n = ScanCallers(a, 10);
    std::string k = lp + "#" + std::to_string(req) + via;
    char b[16];
    for (int i = 1; i < n && i < 7; i++) { _snprintf_s(b, _TRUNCATE, " %08X", (unsigned)a[i]); k += b; }
    { WkLock l; if (g_traceSeen[k]++) return; }
    DWORD ty = 0;
    if (unit) Rd((const BYTE*)unit + 0x1C, &ty);
    Log("lp1 unitsfx: trace %s #%d unit %p type %08X:%s", p, req, unit, (unsigned)ty, k.c_str() + lp.size());
}

// Mods1 2026-12-24: the turning sound of your own Vital Suit. LP1 uCtrlPlayer 0x006C27F0: look stick (player +0x114)
// 12000 or more or a quick turn -> slot 287 starts request 0 of the class bank as a loop, 288 ends it and plays request 1
// (uVs03: 0x6E). LP2's twin 0x008FE790 keeps "it runs" at the control's +0xB9 (with the mouse: feel\vsturnse.cpp); the
// requests it makes itself go to LP2's class bank, which VsDrop drops here.
using SeAttach_t = void(__fastcall*)(BYTE* snd, void* edx, BYTE* res, int req, int owner, void* unit, int joint, int a6, int a7);
extern SeAttach_t oSeAttach;                 // below: 0x00577090
bool TurnAttach(const std::string& bank, int req, u8* u, int type) {
    BYTE* r = BankRes(bank);
    if (!r || !oSeAttach) return false;
    int joint = type == 0 || type == 8 ? -1 : type == 1 ? 0x14 : type == 3 ? 0 : 0x37;   // as LP2's own slots 282 / 284
    Lp2LockSnap snap;
    __try { BYTE* s = *kSound; if (!s) return false; oSeAttach(s, nullptr, r, req, (int)(intptr_t)u, u, joint, 0, 0); }
    __except (Lp2LockFault(GetExceptionCode(), snap, "lp1_unitsfx.cpp TurnAttach")) { return false; }
    return true;
}
void VsTurnFrame() {
    u8 *pl = nullptr, *ctrl = nullptr, *u = nullptr, runs = 0;
    DWORD t = 0;
    const VsCls* V = nullptr;
    if (Rd((const u8*)0x01852078, &pl) && pl && Rd(pl + 0x480, &ctrl) && ctrl && Rd(ctrl + 0x40, &u) && u && Rd(u + 0x1C, &t) &&
        (t >> 24) == 2) {
        auto v = g_vs.find((int)(t >> 16));
        if (v != g_vs.end()) V = &v->second;
        Rd(ctrl + 0xB9, &runs);
    }
    int type = (int)(t >> 16 & 0xFF);
    bool want = V && runs;
    if (g_turnUnit && (!want || u != g_turnUnit)) {
        if (BYTE* r = BankRes(g_turnBank)) Lp1SoundLoopHold(r, 0, (int)(intptr_t)g_turnUnit, false);
        if (StopOwned(g_turnBank, 0, (int)(intptr_t)g_turnUnit)) feel::g_set.vsTurnLp1End++;
        if (V && u == g_turnUnit) TurnAttach(g_turnBank, type == 3 ? 0x6E : 1, u, type);
        g_turnUnit = nullptr;
    }
    if (want && !g_turnUnit && TurnAttach(V->se0, 0, u, type)) {
        g_turnUnit = u; g_turnBank = V->se0; feel::g_set.vsTurnLp1++;
        if (BYTE* r = BankRes(g_turnBank)) Lp1SoundLoopHold(r, 0, (int)(intptr_t)u, true);
    }
}
void OnFrame(const char*, double now, float dt) {
    if (!g_held.empty()) ReleaseHeld(false);   // Board3
    if (g_stage.empty()) return;
    if (g_on) FlushContacts();                 // Sound9
    if (g_on && !g_vs.empty()) {               // Sound9: VS motion SEs
        VsTurnFrame();                         // Mods1 2026-12-24
        EachUnit([&](u8* u) {
            DWORD t = 0;
            if (!Rd(u + 0x1C, &t) || (t >> 24) != 2) return;
            auto v = g_vs.find((int)(t >> 16));
            if (v != g_vs.end()) { VsMotionSe(u, v->second); VsDeathFrame(u, now); }   // Sound12: + death SEs
        });
        for (auto it = g_vsMot.begin(); it != g_vsMot.end();) it = it->second.seen == g_tick ? std::next(it) : g_vsMot.erase(it);
        for (auto it = g_vsLife.begin(); it != g_vsLife.end();) {   // Sound12: a VS gone while its death loop played
            if (it->second.seen == g_tick) { ++it; continue; }
            if (it->second.loopUntil > 0) {
                if (BYTE* r = BankRes(g_vsDieBank)) Lp1SoundLoopHold(r, g_vsDieLoop, (int)(intptr_t)it->first, false);
                StopOwned(g_vsDieBank, g_vsDieLoop, (int)(intptr_t)it->first);
            }
            it = g_vsLife.erase(it);
        }
    }
    if (g_on && !g_akType.empty()) {
        g_tick++;
        EachUnit([&](u8* u) {
            DWORD t = 0;
            if (!Rd(u + 0x1C, &t) || (t >> 24) != 3) return;   // Akrid
            auto c = g_akType.find((int)((t >> 16) & 0xFFFF));
            if (c == g_akType.end()) return;
            auto k = g_akrid.find(c->second);
            if (k != g_akrid.end()) MotionSe(u, k->second);
            auto d = g_death.find(c->second);
            if (d != g_death.end() && k != g_akrid.end()) {
                AkLife& L = g_akLife[u];
                L.cls = c->second; L.seen = g_tick;
                Rd(u + 0x30, &L.pos[0]); Rd(u + 0x34, &L.pos[1]); Rd(u + 0x38, &L.pos[2]);
                float life = 1.f;
                // Sound14 2026-12-22: a unit its script group deletes leaves without a sound in LP1 (delete request only);
                // ours: +0x1938 mIsDeleteUnitReq, or LP2's "deleted by its group" death mark +0xCC4 & 0x800 (s111 group 5:
                // one uAk01 died audibly at the boss's wake in every tour, LP1 never)
                u8 del = 0; uint32_t st2 = 0;
                bool quiet = (Rd(u + 0x1938, &del) && del) || (Rd(u + 0xCC4, &st2) && (st2 & 0x800));
                if (!L.down && !quiet && LifeOf(u, &life) && life <= 0.f) {
                    L.down = true;
                    unsigned char var = 0;
                    Rd(u + 0xB88, &var);   // uAk09: variants 16..18 die without it (LP1 0x00757D60)
                    bool skip = c->second == "uAk09" && var >= 0x10 && var <= 0x12;
                    if (!skip && PlayAt(d->second.slot == 0 ? k->second.se0 : k->second.se3, d->second.dying, L.pos)) g_deaths++;
                    for (auto& x : d->second.extra) PlayAt(x.first == 0 ? k->second.se0 : k->second.se3, x.second, L.pos);   // Sound8
                }
            }
        });
        for (auto it = g_akLife.begin(); it != g_akLife.end();) {
            if (it->second.seen == g_tick) { ++it; continue; }
            if (it->second.down) {   // gone after it died: LP1's vfunc_327
                auto d = g_death.find(it->second.cls);
                auto k = g_akrid.find(it->second.cls);
                if (d != g_death.end() && k != g_akrid.end())
                    PlayAt(d->second.slot == 0 ? k->second.se0 : k->second.se3, d->second.dead, it->second.pos);
            }
            it = g_akLife.erase(it);
        }
        for (auto it = g_unitMot.begin(); it != g_unitMot.end();) it = it->second.seen == g_tick ? std::next(it) : g_unitMot.erase(it);
    }
    if (g_on) { if (g_akType.empty()) g_tick++; HumanFrame(now, dt); }   // Sound8 2026-11-28
    if (g_on) {   // human motion census (squad = uHm41 vtable, you)
        u8* me = (u8*)Lp1MissionPlayer();
        EachUnit([&](u8* u) {
            DWORD vt = 0;
            if (!Rd(u, &vt) || (!IsSquadVt(vt) && u != me)) return;
            unsigned short mot = 0xFFFF;
            if (!Rd(u + 0x2A4, &mot)) return;
            int& last = g_humLast[u];
            if (last != (int)mot + 1) { last = (int)mot + 1; g_humMot[{u == me ? 0 : 1, (int)mot}]++; }
        });
    }
    if (now - g_lastSummary < 60.0) return;
    if (g_lastSummary > 0 && (g_steps || g_motSe))
        Log("lp1 unitsfx: %s: %u steps (%u squad), %u without a material, %u culled, %u SE requests; %u Akrid motion SEs (%zu units), %u LP2 SEs dropped",
            g_stage.c_str(), g_steps, g_squadSteps, g_noMat, g_culled, g_plays, g_motSe, g_unitMot.size(), g_dropped);
    g_lastSummary = now;
}
const Lp1StageHook kHook = {"unit sounds (Sound5)", nullptr, OnLoad, OnFrame, nullptr, OnUnload};

// Sound6 2026-11-26: a VS's steps (uVitalSuit's slot 332 is the same 0x009B7C40): LP1's 0x00690CF0 VS branch = the
// floor material's bank request 0x15 + (joint & 1) (LP1 adds 2 under mRno 1 / 0 / 2 as for humans: left out the same
// way); no foot bank. LP1 s223 tour: MT_METAL 21 / 22 under the VS. LP2's own VS steps are not played on LP1 stages.
bool VsStep(u8* self, const float* pos, int joint) {
    float p[3];
    if (!Rd(pos, &p[0]) || !Rd(pos + 1, &p[1]) || !Rd(pos + 2, &p[2])) return true;
    float uy = 0;
    if (Rd(self + 0x34, &uy) && fabsf(uy - p[1]) < 300.f) p[1] = uy;
    u8* me = (u8*)Lp1MissionPlayer();
    float m[3];
    if (me != self && me && Rd(me + 0x30, &m[0]) && Rd(me + 0x34, &m[1]) && Rd(me + 0x38, &m[2])) {
        float dx = p[0] - m[0], dy = p[1] - m[1], dz = p[2] - m[2];
        if (dx * dx + dy * dy + dz * dz > g_cull * g_cull) { g_culled++; return true; }
    }
    int mat = FloorMaterial(p[0], p[1], p[2]);
    g_vsSteps++;
    if (mat >= 0 && !g_material[mat].empty()) PlayAt(g_material[mat], 0x15 + (joint & 1), p);
    return true;
}

void __fastcall hkFootSe(u8* self, void* edx, const float* pos, int joint, int material) {
    const Klass* k = nullptr;
    bool squad = false;
    if (g_on && !g_stage.empty() && self && pos) {
        DWORD vt = 0, ty = 0;
        Rd(self, &vt);
        if (Rd(self + 0x1C, &ty) && (ty >> 24) == 2 && VsStep(self, pos, joint)) return;   // a VS
        void* me = Lp1MissionPlayer();
        auto it = g_classes.end();
        if ((void*)self == me) it = g_classes.find("player");
        else if (IsSquadVt(vt)) { it = g_classes.find("uHm41"); squad = true; }   // Sound8: + the leader (uHm04)
        if (it != g_classes.end()) k = &it->second;
    }
    if (!k) { oFootSe(self, edx, pos, joint, material); return; }
    float p[3];
    if (!Rd(pos, &p[0]) || !Rd(pos + 1, &p[1]) || !Rd(pos + 2, &p[2])) return;
    // The height: the unit's own (its root stands on the floor). For the squad LP2 hands over a contact ~75 cm under
    // the floor on s223's walkways and ramps (its ground test's end point: LP1's walk SBC there is 1489, LP2's point
    // 1414; s223 run b), which put LP1's material ray under the floor.
    float uy = 0;
    if (Rd(self + 0x34, &uy) && fabsf(uy - p[1]) < 200.f) p[1] = uy;
    if (squad) {
        u8* me = (u8*)Lp1MissionPlayer();
        float m[3];
        if (me && Rd(me + 0x30, &m[0]) && Rd(me + 0x34, &m[1]) && Rd(me + 0x38, &m[2])) {
            float dx = p[0] - m[0], dy = p[1] - m[1], dz = p[2] - m[2];
            if (dx * dx + dy * dy + dz * dz > g_cull * g_cull) { g_culled++; return; }
        }
    }
    // LP1 adds 2 when uFighter::vfunc_382 (cUnit mRno == 1 / 0 / 2) holds; in LP1's logs that is rare (s223: never,
    // squad or Wayne; s104: a few of Wayne's steps) while LP2's mRno is 1 / 0 / 2 for every unit walking normally,
    // so the bytes don't mean the same here: ours keeps LP1's usual 0 / 1 (open: which LP1 state that is).
    int n = joint == 4 ? 1 : 0;
    // Sound12 round 3: LP1's +2 (FUN_00690CF0: uFighter::vfunc_382 0x00718BA0 = the unit's own act is (0, 2), LP1's
    // run: the player's think 0x006D7410 asks (0, 2) for a stick >= 22000, (0, 1) below). LP2 runs every move inside
    // act (0, 0) (motion 0x100), so ours takes the speed: your character at LP1's run speed or more (LP1 tours: W =
    // 2.6..3.9 m/s, run steps 2 / 3; LP1's squad never logs 2 / 3: you only).
    if (!squad && InterlockedCompareExchange(&g_playerRunning, 0, 0)) { n += 2; g_runSteps++; }
    g_steps++;
    if (squad) g_squadSteps++;
    PlayAt(k->foot, n, p);
    int mat = FloorMaterial(p[0], p[1], p[2]);
    if (mat >= 0 && !g_material[mat].empty()) PlayAt(g_material[mat], 0x10 + n, p);
    else if (++g_noMat <= 8) Log("lp1 unitsfx: %s step at %.0f %.0f %.0f: no LP1 floor material %d (%s)", squad ? "squad" : "your", p[0], p[1], p[2], mat, mat < 0 ? "ray missed" : "no bank");
    if (g_step >= 0) { float q[3] = {p[0], p[1] + 90.f, p[2]}; PlayAt(k->se0, g_step, q); }
}

// Sound6 2026-11-26: LP2's own class banks of the Akrid classes above (sound\se\AK\AK_0100\AK_0100, ...; the uAk10
// body's AK_2000) are dropped on LP1 stages: LP1's motion SEs play instead. Their attached requests go through
// 0x00577090 (type 1 sub 2: res, request, owner, unit, joint, a, b; RET 0x1C; LP2's motion SE 0x00834760 / 0x00834B30);
// lp1_cuelog.cpp's hooks on 0x00577010 / 0x00577060 ask Lp1UnitSfxDrop too.
using SeAttach_t = void(__fastcall*)(BYTE* snd, void* edx, BYTE* res, int req, int owner, void* unit, int joint, int a6, int a7);
SeAttach_t oSeAttach = nullptr;
bool CopyPath(const BYTE* res, char* p) {
    __try { memcpy(p, res + 4, 64); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
std::map<std::string, unsigned> g_akcTrace;   // Sound8 2026-11-28 (research): who in LP2 asks for AK_COMMON on LP1 stages
void TraceAkCommon(const char* path) {
    if (g_stage.empty() || !strstr(path, "ak_common") || g_akcTrace.size() >= 40) return;
    void* fr[12] = {};
    USHORT n = CaptureStackBackTrace(1, 12, fr, nullptr);
    std::string k;
    for (USHORT i = 0; i < n; i++) {
        uintptr_t a = (uintptr_t)fr[i];
        if (a < 0x00400000 || a > 0x01400000) continue;   // LP2's code only
        char b[16]; _snprintf_s(b, _TRUNCATE, " %08X", (unsigned)a); k += b;
    }
    unsigned seen;
    { WkLock l; seen = g_akcTrace[k]++; }
    if (seen == 0) Log("lp1 unitsfx: AK_COMMON request from LP2:%s", k.c_str());
}
bool DropRes(const BYTE* res) {
    if (!g_on || !res) return false;
    char p[65] = {0};
    if (!CopyPath(res, p)) return false;
    for (char* q = p; *q; q++) *q = (char)tolower((unsigned char)*q);
    TraceAkCommon(p);
    for (const std::string& d : g_dropPrefix)   // Sound10 2026-11-29: LP2's player voice / costume foley / HM_COMMON
        if (strncmp(p, d.c_str(), d.size()) == 0) { g_dropped++; g_droppedPrefix++; return true; }
    if (g_drop.empty()) return false;
    for (const std::string& d : g_drop)
        if (d == p) { g_dropped++; return true; }
    return false;
}
void __fastcall hkSeAttach(BYTE* snd, void* edx, BYTE* res, int req, int owner, void* unit, int joint, int a6, int a7) {
    { void TracerNoteCaller(void*); TracerNoteCaller(_AddressOfReturnAddress()); }   // Tracer 2026-11-29: exact caller for door `who` (dev/tracer.cpp)
    if (g_on && res) SeTrace(res, req, unit, " attached");   // Sound9 (research, [LP1Test] SeTrace)
    if (DropRes(res)) return;
    if (g_on && res && VsDrop(res, unit)) return;           // Sound9: LP2's VS motion SEs (LP1's play instead)
    // Sound10 2026-11-29: "subst" rows for attached requests too (LP2's machine-gun fire loops WP_10 1 / 21..23 /
    // 26..28 / 31..33 / 38..40 / 43..45 / 48..50 of uWp30::vfunc_450: LP1's gun has no fire loop, only its per-shot
    // WP_0100 1): LP1's replacement at the unit (the gun), or nothing
    if (g_on && res && unit) {
        float up[3] = {0, 0, 0};
        Rd((const BYTE*)unit + 0x30, &up[0]); Rd((const BYTE*)unit + 0x34, &up[1]); Rd((const BYTE*)unit + 0x38, &up[2]);
        if (::Lp1UnitSfxSubst(res, req, up)) return;
    }
    int Lp1SeWallCb(int cb);   // Sound13 2026-12-09: LP1 shut-out zones (lp1_cuelog.cpp)
    a6 = Lp1SeWallCb(a6);
    oSeAttach(snd, edx, res, req, owner, unit, joint, a6, a7);
}

}  // namespace

// Sound12 2026-12-02: the reload. LP1 uWeapon::vfunc_341 0x008430A0 (the reload starts: timer from the weapon data
// +0x36, state 2) calls slot 352 0x00850390: the weapon's slot-0 bank (MG uWp01: WP_0100) request 5 attached to the
// weapon, 6 when its owner (+0x19A4) has +0xD90 bit 29 (set by the wire-hang acts uHm::actWireHang 0x00824330 /
// 0x00834040). LP2's twin uWeapon::vfunc_344 0x00C77C10 (thiscall, plain RET) asks the class's own reload SE inside it
// (MG uWp30::vfunc_468 0x00CD0D80: WP_10 11 at the gun): a "subst" row turns that into LP1's request 5; this hook says
// whether the owner (LP2 +0x2194 = LP1 +0x19A4) hangs on the wire (LP2 mUCharFlag0 +0xD7C bit 29, set the same way by
// LP2's twin 0x00C464A0) so that 5 becomes 6.
using Reload_t = void(__fastcall*)(u8* self, void* edx);
static Reload_t oReload = nullptr;
static void __fastcall hkReload(u8* self, void* edx) {
    bool prevIn = t_inReload, prevW = t_reloadWire;
    u8* owner = nullptr;
    uint32_t f0 = 0;
    t_inReload = g_on && !g_stage.empty();
    t_reloadWire = t_inReload && self && Rd(self + 0x2194, &owner) && owner && Rd(owner + 0xD7C, &f0) && (f0 & 0x20000000);
    oReload(self, edx);
    t_inReload = prevIn; t_reloadWire = prevW;
}
bool Lp1UnitSfxDrop(const BYTE* res) {
    if (g_on && res) SeTrace(res, -1, nullptr, " plain");   // Sound9 (research): lp1_cuelog's 0x00577010 / 0x00577060
    return DropRes(res);
}
// Sound10 2026-11-29: the same with the request number (lp1_cuelog's hooks: SeTrace shows it; via " plain" = 0x00577010,
// " at" = 0x00577060)
bool Lp1UnitSfxDropReq(const BYTE* res, int req, bool at) {
    if (g_on && res) SeTrace(res, req, nullptr, at ? " at" : " plain");
    return DropRes(res);
}
// Sound10 2026-11-29: one request of a bank named in unitsfx.txt ("bank <NAME> ..." rows: WP_COMMON_00, OM_860E, ...)
// at a position. Game thread. false = UnitSfx off, no LP1 stage data, no such bank here, or its files are missing.
bool Lp1UnitSfxPlayBank(const char* name, int req, const float* pos) {
    if (!g_on || g_stage.empty() || !name || !pos) return false;
    float p[3] = {0, 0, 0};
    if (!Rd(pos, &p[0]) || !Rd(pos + 1, &p[1]) || !Rd(pos + 2, &p[2])) return false;
    return PlayAt(name, req, p);
}
// Sound7 2026-11-26: an LP2 SE request at a position that LP1's own replace on LP1 stages (lp1_cuelog.cpp's 0x00577060
// hook asks first): true = handled (LP1's played instead, or dropped)
bool Lp1UnitSfxSubst(const BYTE* res, int req, const float* pos) {
    if (!g_on || g_subst.empty() || !res) return false;
    char p[65] = {0};
    if (!CopyPath(res, p)) return false;
    for (char* q = p; *q; q++) *q = (char)tolower((unsigned char)*q);
    for (const Subst& S : g_subst) {
        if (S.req != req || S.lp2 != p) continue;
        float q[3] = {0, 0, 0};
        if (pos) { Rd(pos, &q[0]); Rd(pos + 1, &q[1]); Rd(pos + 2, &q[2]); }
        int r1 = S.r1;
        if (t_inReload && r1 == 5) {   // Sound12 2026-12-02: LP1 uWeapon::vfunc_352 0x00850390: 5, or 6 on the wire
            g_reloads++;
            if (t_reloadWire) { r1 = 6; g_reloadWire++; }
        }
        if (r1 >= 0) PlayAt(S.b1, r1, q);
        if (S.r2 >= 0) PlayAt(S.b2, S.r2, q);
        g_substN++;
        return true;
    }
    return false;
}

// Board3 2026-11-28: one of your character's LP1 motion SEs (slot 0 = the player's se0 bank, HM_0000) at a position; lp1_vspilot.cpp plays LP1's climb / get-off motion SEs through it
bool Lp1UnitSfxPlayerSe(int slot, int req, const float* pos) {
    if (!g_on || g_stage.empty() || !pos) return false;
    auto it = g_classes.find("player");
    if (it == g_classes.end()) return false;
    if (slot != 0) return false;   // (the class row's se3 isn't kept; LP1's climb / get-off SEs are all slot 0)
    if (!g_heldThisStage) {        // our own reference to the bank for as long as its voices may play (see HeldBank)
        g_heldThisStage = true;
        auto bk = g_banks.find(it->second.se0);
        if (bk != g_banks.end() && BankRes(it->second.se0)) {
            const std::string& p = bk->second.path;
            HeldBank h{RawGet(kSpacDti, p.c_str()), NativeFile(p + ".srd") ? RawGet(kSrndDti, p.c_str()) : nullptr,
                       RawGet(kSreqDti, p.c_str()), 0};
            g_held.push_back(h);
        }
    }
    return PlayAt(it->second.se0, req, pos);
}

// Sound8 2026-11-28: an LP1 script act of a squad member (lp1_events.cpp ACT / ACTW) whose LP1 motion ours doesn't
// run as an LP2 act: ACT 0x1100 (turn to the move target: LP1 uHuman::vfunc_345 0x00830F20 plays 0xC / 0xD for a turn
// of up to 0x500 / 0x10000 of a circle, else 0xE / 0xF, by side) and ACT 0x4500 (hang from the ledge and drop: uHm::
// actWireHang 0x00824330 plays 0x318). Turns pass the point the member turns to.
void Lp1UnitSfxSquadAct(int handle, unsigned act, const float* target) {
    if (!g_on || g_stage.empty() || g_humSe.empty()) return;
    Lp1SquadMember m{};
    if (!Lp1SquadGet(handle, &m) || !m.unit || m.vs || !m.alive) return;
    u8* u = (u8*)m.unit;
    HumPlay& H = g_humPlay[u];
    H.seen = g_tick;
    double now = g_humNow;
    int lp1 = -1;
    if ((act & 0xFF) == 0 && (act >> 8) == 0x45) {
        lp1 = 0x318;
        H.dropping = true; H.dropY = m.pos[1]; H.lastY = m.pos[1];
    }
    else if ((act & 0xFF) == 0 && (act >> 8) == 0x11 && target) {
        if (now - H.turnAt < 0.85) return;   // LP1's turn (0xC..0xF, 17..25 frames) still runs: not restarted
        H.turnAt = now;
        float dx = target[0] - m.pos[0], dz = target[2] - m.pos[2];
        if (dx * dx + dz * dz < 100.f) return;
        float d = atan2f(dx, dz) * 180.f / 3.14159265f - m.yaw;
        while (d > 180.f) d -= 360.f;
        while (d < -180.f) d += 360.f;
        bool big = fabsf(d) > 0x500 * 360.f / 65536.f;
        lp1 = big ? (d <= 0.f ? 0xE : 0xF) : (d <= 0.f ? 0xC : 0xD);
    }
    else if ((act & 0xFF) == 2 && !m.leader) {   // CMD B n (requestAction(2, n)) of a member: uHm41::vfunc_94 LP1 0x0082AC30
        unsigned st = act >> 8;                    // 0x11..0x14: 0x319..0x31C (0x10: 0x310..0x314 by random, no SE rows)
        if (st >= 0x11 && st <= 0x14) lp1 = 0x308 + st;
        else if (st == 0x15) lp1 = 0x31C;          // 0x0082A790: 0x31C from 0 (0x16, 0x0082A860, goes on with it)
    }
    if (lp1 < 0) return;
    char k[48];
    _snprintf_s(k, _TRUNCATE, "S script %04X -> %X", act, lp1);
    g_humActs[k]++;
    HumBegin(u, H, lp1, 0.f, false, now);
}

// Sound11 2026-11-30: the heal starts (LP2's heal machine, its begin 0x00C76D60 = port of LP1 uHm::healBegin 0x0083D340;
// lp1_teng.cpp's hook calls this after it). LP1's begin spawns the heal effects 0x5000006 / 0x5000005 and plays slot 3
// (HM_COMMON_00) request 0x20 at the human (0x0068D550, owner the human), once while its effect flag +0x1140 bit 8 is
// off (the heal's glow). Ours: at each heal begin of you / a squad member on an LP1 stage.
void Lp1UnitSfxHealBegin(void* unit) {
    if (!g_on || g_stage.empty() || !unit) return;
    char who = 0;
    const Klass* K = HumKlass((u8*)unit, &who);
    float p[3];
    if (!K || !Rd((u8*)unit + 0x30, &p[0]) || !Rd((u8*)unit + 0x34, &p[1]) || !Rd((u8*)unit + 0x38, &p[2])) return;
    if (PlayAt(K->se3, 0x20, p)) g_healSe++;
    char k[48];
    _snprintf_s(k, _TRUNCATE, "%c heal begin -> HM_COMMON_00 32", who);
    if (g_humActs.size() < 400 || g_humActs.count(k)) g_humActs[k]++;
}

// GreenEye 2026-11-28: one of an LP1 Akrid's own SE slots (0 = its class bank, 3 = AK_COMMON_00; unitsfx.txt "akrid"
// rows) at a position: lp1_greeneye.cpp's part-break SE (LP1 0x00781460: uAk10 slot 0 request 0x35 at the shape).
// Game thread. false = UnitSfx off, the class has no row here, or the bank is missing.
bool Lp1UnitSfxPlayClass(void* unit, int slot, int req, const float* pos) {
    DWORD ty = 0;
    if (!g_on || !unit || !pos || !Rd((const BYTE*)unit + 0x1C, &ty)) return false;
    auto t = g_akType.find((int)(ty >> 16));
    if (t == g_akType.end()) return false;
    auto k = g_akrid.find(t->second);
    if (k == g_akrid.end()) return false;
    return PlayAt(slot == 0 ? k->second.se0 : slot == 3 ? k->second.se3 : std::string(), req, pos);
}

void Lp1AkSoundInstall();   // lp1_aksound.cpp (Sound14)

void Lp1UnitSfxInstall() {
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    g_firstSight = GetPrivateProfileIntW(L"LP1Test", L"AkridFirstSight", 1, ini.c_str()) != 0;
    g_on = GetPrivateProfileIntW(L"LP1Test", L"UnitSfx", 1, ini.c_str()) != 0;
    g_cull = (float)GetPrivateProfileIntW(L"LP1Test", L"UnitSfxCull", 2500, ini.c_str());
    if (!g_on) { Log("lp1 unitsfx: off ([LP1Test] UnitSfx=0)"); return; }
    bool ok = HookCode((void*)0x009B7C40, (void*)hkFootSe, (void**)&oFootSe, "uCharacterBase::vfunc_332 0x009B7C40 (LP1 footsteps, Sound5)");
    if (ok) Lp1MissionAddHook(&kHook);
    bool im = HookCode((void*)0x00834DD0, (void*)hkMatSe, (void**)&oMatSe, "sPlanet2Sound material SE 0x00834DD0 (LP1 bullet hits by LP1 floor material, Sound8)");
    bool uh = HookCode((void*)0x00DEB4B0, (void*)hkShellHitUnit, (void**)&oShellHitUnit, "uShell00::vfunc_93 0x00DEB4B0 (LP1 WP_COMMON_00 0 on unit hits, Sound8)");
    Log("lp1 unitsfx: LP1 bullet hit sounds %s%s", im ? "on" : "NOT HOOKED", uh ? "" : " (unit hits NOT HOOKED)");
    bool at = HookCode((void*)0x00577090, (void*)hkSeAttach, (void**)&oSeAttach, "sSound SE request attached 0x00577090 (LP2 Akrid banks dropped on LP1 stages, Sound6)");
    Log("lp1 unitsfx: LP1 Akrid motion SEs %s", at ? "on" : "on (LP2's own class banks NOT dropped: hook failed)");
    // Sound9 2026-11-29: debris contacts (uOm862e family), uAk09 part hits; VS motion SEs need no hook (OnFrame) but the
    // drop of LP2's VS bank rides on the 0x00577090 hook above
    bool hc = HookCode((void*)0x00D57650, (void*)hkOmContact, (void**)&oOmContact, "uOm862e::vfunc_35 0x00D57650 (LP1 debris contact SEs, Sound9)");
    bool ah = HookCode((void*)0x00A2A8B0, (void*)hkAkHit, (void**)&oAkHit, "uAk09::vfunc_178 0x00A2A8B0 (LP1 Akrid part-hit SEs, Sound9)");
    Log("lp1 unitsfx: LP1 debris contact SEs %s, Akrid part hits %s, VS motion SEs on%s", hc ? "on" : "NOT HOOKED", ah ? "on" : "NOT HOOKED",
        at ? "" : " (LP2's VS bank NOT dropped)");
    bool hh = HookCode((void*)0x00C53070, (void*)hkHumHit, (void**)&oHumHit, "uHuman::vfunc_184 0x00C53070 (LP1 HM_COMMON_00 hit SEs on humans, Sound11)");
    Log("lp1 unitsfx: LP1 human hit SEs (HM_COMMON_00 0 / 1 / 5 / 6) %s", hh ? "on" : "NOT HOOKED");
    bool vf = HookCode((void*)0x009D2AF0, (void*)hkHitFx, (void**)&oHitFx, "hit effect 0x009D2AF0 (kind capture for LP1 VS hit SEs, Sound11)");
    bool vh = vf && HookCode((void*)0x00B1EC00, (void*)hkVsHit, (void**)&oVsHit, "uVitalSuit::vfunc_178 0x00B1EC00 (LP1 VS_COMMON hit SEs, Sound11)");
    Log("lp1 unitsfx: LP1 VS hit SEs (VS_COMMON 0x4B / 0x19 / 0x1A / 0x1B / 0x55) %s", vh ? "on" : "NOT HOOKED");
    // Sound12 2026-12-02: reloads (LP1 WP_0100 5 / 6), VS armour hits (VS_COMMON 0x59)
    bool rl = HookCode((void*)0x00C77C10, (void*)hkReload, (void**)&oReload, "uWeapon::vfunc_344 0x00C77C10 (LP1 reload SE 5 / 6 on the wire, Sound12)");
    bool va = HookCode((void*)0x00B67EF0, (void*)hkVsArmor, (void**)&oVsArmor, "uVs04::vfunc_745 0x00B67EF0 (LP1 VS_COMMON 0x59, Sound12)");
    Log("lp1 unitsfx: LP1 reload SEs %s, VS armour hit SE %s", rl ? "on" : "NOT HOOKED", va ? "on" : "NOT HOOKED");
    Lp1AkSoundInstall();   // Sound14 2026-12-22: Akrid hit / death / nest / part sounds
    g_actLog = GetPrivateProfileIntW(L"LP1Test", L"ActLog", 0, ini.c_str()) != 0;   // Sound12 (research)
    bool gc = HookCode((void*)0x00DF52C0, (void*)hkShellContact, (void**)&oShellContact, "uShell01::vfunc_35 0x00DF52C0 (LP1 grenade contact SEs, Sound12)");
    bool gb = HookCode((void*)0x00DFABD0, (void*)hkShellBlast, (void**)&oShellBlast, "uShell01::vfunc_111 0x00DFABD0 (LP1 grenade blast SE, Sound12)");
    Log("lp1 unitsfx: LP1 grenade sounds: contacts %s, blast %s", gc ? "on" : "NOT HOOKED", gb ? "on" : "NOT HOOKED");
    {
        wchar_t w[128] = {0};
        GetPrivateProfileStringW(L"LP1Test", L"SeTrace", L"", w, 128, ini.c_str());
        for (wchar_t* q = w; *q; q++) g_seTrace += (char)towlower(*q);
        if (!g_seTrace.empty()) Log("lp1 unitsfx: SE trace on for bank paths with '%s' ([LP1Test] SeTrace)", g_seTrace.c_str());
    }
    Log("lp1 unitsfx: %s ([LP1Test] UnitSfx: LP1 footsteps / step request for you and the squad on LP1 stages)", ok ? "on" : "NOT HOOKED");
}
