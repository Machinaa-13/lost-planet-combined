// What a dead squad soldier leaves behind on LP1 stages: the host rule SQUAD WEAPON DROPS (Drops 2026-11-26, Chris:
// "a modifier, default On"; VsModel 2026-11-25 wrote the LP1 side; parity s223-OB13).
//
// [Rules] SquadDrops (Modifiers > SQUAD WEAPON DROPS, and Settings > GAMEPLAY mid-game; a co-op guest gets the host's
// value through HostRule(), lp1_teng.h). Read live (every 0.5 s); a death keeps the rule that was in force when it died.
// - On (default; also any value but "LP1"): when a squad member (lp1_squad.h, not the VS) is first seen dead, every
//   weapon in its slots (uHuman +0x1688 + 4 * slot; the squad: slot 0 uWp30 MG, slot 1 uWp08 grenades) except the
//   never-drawn uWp00 anchor (model 0) and T-ENG (model 0x0A) is dropped with LP2's own uCharacterBase::dropWeapon
//   0x009C1550 (thiscall (slot, 0), RET 8): it goes onto the WEAPON line 0x26 as a pickup at the hand's joint, on the
//   ground below it. LP2 itself never drops a uHm41's weapons: uControl::vfunc_21 0x008DCA60 -> 0x008D99F0 (drop all)
//   skips a character whose side (+0xCD0) is 2 or 3; LP2 removes the body with the weapons still in its hands
//   2.3-5 s later (measured in LP2w with the old SquadBodyDrops=1, which skipped all of this file: no pickup, body +
//   uWp30 / uWp08 / uWp00 removed at 2.29 s). The "LP2 drops uWp30 + uWp15 by the body" in Play's run 3 were the
//   stage's own MG / grenade pickups (units from the load, seen before the first squad death).
//   The squad's uWp08 grenades are swapped for LP2's uWp15 first (LP2 never offered a uWp08 pickup in our tests; SwapGrenade).
//   The body is still hidden at 2.27 s as in LP1 (cUnit +4 bit 0x800 cleared); the dropped pickups are separate units
//   and stay. Not on a co-op guest: there the host's unit drops (not tested in co-op yet).
//   LP2's pickup rule (uFighter::vfunc_65 0x009DB4C0): a pickup of a weapon you already carry is offered only while
//   that weapon's ammo is below full (0x00C7ACC0), and in aArea_1_08 / 1_14 (every LP1 stage borrows 1_08) a held
//   uWp30 / uWp41 never counts as below full: so while you carry an MG the dropped MG is not offered (the same for
//   the stages' own MG pickups); the grenades are, once you have thrown one.
// - LP1 (LP1's rule): LP1 (game\LP1i, s223, lp1door `kill` on two group-50 uHm41, 2026-11-25) removes the body and ALL
//   its carried weapons (uWp01 MG, uWp08 grenade, uWp00 anchor) together 2.27 s after the death (unit_killed t 91.48 ->
//   unit_removed x4 t 93.75; second kill 124.17 -> 126.44), no pickup. Ours: 2.27 s after we first see it dead, its
//   weapons still in its slots (and those it held while alive that now lie unowned) are taken out of the slots and
//   removed (state 3, cUnit vtable +0x30, as lp1_odds.cpp's enemy anchors), and the body stops being drawn.
// The body itself is never deleted by us (LP2's corpse / AI blackboard clean-up stays LP2's). Every pointer is checked
// against the live unit lines right before it is used.
// Dev: [LP1Test] SquadBodyRemoveS=2.27 (when the body goes), SquadBodyHide=1 (0: the body stays until LP2 removes it),
// SquadDropGrenadeSwap=1 (0: drop the uWp08 as it is). The old SquadBodyDrops switch is gone (the rule replaces it).
// Door: field lp1.squaddrops (1 On, 0 LP1; writes [Rules] SquadDrops), lp1_log lines "squaddrop: ...".
#include "../lpc.h"
#include "mission.h"
#include "lp1_squad.h"
#include "lp1_squaddrop.h"
#include "lp1_teng.h"
#include "../lp2_locks.h"
#include <algorithm>
#include <string>
#include <vector>

namespace {

typedef unsigned char u8;
constexpr DWORD kPlanetUnit = 0x018D0CD0;
constexpr DWORD kDropWeapon = 0x009C1550;   // uCharacterBase::dropWeapon, thiscall (slot, recordModel), RET 8
float g_removeS = 2.27f;
int g_hide = 1;
bool g_dropsOn = true;   // the rule in force (polled)
double g_ruleAt = -1.0;

template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

struct Dead {
    void* body;
    double since;            // first seen dead (mission clock)
    bool done;
    bool drops;              // the rule when it died: true = On (pickups), false = LP1
    std::vector<u8*> weapons;   // held while alive / at death
};
std::vector<Dead> g_dead;
struct Held { void* body; std::vector<u8*> weapons; };
std::vector<Held> g_held;     // last weapons seen in each live member's slots
long g_removedWeapons = 0, g_hiddenBodies = 0, g_dropped = 0;

bool ReadRule(bool* guest = nullptr) {
    bool g = false;
    std::string v = HostRule("SquadDrops", &g);
    if (guest) *guest = g;
    return _stricmp(v.c_str(), "LP1") != 0;
}

bool UnitLive(const u8* p) {   // p is in one of sPlanetUnit's 64 move lines right now
    u8* su = nullptr;
    if (!Rd((void*)kPlanetUnit, &su) || !su || !p) return false;
    for (int line = 0; line < 64; line++) {
        u8* u = nullptr;
        Rd(su + 0x20 + line * 0x18 + 0xC, &u);
        for (int guard = 0; u && guard < 4000; guard++) {
            if (u == p) return true;
            if (!Rd(u + 0xC, &u)) break;
        }
    }
    return false;
}
bool IsWeaponOf(u8* w, u8* body) {
    DWORD t = 0; u8* par = nullptr;
    return w && Rd(w + 0x1C, &t) && (t >> 24) == 0x04 && Rd(w + 0x24, &par) && par == body;
}
std::vector<u8*> Slots(u8* body) {
    std::vector<u8*> out;
    for (int i = 0; i < 8; i++) {
        u8* w = nullptr;
        if (Rd(body + 0x1688 + 4 * i, &w) && IsWeaponOf(w, body)) out.push_back(w);
    }
    return out;
}
bool RemoveWeapon(u8* body, u8* w) {
    if (!UnitLive(w)) return false;
    u8* par = nullptr;
    if (!Rd(w + 0x24, &par) || (par && par != body)) return false;   // someone else holds it now (you picked it up)
    Lp2LockSnap snap;
    __try {
        for (int i = 0; i < 8; i++) if (*(u8**)(body + 0x1688 + 4 * i) == w) *(u8**)(body + 0x1688 + 4 * i) = nullptr;
        ((void(__fastcall*)(u8*, void*))(*(void***)w)[0x30 / 4])(w, nullptr);
    } __except (Lp2LockFault(GetExceptionCode(), snap, "lp1_squaddrop.cpp:RemoveWeapon")) { return false; }
    return true;
}
bool DropSlot(u8* body, int slot) {
    Lp2LockSnap snap;
    __try {
        ((void(__fastcall*)(u8*, void*, int, char))kDropWeapon)(body, nullptr, slot, 0);
    } __except (Lp2LockFault(GetExceptionCode(), snap, "lp1_squaddrop.cpp:DropSlot")) { return false; }
    return true;
}
// The squad's grenades are uWp08, which LP2 never offered as a pickup in our tests (uFighter::vfunc_65 0x009DB4C0 set
// no mpBtnActWep for it, spawned or dropped; a uWp15 pickup is offered once you have thrown one). So the uWp08 in that
// slot is swapped for a new uWp15 (createUnitById 0x009AB870 (4, 0x15, 0, 0, side, 1, -1, 0), attachWeaponToSlot
// 0x009D3F80 into the same slot) right before the drop. [LP1Test] SquadDropGrenadeSwap=0 drops the uWp08 as it is.
using Create_t = u8*(__cdecl*)(int cat, int model, int sub, int sub2, int kind, int reg, int netIdx, int zero);
using Attach_t = void(__fastcall*)(u8* chr, void* edx, u8* weapon, int slot, int flag);   // thiscall, RET 0xC
int g_grenadeSwap = 1;
bool SwapGrenade(u8* body, int slot, u8* old) {
    if (!RemoveWeapon(body, old)) return false;   // out of the slot and gone (never a uWp08 pickup)
    u8 side = 2;
    Rd(body + 0xCD0, &side);
    u8* w = nullptr;
    {
        Lp2LockSnap snap;
        __try { w = ((Create_t)0x009AB870)(4, 0x15, 0, 0, side, 1, -1, 0); }
        __except (Lp2LockFault(GetExceptionCode(), snap, "lp1_squaddrop.cpp:SwapGrenade create")) { w = nullptr; }
    }
    if (!w) return false;
    bool ok = false;
    {
        Lp2LockSnap snap;
        __try { ((Attach_t)0x009D3F80)(body, nullptr, w, slot, 0); ok = true; }
        __except (Lp2LockFault(GetExceptionCode(), snap, "lp1_squaddrop.cpp:SwapGrenade attach")) { ok = false; }
    }
    u8* now = nullptr;
    if (!ok || !Rd(body + 0x1688 + 4 * slot, &now) || now != w) {
        Lp2LockSnap snap;
        __try { ((void(__fastcall*)(u8*, void*))(*(void***)w)[0x30 / 4])(w, nullptr); }
        __except (Lp2LockFault(GetExceptionCode(), snap, "lp1_squaddrop.cpp:SwapGrenade kill")) {}
        return false;
    }
    return true;
}
// On: LP2's own drop for every real weapon in the dead member's slots (not the uWp00 anchor, not T-ENG)
int DropWeapons(u8* body, std::string* what) {
    if (!UnitLive(body)) return 0;
    int n = 0;
    for (int i = 0; i < 8; i++) {
        u8* w = nullptr; u8 model = 0;
        if (!Rd(body + 0x1688 + 4 * i, &w) || !IsWeaponOf(w, body) || !Rd(w + 0x1E, &model)) continue;
        if (model == 0x00 || model == 0x0A || !UnitLive(w)) continue;
        if (model == 0x08 && g_grenadeSwap) {
            if (!SwapGrenade(body, i, w)) { *what += what->empty() ? "uWp08 swap failed" : " uWp08 swap failed"; continue; }
            model = 0x15;
        }
        if (!DropSlot(body, i)) continue;
        n++;
        char b[32];
        sprintf_s(b, "%suWp%02X@%d", what->empty() ? "" : " ", model, i);
        *what += b;
    }
    return n;
}
void HideBody(u8* body, unsigned fl) {
    __try { *(unsigned*)(body + 4) = fl & ~0x800u; } __except (EXCEPTION_EXECUTE_HANDLER) {}
}
Held* HeldOf(void* body) {
    for (auto& h : g_held) if (h.body == body) return &h;
    g_held.push_back({body, {}});
    return &g_held.back();
}

void Frame(const char*, double now, float) {
    if (g_ruleAt < 0 || now - g_ruleAt >= 0.5 || now < g_ruleAt) { g_dropsOn = ReadRule(); g_ruleAt = now; }
    for (int h = 0, n = Lp1SquadCount(); h < n; h++) {
        Lp1SquadMember m{};
        if (!Lp1SquadGet(h, &m) || m.vs || !m.present || !m.unit) continue;
        u8* body = (u8*)m.unit;
        if (m.alive || m.life > 0.f) {
            auto s = Slots(body);
            if (!s.empty()) HeldOf(body)->weapons = s;
            continue;
        }
        Dead* d = nullptr;
        for (auto& x : g_dead) if (x.body == body) d = &x;
        if (!d) {
            g_dead.push_back({body, now, false, g_dropsOn, HeldOf(body)->weapons});
            d = &g_dead.back();
            for (u8* w : Slots(body)) if (std::find(d->weapons.begin(), d->weapons.end(), w) == d->weapons.end()) d->weapons.push_back(w);
            if (d->drops) {
                bool guest = false;
                ReadRule(&guest);
                std::string what;
                int dropped = guest ? 0 : DropWeapons(body, &what);
                g_dropped += dropped;
                Lp1MissionLog("squaddrop: member #%d (group %d) died: %d weapon(s) dropped as pickups (%s)%s (rule On)",
                              m.recordId, m.group, dropped, what.c_str(), guest ? ", co-op guest: the host drops" : "");
            }
        }
        if (now - d->since < g_removeS) continue;
        if (!UnitLive(body)) { d->done = true; continue; }   // LP2 removed it already
        unsigned fl = 0;
        if (g_hide && Rd(body + 4, &fl) && (fl & 0x800)) {   // LP1 removes the body here: not drawn from now on
            HideBody(body, fl);
            if (!d->done) g_hiddenBodies++;
        }
        if (d->done) continue;
        d->done = true;
        if (d->drops) {
            Lp1MissionLog("squaddrop: member #%d (group %d) dead %.2f s: body %s, its pickups stay (rule On)",
                          m.recordId, m.group, now - d->since, g_hide ? "hidden" : "kept");
            continue;
        }
        int removed = 0;
        for (u8* w : Slots(body)) if (std::find(d->weapons.begin(), d->weapons.end(), w) == d->weapons.end()) d->weapons.push_back(w);
        for (u8* w : d->weapons) if (RemoveWeapon(body, w)) removed++;
        g_removedWeapons += removed;
        Lp1MissionLog("squaddrop: member #%d (group %d) dead %.2f s: body hidden, %d of its %d weapons removed (rule LP1: "
                      "body and weapons gone at 2.27 s, no pickups)", m.recordId, m.group, now - d->since, removed,
                      (int)d->weapons.size());
    }
}
void Load(const char*) { g_dead.clear(); g_held.clear(); g_ruleAt = -1.0; }
void Unload(const char*) { g_dead.clear(); g_held.clear(); }
const Lp1StageHook kHook = {"squaddrop", nullptr, Load, Frame, nullptr, Unload};

}  // namespace

bool Lp1SquadDropsRule() { return ReadRule(); }
bool Lp1SquadDropsDoorGet(const char* name, double* v) {
    if (!strcmp(name, "dropped")) { *v = (double)g_dropped; return true; }
    if (!strcmp(name, "removed")) { *v = (double)g_removedWeapons; return true; }
    if (!strcmp(name, "hidden")) { *v = (double)g_hiddenBodies; return true; }
    return false;
}

void Lp1SquadDropInstall() {
    static bool done;
    if (done) return;
    done = true;
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    wchar_t b[32] = {};
    GetPrivateProfileStringW(L"LP1Test", L"SquadBodyRemoveS", L"2.27", b, 32, ini.c_str());
    g_removeS = (float)_wtof(b);
    if (!(g_removeS > 0.f && g_removeS < 30.f)) g_removeS = 2.27f;   // empty / bad value: LP1's
    g_hide = GetPrivateProfileIntW(L"LP1Test", L"SquadBodyHide", 1, ini.c_str());
    g_grenadeSwap = GetPrivateProfileIntW(L"LP1Test", L"SquadDropGrenadeSwap", 1, ini.c_str());
    GetPrivateProfileStringW(L"Rules", L"SquadDrops", L"", b, 32, ini.c_str());
    if (!b[0]) WritePrivateProfileStringW(L"Rules", L"SquadDrops", L"On", ini.c_str());   // make the rule visible
    g_dropsOn = ReadRule();
    Lp1MissionAddHook(&kHook);
    Log("lp1 squaddrop: [Rules] SquadDrops %s ([LP1Test] SquadBodyRemoveS=%.2f SquadBodyHide=%d SquadDropGrenadeSwap=%d)",
        g_dropsOn ? "On (pickups)" : "LP1 (no pickups)", g_removeS, g_hide, g_grenadeSwap);
}
