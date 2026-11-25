// s223 squad stand-ins (Props2, 2026-11-08; audit #8). Notes: notes\lp1-missions.md "LP1 breakables (Props2)" ->
// "s223 squad: LP1's own classes".
//
// LP1's squad soldiers carry their hand grenade uWp08 in the left arm (record +0x127 = 8). LP2's Hm spawner
// cObjSetControl::createHmWithArms 0x00F81980 (cdecl (record, a2, a3), plain RET) forces the left-arm class into
// 0x15..0x19 (0x00F81B67: cmp al,0x15 / jb / cmp al,0x19 / jbe; else 0x15 = uWp15), so every LP1 uWp08 became LP2's
// uWp15. LP2 still has uWp08 (the base of uWp15..19, resident: arcXmlTmpPC\aPowerOn), so on LP1 stages we let 8
// through: while such a record spawns, the lower bound's immediate (0x00F81B68) is 0x08 instead of 0x15.
// [LP1Test] Lp1Grenade=1 (default; 0 = LP2's uWp15 as before). Only while an LP1 table is loaded (Lp1TablesLoaded).
//
// LP1's uVs08 (the leader's VS, a vs00 variant with a closed cockpit) stands in as LP2's uVs00 (lp1_squad.py
// VS_REMAP_LP1; it was uVs04). Its look: lp1_vs08.py converts LP1's vs08 onto LP2's vs00 skeleton (57 bones, the same
// IDs) as lpc\vs\vs08\vs08_full. The class model (model\vs\vs25\vs00) is shared with the player's own uVs00, so no
// redirect: once the squad's uVs00 exists we load the model (textures first, rModel flag 1) and set it on that one
// unit with uPlanetModel::vfunc_17 (+0x44, thiscall(model): uModel::vfunc_17 0x004E9D80 keeps the joint arrays when the
// new model has the same joint count, +0x250 vs model +0x64). [LP1Test] Lp1Vs08Model=1 (default 0 = LP2's vs00 look).
// NOT WORKING YET (LP2y 2026-11-08 15:56 / 16:01): the unit's mpModel (+0xE0) becomes lpc\vs\vs08\vs08_full (read
// back), also with 2 = clear the model first, but the VS still draws LP2's vs00: its draw doesn't come from mpModel
// alone (draw lists / parts built at set-up?). Off by default until that is found.
#include "../lpc.h"
#include "mission.h"
#include "lp1_squad.h"
#include "../lp2_locks.h"   // Hang 2026-11-25: Lp2LockSnap / Lp2LockFault
#include <cstdint>
#include <string>
#include <vector>

namespace {

typedef unsigned char u8;
using CreateHm_t = int*(__cdecl*)(u8* rec, void* a2, void* a3);
CreateHm_t oCreateHm;
int g_grenade = 1;
volatile LONG g_swaps;
u8* const kBound = (u8*)0x00F81B68;   // imm8 of `cmp al,0x15` at 0x00F81B67

bool SetBound(u8 v) {
    DWORD old = 0;
    if (!VirtualProtect(kBound, 1, PAGE_EXECUTE_READWRITE, &old)) return false;
    *kBound = v;
    VirtualProtect(kBound, 1, old, &old);
    FlushInstructionCache(GetCurrentProcess(), kBound, 1);
    return true;
}

int* __cdecl hkCreateHm(u8* rec, void* a2, void* a3) {
    bool lp1 = false;
    __try { lp1 = g_grenade && rec && rec[0x125] == 1 && rec[0x127] == 8 && Lp1TablesLoaded(); } __except (EXCEPTION_EXECUTE_HANDLER) { lp1 = false; }
    if (!lp1 || *kBound != 0x15 || !SetBound(0x08)) return oCreateHm(rec, a2, a3);
    int* u = oCreateHm(rec, a2, a3);
    SetBound(0x15);
    LONG n = InterlockedIncrement(&g_swaps);
    if (n <= 20) Log("lp1 squadlook: LP1 record's left-arm uWp08 kept (LP2's spawner would make it uWp15): unit %p", u);
    return u;
}

// ---------------------------------------------------------------- uVs08's look
int g_vs08 = 0;
void* g_vsUnit = nullptr;       // the unit we gave LP1's vs08 (this stage)
int g_vsTries = 0;
const char* const kVs08Model = "lpc\\vs\\vs08\\vs08_full";
using GetRes_t = void*(__fastcall*)(void* self, void* edx, void* dti, const char* path, uint32_t flags);
using Release_t = void(__fastcall*)(void* self, void* edx, void* res);
using SetModel_t = void(__fastcall*)(void* self, void* edx, void* model);

void* SafeRes(void* dti, const char* path) {
    Lp2LockSnap lp2snap66;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try {
        void* sr = *(void**)0x018D0CCC;
        return sr ? ((GetRes_t)0x0049FE10)(sr, nullptr, dti, path, 1) : nullptr;
    } __except (Lp2LockFault(GetExceptionCode(), lp2snap66, "lp1_squadlook.cpp:66")) { return nullptr; }
}
void SafeRelease(void* r) {
    Lp2LockSnap lp2snap72;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try { void* sr = *(void**)0x018D0CCC; if (sr && r) ((Release_t)0x0049E4A0)(sr, nullptr, r); } __except (Lp2LockFault(GetExceptionCode(), lp2snap72, "lp1_squadlook.cpp:72")) {}
}
std::vector<std::string> ModelTextures(const char* model) {   // the .mod's texture list (header +0x1C count, +0x2C offset)
    std::vector<std::string> out;
    std::wstring file = g_gameDir + L"\\nativePC\\" + std::wstring(model, model + strlen(model)) + L".mod";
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
bool RdU(const void* p, unsigned* out) {
    __try { *out = *(const unsigned*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool SetModel(void* unit, void* model) {
    Lp2LockSnap lp2snap92;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try { ((SetModel_t)(*(void***)unit)[0x44 / 4])(unit, nullptr, model); return true; } __except (Lp2LockFault(GetExceptionCode(), lp2snap92, "lp1_squadlook.cpp:92")) { return false; }
}

// ---------------------------------------------------------------- uHm04's grapple (Props2 2026-11-08, Gait's s223_ai_grapple
// regression at spot 9): uHm41::vfunc_53 0x00C37590 copies its anchor weapon's "wire stuck" bit (FUN_009B6060 = the
// first live hand weapon of anchor category 0x10; its mStatus +0xCC0 bit 0x800000) into its own mStatus every update
// (set when stuck, cleared by vtable +0x114 when not). LP1's leader class uHm04 (0x00C20D50) doesn't: its wire never
// counted as stuck, so Squad2's AnchorStep saw "the wire didn't stick" and LP2's reel-up stopped half way (y 745).
// We do uHm41's copy for squad members of class uHm04 once per frame. [LP1Test] Lp1LeaderWire=1.
// Props2 2026-11-08 (18:48, LP2y): the per-frame copy made the wire count as stuck, but LP2 then only dragged him along
// the floor under the anchor (no lift): the copy has to happen where uHm41 does it, at the end of the update. So
// Lp1LeaderWire=2 (the default now) gives uHm04 uHm41's update: vtable slot 53 (0x014DDF5C, uHm04::vfunc_53 0x00C20D50)
// -> uHm41::vfunc_53 0x00C37590 (uHuman::vfunc_53 + the copy). uHm04's own update only adds mMomentFlag |= 0x8C0 before
// uHuman's; LP2 never places uHm04 itself (only our LP1 leader). 1 = the per-frame copy, 0 = off.
int g_leaderWire = 2;
long g_wireCopies = 0;
using FirstAnchor_t = unsigned char*(__fastcall*)(void* unit);
using ClearStat_t = void(__fastcall*)(void* self, void* edx, unsigned lo, unsigned hi);
void WireCopy(unsigned char* u) {
    Lp2LockSnap lp2snap111;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try {
        unsigned char* w = ((FirstAnchor_t)0x009B6060)(u);
        if (!w) return;
        unsigned* st = (unsigned*)(u + 0xCC0);
        if (*(unsigned*)(w + 0xCC0) & 0x800000) {
            if (!(*st & 0x800000)) { *st |= 0x800000; g_wireCopies++; }
        } else if (*st & 0x800000) {
            ((ClearStat_t)(*(void***)u)[0x114 / 4])(u, nullptr, 0x800000, 0);
        }
    } __except (Lp2LockFault(GetExceptionCode(), lp2snap111, "lp1_squadlook.cpp:111")) {}
}
bool PatchLeaderUpdate() {
    void** slot = (void**)0x014DDF5C;
    if (*slot != (void*)0x00C20D50) return *slot == (void*)0x00C37590;
    DWORD old = 0;
    if (!VirtualProtect(slot, 4, PAGE_READWRITE, &old)) return false;
    *slot = (void*)0x00C37590;
    VirtualProtect(slot, 4, old, &old);
    return true;
}
void LeaderWire() {
    if (g_leaderWire != 1) return;
    for (int h = 0, n = Lp1SquadCount(); h < n; h++) {
        Lp1SquadMember m{};
        unsigned type = 0;
        if (!Lp1SquadGet(h, &m) || m.vs || !m.present || !m.unit) continue;
        if (RdU((unsigned char*)m.unit + 0x1C, &type) && (type & 0xFFFF0000) == 0x01040000) WireCopy((unsigned char*)m.unit);
    }
}

void VsFrame(const char*, double, float) {
    LeaderWire();
    if (!g_vs08 || g_vsTries > 3) return;
    for (int h = 0, n = Lp1SquadCount(); h < n; h++) {
        Lp1SquadMember m{};
        if (!Lp1SquadGet(h, &m) || !m.vs || !m.present || !m.unit || m.unit == g_vsUnit) continue;
        unsigned type = 0;
        if (!RdU((unsigned char*)m.unit + 0x1C, &type) || (type & 0xFFFF0000) != 0x02000000) continue;   // the uVs00 stand-in (uVs04 is LP1's own uVs04)
        std::vector<void*> held;
        for (auto& t : ModelTextures(kVs08Model)) if (void* r = SafeRes((void*)0x018E16B0, t.c_str())) held.push_back(r);
        void* model = SafeRes((void*)0x018E16D0, kVs08Model);
        g_vsTries++;
        if (!model) {
            for (void* r : held) SafeRelease(r);
            Lp1MissionLog("squadlook: %s didn't load (run work\\lp1-port\\lp1_vs08.py): uVs08 keeps LP2's vs00 look", kVs08Model);
            g_vsUnit = m.unit;
            return;
        }
        unsigned joints = 0, mj = 0;
        RdU((unsigned char*)m.unit + 0x250, &joints);
        RdU((unsigned char*)model + 0x64, &mj);
        // Lp1Vs08Model=2 (test): clear the model first, so uModel::vfunc_17 runs its full (re)initialisation
        bool ok = joints && joints == mj && (g_vs08 < 2 || SetModel(m.unit, nullptr)) && SetModel(m.unit, model);
        SafeRelease(model);   // the unit holds its own reference now
        for (void* r : held) SafeRelease(r);
        g_vsUnit = m.unit;
        Lp1MissionLog("squadlook: LP1's uVs08 (record #%d, uVs00 %p): %s (%u joints, model %u)", m.recordId, m.unit,
                      ok ? "LP1 vs08 model set" : "model NOT set (joint counts differ or the call faulted)", joints, mj);
        return;
    }
}
void VsLoad(const char*) { g_vsUnit = nullptr; g_vsTries = 0; }
void VsUnload(const char*) { g_vsUnit = nullptr; g_vsTries = 0; }
const Lp1StageHook kVsHook = {"squadlook", nullptr, VsLoad, VsFrame, nullptr, VsUnload};

}  // namespace

void Lp1SquadLookInstall() {
    static bool done;
    if (done) return;
    done = true;
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    g_grenade = GetPrivateProfileIntW(L"LP1Test", L"Lp1Grenade", 1, ini.c_str());
    g_vs08 = GetPrivateProfileIntW(L"LP1Test", L"Lp1Vs08Model", 0, ini.c_str());
    g_leaderWire = GetPrivateProfileIntW(L"LP1Test", L"Lp1LeaderWire", 2, ini.c_str());
    if (g_leaderWire == 2) Log("lp1 squadlook: uHm04 update -> uHm41's (wire stuck bit): %s", PatchLeaderUpdate() ? "ok" : "FAILED (exe differs)");   // default off: see the note above
    Lp1MissionAddHook(&kVsHook);
    if (*kBound != 0x15) { Log("lp1 squadlook: 0x00F81B68 is 0x%02X, not 0x15: grenade swap off (exe differs)", *kBound); return; }
    if (g_grenade) HookCode((void*)0x00F81980, (void*)hkCreateHm, (void**)&oCreateHm, "createHmWithArms 0x00F81980 (LP1 uWp08 grenade)");
    Log("lp1 squadlook: [LP1Test] Lp1Grenade=%d Lp1Vs08Model=%d", g_grenade, g_vs08);
}
