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
// LP1's uVs08 (the leader's VS) stands in as LP2's uVs00 (lp1_squad.py VS_REMAP_LP1; it was uVs04). Its look:
// lp1_vs08.py converts LP1's VS models onto LP2's vs00 skeleton (57 bones, the same IDs). Note LP1's crossed table
// (VsLook 2026-11-26, see g_held): class uVs08 draws the model file vs00, class uVs00 the file vs08. The class model (model\vs\vs25\vs00) is shared with the player's own uVs00, so no
// redirect: once the squad's uVs00 exists we load the model (textures first, rModel flag 1) and set it on that one
// unit with uPlanetModel::vfunc_17 (+0x44, thiscall(model): uModel::vfunc_17 0x004E9D80 keeps the joint arrays when the
// new model has the same joint count, +0x250 vs model +0x64). [LP1Test] Lp1Vs08Model=1 (old test mode).
// Modes 1 / 2 (the per-unit swap after set-up) never changed the draw. Mode 3 (Squad4, the class model step during
// set-up) does; with lp1_vs08.py's rigid layout (VsModel 2026-11-25) the whole LP1 model draws: see below.
#include "../lpc.h"
#include "mission.h"
#include "lp1_squad.h"
#include "../lp2_locks.h"   // Hang 2026-11-25: Lp2LockSnap / Lp2LockFault
#include <cstdint>
#include <string>
#include <vector>

void* Lp1VsModelsApply(unsigned char* resman, unsigned char* unit);   // VsModel2: lp1_vsmodels.cpp
void Lp1VsLookApply(unsigned char* unit, int mode);                    // Paint1: lp1_vsmodels.cpp (light group + reflection)
bool Lp1VsModelsWanted();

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

// ---------------------------------------------------------------- the grenade isn't drawn in the hand (Squad8 2026-11-28)
// Chris, Mission 0 (11-28): the squad soldiers "are holding their gun but also holding another object too". It is the
// uWp08 above: LP2 draws a carried uWp08 at the left hand (LP2's variant-0 uWp08 model, a big black grenade pack) next
// to the MG; the door's `hideclass uWp08 on` removes exactly that object (LP2w shots 20261128-121533 / -121534). LP1's
// squad carries the grenade without showing it. So on LP1 stages a uWp08 in a squad human's weapon slots (uHuman +0x1688
// + 4 * slot; the squad: slot 1) isn't drawn: uWp08's vtable slot 9 (draw, 0x009B1F00, thiscall (arg), RET 4; uWp15..19
// have their own vtables) skips the weapons on a list rebuilt every mission frame from the squad's slots. The class
// stays uWp08 (s223-SQ01) and Drops' body drops (uWp08 -> uWp15 pickups) are untouched: a dropped weapon is no longer
// in a slot. [LP1Test] Lp1GrenadeHidden=1 (0 = drawn as before).
bool RdU(const void* p, unsigned* out);
int g_grenadeHidden = 1;
void** const kWp08Vtable = (void**)0x01528788;
using WpDraw_t = void(__fastcall*)(void* self, void* edx, void* arg);
WpDraw_t oWp08Draw;
void* volatile g_heldWp[32];
volatile LONG g_heldN;
volatile LONG g_wpSkipped;
LONG g_wpLogged;   // once per stage load (VsLoad)
void __fastcall hkWp08Draw(void* self, void* edx, void* arg) {
    LONG n = g_heldN;
    for (LONG i = 0; i < n && i < 32; i++)
        if (g_heldWp[i] == self) { InterlockedIncrement(&g_wpSkipped); return; }
    oWp08Draw(self, edx, arg);
}
void HeldGrenades() {   // game thread, every mission frame: the uWp08s in the squad humans' slots
    if (!g_grenadeHidden || !oWp08Draw) return;
    void* found[32];
    LONG k = 0;
    for (int h = 0, n = Lp1SquadCount(); h < n && k < 32; h++) {
        Lp1SquadMember m{};
        if (!Lp1SquadGet(h, &m) || m.vs || !m.present || !m.unit) continue;
        for (int s = 0; s < 8 && k < 32; s++) {
            unsigned w = 0, vt = 0;
            if (RdU((u8*)m.unit + 0x1688 + 4 * s, &w) && w && RdU((void*)(uintptr_t)w, &vt) && vt == (unsigned)(uintptr_t)kWp08Vtable)
                found[k++] = (void*)(uintptr_t)w;
        }
    }
    for (LONG i = 0; i < k; i++) g_heldWp[i] = found[i];
    InterlockedExchange(&g_heldN, k);
    if (k && !g_wpLogged && g_wpSkipped) { g_wpLogged = 1; Lp1MissionLog("squadlook: %ld squad-held uWp08 grenade(s) not drawn (LP1 shows none in the hand)", k); }
}
bool PatchWp08Draw() {
    void** slot = &kWp08Vtable[9];
    if (*slot != (void*)0x009B1F00) return false;   // another build, or patched already
    DWORD old = 0;
    if (!VirtualProtect(slot, 4, PAGE_READWRITE, &old)) return false;
    oWp08Draw = (WpDraw_t)*slot;
    *slot = (void*)hkWp08Draw;
    VirtualProtect(slot, 4, old, &old);
    return true;
}

// ---------------------------------------------------------------- uVs08's look
int g_vs08 = 0;
void* g_vsUnit = nullptr;       // the unit we gave LP1's vs08 (this stage)
int g_vsTries = 0;
const char* const kVs08Model = "lpc\\vs\\vs08\\vs08_full";
const char* const kSquadVsModel = "lpc\\vs\\vs00\\vs00_full";   // VsLook 2026-11-26: LP1's class uVs08 draws model vs00 (see g_held)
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
// Safety 2026-11-26: LP2's loader makes a file it can't open a fatal error ("Failed open file ...vs08_full.mod", exit
// 0x4C504601 in a copy without lp1_vs08.py's output). Same rule as lp1_casings.cpp: no .mod or a missing texture on disk
// = don't ask getResource at all; the unit keeps LP2's vs00 (one LPC.log line per model and run).
bool NativeFileThere(const std::string& rel) {
    std::wstring w(rel.begin(), rel.end());
    return GetFileAttributesW((g_gameDir + L"\\nativePC\\" + w).c_str()) != INVALID_FILE_ATTRIBUTES;
}
bool ModelFilesThere(const char* model, std::string* missing) {
    std::string mod = std::string(model) + ".mod";
    if (!NativeFileThere(mod)) { *missing = mod; return false; }
    for (auto& t : ModelTextures(model)) {
        std::string tex = t.find('.') == std::string::npos ? t + ".tex" : t;
        if (!NativeFileThere(tex)) { *missing = tex; return false; }
    }
    return true;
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

// ---------------------------------------------------------------- the leader's gun in the right hand (VsDetail 2026-12-09, s223-SQ05)
// Chris (Mission 0): Gale's gun "looks messed up". It hung on his LEFT wrist: equipWeapon 0x009D21E0 takes the joint ID
// per slot from the table at human +0x16A8 (a pointer, set by the class's newInstance), and uHm04's (0x014D7518,
// uHm04::MyDTI::newInstance) is in LP1's joint numbering: slot 0 (gun) 19, slot 1 (grenade) 20, slot 6 (anchor) 20,
// slot 7 (stowed) 28. LP1 (LP1p s223, own read): the leader's uWp01 hangs at his ID 19 = LP1's right weapon hand, the
// grenade and anchor at 20 = left hand. Our leader wears LP1's hm44 on LP2's skeleton (lp1_char.py), where 19 is the
// left wrist, 20 / 21 the right / left weapon hands, 28 a right-hand finger, 100 the back. So on LP1 stages his table
// pointer becomes uHm41's (0x014D7548: 20, 25, -, -, -, -, 21, 100; the squad members' own, same skeleton) and the
// weapons already hanging on him move to their slot's joint. Measured at (2, 0) (gunpose.py): ours' joint 20 frame is
// LP1's joint 19 frame within 0.5 deg in the body frame, and LP2's wp10 and LP1's wp01 share the grip origin, so the gun
// now sits in his right hand as LP1's does. [LP1Test] Lp1LeaderGunJoint=1 (0 = LP2's uHm04 table, the left wrist).
int g_leaderGunJoint = 1;
long g_leaderGunFixes = 0;
const unsigned kHm04AttachTable = 0x014D7518, kHm41AttachTable = 0x014D7548;
void LeaderGunJoint() {
    if (!g_leaderGunJoint) return;
    for (int h = 0, n = Lp1SquadCount(); h < n; h++) {
        Lp1SquadMember m{};
        unsigned tbl = 0;
        if (!Lp1SquadGet(h, &m) || m.vs || !m.present || !m.unit) continue;
        u8* u = (u8*)m.unit;
        if (!RdU(u + 0x16A8, &tbl) || tbl != kHm04AttachTable) continue;   // once per unit (then it holds uHm41's)
        __try {
            *(unsigned*)(u + 0x16A8) = kHm41AttachTable;
            const unsigned short* t = (const unsigned short*)(uintptr_t)kHm41AttachTable;
            for (int s = 0; s < 8; s++) {
                u8* w = *(u8**)(u + 0x1688 + 4 * s);
                if (!w || *(u8**)(w + 0x24) != u || t[s] == 0xFFFF) continue;
                *(unsigned*)(w + 0x28) = t[s];
            }
            long k = ++g_leaderGunFixes;
            if (k <= 4) Lp1MissionLog("squadlook: leader %p: weapon joints from uHm41's table (gun 19 -> 20 = right hand, as LP1's ID 19)", u);
        } __except (EXCEPTION_EXECUTE_HANDLER) {}
    }
}

void VsFrame(const char*, double, float) {
    LeaderGunJoint();   // VsDetail 2026-12-09
    LeaderWire();
    HeldGrenades();   // Squad8 2026-11-28
    if (!g_vs08 || g_vs08 >= 3 || g_vsTries > 3) return;
    for (int h = 0, n = Lp1SquadCount(); h < n; h++) {
        Lp1SquadMember m{};
        if (!Lp1SquadGet(h, &m) || !m.vs || !m.present || !m.unit || m.unit == g_vsUnit) continue;
        unsigned type = 0;
        if (!RdU((unsigned char*)m.unit + 0x1C, &type) || (type & 0xFFFF0000) != 0x02000000) continue;   // the uVs00 stand-in (uVs04 is LP1's own uVs04)
        std::string missing;
        if (!ModelFilesThere(kSquadVsModel, &missing)) {
            g_vsTries = 4;   // no retries this stage
            g_vsUnit = m.unit;
            Lp1MissionLog("squadlook: %s MISSING (run work\\lp1-port\\lp1_vs08.py --model vs00): uVs08 keeps LP2's vs00 look", missing.c_str());
            return;
        }
        std::vector<void*> held;
        for (auto& t : ModelTextures(kSquadVsModel)) if (void* r = SafeRes((void*)0x018E16B0, t.c_str())) held.push_back(r);
        void* model = SafeRes((void*)0x018E16D0, kSquadVsModel);
        g_vsTries++;
        if (!model) {
            for (void* r : held) SafeRelease(r);
            Lp1MissionLog("squadlook: %s didn't load (run work\\lp1-port\\lp1_vs08.py --model vs00): uVs08 keeps LP2's vs00 look", kSquadVsModel);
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
                      ok ? "LP1 model vs00 set" : "model NOT set (joint counts differ or the call faulted)", joints, mj);
        return;
    }
}
// Squad4 2026-11-24: Lp1Vs08Model=3 = LP1's vs08 as the unit's model from its creation on. The per-unit swap above
// sets mpModel after set-up, but the VS keeps drawing vs00: the class resource step that gives a new unit its model
// (FUN_00F8F380, thiscall(cResMan; unit), RET 4: unit vfunc +0x44 with the class model = cResItem (cResMan +4) +0x18,
// then holder +0xC = unit vfunc +0x10) is followed by the rest of uVs00::vfunc_41 0x00B3FDE0 (parts, motion,
// collision...) built from that model. uVs00's constructor points unit +0xB70 at its cResMan 0x0186ABA8, and its class
// resources load during the creation (the holder is still empty when createVsWithArms starts). So: our
// cObjSetControl::createVsWithArms 0x00F81FD0 hook (cdecl, the ObjSet record) marks the creation of the squad's uVs08
// stand-in (record list 1, id 5 on s223 = unit +0x1170 0x000103ED) and remembers the unit; its class resource step
// runs later (uVs00::vfunc_41 0x00B3FDE0, thiscall, RET 0, when the unit is set up): we hook that too, and while it
// runs for that unit the model step for uVs00's cResMan hands out LP1's vs08 as the class model; the class model (and
// holder +0xC) goes back when vfunc_41 returns. Every other uVs00 (yours) gets LP2's vs00 as before.
using CreateVs_t = int*(__cdecl*)(u8* rec);
CreateVs_t oCreateVs;
using ApplyModel_t = int(__fastcall*)(u8* resman, void* edx, u8* unit);
ApplyModel_t oApplyModel;
using Vfunc41_t = bool(__fastcall*)(u8* self, void* edx);
Vfunc41_t oVs00Res;
u8* const kVs00ResMan = (u8*)0x0186ABA8;
// VsModel 2026-11-25: LP1's VS models on every uVs00 of an LP1 stage. lp1_vs08.py now writes them in LP2 vs00's own
// rigid layout (the 4-weight human layout drew nothing: LP1's VS materials say rigid 0x82, so the shader wants LP2's
// VS input layout; Squad4's "cockpit pod" was LP2's own separate piece). The squad's uVs08 stand-in (record 5 on s223,
// marked by createVsWithArms) gets LP1 class uVs08's model ([LP1Test] Lp1Vs08Model=3, the default now), every other
// uVs00 (your bay VS in s223, s223-VI10) LP1 class uVs00's model ([LP1Test] Lp1Vs00Model=1). 0 = LP2's vs00.
// Which file is which: g_held below (VsLook 2026-11-26: uVs08 -> lpc\vs\vs00\vs00_full, uVs00 -> lpc\vs\vs08\vs08_full).
// Our references (model + textures) are taken once and kept for the whole run: the units never outlive them, and a
// restart reuses the loaded model.
// VsLook 2026-11-26 (s223-VI10, the "tint"): LP1's class -> model table is crossed. LP1's uVs00 class resources
// (uVs00::vfunc_32 -> 0x007CDFF0) load model\vs\vs08\vs08 (tan, "08 80" markings) and LP1's uVs08 (uVs08::vfunc_32 ->
// 0x00801210) model\vs\vs00\vs00 (grey-white); both use motion\vs\vs00\vs00_mot. Live LP1 s223 agrees: the bay uVs00's
// 9 materials sample vs08_BM-00 / -01, the squad uVs08's 8 materials vs00_BM-00 / -01. So the bay VS gets the vs08 file
// and the squad's uVs08 stand-in the vs00 file (before: the other way round, which read as "LP1 is tan, ours white").
int g_vs00 = 1;
const char* const kVs00Model = "lpc\\vs\\vs00\\vs00_full";
const char* const kUvs08ClassModel = kVs00Model;   // LP1 class uVs08 (the squad's VS) draws model vs00
const char* const kUvs00ClassModel = kVs08Model;   // LP1 class uVs00 (your bay VS) draws model vs08
struct HeldModel { const char* path; const char* convert; void* model; bool tried; };
HeldModel g_held[2] = {{kUvs08ClassModel, " --model vs00", nullptr, false}, {kUvs00ClassModel, "", nullptr, false}};
int g_vsLight = 1;             // [LP1Test] Lp1VsLightGroup (VsLook 2026-11-26), see hkVs00Res
u8* g_markUnit;                // the squad's uVs08 stand-in, until its vfunc_41 ran
void* g_wantModel;             // the model the unit in vfunc_41 gets
u8* g_curUnit;                 // vfunc_41 running for that unit
u8* g_swapHolder; void* g_swapOld; unsigned g_swapOldC; bool g_swapped;
volatile LONG g_vsSwaps[2];

bool Lp1StageNow() {           // an LP1 stage (also while its units are created, before the mission data loads)
    return Lp1TablesLoaded() && (Lp1MissionStage().size() || Lp1CurrentTable().find("redirect_env_full_s") != std::string::npos);
}
bool IsS223() {
    return Lp1MissionStage() == "s223" || Lp1CurrentTable().find("_s223.txt") != std::string::npos;
}
void* HeldModelFor(int i) {
    HeldModel& h = g_held[i];
    if (h.model || h.tried) return h.model;
    h.tried = true;
    std::string missing;
    if (!ModelFilesThere(h.path, &missing)) {   // Safety 2026-11-26: fail-safe, see NativeFileThere
        Log("lp1 squadlook: %s MISSING (run work\\lp1-port\\lp1_vs08.py%s): LP2's vs00 look stays", missing.c_str(),
            h.convert);
        return nullptr;
    }
    for (auto& t : ModelTextures(h.path)) SafeRes((void*)0x018E16B0, t.c_str());   // textures first; kept (our reference)
    h.model = SafeRes((void*)0x018E16D0, h.path);
    if (!h.model)
        Lp1MissionLog("squadlook: %s didn't load (run work\\lp1-port\\lp1_vs08.py%s): LP2's vs00 look stays", h.path,
                      h.convert);
    return h.model;
}
bool IsSquadVs08(u8* rec) {
    __try { return rec[0x19] == 2 && rec[0x1A] == 0 && *(unsigned short*)rec == 1 && *(int*)(rec + 0x110) == 5; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
int __fastcall hkApplyModel(u8* resman, void* edx, u8* unit) {
    if (Lp1VsModelsApply(resman, unit)) return oApplyModel(resman, edx, unit);   // VsModel2: uVs04 / uVs05 / uVsE3 (lp1_vsmodels.cpp)
    if (g_wantModel && g_curUnit && unit == g_curUnit && resman == kVs00ResMan && !g_swapped) {
        __try {
            u8* holder = *(u8**)(resman + 4);
            if (holder && *(void**)(holder + 0x18)) {
                g_swapHolder = holder;
                g_swapOld = *(void**)(holder + 0x18);
                g_swapOldC = *(unsigned*)(holder + 0xC);
                *(void**)(holder + 0x18) = g_wantModel;
                g_swapped = true;
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {}
    }
    return oApplyModel(resman, edx, unit);
}
void SwapBack() {
    if (!g_swapped) return;
    __try { *(void**)(g_swapHolder + 0x18) = g_swapOld; *(unsigned*)(g_swapHolder + 0xC) = g_swapOldC; } __except (EXCEPTION_EXECUTE_HANDLER) {}
    g_swapped = false;
    g_swapHolder = nullptr;   // LiveUnit 2026-11-30: only used inside one vfunc_41 call; don't keep it past it
}
int* __cdecl hkCreateVs(u8* rec) {
    if (g_vs08 < 3 || !IsSquadVs08(rec) || !Lp1StageNow() || !IsS223()) return oCreateVs(rec);
    int* u = oCreateVs(rec);
    g_markUnit = (u8*)u;
    Lp1MissionLog("squadlook: LP1's uVs08 (record #5) created: unit %p; LP1's vs08 waits for its set-up", u);
    return u;
}
bool __fastcall hkVs00Res(u8* self, void* edx) {
    int which = -1;
    if (g_markUnit && self == g_markUnit) which = 0;
    else if (g_vs00 && Lp1StageNow()) which = 1;
    void* model = which >= 0 ? HeldModelFor(which) : nullptr;
    if (!model) {
        if (which == 0) g_markUnit = nullptr;
        return oVs00Res(self, edx);
    }
    g_curUnit = self;
    g_wantModel = model;
    bool r = oVs00Res(self, edx);
    bool did = g_swapped;
    void* cls = g_swapOld;
    SwapBack();
    g_curUnit = nullptr;
    g_wantModel = nullptr;
    if (which == 0) g_markUnit = nullptr;
    if (did) InterlockedIncrement(&g_vsSwaps[which]);
    void* now = nullptr;
    RdU(self + 0xE0, (unsigned*)&now);
    Lp1MissionLog("squadlook: %s set up %s %s: unit %p, mpModel %p (LP1 model %p, class vs00 %p), resources %s",
                  which ? "a uVs00 (LP1 uVs00)" : "LP1's uVs08", did ? "with LP1's model" : "WITHOUT the swap (uVs00's model step not seen)",
                  g_held[which].path, self, now, model, cls, r ? "ok" : "FAILED");
    return r;
}
// VsLook 2026-11-26: LP1 lights its VSs with the humans' light set (LP1 uModel +0x120 mLightGroup = 0x2002 on the bay
// uVs00, the squad uVs08, uVs04 and every human in s223). Ours had LP2's VS rig 0x202000 against our LP1 humans' 0x12000
// (the set Lumen tuned against LP1). uCharacter::vfunc_52 0x009B1860 builds the group in the set-up (|= 0x2000, then
// by category: human |= 0x10000, VS |= 0x200000); uVs00::vfunc_52 0x00B44630 (thiscall, plain RET) calls it. After it,
// a uVs00 wearing one of our LP1 models (+0xE0 = a held model) gets LP1's group; LP2 keeps it (also through boarding).
// Paint1 2026-12-22: 0x2000, not 0x12000 (0x10000 = LP2's blue-white specular rig for humans, not in LP1), and the white
// cube scaled per stage: lp1_vsmodels.cpp Lp1VsLookApply. [LP1Test] Lp1VsLightGroup=1 (0 = LP2's 0x202000, 2 = 0x12000).
using Vs52_t = void(__fastcall*)(u8* self, void* edx);
Vs52_t oVs52;
void __fastcall hkVs52(u8* self, void* edx) {
    oVs52(self, edx);
    if (!g_vsLight) return;
    __try {
        void* m = *(void**)(self + 0xE0);
        if (m && (m == g_held[0].model || m == g_held[1].model)) Lp1VsLookApply(self, g_vsLight);
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}
void VsLoad(const char*) { g_vsUnit = nullptr; g_vsTries = 0; g_wpLogged = 0; }
void VsUnload(const char*) { g_vsUnit = nullptr; g_vsTries = 0; g_markUnit = nullptr; InterlockedExchange(&g_heldN, 0); }
// LiveUnit 2026-11-30: the same at the area exit, before LP2 frees the old area's units (VsUnload runs only in the next
// stage's first mission frame). The held-weapon list is only compared in the uWp08 draw, g_vsUnit / g_markUnit only
// compared, but a new stage's unit at the same address would match them.
void AreaExit() {
    InterlockedExchange(&g_heldN, 0);
    for (auto& w : g_heldWp) w = nullptr;
    g_vsUnit = nullptr;
    g_markUnit = nullptr;
}
const Lp1StageHook kVsHook = {"squadlook", nullptr, VsLoad, VsFrame, nullptr, VsUnload};

}  // namespace

void Lp1SquadLookInstall() {
    static bool done;
    if (done) return;
    done = true;
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    g_grenade = GetPrivateProfileIntW(L"LP1Test", L"Lp1Grenade", 1, ini.c_str());
    g_grenadeHidden = GetPrivateProfileIntW(L"LP1Test", L"Lp1GrenadeHidden", 1, ini.c_str());   // Squad8 2026-11-28
    if (g_grenadeHidden) Log("lp1 squadlook: squad-held uWp08 not drawn (LP1 carries it unseen): %s", PatchWp08Draw() ? "ok" : "FAILED (uWp08 vtable slot 9 differs)");
    g_vs08 = GetPrivateProfileIntW(L"LP1Test", L"Lp1Vs08Model", 3, ini.c_str());   // VsModel 2026-11-25: 3 by default
    g_vs00 = GetPrivateProfileIntW(L"LP1Test", L"Lp1Vs00Model", 1, ini.c_str());
    g_vsLight = GetPrivateProfileIntW(L"LP1Test", L"Lp1VsLightGroup", 1, ini.c_str());
    g_leaderWire = GetPrivateProfileIntW(L"LP1Test", L"Lp1LeaderWire", 2, ini.c_str());
    g_leaderGunJoint = GetPrivateProfileIntW(L"LP1Test", L"Lp1LeaderGunJoint", 1, ini.c_str());   // VsDetail 2026-12-09
    if (g_leaderWire == 2) Log("lp1 squadlook: uHm04 update -> uHm41's (wire stuck bit): %s", PatchLeaderUpdate() ? "ok" : "FAILED (exe differs)");   // default off: see the note above
    Lp1MissionAddHook(&kVsHook);
    AreaExitAddHook(&AreaExit, "lp1_squadlook");   // LiveUnit 2026-11-30
    if (g_vs08 >= 3 || g_vs00 || Lp1VsModelsWanted()) {   // VsModel2: lp1_vsmodels.cpp uses the model step hook too
        HookCode((void*)0x00F81FD0, (void*)hkCreateVs, (void**)&oCreateVs, "createVsWithArms 0x00F81FD0 (LP1 uVs08 model, Squad4)");
        HookCode((void*)0x00F8F380, (void*)hkApplyModel, (void**)&oApplyModel, "class model step 0x00F8F380 (LP1 uVs08 model, Squad4)");
        HookCode((void*)0x00B3FDE0, (void*)hkVs00Res, (void**)&oVs00Res, "uVs00::vfunc_41 0x00B3FDE0 (LP1 uVs08 model, Squad4)");
        if (g_vsLight) HookCode((void*)0x00B44630, (void*)hkVs52, (void**)&oVs52, "uVs00::vfunc_52 0x00B44630 (LP1 VS light group, VsLook)");
    }
    if (*kBound != 0x15) { Log("lp1 squadlook: 0x00F81B68 is 0x%02X, not 0x15: grenade swap off (exe differs)", *kBound); return; }
    if (g_grenade) HookCode((void*)0x00F81980, (void*)hkCreateHm, (void**)&oCreateHm, "createHmWithArms 0x00F81980 (LP1 uWp08 grenade)");
    Log("lp1 squadlook: [LP1Test] Lp1Grenade=%d Lp1Vs08Model=%d Lp1Vs00Model=%d Lp1VsLightGroup=%d", g_grenade, g_vs08, g_vs00, g_vsLight);
}
