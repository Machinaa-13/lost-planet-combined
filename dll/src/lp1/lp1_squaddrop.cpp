// What a dead squad soldier leaves behind on LP1 stages (VsModel 2026-11-25; parity s223-OB13).
//
// LP1 (game\LP1i, s223, lp1door `kill` on two group-50 uHm41, 2026-11-25): the body and ALL of its carried weapons
// (uWp01 MG, uWp08 grenade, uWp00 anchor) are removed together 2.27 s after the death (unit_killed t 91.48 ->
// unit_removed x4 t 93.75; second kill 124.17 -> 126.44). No pickup is left, nothing new is spawned. (Parity's "LP1 one
// uWp00 next to bodies" came from s104 rows that were uOm8634 debris, not weapons.)
// LP2 keeps a dead uHm41's weapons in its hand slots (uHuman +0x1688 + 4 * slot; the squad: slot 0 uWp30, slot 1 uWp08)
// and later puts them on the ground as pickups (parity run 3: uWp30 + uWp15 at every body).
// Ours: for every squad member (lp1_squad.h, not the VS) whose life is <= 0, 2.27 s after we first see it dead, its
// weapons still in its slots (and those it held while alive that now lie unowned) are taken out of the slots and removed
// (state 3, cUnit vtable +0x30, as lp1_odds.cpp's enemy anchors), and the body stops being drawn (cUnit +4 bit 0x800),
// which is what LP1's removal looks like. The body itself is not deleted (LP2's corpse / AI blackboard clean-up stays
// LP2's). Every pointer is checked against the live unit lines right before it is used.
// [LP1Test] SquadBodyDrops=0 (default: LP1's rule) / 1 = LP2's pickups. SquadBodyRemoveS=2.27. Door: lp1_log lines
// "squaddrop: ...".
#include "../lpc.h"
#include "mission.h"
#include "lp1_squad.h"
#include "../lp2_locks.h"
#include <algorithm>
#include <vector>

namespace {

typedef unsigned char u8;
constexpr DWORD kPlanetUnit = 0x018D0CD0;
int g_keepDrops = 0;
float g_removeS = 2.27f;

template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

struct Dead {
    void* body;
    double since;            // first seen dead (mission clock)
    bool done;
    std::vector<u8*> weapons;   // held while alive / at death
};
std::vector<Dead> g_dead;
struct Held { void* body; std::vector<u8*> weapons; };
std::vector<Held> g_held;     // last weapons seen in each live member's slots
long g_removedWeapons = 0, g_hiddenBodies = 0;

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
std::vector<u8*> Slots(u8* body) {
    std::vector<u8*> out;
    for (int i = 0; i < 8; i++) {
        u8* w = nullptr; DWORD t = 0; u8* par = nullptr;
        if (Rd(body + 0x1688 + 4 * i, &w) && w && Rd(w + 0x1C, &t) && (t >> 24) == 0x04 && Rd(w + 0x24, &par) && par == body)
            out.push_back(w);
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
void HideBody(u8* body, unsigned fl) {
    __try { *(unsigned*)(body + 4) = fl & ~0x800u; } __except (EXCEPTION_EXECUTE_HANDLER) {}
}
Held* HeldOf(void* body) {
    for (auto& h : g_held) if (h.body == body) return &h;
    g_held.push_back({body, {}});
    return &g_held.back();
}

void Frame(const char*, double now, float) {
    if (g_keepDrops) return;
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
            g_dead.push_back({body, now, false, HeldOf(body)->weapons});
            d = &g_dead.back();
            for (u8* w : Slots(body)) if (std::find(d->weapons.begin(), d->weapons.end(), w) == d->weapons.end()) d->weapons.push_back(w);
        }
        if (now - d->since < g_removeS) continue;
        if (!UnitLive(body)) { d->done = true; continue; }   // LP2 removed it already
        unsigned fl = 0;
        if (Rd(body + 4, &fl) && (fl & 0x800)) {   // LP1 removes the body here: not drawn from now on
            HideBody(body, fl);
            if (!d->done) g_hiddenBodies++;
        }
        if (d->done) continue;
        d->done = true;
        int removed = 0;
        for (u8* w : Slots(body)) if (std::find(d->weapons.begin(), d->weapons.end(), w) == d->weapons.end()) d->weapons.push_back(w);
        for (u8* w : d->weapons) if (RemoveWeapon(body, w)) removed++;
        g_removedWeapons += removed;
        Lp1MissionLog("squaddrop: member #%d (group %d) dead %.2f s: body hidden, %d of its %d weapons removed (LP1: body and "
                      "weapons gone at 2.27 s, no pickups)", m.recordId, m.group, now - d->since, removed, (int)d->weapons.size());
    }
}
void Load(const char*) { g_dead.clear(); g_held.clear(); }
void Unload(const char*) { g_dead.clear(); g_held.clear(); }
const Lp1StageHook kHook = {"squaddrop", nullptr, Load, Frame, nullptr, Unload};

}  // namespace

void Lp1SquadDropInstall() {
    static bool done;
    if (done) return;
    done = true;
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    g_keepDrops = GetPrivateProfileIntW(L"LP1Test", L"SquadBodyDrops", 0, ini.c_str());
    wchar_t b[32] = {};
    GetPrivateProfileStringW(L"LP1Test", L"SquadBodyRemoveS", L"2.27", b, 32, ini.c_str());
    g_removeS = (float)_wtof(b);
    Lp1MissionAddHook(&kHook);
    Log("lp1 squaddrop: [LP1Test] SquadBodyDrops=%d SquadBodyRemoveS=%.2f", g_keepDrops, g_removeS);
}
