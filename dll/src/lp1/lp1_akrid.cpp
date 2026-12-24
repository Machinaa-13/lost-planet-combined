// LP1's own Akrid looks, sizes and nests on LP1 stages (Kin2, 2026-11-07). Chris: "I think the Akrid sizes might be
// too big on LP1?" Mirror measured it (notes\lp1-missions.md "Akrid sizes, LP1 vs ours: measured"): the map is 1:1;
// the differences are LP2 bodies and LP2 class code standing in for LP1's. Notes: notes\lp1-missions.md "LP1 Akrid
// looks, sizes, nests and uAk31 (Kin2, 2026-11-07)", notes\engine\units-and-characters.md "Akrid size roll, nests".
//
// 1. Models. work\lp1-port\lp1_akrid.py converts LP1's nest `ak0d` (for uAk0D / uAk0E, which LP2 draws with its 5 m
//    egg sac ak65) into lpc\akrid\ and writes lpc\akrid\redirect_lp1_akrid.txt. Lp1AkridTables() hands it to
//    lp1_redirect.cpp, which appends it to every LP1 table set (like Kin's character tables): LP1 stages only.
//    [LP1Test] Lp1AkridModels=1 (0 = LP2's ak65).
//    LP1's ak0b (uAk0B) is converted too (lpc\akrid\redirect_lp1_akrid_ak0b.txt) but OFF by default: LP2's ak0b is
//    the same creature (same skeleton, same texture layout at twice the resolution); the "orange three-lobed" look
//    in Mirror's pair is the open-shell pose of motion 0x35, which LP1's uAk0B plays too (its wait act 0x00763C50).
//    [LP1Test] Lp1AkridAk0B=1 swaps in LP1's mesh, textures and LP1's 6 motions LP2 redid.
// 2. Size roll. LP2's Akrid set-ups call FUN_00B15180 (random size by model number: 0.8 / 1.0 / 1.1 / 1.2 ..., then
//    uCharacterBase::vfunc_223 multiplies mCharScaleReq +0xCB0 and applies it). LP1's copy FUN_007BAFF0 is called by
//    uAk00 / 01 / 05 / 09 / 0f / 11 / 15 only; LP2 added it to uAk0B::vfunc_52 (call at 0x00A3EE84). LP1 draws every
//    uAk0B at its record scale (Mirror: 1.0 x19; ours 1.0 / 1.1 / 1.2). On LP1 stages the call from uAk0B's set-up
//    (return address 0x00A3EE89) applies 1.0 instead of the roll; every other class rolls as in LP1 (same table).
//    [LP1Test] Lp1AkridSizes=1.
// 3. Nests without a target. LP2's nest / generator thinks only act once the unit has a target (uCharacterBase
//    mpTarget +0x1194): uAk0E's think (LP2 0x0177D760) issues ACT 0x102 (one child, uAk0E::vfunc_94 case 1) about
//    every 3 s, uAk0D's issues ACT 0x002 (the batch, vfunc_94 case 0). LP1's nests fill up before you arrive
//    (Mirror's LP1 runs, Match: one child at the wake, then one every 2.8 s; generators burst at the wake). On LP1
//    stages, for an awake, set-up nest that is idle (act 0 mode 0), not frozen by a cut-scene (cUnit +4 bit 0x400)
//    and has no target:
//      uAk0E type 0: one child at the wake; then one every 2.8 s only if userData[0] is 0 or you are within
//                    userData[0] cm (XZ) of it (LP1, s104: group 1 (ud0 0) fills to its 4, group 5 (ud0 10..18 m)
//                    stays at one each). Each child while canGenerate (0x00A45C10: alive < mInitNum, budget
//                    mTotalNum left): generateChild 0x00A487D0 (type userData[3], appear 1) + motion 1, as LP2's
//                    own act 0x102 step 0 (0x00A49520);
//      uAk0D (any type) and uAk0E type 1: once, the unit's own act 0 mode 2 handler (vtable slot 94: spawn the batch
//                    min(userData[1], [2]) and, for types 1 / 2, remove itself), as the think's ACT 0x002 would.
//      uAk31 (LP1's invisible spawner, placed again by lp1_osf.py): its act 1 body 0x00A860D0 every 2.8 s while you
//                    are within userData[0] (s102: LP1 releases its uAk89 under notarget, LP2's think doesn't).
//    With a target LP2's think runs them as before. [LP1Test] Lp1Nests=1 (0 = LP2's way), Lp1NestInterval=2.8.
#include "../lpc.h"
#include "../unitclass.h"   // Cine9: UnitHas
#include "mission.h"
#include "../lp2_locks.h"   // Hang 2026-11-25: Lp2LockSnap / Lp2LockFault
#include <cstdio>
#include <cstring>
#include <string>
#include <unordered_map>
#include <intrin.h>

void* Lp1FxSpawnFree(const char* efl, const float pos[3]);   // lp1_fx.cpp (Dead1 2026-12-09)
bool Lp1FxLoadResList(const char* rel);                      // lp1_fx.cpp

#pragma intrinsic(_ReturnAddress)

bool Lp1BossStageUp();   // lp1_boss.cpp: an LP1 stage is up (aArea_1_08 + an LP1 table set)

// Hive10 2026-12-23: lp1_shadowlights.cpp
int Lp1LightWatch(const float* c, uint32_t group);
void Lp1LightWatchMove(int i, const float* c);
void Lp1LightWatchEnd(int i);
int Lp1LightWatchSum(int i, float* sh);

namespace {

using u8 = uint8_t;
using Roll_t = void(__fastcall*)(u8* unit);                                  // FUN_00B15180 (ECX = unit; plain RET)
using Scale_t = void(__thiscall*)(u8* unit, float x, float y, float z, float w);   // vtable +0x37C (vfunc_223)
using CanGen_t = bool(__fastcall*)(u8* unit);                                // 0x00A45C10 (plain RET)
using GenChild_t = unsigned(__thiscall*)(u8* unit, unsigned type, unsigned appear);   // 0x00A487D0 (RET 8)
using Act_t = void(__thiscall*)(u8* unit);                                   // vtable slot 94 (act mode 2)
using PlayMot_t = void(__fastcall*)(u8* self, void* edx, unsigned motion, float blend, float start, float speed, unsigned attr);

constexpr uintptr_t kRoll = 0x00B15180;
constexpr uintptr_t kRetAk0B = 0x00A3EE89;        // after the call in uAk0B::vfunc_52 (0x00A3EAD0)
constexpr uintptr_t kCanGen = 0x00A45C10, kGenChild = 0x00A487D0;
constexpr uintptr_t kVtAk0D = 0x0142B080, kVtAk0E = 0x0142B8A8, kVtAk31 = 0x01439098;
constexpr uintptr_t kAk31Spawn = 0x00A860D0;      // uAk31 act 1 body (fastcall, plain RET)
constexpr uintptr_t kPlanetUnit = 0x018D0CD0;     // g_sPlanetUnit: line i at +0x20 + 0x18 i, first unit +0xC
constexpr int kAkridLine = 23;
constexpr uint32_t kMove = 0x400;                 // cUnit +4: moves (lp1_demo.cpp clears it under a cut-scene)

Roll_t oRoll;
int g_models = 1, g_sizes = 1, g_nests = 1, g_ak0b = 0;
int g_ownTick = 1;                // Map104: [LP1Test] Lp1NestOwnTick (LP2's child act spawns nothing; our 2.8 s tick only)
long g_lp2ChildActs;              // Map104: LP2 child acts (0x102 step 0) that spawned nothing
using ChildAct_t = void(__fastcall*)(u8* unit);   // LP2 FUN_00A49520: uAk0E act 0x102 step 0 (plain RET)
ChildAct_t oChildAct;
float g_handover = 3.5f;          // Map104: [LP1Test] Lp1NestHandover (s after LP2's last act on the nest; 0 = off)
float g_interval = 2.8f;
volatile LONG g_fixed, g_rolled;
long g_nestKids, g_batches, g_ak31Kids;

struct V3 { float x, y, z; };
struct Nest { double seen = -1, last = -1, lp2Act = -1; bool batched = false; int burst = 0; };   // Map104: lp2Act
std::unordered_map<u8*, Nest> g_nestState;

template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

bool ApplyScale1(u8* unit) {
    Lp2LockSnap lp2snap82;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try {
        ((Scale_t)(*(void***)unit)[0x37C / 4])(unit, 1.f, 1.f, 1.f, 1.f);
        return true;
    } __except (Lp2LockFault(GetExceptionCode(), lp2snap82, "lp1_akrid.cpp:82")) { return false; }
}

void __fastcall hkRoll(u8* unit) {
    void* ret = _ReturnAddress();
    if (g_sizes > 0 && (uintptr_t)ret == kRetAk0B && Lp1BossStageUp()) {
        // LP1's uAk0B never rolls: keep the record's scale (vfunc_223 with 1.0 = what LP2 does for its +0x1D0D case)
        if (ApplyScale1(unit)) { InterlockedIncrement(&g_fixed); return; }
    }
    InterlockedIncrement(&g_rolled);
    oRoll(unit);
}

// ---------------------------------------------------------------- nests (game thread, mission frame)
bool SafeCanGen(u8* u, bool* out) { Lp2LockSnap lp2snap99; __try { *out = ((CanGen_t)kCanGen)(u); return true; } __except (Lp2LockFault(GetExceptionCode(), lp2snap99, "lp1_akrid.cpp:99")) { return false; } }
bool SafeGenChild(u8* u, unsigned type, unsigned* out) {
    Lp2LockSnap lp2snap101;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try { *out = ((GenChild_t)kGenChild)(u, type, 1); return true; } __except (Lp2LockFault(GetExceptionCode(), lp2snap101, "lp1_akrid.cpp:101")) { return false; }
}
using Ak0DChild_t = bool(__fastcall*)(u8* unit);                            // 0x00A44F90 = LP1 FUN_0076DB70 (one child)
constexpr uintptr_t kAk0DChild = 0x00A44F90;
float g_trickle = 0.51f, g_trickleRest = 2.5f;   // [LP1Test] Lp1NestTrickle / Lp1NestTrickleRest (Akfix)
long g_trickleKids;
bool SafeAk0DChild(u8* u, bool* ok) { Lp2LockSnap lp2snap107; __try { *ok = ((Ak0DChild_t)kAk0DChild)(u); return true; } __except (Lp2LockFault(GetExceptionCode(), lp2snap107, "lp1_akrid.cpp:107")) { return false; } }
bool SafeAct2(u8* u) { Lp2LockSnap lp2snap108; __try { ((Act_t)(*(void***)u)[94])(u); return true; } __except (Lp2LockFault(GetExceptionCode(), lp2snap108, "lp1_akrid.cpp:108")) { return false; } }
bool SafePlay(u8* u, unsigned mot, float blend, float speed) {
    Lp2LockSnap lp2snap110;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try { ((PlayMot_t)(*(void***)u)[0x38C / 4])(u, nullptr, mot, blend, 0.f, speed, 4); return true; }
    __except (Lp2LockFault(GetExceptionCode(), lp2snap110, "lp1_akrid.cpp:110")) { return false; }
}

// userData[0] (mUserWork_0, +0xB88) as a range in cm: 0 = anywhere, else you within it (XZ)
bool InRange(u8* u) {
    uint32_t range = 0;
    Rd(u + 0xB88, &range);
    if (!range) return true;
    u8* pl = (u8*)Lp1MissionPlayer();
    V3 pp{}, np{};
    if (!pl || !Rd(pl + 0x30, &pp) || !Rd(u + 0x30, &np)) return false;
    float dx = pp.x - np.x, dz = pp.z - np.z;
    return dx * dx + dz * dz <= (float)range * (float)range;
}

// uAk31 (LP1's invisible spawner; LP2 has the class): LP1 releases its child (userData[6]) without a target too
// (s102 groups 2 / 3: LP1 11 uAk89 under notarget, ours 7 = the placed ones). Its act 1 (vfunc_92 -> 0x00A860D0)
// spawns one while spawned < total (userData[4] / 100) and alive < cap (userData[4] % 100); at the total, variant 0
// removes itself. We call it every interval while you are within userData[0] (its think's range) and it has no target.
void Ak31Frame(u8* u, double now) {
    uint32_t f = 0, d80 = 0, act = 0;
    u8* target = nullptr;
    if (!Rd(u + 4, &f) || !((f & 7) == 1 || (f & 7) == 2) || !(f & kMove)) return;
    if (!Rd(u + 0xD80, &d80) || ((d80 >> 21) & 1)) return;
    if (!Rd(u + 0x18, &act) || (act & 0xFF) == 0) return;
    if (!Rd(u + 0x1194, &target) || target) return;
    if (((act >> 8) & 0xFFFF) != 0) return;
    Nest& n = g_nestState[u];
    if (n.seen < 0) n.seen = now;
    if (now - n.seen < 0.3 || (n.last >= 0 && now - n.last < g_interval) || !InRange(u)) return;
    int before = 0, after = 0;
    Rd(u + 0x2354, &before);
    Lp2LockSnap lp2snap143;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try { ((Roll_t)kAk31Spawn)(u); } __except (Lp2LockFault(GetExceptionCode(), lp2snap143, "lp1_akrid.cpp:143")) { return; }
    n.last = now;
    if (Rd(u + 0x2354, &after) && after > before) g_ak31Kids += after - before;
}

// Map104 2026-12-02 (parity s104-TI07, interval): LP2's own uAk0E think runs act 0x102 about every 3.03 s, LP1 one child
// every 2.8 s. On LP1 stages a type-0 uAk0E's act 0x102 step 0 does what LP2's does on success (pulse motion 1, +0xCC0
// |= 0x100, next step) without generateChild; the children come from NestFrame's 2.8 s tick alone.
void __fastcall hkChildAct(u8* u) {
    uintptr_t vt = 0; u8 type = 0xFF, step = 0xFF, d4 = 0;
    if (g_nests > 0 && g_ownTick && Lp1BossStageUp() && Rd(u, &vt) && vt == kVtAk0E && Rd(u + 0x2350, &type) && type == 0 &&
        Rd(u + 0x1B, &step) && step == 0 && Rd(u + 0x1E, &d4) && d4 != 0xD4) {
        float speed = 1.f;
        Rd(u + 0xD4C, &speed);
        SafePlay(u, 1, 4.f, speed);
        uint32_t st = 0;
        if (Rd(u + 0xCC0, &st)) { __try { *(uint32_t*)(u + 0xCC0) = st | 0x100; *(u8*)(u + 0x1B) = 1; } __except (EXCEPTION_EXECUTE_HANDLER) {} }
        g_lp2ChildActs++;
        return;
    }
    oChildAct(u);
}

void NestFrame(u8* u, uintptr_t vt, double now) {
    uint32_t f = 0, d80 = 0, act = 0;
    u8* target = nullptr;
    if (!Rd(u + 4, &f) || !((f & 7) == 1 || (f & 7) == 2) || !(f & kMove)) return;   // dead / frozen by a cut-scene
    if (!Rd(u + 0xD80, &d80) || ((d80 >> 21) & 1)) return;                             // dormant (not woken yet)
    if (!Rd(u + 0x18, &act) || (act & 0xFF) == 0) return;                             // set-up (vfunc_52) not run yet
    Nest& n = g_nestState[u];
    if (n.seen < 0) n.seen = now;
    if (vt == kVtAk0D && Rd(u + 0x1194, &target) && target) {
        // Akfix 2026-11-24: LP1's uAk0D think acts at the wake with or without a target (batch for types 1 / 2, act
        // 0x102 bursts for type 0). LP2's think with a target batches every type, later (Parity's s223 tour: group 41's
        // 12 came 15 s after the wake, group 30's 23 at once). A uAk0D on an LP1 stage never keeps a target here.
        __try { *(u8**)(u + 0x1194) = nullptr; } __except (EXCEPTION_EXECUTE_HANDLER) { return; }
        target = nullptr;
    }
    u8 type = 0;
    Rd(u + 0x2350, &type);                                                             // mGeneratorType (both classes)
    // Map104 2026-12-02: with LP1's own tick (hkChildAct) a type-0 uAk0E's children are ours, target or not (LP1: one
    // every 2.8 s either way), and LP2's (now empty) child act 0x102 doesn't count as busy.
    bool own = g_ownTick && vt == kVtAk0E && type == 0;
    if (!Rd(u + 0x1194, &target) || (target && !own)) return;                         // LP2's think has it
    bool childAct = own && ((act >> 8) & 0xFFFF) == 0x0102;
    if (((act >> 8) & 0xFFFF) != 0 && !childAct) { n.lp2Act = now; return; }       // busy: act / mode not 0 / 0
    // Akfix 2026-11-24: LP1's uAk0D think (cThinkEmAk0D 0x006E7400) asks for the batch (2, 0) only for types 1 / 2;
    // a type-0 uAk0D runs act 0x102 (LP1 FUN_0076DE20 = LP2 FUN_00A45310): one child, then up to 4 per act, and the
    // think asks again. s223 group 30 (2 uAk0D, type 0), measured in Parity's LP1 run: one child per nest every
    // 0.51 s, 4 per burst, the next burst ~2.2-2.9 s later (ours made all 23 at the wake).
    if (vt == kVtAk0D && type == 0) {
        if (now - n.seen < 0.3) return;
        if (n.last >= 0 && now - n.last < (n.burst >= 4 ? g_trickleRest : g_trickle)) return;
        if (n.last >= 0 && !InRange(u)) return;
        if (n.burst >= 4) n.burst = 0;
        bool ok = false;
        if (!SafeAk0DChild(u, &ok) || !ok) { n.last = now; n.burst = 4; return; }   // full / budget spent: rest, then try again
        n.last = now;
        n.burst++;
        g_nestKids++;
        g_trickleKids++;
        float speed = 1.f;
        Rd(u + 0xD4C, &speed);
        SafePlay(u, 3, 0.f, speed);                                                     // LP2's own child motion (FUN_00A45310)
        return;
    }
    bool batch = vt == kVtAk0D || type == 1;
    if (batch) {
        if (n.batched || now - n.seen < 0.3) return;
        n.batched = true;
        int spawned = 0, before = 0;
        Rd(u + 0x2354, &before);
        if (SafeAct2(u)) {
            if (Rd(u + 0x2354, &spawned)) g_nestKids += spawned - before;
            g_batches++;
            Lp1MissionLog("akrid: %s %p (type %d) without a target: LP1's batch at the wake, %d children",
                          vt == kVtAk0D ? "uAk0D" : "uAk0E", u, type, spawned - before);
        }
        return;
    }
    if (n.last >= 0 && now - n.last < g_interval) return;
    // Map104 2026-12-02 (parity s104-TI07): LP2's own think now runs a uAk0E's child act (0x102: FUN_00A49520 ->
    // generateChild) every ~3.03 s even without a target (LP2m, our tick set to 10 s: children at 3.17 / 6.20 / 9.22).
    // Our tick on top made two at once (tour: 56.0 / 59.2 x2 / 62.2; LP2m 0.03 / 3.16 x2 / 6.13; LP1 one every 2.8 s).
    // So while LP2's think is acting on the nest (any act within [LP1Test] Lp1NestHandover s, default 3.5) our tick
    // stays out; the wake child (n.last < 0) and nests LP2 leaves alone are unchanged.
    if (!g_ownTick && n.last >= 0 && n.lp2Act >= 0 && now - n.lp2Act < g_handover) return;
    if (n.last >= 0) {
        // After the first child, LP1 goes on without a target only for nests with userData[0] = 0, or while you are
        // within userData[0] cm (XZ) of the nest: s104 group 1 (ud0 0) fills to its 4, group 5 (ud0 10..18 m) stays at
        // one child each until you come close (Mirror's LP1 snapshots: 8 = 3 placed + 5 for the whole tour).
        if (!InRange(u)) return;
    }
    bool can = false;
    if (!SafeCanGen(u, &can) || !can) return;
    u8 childType = 0;
    Rd(u + 0x2358, &childType);
    unsigned ok = 0;
    if (!SafeGenChild(u, childType, &ok) || !(ok & 0xFF)) return;
    n.last = now;
    g_nestKids++;
    float speed = 1.f;
    Rd(u + 0xD4C, &speed);                                                              // mBaseMotSpd
    SafePlay(u, 1, 4.f, speed);                                                         // LP2's child pulse (0x00A49520)
}

// 4. Frozen Akrid drawn as white silhouettes (Chris 2026-11-07, s102: "can we fix the transparency, I think it's
//    supposed to be sort of clear"). LP2 draws a frozen Akrid (the ice death in snow areas, and LP1's placed frozen
//    corpses: uAk89 variant 16 = act (4, 0x83), as LP1) with its freeze shader: uCharacterBase +0x1D94 = 1, shader
//    kind byte +0xB22 = 1 (freeze textures model\ice_*), freeze work +0x1D88 type 0 (ice). That shader is lit almost
//    only by the hemisphere light of the unit's light group. LP2's own 1-08 hemisphere is tiny (0.03 / 0.1); the LP1
//    stages' converted Light scheduler (env_mod.py) sets LP1's hemisphere x 1.5 (1.15) on the same group 0x2000 for
//    the scenery look, and the ice shader saturates to flat white (measured: LP2's 1-08 Light SDL with only the LP1
//    hemisphere = white, with only LP1's sun / directions / shadow = ice). Fix: on LP1 stages a frozen unit's light
//    group (uBaseModel +0x14C) takes LP2's character rig 0x10000 (the scheduler's HM_Light objects, LP2's own values,
//    left alone by env_mod) instead of 0x2000: a blue, see-through ice body as in LP2 and close to LP1's.
//    [LP1Test] Lp1IceLight=1. Hive10 2026-12-23: 2 is the default now, see IceUnlit.
int g_iceLight = 2;
long g_iceFixed;
// Kin2 2026-11-07 (Chris: "sort of clear and also show the T-energy inside the body"): LP1's frozen Akrid is
// see-through ice with the orange T-ENG glowing inside (LP1 had mIceTransparency / mTransmit for it; LP2's freeze shader
// dropped both). LP2 still blends per material in the freeze technique: uCharacterBase::vfunc_24 0x009B9860 (per
// material, when the model's materials are dirty: uPlanetModel +0xB20 bit 0x4000000) marks freeze materials translucent
// (flag 0x8000000 while cShaderParam +0x50 != 0) and, with uCharacter mUCharFlag2 +0xD84 bit 0x20000000, writes
// mMaterialTransparency[material] (+0xD0C, u8[32]) / 255 into the material's alpha (+0x5C). So: alpha
// [LP1Test] Lp1IceAlpha (default 128) on every material, and LP2's own T-ENG pickup glow
// (effect\efl_OM\act_om7000_ikd_Ewaiting, the waiting glow of a uOm7000 thermal-energy pickup) at the unit's root
// joint (joint 0 = the body's centre), [LP1Test] Lp1IceCore copies (default 1, was 3, staggered; 0 = off) Lp1IceCoreLift cm higher (30), kept there while the
// unit stays frozen. The effect is fetched cache-only: it is resident (arcXmlTmpPC\aPowerOn.arc), and a missing file
// would be fatal to LP2's loader.
int g_iceAlpha = 128, g_iceCore = 3, g_iceLift = 30;
// Dead1 2026-12-09 (P3, parity m01-EN02): the glow stand-in was far too big. Measured (s104, frozen uAk0B, same camera
// pose relative to the body, unit mask from a shot without the unit): LP1's orange / red core pixels are 0.2-1 % of the
// unit's pixels, ours with one full-size pickup glow 19-37 % (a red ball wider than the Akrid). The glow effect's own
// scale (uCoord mScale +0x50) is now set every frame: [LP1Test] Lp1IceCoreScale (x the class factor below).
// Lp1IceTransp: the freeze work's mTransparency (+0x6C) once the freeze has ended (LP1 0x007031B0 ends at 0.3, LP2
// 0x009C9ED0 at 0.7; -1 = leave LP2's). Both are re-read at every stage load (tuning: write ini + warp).
// Measured after (same poses, 3-5 kills; work\scratch\dead1\cmp_core2.png, cmp_t5.png): the mScale write barely
// shrinks LP2's glow (scale 0.2: orange + red 8-9 %, 0.05: 13-15 %; its halo is a screen-size sprite), so the core is now
// LP1's own T-ENG pickup glow, the converted twin set om700005_g0 (the smallest amount group; lpc\fx\twin, lp1_fxtwin.py):
// orange + red 1.1-2 % (LP1 0.2-1.3 %), a small red-orange spot in the body. mTransparency end 0.5: see-through (unit vs
// background correlation, front pose) 0.48 vs LP1 0.49 (LP2's 0.7: 0.14-0.38), brightness std 58 vs LP1 65; LP1's own 0.3
// is as see-through (0.31-0.46) but loses all the sparkle (std 36, no white vs LP1 4 %).
float g_iceScale = 1.f, g_iceTransp = 0.5f;
std::string g_iceEfl;   // Dead1 2026-12-09: [LP1Test] Lp1IceCoreEfl (default lpc\fx\twin\om700005_g0; "lp2" = LP2's pickup glow)
int g_iceEflFails;
void IceTunables();
long g_coreSpawns;
constexpr uintptr_t kGetResource = 0x0049FE10, kResMgr = 0x018D0CCC, kEflGetDTI = 0x0067FA10;
constexpr uintptr_t kSpawn = 0x008424A0, kEffectMgr = 0x018DE7F0;
constexpr int kEffectLine = 0x30;
const char* const kCoreEfl = "effect\\efl_OM\\act_om7000_ikd_Ewaiting";
using GetResource_t = void*(__fastcall*)(void* self, void* edx, void* dti, const char* path, uint32_t flags);
using Spawn_t = u8*(__thiscall*)(void* mgr, void* efl, const float* pos, const float* rot, uint32_t p4, float loopFrame);
using Kill_t = void(__thiscall*)(u8* unit);
constexpr int kMaxGlows = 4;
// exits: AreaExitCount() when the glows were spawned. Effects come back at the same addresses after a stage change, so a
// glow of an earlier area instance is never killed or moved (Crash.md; GreenEye2 2026-11-29).
struct Frozen { int watch = -1; bool unlit = false; u8* fx[kMaxGlows] = {}; double tried = -1; bool seen = false; unsigned exits = AreaExitCount(); };
std::unordered_map<u8*, Frozen> g_frozen;
void* g_coreRes = nullptr;
bool g_coreLooked = false;

void* CoreRes() {
    if (g_coreLooked) return g_coreRes;
    g_coreLooked = true;
    void* dti = nullptr;
    void* mgr = nullptr;
    __try { const u8* q = (const u8*)kEflGetDTI; dti = q[0] == 0xB8 ? *(void**)(q + 1) : nullptr; }
    __except (EXCEPTION_EXECUTE_HANDLER) { dti = nullptr; }
    Rd((void*)kResMgr, &mgr);
    if (!dti || !mgr) return nullptr;
    __try { g_coreRes = ((GetResource_t)kGetResource)(mgr, nullptr, dti, kCoreEfl, 0x80); }   // cache only
    __except (EXCEPTION_EXECUTE_HANDLER) { g_coreRes = nullptr; }
    Lp1MissionLog("akrid: frozen Akrid core glow %s %s", kCoreEfl, g_coreRes ? "found" : "not loaded here (no glow)");
    return g_coreRes;
}
bool FxAlive(u8* fx, unsigned exits) {
    if (!fx || exits != AreaExitCount()) return false;
    u8* su = nullptr;
    u8* e = nullptr;
    if (!Rd((void*)kPlanetUnit, &su) || !su || !Rd(su + 0x20 + kEffectLine * 0x18 + 0xC, &e)) return false;
    for (int guard = 0; e && guard < 16384; guard++) {
        if (e == fx) return true;
        if (!Rd(e + 0xC, &e)) break;
    }
    return false;
}
void FxKill(u8* fx, unsigned exits) {
    if (!FxAlive(fx, exits)) return;
    Lp2LockSnap lp2snap287;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try { ((Kill_t)(*(void***)fx)[12])(fx); } __except (Lp2LockFault(GetExceptionCode(), lp2snap287, "lp1_akrid.cpp:287")) {}
}
bool RootJoint(u8* u, V3* out) {
    uint32_t n = 0;
    u8* arr = nullptr;
    return Rd(u + 0x250, &n) && n && n < 512 && Rd(u + 0x254, &arr) && arr && Rd(arr + 0x80, out) && out->x == out->x;
}
// Dead2 2026-12-09: the mean of all joint origins (uModel +0x250 count byte, +0x254 joints 0x90 each, origin +0x80).
// uAk0B: = the root (within 7 cm), so its glow stays where it was measured; the big Dongo (uAk00) stands up in its frozen
// pose and the root sits at the ground, where its glow was out of the body (LP1's frozen Dongo shows its glow spots in
// the body). [LP1Test] Lp1IceCoreAt 0 = root, 1 = joint mean, 2 = hub joint (default, below).
int g_iceAt = 2;
bool BodyCentre(u8* u, V3* out) {
    uint32_t n = 0;
    u8* arr = nullptr;
    if (!Rd(u + 0x250, &n) || !Rd(u + 0x254, &arr) || !arr) return false;
    n &= 0xFF;
    if (!n) return false;
    V3 sum{}, j{};
    int k = 0;
    for (uint32_t i = 0; i < n; i++) {
        if (!Rd(arr + i * 0x90 + 0x80, &j) || !(j.x == j.x)) continue;
        sum.x += j.x; sum.y += j.y; sum.z += j.z; k++;
    }
    if (!k) return false;
    out->x = sum.x / k; out->y = sum.y / k; out->z = sum.z / k;
    return true;
}
// Dead2 2026-12-10: the hub joint = the joint with the most children (joint +5 = parent index, 0xFF = none). uAk00's
// hub is joint 13 (id 0x0B, the end of the spine 0 -> 11 -> 12 -> 13), where its 4 legs, 2 arm chains and 2 feelers
// attach: the thorax / abdomen junction where LP1's frozen Dongo shows its orange spot. The joint mean sat low between
// the standing legs. [LP1Test] Lp1IceCoreAt 2 = hub (default).
bool HubJoint(u8* u, V3* out) {
    uint32_t n = 0;
    u8* arr = nullptr;
    if (!Rd(u + 0x250, &n) || !Rd(u + 0x254, &arr) || !arr) return false;
    n &= 0xFF;
    if (!n) return false;
    uint8_t kids[256] = {};
    for (uint32_t i = 0; i < n; i++) {
        uint8_t par = 0xFF;
        if (Rd(arr + i * 0x90 + 5, &par) && par < n) kids[par]++;
    }
    uint32_t best = 0;
    for (uint32_t i = 1; i < n; i++) if (kids[i] > kids[best]) best = i;
    return Rd(arr + best * 0x90 + 0x80, out) && out->x == out->x;
}

bool IsFrozenIce(u8* u) {
    uint32_t on = 0, kind = 0, f = 0;
    u8* work = nullptr;
    if (!Rd(u + 4, &f) || !((f & 7) == 1 || (f & 7) == 2)) return false;
    if (!Rd(u + 0x1D94, &on) || !on || !Rd(u + 0xB20, &kind) || ((kind >> 16) & 0xFF) != 1) return false;
    return Rd(u + 0x1D88, &work) && work && Rd(work + 4, &kind) && kind == 0;   // ice (1 = carbon)
}

// Cine9 2026-12-22 (m01-CS18, the 0x80808080 crashes): line 23 starts with the stage's uPlanetCamera (0xF0 bytes), and
// IsFrozenIce read its "freeze" fields up to +0x1D94 from the blocks behind it. When those bytes happened to look
// frozen, the alpha write below put 128 x 32 bytes at camera +0xD0C: a demo actor's joints (d70000), a squad member's
// joints (s223), a T-ENG supplier's cEfcMotSync (s111). Only units whose class really has these fields.
constexpr DWORD kIceEnd = 0x1D98;

// Hive10 2026-12-23 (m01-EN02): LP1's ice takes NO stage light. LP1 lays the ice picture (ice_BM-01 + a cube reflection,
// XfMaterialFreeze, blended at mIceTransparency 0.3 by 0x0070AA90) over the lit body as it is; LP2's freeze shader
// (RenderDoc) adds a constant to the ice picture and lights the sum:
// (body x (1 - t) + (ice + mCorrectColor x 1.85) x t) x light. With LP2's 0.41 / 0.41 / 0.46 that is 1.42 x light: flat
// white in s111 (light 0.9), about right in s104's garage. So mCorrectColor (freeze work +0x70) is set per unit so that
// (ice + colour x 1.85) x light = ice. light = from the SH the shader gets (its mean checked against the shader's own
// constants in a RenderDoc capture). The light group stays LP1's 0x2000. Needs [LP1Look] ShadowPerUnit=1 (its hooks).
// [LP1Test] Lp1IceLight=2 (1 = Kin2's human rig 0x10000: blue; 0 = LP2's colour in LP1's light: white).
long g_iceUnlit;
void IceUnlit(u8* u, Frozen& fz) {
    constexpr float kIce[3] = {0.66f, 0.67f, 0.71f};   // ice_BM-01's mean, the same picture in both games
    V3 c{};
    u8* fw = nullptr;
    if (!BodyCentre(u, &c) || !Rd(u + 0x1D88, &fw) || !fw) return;
    if (fz.watch < 0) { uint32_t g = 0; Rd(u + 0x14C, &g); fz.watch = Lp1LightWatch(&c.x, g); }
    Lp1LightWatchMove(fz.watch, &c.x);
    float sh[36];
    static float last = 0.9f;   // a body that freezes off camera has no answer yet: start from the last one seen
    const bool lit = Lp1LightWatchSum(fz.watch, sh) > 0;
    if (!lit && fz.unlit) return;
    // the strength only: the light's tint stays, as LP1's reflection and lit body under the ice carry it (per channel,
    // s104's garage came out grey, blue share 0.34 vs LP1's 0.38)
    // The mean over the upper half (first coefficient x 0.2821, the y one x -0.3257 x 1/2): you look down on the bodies.
    float light = 0.f;
    const float kLuma[3] = {0.299f, 0.587f, 0.114f};
    for (int i = 0; i < 3; i++) light += kLuma[i] * (sh[12 * i] * 0.2821f - sh[12 * i + 1] * 0.1629f);
    if (!lit) light = last;
    if (!(light > 0.1f)) light = 0.1f;   // (also NaN) near-dark spots
    if (light > 8.f) light = 8.f;
    last = light;
    float col[3];
    for (int i = 0; i < 3; i++) col[i] = kIce[i] * (1.f / light - 1.f) / 1.85f;
    __try { for (int i = 0; i < 3; i++) *(float*)(fw + 0x70 + 4 * i) = col[i]; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return; }
    if (lit && !fz.unlit) {
        fz.unlit = true;
        if (g_iceUnlit++ < 20) Log("akrid: frozen %p: light %.2f, ice colour %.2f %.2f %.2f (LP1's unlit ice)", u, light, col[0], col[1], col[2]);
    }
}
void IceFrame(u8* u, double now) {
    if (!UnitHas(u, kIceEnd)) return;
    if (!IsFrozenIce(u)) return;
    uint32_t grp = 0;
    if (g_iceLight == 1 && Rd(u + 0x14C, &grp) && (grp & 0x2000)) {
        __try { *(uint32_t*)(u + 0x14C) = (grp & ~0x2000u) | 0x10000u; g_iceFixed++; } __except (EXCEPTION_EXECUTE_HANDLER) {}
    }
    Frozen& fz = g_frozen[u];
    if (fz.exits != AreaExitCount()) { Lp1LightWatchEnd(fz.watch); fz = Frozen(); }   // an entry of a gone area (its unit and glows went with it)
    fz.seen = true;
    if (g_iceLight == 2) IceUnlit(u, fz);
    if (g_iceAlpha >= 0 && g_iceAlpha < 255) {
        uint32_t f2 = 0, b20 = 0;
        u8 a = 0;
        if (Rd(u + 0xD84, &f2) && Rd(u + 0xD0C, &a) && (!(f2 & 0x20000000u) || a != (u8)g_iceAlpha)) {
            __try {
                memset(u + 0xD0C, g_iceAlpha, 32);
                *(uint32_t*)(u + 0xD84) = f2 | 0x20000000u;
                if (Rd(u + 0xB20, &b20)) *(uint32_t*)(u + 0xB20) = b20 | 0x4000000u;   // materials dirty: vfunc_24 runs
            } __except (EXCEPTION_EXECUTE_HANDLER) {}
        }
    }
    if (g_iceTransp >= 0.f) {   // Dead1 2026-12-09: LP1's end value once LP2's freeze step is done (timer <= 0)
        u8* w = nullptr;
        float tm = 1.f;
        if (Rd(u + 0x1D88, &w) && w && Rd(w + 0x64, &tm) && tm <= 0.f)
            __try { *(float*)(w + 0x6C) = g_iceTransp; } __except (EXCEPTION_EXECUTE_HANDLER) {}
    }
    if (g_iceCore <= 0) return;
    V3 p{};
    if (!(g_iceAt == 2 ? HubJoint(u, &p) : g_iceAt == 1 ? BodyCentre(u, &p) : false) && !RootJoint(u, &p)) return;
    if (g_iceAt != 2) p.y += (float)g_iceLift;   // (the hub is inside the body already) LP1's core sits in the upper body; the root is low (the glow lit the snow under it)
    int want = g_iceCore < kMaxGlows ? g_iceCore : kMaxGlows;
    int missing = -1;
    for (int i = 0; i < want; i++) {
        if (FxAlive(fz.fx[i], fz.exits)) {
            __try {
                float* q = (float*)(fz.fx[i] + 0x30); q[0] = p.x; q[1] = p.y; q[2] = p.z;
                float* sc = (float*)(fz.fx[i] + 0x50); sc[0] = sc[1] = sc[2] = g_iceScale;   // Dead1 2026-12-09
            } __except (EXCEPTION_EXECUTE_HANDLER) {}
        } else if (missing < 0) {
            missing = i;
        }
    }
    // one glow at a time, 0.4 s apart: the pickup glow pulses, staggered copies keep the core lit (3 at 30 cm up = closest
    // to LP1's frozen uAk89 in matched shots), and a failed spawn waits 2 s
    if (missing < 0 || (fz.tried >= 0 && now - fz.tried < 0.4)) return;
    fz.tried = now;
    float pos[4] = {p.x, p.y, p.z, 0}, rot[4] = {0, 0, 0, 0};
    u8* fx = nullptr;
    if (!g_iceEfl.empty()) {   // Dead1 2026-12-09: an LP1 effect (converted, lp1_fx.cpp) as the core
        static bool resOk = false;   // the twin sets' textures (LP1's own T-ENG glow is a twin set, lp1_fxtwin.py)
        if (!resOk) { resOk = true; Lp1FxLoadResList("lpc\\fx\\twin\\twin_fx.txt"); }
        fx = (u8*)Lp1FxSpawnFree(g_iceEfl.c_str(), pos);
        fz.fx[missing] = fx;
        if (fx) { g_coreSpawns++; return; }
        fz.tried = now + 1.6;
        if (++g_iceEflFails >= 3) {   // the converted set isn't there (data not built): back to LP2's glow
            Log("akrid: frozen core %s did not spawn 3 times; LP2's pickup glow from now on", g_iceEfl.c_str());
            g_iceEfl.clear();
        }
        return;
    }
    void* res = CoreRes();
    void* mgr = nullptr;
    if (!res || !Rd((void*)kEffectMgr, &mgr) || !mgr) { fz.tried = now + 1.6; return; }
    Lp2LockSnap lp2snap344;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try { fx = ((Spawn_t)kSpawn)(mgr, res, pos, rot, 0, 0.f); } __except (Lp2LockFault(GetExceptionCode(), lp2snap344, "lp1_akrid.cpp:344")) { fx = nullptr; }
    fz.fx[missing] = fx;
    if (fx) g_coreSpawns++; else fz.tried = now + 1.6;
}

void IceSweep() {   // frozen units gone (shattered, deleted) or thawed: their glow goes too
    for (auto it = g_frozen.begin(); it != g_frozen.end();) {
        if (!it->second.seen) { Lp1LightWatchEnd(it->second.watch); for (u8* fx : it->second.fx) FxKill(fx, it->second.exits); it = g_frozen.erase(it); }
        else { it->second.seen = false; ++it; }
    }
}
void IceClear() {
    for (auto& kv : g_frozen) { Lp1LightWatchEnd(kv.second.watch); for (u8* fx : kv.second.fx) FxKill(fx, kv.second.exits); }
    g_frozen.clear();
    g_coreRes = nullptr;   // the reference stays with the stage's cache (released when the area unloads its archive)
    g_coreLooked = false;
}

void OnFrame(const char*, double now, float) {
    u8* su = nullptr;
    u8* u = nullptr;
    if (!Rd((void*)kPlanetUnit, &su) || !su || !Rd(su + 0x20 + kAkridLine * 0x18 + 0xC, &u)) return;
    for (int guard = 0; u && guard < 8192; guard++) {
        uintptr_t vt = 0;
        IceFrame(u, now);
        if (g_nests <= 0) { /* nests off */ }
        else if (Rd(u, &vt) && (vt == kVtAk0E || vt == kVtAk0D)) NestFrame(u, vt, now);
        else if (vt == kVtAk31) Ak31Frame(u, now);
        u8* nx = nullptr;
        if (!Rd(u + 0xC, &nx)) break;
        u = nx;
    }
    IceSweep();
}

void OnLoad(const char* stage) {
    g_nestState.clear();
    IceClear();
    IceTunables();   // Dead1 2026-12-09
    Lp1MissionLog("akrid: %s: LP1 nest model %s, uAk0B %s; uAk0B size rolls skipped so far %ld (other Akrid rolled %ld, "
                  "as LP1); nests / uAk31 without a target %s (children %ld, batches %ld, uAk31 releases %ld so far); frozen Akrid relit %ld, core glows %ld", stage,
                  g_models > 0 ? "on" : "off", g_ak0b > 0 ? "LP1's" : "LP2's", g_fixed, g_rolled,
                  g_nests > 0 ? "on" : "off", g_nestKids, g_batches, g_ak31Kids, g_iceFixed, g_coreSpawns);
}
void OnUnload(const char*) { g_nestState.clear(); IceClear(); }

const Lp1StageHook kHook = {"akrid: LP1 Akrid looks / sizes / nests (Kin2)", nullptr, OnLoad, OnFrame, nullptr, OnUnload};

void IceTunables() {   // Dead1 2026-12-09: the frozen-Akrid look values, re-read at every stage load
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    wchar_t v[32] = {};
    GetPrivateProfileStringW(L"LP1Test", L"Lp1IceCoreScale", L"1.0", v, 32, ini.c_str());
    g_iceScale = (float)_wtof(v);
    if (!(g_iceScale > 0.f && g_iceScale <= 4.f)) g_iceScale = 1.f;
    GetPrivateProfileStringW(L"LP1Test", L"Lp1IceTransp", L"0.5", v, 32, ini.c_str());
    g_iceTransp = (float)_wtof(v);
    if (g_iceTransp > 1.f) g_iceTransp = 1.f;
    wchar_t e[160] = {};   // "lp2" = LP2's pickup glow (Kin2's stand-in)
    GetPrivateProfileStringW(L"LP1Test", L"Lp1IceCoreEfl", L"lpc\\fx\\twin\\om700005_g0", e, 160, ini.c_str());
    g_iceEfl.clear();
    for (const wchar_t* c = e; *c; c++) g_iceEfl += (char)*c;   // effect paths are ASCII
    if (_stricmp(g_iceEfl.c_str(), "lp2") == 0) g_iceEfl.clear();
    g_iceEflFails = 0;
    g_iceAlpha = GetPrivateProfileIntW(L"LP1Test", L"Lp1IceAlpha", 128, ini.c_str());
    g_iceCore = GetPrivateProfileIntW(L"LP1Test", L"Lp1IceCore", 1, ini.c_str());
    g_iceLift = GetPrivateProfileIntW(L"LP1Test", L"Lp1IceCoreLift", 30, ini.c_str());
    g_iceAt = GetPrivateProfileIntW(L"LP1Test", L"Lp1IceCoreAt", 2, ini.c_str());   // Dead2 2026-12-09 / 12-10 (hub)
    Lp1MissionLog("akrid: frozen look: alpha %d, core glows %d (%s) x scale %.2f at +%d cm, ice transparency %.2f%s", g_iceAlpha,
                  g_iceCore, g_iceEfl.empty() ? "LP2 act_om7000_ikd_Ewaiting" : g_iceEfl.c_str(), g_iceScale, g_iceLift, g_iceTransp < 0.f ? 0.7f : g_iceTransp, g_iceTransp < 0.f ? " (LP2's)" : "");
}

bool TableExists(const char* t) {
    std::wstring w(t, t + strlen(t));
    return GetFileAttributesW((g_gameDir + L"\\nativePC\\" + w).c_str()) != INVALID_FILE_ATTRIBUTES;
}

}  // namespace

// lp1_redirect.cpp appends what this returns to every LP1 table set ("" = off or not generated: lp1_akrid.py build)
std::string Lp1AkridTables() {
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    std::string out;
    const char* nests = "lpc\\akrid\\redirect_lp1_akrid.txt";
    const char* ak0b = "lpc\\akrid\\redirect_lp1_akrid_ak0b.txt";
    if (GetPrivateProfileIntW(L"LP1Test", L"Lp1AkridModels", 1, ini.c_str()) && TableExists(nests)) out = nests;
    if (GetPrivateProfileIntW(L"LP1Test", L"Lp1AkridAk0B", 0, ini.c_str()) && TableExists(ak0b))
        out += (out.empty() ? "" : ";") + std::string(ak0b);
    // Lumen12 2026-12-02: LP1's Akrid sheen (lp1_akspec.py: LP1's specular / fresnel / reflection words + LP1's
    // neutral reflection cube in LP2's own Akrid models; LP2's fresnel bias >= 1 drew no specular at all). The nest
    // table (ak65 -> the LP1 nest with the cube) goes FIRST, only with the LP1 nests on, so it wins on that key.
    const char* spec = "lpc\\akrid\\redirect_lp1_akspec.txt";
    const char* specNest = "lpc\\akrid\\redirect_lp1_akspec_nest.txt";
    if (GetPrivateProfileIntW(L"LP1Look", L"AkridLp1Spec", 1, ini.c_str())) {
        if (TableExists(spec)) out += (out.empty() ? "" : ";") + std::string(spec);
        if (GetPrivateProfileIntW(L"LP1Test", L"Lp1AkridModels", 1, ini.c_str()) && TableExists(specNest))
            out = std::string(specNest) + ";" + out;
    }
    return out;
}

void Lp1AkridInstall() {
    static bool done;
    if (done) return;
    done = true;
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    g_models = GetPrivateProfileIntW(L"LP1Test", L"Lp1AkridModels", 1, ini.c_str());
    g_ak0b = GetPrivateProfileIntW(L"LP1Test", L"Lp1AkridAk0B", 0, ini.c_str());
    g_sizes = GetPrivateProfileIntW(L"LP1Test", L"Lp1AkridSizes", 1, ini.c_str());
    g_nests = GetPrivateProfileIntW(L"LP1Test", L"Lp1Nests", 1, ini.c_str());
    g_ownTick = GetPrivateProfileIntW(L"LP1Test", L"Lp1NestOwnTick", 1, ini.c_str());   // Map104 2026-12-02
    {   // Map104 2026-12-02
        wchar_t hv[32] = {0};
        GetPrivateProfileStringW(L"LP1Test", L"Lp1NestHandover", L"3.5", hv, 32, ini.c_str());
        g_handover = (float)_wtof(hv);
        if (!(g_handover >= 0.f && g_handover < 60.f)) g_handover = 3.5f;
    }
    g_iceLight = GetPrivateProfileIntW(L"LP1Test", L"Lp1IceLight", 2, ini.c_str());   // Kin2 2026-11-07 (Chris: white Akrid); 2 = Hive10
    g_iceAlpha = GetPrivateProfileIntW(L"LP1Test", L"Lp1IceAlpha", 128, ini.c_str());   // Kin2 2026-11-07: 255 = opaque (off)
    g_iceCore = GetPrivateProfileIntW(L"LP1Test", L"Lp1IceCore", 1, ini.c_str());   // 1 glow by default (Chris 11-08: "glow less")       // Kin2 2026-11-07: T-ENG glows inside (0 = off)
    g_iceLift = GetPrivateProfileIntW(L"LP1Test", L"Lp1IceCoreLift", 30, ini.c_str());  // Kin2 2026-11-07: cm above the root joint
    wchar_t iv[32] = {};
    GetPrivateProfileStringW(L"LP1Test", L"Lp1NestInterval", L"2.8", iv, 32, ini.c_str());
    g_interval = (float)_wtof(iv);
    if (g_interval < 0.2f) g_interval = 0.2f;
    GetPrivateProfileStringW(L"LP1Test", L"Lp1NestTrickle", L"0.51", iv, 32, ini.c_str());
    g_trickle = (float)_wtof(iv);
    if (g_trickle < 0.1f) g_trickle = 0.1f;
    GetPrivateProfileStringW(L"LP1Test", L"Lp1NestTrickleRest", L"2.5", iv, 32, ini.c_str());
    g_trickleRest = (float)_wtof(iv);
    if (g_sizes > 0)
        HookCode((void*)kRoll, (void*)hkRoll, (void**)&oRoll, "Akrid size roll 0x00B15180 (uAk0B: LP1 never rolls, Kin2)");
    if (g_nests > 0 && g_ownTick)   // Map104 2026-12-02
        HookCode((void*)0x00A49520, (void*)hkChildAct, (void**)&oChildAct, "uAk0E child act 0x102 step 0 0x00A49520 (LP1's 2.8 s tick only, Map104)");
    Lp1MissionAddHook(&kHook);
    std::string t = Lp1AkridTables();
    Log("lp1 akrid: [LP1Test] Lp1AkridModels=%d Lp1AkridAk0B=%d (tables: %s) Lp1AkridSizes=%d Lp1Nests=%d interval %.1f s Lp1IceLight=%d Lp1IceAlpha=%d Lp1IceCore=%d",
        g_models, g_ak0b, t.empty() ? "none" : t.c_str(), g_sizes, g_nests, g_interval, g_iceLight, g_iceAlpha, g_iceCore);
}
