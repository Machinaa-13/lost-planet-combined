// The T-ENG SUPPLIER host rule (Supplier 2026-11-26, Chris: "be able to remove it"; notes\engine\weapons.md "Starting
// loadout and the T-ENG Supplier").
//
// [Rules] TEngSupplier = On (default, LP2's own loadout) | Off. Modifiers > T-ENG SUPPLIER and Settings > GAMEPLAY
// (mid-game); read live through HostRule() (lp1_teng.h), so a co-op guest gets the host's value. Both campaigns (LP2
// chapters and LP1 stages borrow the same player spawn).
//
// Where LP2 gives it: every player body is built by uCtrlPlayer::spawnBody 0x008FB130 (thiscall on the player's
// uCtrlPlayer; char keep, uWeapon* hand, uWeapon* left; RET 0xC):
//  - keep 0 (level start, checkpoint restart, LP1 Retry; called by the area set-up 0x00F8CCE0): the body is created
//    from the cPlayer record (sGameManager mpPlayer[idx], +0x0C body type, +0x10 + 4 * slot = the type id for weapon
//    slots 0..7) and every slot's weapon with createUnitById, then equipWeapon. LP2's loadout tables
//    (0x007F29F0 / 0x007F2BA0 / 0x007F2E40: sGameManager +0x5DAC + idx * 0xA4) put the supplier uWp0A (0x040A0000)
//    in slot 5 for every player, next to the MG uWp30 (slot 0), grenade uWp15 (1) and anchor uWp00 (6).
//  - keep 1 (respawn after a death, uCtrlPlayer::vfunc_17 state 5): the hand / left weapons come new from the
//    network create requests (0x008FA660); the old body's T-ENG (model 0x0A) and anchor (model 0) are carried over
//    (0x008F9070 finds them by model, ctrl +0xE4 / +0xE8; LP2's death drop 0x008D99F0 skips both) and equipped into
//    slots 5 / 6, then the old body is removed (its vfunc_12 clears its slots).
// Off, for players (not LP2's AI partners: their respawn, vfunc_17 state 6, waits for ctrl +0xE4):
//  - keep 0: the record's supplier slot reads 0 for the length of the call (a 0 type id creates nothing, as for the
//    empty slots 2-4 / 7), then LP2's value is put back: nothing is created, nothing to delete.
//  - keep 1: ctrl +0xE4 is cleared before the call and the carried unit is retired (uWp0A::vfunc_387(0) = stop
//    supplying, parent cleared, removed with cUnit vtable +0x30 as LP2 removes the old body).
// On again: keep 1 with no carried supplier (it was Off at the last spawn) gets a new uWp0A in ctrl +0xE4, which the
// call equips into slot 5 as if carried; keep 0 gives it anyway (the record kept LP2's value).
// Mid-game (rule changed): your own body (the one the camera follows), when standing / moving (mode 0) and alive:
// Off takes the supplier out of slot 5 at once (dropWeapon's detach without the drop: slot byte +0x164D, vfunc_387(0),
// joint slots 0x009B3E60, then removed); held in your hand (slot 1) it waits until you put it away (or the next
// respawn). On gives a new one into slot 5 with attachWeaponToSlot 0x009D3F80 (LP2's "T-ENG Supplier" notice).
// With slot 5 empty LP2's equipment switch does nothing (cThink::startWeaponSwap 0x0090CA60 refuses an empty
// "from" slot) and its HUD / ours list no supplier.
// Door: teng.supplier (1 On / 0 Off, writes [Rules] TEngSupplier), teng.supplierSlot (your supplier's slot, -1 none),
// teng.supplierBlocked / Removed / Given / Retired (counters), teng.supplierPending. LPC.log lines "supplier: ...".
#include "lp1/lp1_nades.h"
#include "lpc.h"
#include "teng_supplier.h"
#include "dev/warp.h"   // Mods1 2026-12-24: WarpLeavesLp1
#include "lp1/lp1_teng.h"
#include "lp1/lp1_bandero.h"   // Bandero 2026-12-22: Lp1BanderoBeforeSpawn
#include "lp2_locks.h"
#include "rebuild/rebuild.h"
#include <cstdio>
#include <cstring>
#include <string>

namespace {

typedef unsigned char u8;
constexpr DWORD kSpawnBody = 0x008FB130;       // uCtrlPlayer::spawnBody, thiscall (char keep, hand, left), RET 0xC
constexpr DWORD kGameManagerPtr = 0x018520C0;  // g_sGameManager (pointer)
constexpr DWORD kNetRulePtr = 0x01852850;      // g_sNetRuleMediator (pointer)
constexpr DWORD kCreate = 0x009AB870;          // createUnitById (cdecl)
constexpr DWORD kAttach = 0x009D3F80;          // attachWeaponToSlot, thiscall on the body (weapon, slot, quiet), RET 0xC
constexpr DWORD kClearSlot = 0x009B3E60;       // the body's joint records of a weapon slot, thiscall (slot), RET 4
constexpr DWORD kGetLife = 0x009B6F80;         // uCharacterBase mLife getter, thiscall
constexpr DWORD kTengId = 0x040A0000;          // uWp0A, the T-ENG Supplier
constexpr int kWp = 0x1688;                    // uCharacterBase mpWp[8]
constexpr int kCarried = 0xE4;                 // uCtrlPlayer: the T-ENG carried over at a respawn (state 5 -> 6)

using Spawn_t = char(__fastcall*)(u8* ctrl, void* edx, char keep, u8* hand, u8* left);
using Create_t = u8*(__cdecl*)(int cat, int model, int sub, int sub2, int kind, int reg, int netIdx, int zero);
using Attach_t = void(__thiscall*)(u8* body, u8* weapon, int slot, char quiet);
using Slot_t = void(__thiscall*)(u8* body, int slot);
using Vf1_t = void(__thiscall*)(u8* self, int a);
using Vf0_t = void(__thiscall*)(u8* self);
using GetLife_t = float(__thiscall*)(u8* self);
Spawn_t oSpawn;

template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
template <class T> bool Wr(void* p, T v) {
    __try { *(T*)p = v; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

long g_blocked, g_removed, g_given, g_retired, g_spawns;
bool g_on = true, g_known, g_pending;
u8* g_late, * g_lateCtrl;   // a carried supplier left in ctrl +0xE4 for state 6 (Bit17), retired when LP2 clears it

bool ReadRule() {
    TengModeNow();   // keeps the host-rules channel polled (a guest's copy of the host's [Rules])
    std::string v = HostRule("TEngSupplier");
    return !(!_stricmp(v.c_str(), "Off") || v == "0");
}

bool IsTengId(DWORD t) { return (t >> 24) == 4 && ((t >> 16) & 0xFF) == 0x0A; }
bool IsTeng(u8* w) { DWORD t = 0; return w && Rd(w + 0x1C, &t) && IsTengId(t); }

u8* Record(int idx) {
    u8* gm = nullptr, * rec = nullptr;
    if (idx < 0 || idx >= 16 || !Rd((void*)kGameManagerPtr, &gm) || !gm) return nullptr;
    Rd(gm + 0x28 + idx * 4, &rec);
    return rec;
}
u8 CpuFlag(int idx) {   // sNetRuleMediator member record (+0x174 + idx * 0x7C) +0x3D: 1 = one of LP2's AI partners
    u8* nr = nullptr; u8 f = 0;   // (0x007F29F0 gives such a slot the partner body uHm27; you are uHm22)
    if (idx >= 0 && idx < 16 && Rd((void*)kNetRulePtr, &nr) && nr) Rd(nr + 0x1B1 + idx * 0x7C, &f);
    return f;
}

// A player's body (you, a co-op friend), not one of LP2's AI partners (measured in 1-08: you 0, partners 1-3 = 1).
bool IsPlayerSlot(int idx) { return idx >= 0 && CpuFlag(idx) == 0; }

// uCharacterBase::isNetPuppet 0x009AAF00 (another PC runs the body; +0xD7C bit 17 of the rider chain): with it set on the new body, vfunc_17
// state 6 waits for ctrl +0xE4 (a player stays there while it is 0)
bool Bit17(u8* body) {
    DWORD f84 = 0, f7c = 0;
    for (int guard = 0; body && guard < 4 && Rd(body + 0xD84, &f84) && (f84 >> 22 & 1); guard++) {
        u8* next = nullptr;
        if (!Rd(body + 0x2334, &next) || !next) break;
        body = next;
    }
    return body && Rd(body + 0xD7C, &f7c) && (f7c >> 17 & 1);
}

int TengSlotOf(u8* body) {
    for (int s = 0; s < 8; s++) { u8* w = nullptr; if (Rd(body + kWp + 4 * s, &w) && IsTeng(w)) return s; }
    return -1;
}
bool RecordHasTeng(u8* rec) {
    for (int s = 0; s < 8; s++) { DWORD t = 0; if (rec && Rd(rec + 0x10 + 4 * s, &t) && IsTengId(t)) return true; }
    return false;
}

u8* NewTeng(int kind) {
    Lp2LockSnap snap;
    __try { return ((Create_t)kCreate)(4, 0x0A, 0, 0, kind, 1, -1, 0); }
    __except (Lp2LockFault(GetExceptionCode(), snap, "teng_supplier.cpp:NewTeng")) { return nullptr; }
}

// A supplier no slot points at any more (the respawn's carried one): stop it supplying, unparent it, remove it.
bool Retire(u8* w) {
    Lp2LockSnap snap;
    __try {
        ((Vf1_t)(*(void***)w)[0x60C / 4])(w, 0);   // uWp0A::vfunc_387: stop supplying (as dropWeapon does)
        *(u8**)(w + 0x24) = nullptr;               // uCoord mpParent / mParentNo, as equipWeapon leaves a free weapon
        *(int*)(w + 0x28) = -1;
        ((Vf0_t)(*(void***)w)[0x30 / 4])(w);       // remove (cUnit vtable +0x30, as vfunc_17 removes the old body)
    } __except (Lp2LockFault(GetExceptionCode(), snap, "teng_supplier.cpp:Retire")) { return false; }
    return true;
}

// Take the supplier out of a live body's slot: dropWeapon's detach (0x009C1550, first part) without the drop.
bool TakeFromSlot(u8* body, int slot) {
    u8* w = nullptr;
    if (!Rd(body + kWp + 4 * slot, &w) || !IsTeng(w)) return false;
    Lp2LockSnap snap;
    __try {
        body[0x164D + slot] = 0;
        ((Vf1_t)(*(void***)w)[0x60C / 4])(w, 0);
        ((Slot_t)kClearSlot)(body, slot);
        *(u8**)(body + kWp + 4 * slot) = nullptr;
    } __except (Lp2LockFault(GetExceptionCode(), snap, "teng_supplier.cpp:TakeFromSlot")) { return false; }
    return Retire(w);
}

void LogSpawn(const char* what, u8* ctrl, int idx, char keep, u8* rec) {
    u8* cam = nullptr, * think = nullptr; DWORD thinkVt = 0, body = 0;
    Rd(ctrl + 0x50, &cam); Rd(ctrl + 0x38, &think); if (think) Rd(think, &thinkVt);
    Rd(ctrl + 0x40, &body);
    DWORD slots[8] = {};
    for (int s = 0; s < 8; s++) if (rec) Rd(rec + 0x10 + 4 * s, &slots[s]);
    DWORD fl = 0; if (body) Rd((u8*)(uintptr_t)body + 0xD7C, &fl);
    Log("supplier: %s: player %d keep %d cpu %d cam %p think vt %08lX body %08lX (+0xD7C bit 17: %d) record slots "
        "%08lX %08lX %08lX %08lX %08lX %08lX %08lX %08lX", what, idx, (int)keep, (int)CpuFlag(idx), cam, thinkVt, body,
        (int)((fl >> 17) & 1), slots[0], slots[1], slots[2], slots[3], slots[4], slots[5], slots[6], slots[7]);
}

// Mods1 2026-12-24: LP2 carries the Vital Suit you sit in over to the next area (PlInfo::captureUnit 0x00F89D30 -> record
// +0xC), which only works where that suit's class is loaded. Our dev warp also goes from LP1 stages and the dev room to
// LP2 maps: LP2 made an empty shell there and the mission ran without a player. Then the record starts over
// (resetPlayerInfo 0x00FF9720, cdecl (player): LP2's own at a mission's start) and you arrive on foot. Dev warps only.
void LeaveForeignSuit(int idx, u8* rec) {
    DWORD id = 0;
    u8* pl = nullptr;
    if (!rec || !Rd(rec + 0xC, &id) || (id >> 24) != 2 || !WarpLeavesLp1()) return;
    if (!Rd((u8**)0x01852078 + idx, &pl) || !pl) return;
    ((void(__cdecl*)(u8*))0x00FF9720)(pl);
    Log("spawn: player %d warped to an LP2 map in Vital Suit %08X: on foot", idx, id);
}
char __fastcall hkSpawn(u8* ctrl, void* edx, char keep, u8* hand, u8* left) {
    u8 idx8 = 0xFF;
    Rd(ctrl + 0xB0, &idx8);
    int idx = idx8 < 16 ? idx8 : -1;
    u8* rec = Record(idx);
    long n = ++g_spawns;
    bool on = ReadRule();
    bool player = IsPlayerSlot(idx);
    if (!keep && player) LeaveForeignSuit(idx, rec);
    if (n <= 40) LogSpawn("spawn", ctrl, idx, keep, rec);
    if (!keep) Lp1BanderoBeforeSpawn(idx, rec);   // Bandero 2026-12-22: Bandero's pistol carried (lp1\lp1_bandero.cpp)
    if (!player || !rec) return oSpawn(ctrl, edx, keep, hand, left);

    if (!keep) {
        if (on) return oSpawn(ctrl, edx, keep, hand, left);
        DWORD saved[8] = {};   // the record's supplier slot reads 0 for this call only: LP2 creates nothing there
        int hit = 0;
        for (int s = 0; s < 8; s++) {
            DWORD t = 0;
            if (Rd(rec + 0x10 + 4 * s, &t) && IsTengId(t) && Wr(rec + 0x10 + 4 * s, (DWORD)0)) { saved[s] = t; hit++; }
        }
        char r = oSpawn(ctrl, edx, keep, hand, left);
        for (int s = 0; s < 8; s++) if (saved[s]) Wr(rec + 0x10 + 4 * s, saved[s]);
        u8* body = nullptr;
        Rd(ctrl + 0x40, &body);
        if (hit) g_blocked++;
        Log("supplier: Off: player %d spawned without the T-ENG Supplier (record slots blanked: %d; body %p, its "
            "supplier slot %d)", idx, hit, body, body ? TengSlotOf(body) : -9);
        return r;
    }

    u8* carried = nullptr;
    Rd(ctrl + kCarried, &carried);
    if (!on && IsTeng(carried)) {
        Wr(ctrl + kCarried, (u8*)nullptr);
        char r = oSpawn(ctrl, edx, keep, hand, left);
        u8* body = nullptr;
        Rd(ctrl + 0x40, &body);
        if (body && Bit17(body)) {   // state 6 would wait for +0xE4: give it back there, retire it once LP2 lets go
            Wr(ctrl + kCarried, carried);
            g_lateCtrl = ctrl;
            g_late = carried;
            Log("supplier: Off: player %d respawned (isNetPuppet set): its carried supplier %p goes after state 6", idx, carried);
            return r;
        }
        bool ok = Retire(carried);
        if (ok) g_retired++;
        Log("supplier: Off: player %d respawned without the T-ENG Supplier (carried %p %s; body %p, its supplier slot %d)",
            idx, carried, ok ? "removed" : "REMOVE FAILED", body, body ? TengSlotOf(body) : -9);
        return r;
    }
    if (on && !carried && RecordHasTeng(rec)) {   // it was Off at the last spawn: give it back as if carried
        DWORD bt = 0;
        Rd(rec + 0x0C, &bt);
        u8* w = (bt >> 24) == 1 ? NewTeng(1) : nullptr;
        if (w) Wr(ctrl + kCarried, w);
        char r = oSpawn(ctrl, edx, keep, hand, left);
        u8* body = nullptr, * in5 = nullptr;
        Rd(ctrl + 0x40, &body);
        if (body) Rd(body + kWp + 5 * 4, &in5);
        if (w && in5 == w) g_given++;
        else if (w) { Wr(ctrl + kCarried, (u8*)nullptr); Retire(w); }
        Log("supplier: On: player %d respawned with a new T-ENG Supplier (%p, slot 5 %s)", idx, w,
            w && in5 == w ? "ok" : "FAILED");
        return r;
    }
    return oSpawn(ctrl, edx, keep, hand, left);
}

u8* MyBody() {   // the human the camera follows (null outside gameplay or in a VS)
    u8* cam = (u8*)rb::CameraIfFresh();
    u8* u = nullptr; u8 cat = 0;
    if (!cam || !Rd(cam + 0x200, &u) || !u || !Rd(u + 0x1F, &cat) || cat != 1) return nullptr;
    return u;
}
u8* RecordOf(u8* body) {
    for (int i = 0; i < 16; i++) {
        u8* rec = Record(i), * ctrl = nullptr, * b = nullptr;
        if (rec && Rd(rec + 0x480, &ctrl) && ctrl && Rd(ctrl + 0x40, &b) && b == body) return rec;
    }
    return nullptr;
}
bool Alive(u8* u) {
    Lp2LockSnap snap;
    __try { return ((GetLife_t)kGetLife)(u) > 0.f; }
    __except (Lp2LockFault(GetExceptionCode(), snap, "teng_supplier.cpp:Alive")) { return false; }
}

}  // namespace

bool TengSupplierRule() { return ReadRule(); }

void TengSupplierFrame() {
    static ULONGLONG next;
    Lp1NadesFrame(MyBody());   // Nades 2026-12-23: LP1's grenades as LP2's units after leaving the LP1 stages
    if (g_late) {   // LP2 clears ctrl +0xE4 at the end of state 6
        u8* e4 = nullptr;
        if (!Rd(g_lateCtrl + kCarried, &e4) || e4 != g_late) {
            u8* par = nullptr;
            if (Rd(g_late + 0x24, &par) && IsTeng(g_late)) {   // not picked up by a body since (equipWeapon sets +0x24)
                int s = -1;
                if (par) for (int i = 0; i < 8; i++) { u8* w = nullptr; if (Rd(par + kWp + 4 * i, &w) && w == g_late) s = i; }
                bool ok = s >= 0 ? TakeFromSlot(par, s) : Retire(g_late);
                if (ok) g_retired++;
                Log("supplier: Off: the carried supplier %p %s after state 6", g_late, ok ? "removed" : "REMOVE FAILED");
            }
            g_late = g_lateCtrl = nullptr;
        }
    }
    ULONGLONG now = GetTickCount64();
    if (now < next) return;
    next = now + 500;
    bool on = ReadRule();
    if (g_known && on != g_on) {
        g_pending = true;
        Log("supplier: [Rules] TEngSupplier now %s: applied to you now if it can be, else at the next spawn", on ? "On" : "Off");
    }
    g_on = on;
    g_known = true;
    if (!g_pending) return;
    u8* me = MyBody();
    u8 mode = 0xFF;
    if (!me || !Rd(me + 0xB78, &mode) || mode != 0 || !Alive(me)) return;   // standing / moving, alive
    int ts = TengSlotOf(me);
    if (!on) {
        if (ts < 0) { g_pending = false; return; }
        if (ts == 1) return;   // in your hand: when you put it away (or at the next respawn)
        bool ok = TakeFromSlot(me, ts);
        if (ok) g_removed++;
        g_pending = false;
        Log("supplier: Off: the T-ENG Supplier taken out of your slot %d %s", ts, ok ? "now" : "FAILED (the next spawn will)");
        return;
    }
    g_pending = false;
    if (ts >= 0) return;
    if (!RecordHasTeng(RecordOf(me))) { Log("supplier: On: LP2's loadout here has no T-ENG Supplier: none given"); return; }
    u8* in5 = nullptr;
    Rd(me + kWp + 5 * 4, &in5);
    if (in5) { Log("supplier: On: your slot 5 holds something else: the supplier comes at the next spawn"); return; }
    u8 kind = 1;
    Rd(me + 0xCD0, &kind);
    u8* w = NewTeng(kind);
    bool ok = false;
    if (w) {
        Lp2LockSnap snap;
        __try { ((Attach_t)kAttach)(me, w, 5, 0); ok = *(u8**)(me + kWp + 5 * 4) == w; }
        __except (Lp2LockFault(GetExceptionCode(), snap, "teng_supplier.cpp:give")) { ok = false; }
        if (!ok) Retire(w);
    }
    if (ok) g_given++;
    Log("supplier: On: a T-ENG Supplier given into your slot 5 %s", ok ? "now" : "FAILED (the next spawn will)");
}

bool TengSupplierDoorGet(const char* name, double* v) {
    if (!strcmp(name, "teng.supplier")) { *v = ReadRule() ? 1 : 0; return true; }
    if (!strcmp(name, "teng.supplierSlot")) { u8* me = MyBody(); *v = me ? TengSlotOf(me) : -2; return true; }
    if (!strcmp(name, "teng.supplierBlocked")) { *v = g_blocked; return true; }
    if (!strcmp(name, "teng.supplierRemoved")) { *v = g_removed; return true; }
    if (!strcmp(name, "teng.supplierGiven")) { *v = g_given; return true; }
    if (!strcmp(name, "teng.supplierRetired")) { *v = g_retired; return true; }
    if (!strcmp(name, "teng.supplierPending")) { *v = g_pending ? 1 : 0; return true; }
    if (!strcmp(name, "teng.supplierSpawns")) { *v = g_spawns; return true; }
    return false;
}

void TengSupplierInstall() {
    static bool done;
    if (done) return;
    done = true;
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    wchar_t b[32];
    GetPrivateProfileStringW(L"Rules", L"TEngSupplier", L"", b, 32, ini.c_str());
    if (!b[0]) WritePrivateProfileStringW(L"Rules", L"TEngSupplier", L"On", ini.c_str());   // make the rule visible
    bool ok = HookCode((void*)kSpawnBody, (void*)hkSpawn, (void**)&oSpawn, "uCtrlPlayer::spawnBody 0x008FB130 (Supplier: T-ENG SUPPLIER rule)");
    g_on = ReadRule();
    g_known = true;
    Log("supplier: T-ENG SUPPLIER host rule %s: [Rules] TEngSupplier = %s", ok ? "installed" : "NOT installed (hook failed)",
        g_on ? "On" : "Off");
}
