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
#include "mission.h"
#include <cstdio>
#include <cstring>
#include <string>
#include <unordered_map>
#include <intrin.h>

#pragma intrinsic(_ReturnAddress)

bool Lp1BossStageUp();   // lp1_boss.cpp: an LP1 stage is up (aArea_1_08 + an LP1 table set)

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
float g_interval = 2.8f;
volatile LONG g_fixed, g_rolled;
long g_nestKids, g_batches, g_ak31Kids;

struct V3 { float x, y, z; };
struct Nest { double seen = -1, last = -1; bool batched = false; };
std::unordered_map<u8*, Nest> g_nestState;

template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

bool ApplyScale1(u8* unit) {
    __try {
        ((Scale_t)(*(void***)unit)[0x37C / 4])(unit, 1.f, 1.f, 1.f, 1.f);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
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
bool SafeCanGen(u8* u, bool* out) { __try { *out = ((CanGen_t)kCanGen)(u); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; } }
bool SafeGenChild(u8* u, unsigned type, unsigned* out) {
    __try { *out = ((GenChild_t)kGenChild)(u, type, 1); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool SafeAct2(u8* u) { __try { ((Act_t)(*(void***)u)[94])(u); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; } }
bool SafePlay(u8* u, unsigned mot, float blend, float speed) {
    __try { ((PlayMot_t)(*(void***)u)[0x38C / 4])(u, nullptr, mot, blend, 0.f, speed, 4); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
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
    __try { ((Roll_t)kAk31Spawn)(u); } __except (EXCEPTION_EXECUTE_HANDLER) { return; }
    n.last = now;
    if (Rd(u + 0x2354, &after) && after > before) g_ak31Kids += after - before;
}

void NestFrame(u8* u, uintptr_t vt, double now) {
    uint32_t f = 0, d80 = 0, act = 0;
    u8* target = nullptr;
    if (!Rd(u + 4, &f) || !((f & 7) == 1 || (f & 7) == 2) || !(f & kMove)) return;   // dead / frozen by a cut-scene
    if (!Rd(u + 0xD80, &d80) || ((d80 >> 21) & 1)) return;                             // dormant (not woken yet)
    if (!Rd(u + 0x18, &act) || (act & 0xFF) == 0) return;                             // set-up (vfunc_52) not run yet
    Nest& n = g_nestState[u];
    if (n.seen < 0) n.seen = now;
    if (!Rd(u + 0x1194, &target) || target) return;                                    // LP2's think has it
    if (((act >> 8) & 0xFFFF) != 0) return;                                            // busy: act / mode not 0 / 0
    u8 type = 0;
    Rd(u + 0x2350, &type);                                                             // mGeneratorType (both classes)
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
//    [LP1Test] Lp1IceLight=1.
int g_iceLight = 1;
long g_iceFixed;

void IceFrame(u8* u) {
    uint32_t on = 0, grp = 0, kind = 0, f = 0;
    u8* work = nullptr;
    if (!Rd(u + 4, &f) || !((f & 7) == 1 || (f & 7) == 2)) return;
    if (!Rd(u + 0x1D94, &on) || !on || !Rd(u + 0xB20, &kind) || ((kind >> 16) & 0xFF) != 1) return;
    if (!Rd(u + 0x1D88, &work) || !work || !Rd(work + 4, &kind) || kind != 0) return;   // ice (1 = carbon)
    if (!Rd(u + 0x14C, &grp) || !(grp & 0x2000)) return;
    __try { *(uint32_t*)(u + 0x14C) = (grp & ~0x2000u) | 0x10000u; } __except (EXCEPTION_EXECUTE_HANDLER) { return; }
    g_iceFixed++;
}

void OnFrame(const char*, double now, float) {
    u8* su = nullptr;
    u8* u = nullptr;
    if (!Rd((void*)kPlanetUnit, &su) || !su || !Rd(su + 0x20 + kAkridLine * 0x18 + 0xC, &u)) return;
    for (int guard = 0; u && guard < 8192; guard++) {
        uintptr_t vt = 0;
        if (g_iceLight > 0) IceFrame(u);
        if (g_nests <= 0) { /* nests off */ }
        else if (Rd(u, &vt) && (vt == kVtAk0E || vt == kVtAk0D)) NestFrame(u, vt, now);
        else if (vt == kVtAk31) Ak31Frame(u, now);
        u8* nx = nullptr;
        if (!Rd(u + 0xC, &nx)) break;
        u = nx;
    }
}

void OnLoad(const char* stage) {
    g_nestState.clear();
    Lp1MissionLog("akrid: %s: LP1 nest model %s, uAk0B %s; uAk0B size rolls skipped so far %ld (other Akrid rolled %ld, "
                  "as LP1); nests / uAk31 without a target %s (children %ld, batches %ld, uAk31 releases %ld so far); frozen Akrid relit %ld", stage,
                  g_models > 0 ? "on" : "off", g_ak0b > 0 ? "LP1's" : "LP2's", g_fixed, g_rolled,
                  g_nests > 0 ? "on" : "off", g_nestKids, g_batches, g_ak31Kids, g_iceFixed);
}
void OnUnload(const char*) { g_nestState.clear(); }

const Lp1StageHook kHook = {"akrid: LP1 Akrid looks / sizes / nests (Kin2)", nullptr, OnLoad, OnFrame, nullptr, OnUnload};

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
    g_iceLight = GetPrivateProfileIntW(L"LP1Test", L"Lp1IceLight", 1, ini.c_str());   // Kin2 2026-11-07 (Chris: white Akrid)
    wchar_t iv[32] = {};
    GetPrivateProfileStringW(L"LP1Test", L"Lp1NestInterval", L"2.8", iv, 32, ini.c_str());
    g_interval = (float)_wtof(iv);
    if (g_interval < 0.2f) g_interval = 0.2f;
    if (g_sizes > 0)
        HookCode((void*)kRoll, (void*)hkRoll, (void**)&oRoll, "Akrid size roll 0x00B15180 (uAk0B: LP1 never rolls, Kin2)");
    Lp1MissionAddHook(&kHook);
    std::string t = Lp1AkridTables();
    Log("lp1 akrid: [LP1Test] Lp1AkridModels=%d Lp1AkridAk0B=%d (tables: %s) Lp1AkridSizes=%d Lp1Nests=%d interval %.1f s Lp1IceLight=%d",
        g_models, g_ak0b, t.empty() ? "none" : t.c_str(), g_sizes, g_nests, g_interval, g_iceLight);
}
