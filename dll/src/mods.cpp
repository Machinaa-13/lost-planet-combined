// Gameplay modifiers (Mods1, 2026-12-23; Chris: "For certain functions if you think it would be nice for gameplay add
// it to modifiers"). Host rules: LPC.ini [Rules], shown in the MODIFIERS screen (ui\ui_menu.cpp kRules), read through
// HostRule() (a co-op guest gets the host's within about a second) and live in a running game. Every rule is Normal by
// default; Normal multiplies by 1 or returns before touching anything, so LP2's own numbers stay as they are.
// Notes: notes\engine\tuning-values.md "Gameplay modifiers (Mods1)".
//
//   EnemySenses  Normal | Dull | Sharp        reach x0.5 / x2, cone x0.7 / x1.25 (detours in lp1\lp1_difficulty.cpp)
//   EnemySpeed   Normal | Slow | Fast         x0.75 / x1.3 on an enemy's own time step (+0x14), written just before its
//                                             update by sUnit::moveLine 0x004A1520 and used by moves, motions and acts
//   EnemyDamage  Normal | Half | Double       hits by enemies on your side
//   AkridSize    Normal | Small | Big         x0.7 / x1.5 through uCharacterBase::vfunc_223 (what LP2's size roll calls)
//   WeakSpots    Normal | Double | Triple     your side's hits on weak spots and heads
//   Ammo         Normal | Bottomless          uWeapon::spendShot spends nothing (detour in lp1\lp1_bandero.cpp)
//   FireRate     Normal | Fast | Slow         x1.5 / x0.65 on the shot timer's countdown (weapon +0x2104)
//   BlastSize    Normal | Big | Huge          x1.5 / x2.5 on the hit sphere of your side's explosions (uShellA3)
//   VsArmor      Normal | Sturdy | Fragile    x0.5 / x2 on the damage a manned Vital Suit of yours takes
//   Gravity      Normal | Low | Moon          x0.6 / x0.35 on cJump's gravity for players and their squad
//   LifeSteal    Off | On                     5 % of the damage you do to enemies comes back as life
//   RespawnTime  Normal | Fast | Slow         1 s / 10 s before LP2 lets you back in after a death
//   EnemyAggression Normal | Calm | Very calm  one attack start in 2.5 / 6 s for all enemies together
//   VsEnergy     Normal | Half | Free         what a Vital Suit of yours spends (detour in lp1\lp1_teng.cpp)
//   HoverTime    Normal | Long | Very long    x2 / x4 on the time a Vital Suit of yours can hover
//   EnemyAim     Normal | Poor | Stormtrooper  x4 / x12 on the spread enemy soldiers aim with (called from fpssafe.cpp's aim detour)
//   EnemyDodge   Normal | Off                  enemy soldiers on the move don't leave your line of fire
//   FreeHealing  Off | On                      healing costs no thermal energy (lp1\lp1_teng.cpp has both detours)
#include "lpc.h"
#include "mods.h"
#include "lp2_locks.h"
#include "lp1/lp1_teng.h"
#include "ui/ui_cutscene.h"
#include <atomic>
#include <intrin.h>
#include <cstring>
#include <unordered_map>

namespace {

using u8 = uint8_t;
template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
template <class T> bool Wr(void* p, T v) {
    __try { *(T*)p = v; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// ---------------------------------------------------------------- the rules
enum { rSenses, rSpeed, rDamage, rSize, rWeak, rAmmo, rRate, rBlast, rArmor, rGravity, rSteal, rRespawn, rAggro, rVsEnergy, rHover, rAim, rDodge, rHeal, rN };
struct Rule { const char* key; const char* names[3]; float f[3]; };
const Rule kRule[rN] = {
    {"EnemySenses", {"Normal", "Dull", "Sharp"}, {1.f, 0.5f, 2.f}},
    {"EnemySpeed", {"Normal", "Slow", "Fast"}, {1.f, 0.75f, 1.3f}},
    {"EnemyDamage", {"Normal", "Half", "Double"}, {1.f, 0.5f, 2.f}},
    {"AkridSize", {"Normal", "Small", "Big"}, {1.f, 0.7f, 1.5f}},
    {"WeakSpots", {"Normal", "Double", "Triple"}, {1.f, 2.f, 3.f}},
    {"Ammo", {"Normal", "Bottomless", nullptr}, {0.f, 1.f, 0.f}},
    {"FireRate", {"Normal", "Fast", "Slow"}, {1.f, 1.5f, 0.65f}},
    {"BlastSize", {"Normal", "Big", "Huge"}, {1.f, 1.5f, 2.5f}},
    {"VsArmor", {"Normal", "Sturdy", "Fragile"}, {1.f, 0.5f, 2.f}},
    {"Gravity", {"Normal", "Low", "Moon"}, {1.f, 0.6f, 0.35f}},
    {"LifeSteal", {"Off", "On", nullptr}, {0.f, 0.05f, 0.f}},
    {"RespawnTime", {"Normal", "Fast", "Slow"}, {0.f, 1.f, 10.f}},   // seconds; 0 = LP2's own (3 s, some versus rules 10 s)
    {"EnemyAggression", {"Normal", "Calm", "Very calm"}, {0.f, 2.5f, 6.f}},   // seconds between two attack starts
    {"VsEnergy", {"Normal", "Half", "Free"}, {1.f, 0.5f, 0.f}},
    {"HoverTime", {"Normal", "Long", "Very long"}, {1.f, 2.f, 4.f}},
    {"EnemyAim", {"Normal", "Poor", "Stormtrooper"}, {1.f, 4.f, 12.f}},
    {"EnemyDodge", {"Normal", "Off", nullptr}, {0.f, 1.f, 0.f}},
    {"FreeHealing", {"Off", "On", nullptr}, {0.f, 1.f, 0.f}},
};
std::atomic<float> g_f[rN];
std::atomic<int> g_opt[rN];
bool g_installed;
bool g_demo;         // a cut-scene is on screen: enemies keep their own speed (authored timing)
float F(int r) { return g_f[r].load(std::memory_order_relaxed); }

void ReadRules() {
    static unsigned gen;
    unsigned g = HostRulesGen();   // polls the host's rules / LPC.ini at most once a second
    if (g == gen) return;
    gen = g;
    for (int r = 0; r < rN; r++) {
        std::string v = HostRule(kRule[r].key);
        int o = 0;
        for (int i = 1; i < 3; i++)
            if (kRule[r].names[i] && !_stricmp(v.c_str(), kRule[r].names[i])) o = i;
        if (g_opt[r].exchange(o) != o) Log("mods: %s = %s (x%.2f)", kRule[r].key, kRule[r].names[o], kRule[r].f[o]);
        g_f[r] = kRule[r].f[o];
    }
}

// ---------------------------------------------------------------- units
constexpr int kDt = 0x14, kType = 0x1C, kModel = 0x1E, kCat = 0x1F, kSide = 0xCD0, kScaleReq = 0xCB0;
constexpr int kLifeMax = 0x18D4;
u8* RootAttacker(u8* a) {   // shell (5) -> its owner, weapon (4) -> who holds it (as the damage core resolves it)
    for (int i = 0; a && i < 3; i++) {
        u8 cat = 0;
        if (!Rd(a + kCat, &cat)) return nullptr;
        if (cat == 5) { if (!Rd(a + 0xCFC, &a)) return nullptr; }
        else if (cat == 4) { if (!Rd(a + 0x24, &a)) return nullptr; }
        else return a;
    }
    return a;
}
int Side(u8* u) { u8 s = 0; return u && Rd(u + kSide, &s) ? s : -1; }   // 1 players' side, 2 friendly NPC, 3 enemy
bool Ours(int side) { return side == 1 || side == 2; }

// ---------------------------------------------------------------- damage
// The damage core uCharacterBase::vfunc_151 0x009D4210 (thiscall(victim; list, hit, attacker, remote), RET 0x10) picks
// the shot's damage, lets the victim's class change it (vtable slot 174: Akrid weak-shape factor) and then applies
// falloff, difficulty, abilities, weak-spot factor (slot 168) and part factor. Hooked right after the slot-174 call
// (0x009D4881, the FSTP of its result; ESI = victim, EBP = the core's frame): one factor there reaches the life loss,
// the part damage and the amount a co-op guest sends to the host alike, whatever the class.
constexpr uintptr_t kDmgMid = 0x009D4881;
void* oDmgMid;
long g_dmgEnemy, g_dmgArmor, g_dmgWeak;
float g_lastFactor = 1.f, g_lastIn = 0.f;
int g_lastShape = -1;
bool WeakShape(u8* victim, int shape) {   // slot 214 (+0x358): thiscall(byte shape): is it one of the class's weak shapes
    Lp2LockSnap snap;
    __try { return ((char(__fastcall*)(u8*, void*, int))(*(void***)victim)[0x358 / 4])(victim, nullptr, shape) != 0; }
    __except (Lp2LockFault(GetExceptionCode(), snap, "mods.cpp:WeakShape")) { return false; }
}
// Akrid: after slot 174 the core calls 0x009B7A60 (thiscall(float), RET 4; its only caller) for a hit on a weak shape:
// damage x the class's core ratio / 100 (0x00F595C0: a Dongo's back x6).
thread_local u8* t_weak;   // the Akrid the current core call hits, when WEAK SPOTS applies to the attacker
thread_local int t_weakShape;
using CoreRatio_t = float(__fastcall*)(u8*, void*, float);
CoreRatio_t oCoreRatio;
float __fastcall hkCoreRatio(u8* u, void* edx, float dmg) {
    float r = oCoreRatio(u, edx, dmg);
    float fw = F(rWeak);
    if (t_weak != u || fw == 1.f || !(r > dmg)) return r;   // (a ratio below 100 is armour, no weak spot)
    t_weak = nullptr;
    InterlockedIncrement(&g_dmgWeak);
    g_lastFactor = fw; g_lastIn = r; g_lastShape = t_weakShape;
    return r * fw;
}
float __cdecl DmgFactor(u8* victim, u8* hit, u8* attacker, float, int shape, float out) {
    (void)hit;
    t_weak = nullptr;
    float fe = F(rDamage), fa = F(rArmor), fw = F(rWeak);
    if ((fe == 1.f && fa == 1.f && fw == 1.f) || !(out > 0.f)) return out;
    u8 cat = 0;
    if (!Rd(victim + kCat, &cat) || cat < 1 || cat > 3) return out;
    int vs = Side(victim);
    u8* root = RootAttacker(attacker);
    int as = Side(root);
    shape &= 0xFF;
    float f = 1.f;
    if (Ours(vs) && as == 3 && fe != 1.f) { f *= fe; InterlockedIncrement(&g_dmgEnemy); }
    if (cat == 2 && vs == 1 && as != 1 && fa != 1.f) { f *= fa; InterlockedIncrement(&g_dmgArmor); }
    if (vs == 3 && as == 1 && fw != 1.f) {
        bool weak = false;
        if (cat == 1) { u8 head = 0xFF; weak = Rd(victim + 0x24DB, &head) && shape == head; }   // the core's own head test
        else weak = WeakShape(victim, shape);   // Vital Suits (and the few Akrid with slot 168 weak spots)
        if (weak) { f *= fw; InterlockedIncrement(&g_dmgWeak); }
        else if (cat == 3) {   // an Akrid's glowing spots: hkCoreRatio, later in this same core call
            DWORD at = 0;
            bool blast = attacker && Rd(attacker + kType, &at) && (at & 0xFFFF0000) == 0x05A30000;   // blasts are flat on LP1 stages
            if (!blast) { t_weak = victim; t_weakShape = shape; }
        }
    }
    if (f != 1.f) { g_lastFactor = f; g_lastIn = out; g_lastShape = shape; }
    return out * f;
}
__declspec(naked) void hkDmgMid() {
    __asm {
        sub esp, 4
        fstp dword ptr [esp]            // out: slot 174's result
        mov eax, [esp + 4 + 0x34]       // the hit shape (the core's local)
        mov ecx, [esp + 4 + 0x0C]       // in: the damage given to slot 174
        push eax
        push ecx
        push dword ptr [ebp + 0x10]     // attacker
        push dword ptr [ebp + 0x0C]     // hit
        push esi                        // victim
        call DmgFactor
        add esp, 0x18
        jmp dword ptr [oDmgMid]         // ST0 = the new damage; FSTP and on
    }
}

// Life steal: uCharacterBase 0x009D6D90 (thiscall(victim; hit, attacker, damage, life before), RET 0x10): LP2's own "a
// hit did this much" bookkeeping (weapon points), called by hitReceive 0x009D70A0 after the core on the attacker's machine.
using DmgDone_t = void(__fastcall*)(u8*, void*, u8*, u8*, float, float);
DmgDone_t oDmgDone;
float g_stolen;
long g_steals;
void __fastcall hkDmgDone(u8* victim, void* edx, u8* hit, u8* attacker, float dmg, float before) {
    oDmgDone(victim, edx, hit, attacker, dmg, before);
    float f = F(rSteal);
    if (f <= 0.f || !(dmg > 0.f) || !(before > 0.f) || !attacker) return;
    u8 cat = 0;
    if (!Rd(victim + kCat, &cat) || cat < 1 || cat > 3 || Side(victim) != 3) return;
    u8* me = RootAttacker(attacker), * local = nullptr;
    if (!me || !Rd((void*)0x01852068, &local) || me != local) return;
    if (dmg > before) dmg = before;   // no life from overkill
    Lp2LockSnap snap;
    __try {
        float life = ((float(__thiscall*)(u8*))0x009B6F80)(me), max = *(float*)(me + kLifeMax);
        if (!(life > 0.f) || !(life < max)) return;
        float n = life + dmg * f;
        if (n > max) n = max;
        ((void(__thiscall*)(u8*, float))0x009B6FA0)(me, n);
        g_stolen += n - life;
        g_steals++;
    } __except (Lp2LockFault(GetExceptionCode(), snap, "mods.cpp:LifeSteal")) {}
}

// ---------------------------------------------------------------- enemy speed
// 0x009A8640 (fastcall unit), called near the top of uCharacterBase / uCharacter vfunc_06 (a unit's update).
using UnitTop_t = void(__fastcall*)(u8*);
UnitTop_t oUnitTop;
long g_slowed, g_ownSpeed, g_cannon;
// States that keep LP2's own speed (lead 2026-12-23): a unit an event script drives (mIsFSM +0x1D0D: its moves are timed
// against the script), one in the air (cJump +0x17BC state +4: 2 rising, 3 falling; cJump runs on the game's step, so
// the motion must too), a dead or dying one, and a frozen one (+0x1D94, the ice look). Cut-scenes: g_demo.
bool OwnSpeed(u8* u) {
    if (u[0x1D0D] || u[0x1D94]) return true;
    int jump = *(int*)(u + 0x17BC + 4);
    if (jump == 2 || jump == 3) return true;
    return !(((float(__thiscall*)(u8*))0x009B6F80)(u) > 0.f);
}
void __fastcall hkUnitTop(u8* u) {
    float f = F(rSpeed);
    if (f != 1.f && !g_demo) {
        u8 cat = u[kCat];
        if (cat >= 1 && cat <= 3 && u[kSide] == 3) {
            if (OwnSpeed(u)) InterlockedIncrement(&g_ownSpeed);
            else { *(float*)(u + kDt) *= f; InterlockedIncrement(&g_slowed); }
        }
    }
    // AMMO Bottomless: the cannon built into uVs03 / uVs13 counts its own rounds (+0x26B0, 30 at setup), not through
    // uWeapon::spendShot like every other gun
    if (F(rAmmo) > 0.f && u[kCat] == 2 && u[kSide] == 1 && (u[kModel] == 0x03 || u[kModel] == 0x13) && *(short*)(u + 0x26B0) < 30) {
        *(short*)(u + 0x26B0) = 30;
        InterlockedIncrement(&g_cannon);
    }
    oUnitTop(u);
}

// ---------------------------------------------------------------- fire rate
// uWeapon::tickTimer 0x00C7A790 (fastcall weapon, RET): if (+0x2104 > 0) +0x2104 -= sMain's time step. A shot adds its row's
// interval to the timer; the countdown runs faster / slower here, so the rule multiplies whatever interval is active.
using Tick_t = void(__fastcall*)(u8*);
Tick_t oTick;
long g_ticks;
void __fastcall hkTick(u8* w) {
    float f = F(rRate);
    float t0 = f != 1.f ? *(float*)(w + 0x2104) : 0.f;
    oTick(w);
    if (f == 1.f || !(t0 > 0.f)) return;
    u8* holder = *(u8**)(w + 0x24);
    if (!holder || Side(holder) != 1) return;
    float t1 = *(float*)(w + 0x2104);
    *(float*)(w + 0x2104) = t0 - (t0 - t1) * f;
    InterlockedIncrement(&g_ticks);
}

// ---------------------------------------------------------------- blast size
// uShellA3::init 0x00E2B110 (thiscall, 13 arguments, RET 0x34, AL = made): the explosion volume. Its hit shape's radius
// is +0x160 / +0x164 (from the attack data's +0x44) and grows by +0x1440 per second (stepSphere 0x00E2A8B0).
using BlastInit_t = char(__fastcall*)(u8*, void*, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD);
BlastInit_t oBlastInit;
long g_blasts;
float g_blastWas, g_blastNow;
char __fastcall hkBlastInit(u8* s, void* edx, DWORD a, DWORD b, DWORD c, DWORD d, DWORD owner, DWORD g, DWORD data, DWORD type, DWORD i,
                            DWORD j, DWORD k, DWORD l, DWORD m) {
    char r = oBlastInit(s, edx, a, b, c, d, owner, g, data, type, i, j, k, l, m);
    float f = F(rBlast);
    if (!r) return r;
    switch (type & 0xFF) { case 1: case 7: case 9: case 0xF: case 0x10: case 0x11: case 0x12: break; default: return r; }   // spheres
    u8* root = RootAttacker((u8*)owner);
    u8 cat = 0;
    int side = Side(root);
    if (root) Rd(root + kCat, &cat);
    if (!Ours(side) && cat != 6) return r;   // yours, your squad's, and barrels / crates; never an enemy's attack volume
    Lp2LockSnap snap;
    __try {
        u8* node = ((u8*(__thiscall*)(u8*, int))0x00F99100)(s + 0x10D0, 0);
        if (!node) return r;
        g_blastWas = *(float*)(node + 0x160);
        // The second volume an explosion starts when its first ends (uShellA3::vfunc_53 0x00E2BDE0) always uses the data
        // rows 0x018A4240 (+0x58 in game mode 1) and gets the first one's radius, which has the factor already.
        bool second = data == 0x018A4240 || data == 0x018A4298;
        if (f != 1.f && !second) {
            *(float*)(node + 0x160) *= f;
            *(float*)(node + 0x164) *= f;
            *(float*)(s + 0x1440) *= f;   // its growth per second
            *(float*)(s + 0x1444) *= f;
        }
        g_blastNow = *(float*)(node + 0x160);
        InterlockedIncrement(&g_blasts);
    } __except (Lp2LockFault(GetExceptionCode(), snap, "mods.cpp:Blast")) {}
    return r;
}

// ---------------------------------------------------------------- gravity
// cJump::update 0x00F7BED0 (thiscall(jump; float* posY, bool), RET 8): speed +0x08 += time step x gravity +0x10. uCharacterBase
// keeps its cJump at +0x17BC; the two calls in adjustPosition 0x009D3970 return to 0x009D3A45 / 0x009D3DDC.
using Jump_t = void(__fastcall*)(u8*, void*, float*, DWORD);
Jump_t oJump;
long g_jumps;
void __fastcall hkJump(u8* j, void* edx, float* y, DWORD b) {
    float f = F(rGravity);
    uintptr_t ret = (uintptr_t)_ReturnAddress();
    if (f != 1.f && (ret == 0x009D3A45 || ret == 0x009D3DDC)) {
        u8* u = j - 0x17BC;
        u8 cat = u[kCat];
        if ((cat == 1 || cat == 2) && u[kSide] == 1) {
            float g = *(float*)(j + 0x10);
            *(float*)(j + 0x10) = g * f;
            oJump(j, edx, y, b);
            *(float*)(j + 0x10) = g;
            InterlockedIncrement(&g_jumps);
            return;
        }
    }
    oJump(j, edx, y, b);
}

// ---------------------------------------------------------------- Akrid size
// LP2's own size roll (uAkrid::rollRandomSize 0x00B15180, x0.8 .. x2 by model) ends in slot 223 (+0x37C: thiscall(x, y, z,
// radius)), which multiplies the unit's scale and its hit / collision shapes. The same call here with our factor, once
// per living Akrid, and with the inverse when the rule changes. Units are followed on LP2's move lines every frame; one
// that was gone for a frame is a new unit.
struct Sized { DWORD type; uintptr_t vt; float f; unsigned seen; };
std::unordered_map<u8*, Sized> g_sized;
unsigned g_sweep;
int g_sizedNow;
bool KeepsSize(DWORD type) {   // the giants keep their size (arenas, climbing and scripts are built around it)
    u8 m = (u8)(type >> 16);
    return m >= 0xC0 || (m >= 0x60 && m < 0x80) || m == 0x10 || m == 0x0D || m == 0x0E;   // + the nests (fixed in walls)
}
bool ScaleUnit(u8* u, float f) {
    Lp2LockSnap snap;
    __try { ((void(__thiscall*)(u8*, float, float, float, float))(*(void***)u)[0x37C / 4])(u, f, f, f, f); return true; }
    __except (Lp2LockFault(GetExceptionCode(), snap, "mods.cpp:ScaleUnit")) { return false; }
}
void SizeFrame() {
    float f = F(rSize);
    if (f == 1.f && g_sized.empty()) { g_sizedNow = 0; return; }
    if (g_demo) return;   // a cut-scene's Akrid keep the size they have
    g_sweep++;
    u8* su = nullptr;
    if (!Rd((void*)0x018D0CD0, &su) || !su) { g_sized.clear(); return; }
    int n = 0;
    for (int line = 0; line < 64; line++) {
        u8* u = nullptr;
        Rd(su + 0x20 + line * 0x18 + 0xC, &u);
        for (int guard = 0; u && guard < 4000; guard++) {
            DWORD fl = 0, type = 0;
            uintptr_t vt = 0;
            u8* next = nullptr;
            if (!Rd(u + 0xC, &next)) break;
            if (Rd(u + 4, &fl) && (fl & 7) == 2 && Rd(u + kType, &type) && (type >> 24) == 3 && Side(u) == 3 && !KeepsSize(type) && Rd(u, &vt)) {
                auto it = g_sized.find(u);
                if (it != g_sized.end() && (it->second.type != type || it->second.vt != vt || it->second.seen + 1 != g_sweep)) {
                    g_sized.erase(it);
                    it = g_sized.end();
                }
                float was = it != g_sized.end() ? it->second.f : 1.f;
                if (was != f && ScaleUnit(u, f / was)) was = f;
                if (was != 1.f || it != g_sized.end()) g_sized[u] = {type, vt, was, g_sweep};
                if (was != 1.f) n++;
            }
            u = next;
        }
    }
    g_sizedNow = n;
    for (auto it = g_sized.begin(); it != g_sized.end();)
        it = (it->second.seen != g_sweep || it->second.f == 1.f) ? g_sized.erase(it) : std::next(it);
}

}  // namespace

// ================================================================ API
float ModsSenseRange() { return g_installed ? F(rSenses) : 1.f; }
float ModsSenseAngle() { if (!g_installed) return 1.f; float f = F(rSenses); return f == 1.f ? 1.f : f < 1.f ? 0.7f : 1.25f; }
bool ModsBottomless(const void* weapon) {
    if (!g_installed || F(rAmmo) <= 0.f || !weapon) return false;
    u8* holder = nullptr;
    return Rd((const u8*)weapon + 0x24, &holder) && Side(holder) == 1;
}

// ---------------------------------------------------------------- enemy aggression
// Enemies ask before they start an attack (think condition 0x40000008, 0x0098A3F0; lp1_attackwin.cpp has the hook). The
// game lets most asks through (measured with 8 Dongos: 23 of 26 in 20 s, on LP1 stages 19 of 33), so granting every one
// changes nothing you would notice (20): there is no "more aggressive" here. Calm / Very calm: one start in 2.5 / 6 s of
// game time, for all enemies together. 0 = the game's own rule answers.
long g_asks, g_asksYes;
float g_calm;   // game frames (1/29.97 s) until the next start
int AttackAsk() {
    float f = F(rAggro);
    if (f == 0.f) return 0;
    InterlockedIncrement(&g_asks);
    if (g_calm > 0.f) return -1;
    g_calm = f * 29.97f;
    InterlockedIncrement(&g_asksYes);
    return 1;
}
void CalmTick() {
    u8* m = nullptr;
    float dt = 0.f;
    if (g_calm > 0.f && Rd((void*)0x018D08AC, &m) && m && Rd(m + 0x14810, &dt) && dt >= 0.f && dt < 10.f) g_calm -= dt;   // mTrueDeltaTime
}

// ---------------------------------------------------------------- Vital Suit energy, hover time
bool MySuit(u8* u) {
    u8 cat = 0;
    return u && Rd(u + kCat, &cat) && cat == 2 && Side(u) == 1;
}
float g_vsSaved;
long g_vsSpends;
// Called by lp1_teng.cpp's detour of uCharacterBase::addEnergy 0x009C3AC0 with the caller's address. Only what the suit
// itself spends: suit code, its weapons' costs, its brain and LP2's per-frame update; not T-ENG lost to hits or taken by
// traps and machines.
float VsSpend(u8* u, uintptr_t from, float d) {
    if (d < 0.f && from >= 0x00C54FC0 && from < 0x00C55300 && F(rHeal) > 0.f && Side(u) == 1) return 0.f;   // FREE HEALING: LP2's heal step
    float f = F(rVsEnergy);
    if (f == 1.f || !(d < 0.f)) return d;
    bool own = (from >= 0x00B20000 && from < 0x00BA0000) || (from >= 0x00C78000 && from < 0x00C7B000) ||
               (from >= 0x009447C0 && from < 0x00946000) || (from >= 0x009C3CA0 && from < 0x009C4020) ||
               (from >= 0x01001F80 && from < 0x01002200);
    if (!own || !MySuit(u)) return d;
    g_vsSaved += d * (f - 1.f);
    InterlockedIncrement(&g_vsSpends);
    return d * f;
}
// The time a suit's model can hover (thiscall, float, plain RET), copied to +0x23E0 at the start of a hover and counted
// down: 0x00B23100 initHoveringTimeTbl (jump again in the air: VS00 3 s, VS03 / VS04 4 s, 0 = cannot; the function map
// calls it getHoverSpeed) and 0x00B23280 initHoverTimeTbl (uVitalSuit::vfunc_362 0x00B30020).
using HoverTime_t = float(__fastcall*)(u8*);
HoverTime_t oHover, oHovering;
float g_hoverWas, g_hoverNow;
float HoverFor(u8* u, float t) {
    float f = F(rHover);
    if (Side(u) != 1) return t;
    g_hoverWas = t;
    if (f != 1.f) t *= f;
    g_hoverNow = t;
    return t;
}
float __fastcall hkHover(u8* u) { return HoverFor(u, oHover(u)); }
float __fastcall hkHovering(u8* u) { return HoverFor(u, oHovering(u)); }

// ---------------------------------------------------------------- enemy soldiers: aim, dodging
// The spread an AI soldier aims with (cVirtualCursor, cm at 20 m): (1 - how long it has been on target / 10 s) x +0x08, at
// least +0x0C. (A smaller spread, x0.2, made no difference you would notice: their guns' own spread is left, 2026-12-23.) 0x00FC05F0 writes both from a table before every 0x00FBF460 moveCursor, so they are changed for that call.
long g_aims;
float g_aimWas, g_aimNow;
void AimSpread(u8* cur, u8* unit) {
    float f = F(rAim);
    if (f == 1.f || !cur || !unit || Side(unit) != 3) return;
    float a = *(float*)(cur + 8), m = *(float*)(cur + 0xC);
    g_aimWas = m;
    a = a * f < 70.f * f ? 70.f * f : a * f;
    m = m * f < 50.f * f ? 50.f * f : m * f;
    *(float*)(cur + 8) = a;
    *(float*)(cur + 0xC) = m;
    g_aimNow = m;
    InterlockedIncrement(&g_aims);
}
// cAIPlanMoveTrace::vfunc_06 start 0x009933E0 (thiscall, 3 arguments, RET 0xC) sets +0x14 = 1: "break off this walk when a
// player aims at me" (read by vfunc_07 0x009988A0).
using WalkStart_t = DWORD(__fastcall*)(u8*, void*, u8*, void*, void*);
WalkStart_t oWalkStart;
long g_walks, g_dodges;
DWORD __fastcall hkWalkStart(u8* p, void* edx, u8* unit, void* b, void* c) {
    uintptr_t from = (uintptr_t)_ReturnAddress();
    DWORD r = oWalkStart(p, edx, unit, b, c);
    if (Side(unit) != 3) return r;
    if (from >= 0x00999DE0 && from < 0x0099A010) InterlockedIncrement(&g_dodges);   // cAIPlanMoveAvoidLOF's start: it steps aside
    if (F(rDodge) > 0.f) { p[0x14] = 0; InterlockedIncrement(&g_walks); }
    return r;
}

// ---------------------------------------------------------------- respawn time
// uCtrlPlayer::vfunc_17 0x008FF650 (thiscall, no arguments, RET): your death, step +0x19 0 -> 1 sets the shortest wait
// +0x100 (ticks of 1/29.97 s, counts down on the true frame time) and the forced respawn +0xFC (33 s).
using Reborn_t = void(__fastcall*)(u8*);
Reborn_t oReborn;
long g_reborns;
float g_rebornWas, g_rebornNow;
void __fastcall hkReborn(u8* c) {
    u8 s0 = c[0x19];
    oReborn(c);
    if (s0 != 0 || c[0x19] != 1) return;
    float* w = (float*)(c + 0x100);
    g_rebornWas = *w / 29.97f;
    float sec = F(rRespawn);
    if (sec > 0.f && *w < 100000.f) *w = sec * 29.97f;   // (1,080,000 ticks: a versus rule's "no respawn", kept)
    g_rebornNow = *w / 29.97f;
    InterlockedIncrement(&g_reborns);
}

void ModsFrame() {
    if (!g_installed) return;
    ReadRules();
    g_demo = ui::CutsceneActive();
    SizeFrame();
    CalmTick();
}

void ModsInstall() {
    static bool done;
    if (done) return;
    done = true;
    for (int r = 0; r < rN; r++) g_f[r] = kRule[r].f[0];
    if (!GetPrivateProfileIntW(L"LP1Test", L"Modifiers", 1, (g_gameDir + L"\\LPC.ini").c_str())) {
        Log("mods: [LP1Test] Modifiers=0: gameplay modifiers off");
        return;
    }
    HookCode((void*)kDmgMid, (void*)hkDmgMid, &oDmgMid, "damage core 0x009D4881, after slot 174 (ENEMY DAMAGE / VS ARMOR / WEAK SPOTS)");
    HookCode((void*)0x009B7A60, (void*)hkCoreRatio, (void**)&oCoreRatio, "Akrid core damage ratio 0x009B7A60 (WEAK SPOTS)");
    HookCode((void*)0x009D6D90, (void*)hkDmgDone, (void**)&oDmgDone, "uCharacterBase damage done 0x009D6D90 (LIFE STEAL)");
    HookCode((void*)0x009A8640, (void*)hkUnitTop, (void**)&oUnitTop, "unit update top 0x009A8640 (ENEMY SPEED)");
    HookCode((void*)0x00C7A790, (void*)hkTick, (void**)&oTick, "uWeapon::tickTimer 0x00C7A790 (FIRE RATE)");
    HookCode((void*)0x00E2B110, (void*)hkBlastInit, (void**)&oBlastInit, "uShellA3::init 0x00E2B110 (BLAST SIZE)");
    HookCode((void*)0x00F7BED0, (void*)hkJump, (void**)&oJump, "cJump::update 0x00F7BED0 (GRAVITY)");
    HookCode((void*)0x008FF650, (void*)hkReborn, (void**)&oReborn, "uCtrlPlayer death / respawn 0x008FF650 (RESPAWN TIME)");
    HookCode((void*)0x009933E0, (void*)hkWalkStart, (void**)&oWalkStart, "cAIPlanMoveTrace start 0x009933E0 (ENEMY DODGING)");
    HookCode((void*)0x00B23280, (void*)hkHover, (void**)&oHover, "uVitalSuit hover time 0x00B23280 (HOVER TIME)");
    HookCode((void*)0x00B23100, (void*)hkHovering, (void**)&oHovering, "uVitalSuit hovering time 0x00B23100 (HOVER TIME)");
    g_installed = true;
    Log("mods: gameplay modifiers installed (18 host rules, all Normal unless [Rules] says otherwise)");
}

int ModsAttackAsk() { return AttackAsk(); }
void ModsAttackAnswer(bool yes) { InterlockedIncrement(&g_asks); if (yes) InterlockedIncrement(&g_asksYes); }
float ModsVsSpend(void* unit, uintptr_t from, float amount) { return VsSpend((u8*)unit, from, amount); }
float ModsVsEnergy() { return F(rVsEnergy); }
void ModsAimSpread(void* cursor, void* unit) { if (g_installed) AimSpread((u8*)cursor, (u8*)unit); }
bool ModsFreeHealing() { return g_installed && F(rHeal) > 0.f; }

bool ModsDoorGet(const char* n, double* v) {
    if (strncmp(n, "mods.", 5)) return false;
    n += 5;
    static const char* const kOpt[rN] = {"senses", "speed", "damage", "size", "weak", "ammo", "rate", "blast", "armor", "gravity", "steal", "respawn", "aggro", "vsEnergy", "hover", "aim", "dodge", "heal"};
    for (int r = 0; r < rN; r++) if (!strcmp(n, kOpt[r])) { *v = g_opt[r]; return true; }
    if (!strcmp(n, "hitsEnemy")) { *v = g_dmgEnemy; return true; }
    if (!strcmp(n, "hitsArmor")) { *v = g_dmgArmor; return true; }
    if (!strcmp(n, "hitsWeak")) { *v = g_dmgWeak; return true; }
    if (!strcmp(n, "lastFactor")) { *v = g_lastFactor; return true; }
    if (!strcmp(n, "lastShape")) { *v = g_lastShape; return true; }
    if (!strcmp(n, "stolen")) { *v = g_stolen; return true; }
    if (!strcmp(n, "speedUnits")) { *v = g_slowed; return true; }
    if (!strcmp(n, "speedOwn")) { *v = g_ownSpeed; return true; }
    if (!strcmp(n, "rateTicks")) { *v = g_ticks; return true; }
    if (!strcmp(n, "blasts")) { *v = g_blasts; return true; }
    if (!strcmp(n, "blastWas")) { *v = g_blastWas; return true; }
    if (!strcmp(n, "blastNow")) { *v = g_blastNow; return true; }
    if (!strcmp(n, "gravityCalls")) { *v = g_jumps; return true; }
    if (!strcmp(n, "vsSaved")) { *v = g_vsSaved; return true; }
    if (!strcmp(n, "vsSpends")) { *v = g_vsSpends; return true; }
    if (!strcmp(n, "hoverWas")) { *v = g_hoverWas; return true; }
    if (!strcmp(n, "hoverNow")) { *v = g_hoverNow; return true; }
    if (!strcmp(n, "aims")) { *v = g_aims; return true; }
    if (!strcmp(n, "aimWas")) { *v = g_aimWas; return true; }
    if (!strcmp(n, "aimNow")) { *v = g_aimNow; return true; }
    if (!strcmp(n, "walks")) { *v = g_walks; return true; }
    if (!strcmp(n, "dodges")) { *v = g_dodges; return true; }
    if (!strcmp(n, "cannon")) { *v = g_cannon; return true; }
    if (!strcmp(n, "asks")) { *v = g_asks; return true; }
    if (!strcmp(n, "asksYes")) { *v = g_asksYes; return true; }
    if (!strcmp(n, "respawns")) { *v = g_reborns; return true; }
    if (!strcmp(n, "respawnWas")) { *v = g_rebornWas; return true; }
    if (!strcmp(n, "respawnNow")) { *v = g_rebornNow; return true; }
    if (!strcmp(n, "sized")) { *v = g_sizedNow; return true; }
    return false;
}
