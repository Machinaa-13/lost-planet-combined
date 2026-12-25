// Odds 2026-11-08
// Mission 2 / Mission 0 leftovers (Odds, 2026-11-08). Header: lp1_odds.h. Notes: notes\lp1-missions.md "Leftover
// gameplay items (Odds, 2026-11-08)", notes\engine\lp1.md "Windmill rotors, damage zones, Green Eye damage (Odds)".
//
// What lives here:
//   2. s223's Green Eye: its lunge and catwalk hits take your whole life, as LP1's (LP2's damage core ignores LP1's
//      lethal marks): [LP1Test] Ak10Lethal=1
//   3. LP1's enemy soldiers carry no anchor: LP2's uWp00 is taken from them: [LP1Test] EnemyAnchors=0; the ones LP1
//      lets down on a wire (kind 0x20) keep it: [LP1Test] EnemyWireGun=1; the soldiers with a start script (jump down,
//      wire, run to a post) go on fighting after it: [LP1Test] EnemyStartEnd=1 (Pirate2 2026-12-24)
//   5. s124's uOm8303: LP1's invisible damage zone (7 capsules): [LP1Test] Hazards=1
//   * a life / death watch for humans on LP1 stages (who hit whom, with LP2's own hit record): LPC.log
//     "odds: <class> ... killed by ..." ([LP1Test] OddsDeaths=1 default; OddsLifeLog=1 = every life change)
//
// LP2 pieces (LP2DX11 addresses):
//   life = uCharacterBase +0x18D8 XOR *(*(0x01852850) + 0x1F58) (0x009B6F80); the last hit record = char +0x10DC
//   (pointer, valid when its +0x55 is set: 0x00916BC0); hit +0x30 u16 attacker handle -> sGameManager (0x018520C0)
//   +0x6814[handle & 0x7FFF] -> +0x40 unit; a shell (category 5) -> its owner +0xCFC (ui_obit.cpp, Obit).
#include "../lpc.h"
#include "../door/json.h"
#include "../ui/enemy_names.h"
#include "../dev/cheats.h"
#include "mission.h"
#include "lp1_odds.h"
#include "../lp2_locks.h"   // Hang 2026-11-25: Lp2LockSnap / Lp2LockFault
#include "../lpc_lock.h"   // team/locks
#include <atomic>
#include <cmath>
#include <cstdio>
#include <map>
#include <mutex>
#include <string>
#include <vector>

using door::Json;

bool Lp1SquadGuarded(void* u);   // lp1_tough.cpp (Tough4): LP1's squad uHm41 guard

namespace {

typedef unsigned char u8;
constexpr DWORD kPlanetUnit = 0x018D0CD0;

template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
template <class T> bool Wr(void* p, const T& v) {
    __try { *(T*)p = v; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
u8* Ptr(DWORD a) { u8* p = nullptr; Rd((void*)a, &p); return p; }

std::recursive_mutex g_lock;
std::string g_stage;
int g_deathsOn = 1, g_lifeLog = 0, g_spareOn = 1, g_spinOn = 1, g_lethalOn = 1, g_hazOn = 1, g_anchorsKeep = 0, g_wireGun = 1, g_startEnd = 1;
volatile bool g_onLp1 = false;   // an LP1 stage is loaded (read by the damage hook, on LP2's move workers)
std::vector<std::string> g_events;
LpcLock g_evLock;   // Squad7 team/locks 2026-12-24: Event runs on the game thread and in hkHumanDamage (move workers, 2 threads seen)

void Event(const char* fmt, ...) {
    char b[600];
    va_list ap;
    va_start(ap, fmt);
    _vsnprintf_s(b, _TRUNCATE, fmt, ap);
    va_end(ap);
    Log("odds: %s", b);
    Lp1MissionLog("odds: %s", b);
    LpcHold h(g_evLock);
    g_events.push_back(b);
    if (g_events.size() > 40) g_events.erase(g_events.begin());
}

void ReadIni() {
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    g_deathsOn = GetPrivateProfileIntW(L"LP1Test", L"OddsDeaths", 1, ini.c_str());
    g_lifeLog = GetPrivateProfileIntW(L"LP1Test", L"OddsLifeLog", 0, ini.c_str());
    g_spareOn = GetPrivateProfileIntW(L"LP1Test", L"SameSideSpare", 1, ini.c_str());
    g_spinOn = GetPrivateProfileIntW(L"LP1Test", L"Spin", 1, ini.c_str());
    g_lethalOn = GetPrivateProfileIntW(L"LP1Test", L"Ak10Lethal", 1, ini.c_str());
    g_hazOn = GetPrivateProfileIntW(L"LP1Test", L"Hazards", 1, ini.c_str());
    g_anchorsKeep = GetPrivateProfileIntW(L"LP1Test", L"EnemyAnchors", 0, ini.c_str());
    g_wireGun = GetPrivateProfileIntW(L"LP1Test", L"EnemyWireGun", 1, ini.c_str());
    g_startEnd = GetPrivateProfileIntW(L"LP1Test", L"EnemyStartEnd", 1, ini.c_str());
}

// ---------------------------------------------------------------- units
bool LifeOf(u8* u, float* life) {
    DWORD med = 0, key = 0, bits = 0;
    if (!Rd((void*)0x01852850, &med) || !med || !Rd((u8*)(uintptr_t)med + 0x1F58, &key) || !Rd(u + 0x18D8, &bits)) return false;
    bits ^= key;
    memcpy(life, &bits, 4);
    return std::isfinite(*life);
}
// the attacker of a hit record, as LP2's 0x00912590 resolves it (ui_obit.cpp)
u8* Attacker(u8* hit, DWORD* weaponType) {
    *weaponType = 0xFFFFFFFF;
    if (!hit) return nullptr;
    __try {
        u8* gm = *(u8**)0x018520C0;
        if (!gm) return nullptr;
        signed char slot = (signed char)hit[0x53];
        if (slot >= 0) { u8* w = *(u8**)(gm + 0x7814 + slot * 4); if (w) *weaponType = *(DWORD*)(w + 0x1C); }
        uint16_t h = *(uint16_t*)(hit + 0x30);
        if (h == 0 || h == 0xFFFF || (h & 0x7FFF) >= 0x200) return nullptr;
        u8* e = *(u8**)(gm + 0x6814 + (h & 0x7FFF) * 4);
        u8* a = e ? *(u8**)(e + 0x40) : nullptr;
        if (a && (*(DWORD*)(a + 0x1C) & 0xFF000000) == 0x05000000 && *(u8**)(a + 0xCFC)) a = *(u8**)(a + 0xCFC);
        return a;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return nullptr; }
}
u8* LastHit(u8* u) {
    u8* hit = nullptr; u8 valid = 0;
    if (!Rd(u + 0x10DC, &hit) || !hit || !Rd(hit + 0x55, &valid) || !valid) return nullptr;
    return hit;
}
std::string Describe(u8* a) {
    if (!a) return "(no attacker in the hit record)";
    DWORD id = 0; float p[3] = {}; u8 g = 0;
    Rd(a + 0x1C, &id); Rd(a + 0x30, &p[0]); Rd(a + 0x34, &p[1]); Rd(a + 0x38, &p[2]); Rd(a + 0xCD1, &g);
    char b[200];
    _snprintf_s(b, _TRUNCATE, "%s %p (type 0x%08lX, group %u, at %.0f %.0f %.0f%s)", EnemyClassName(a), a, id, g, p[0], p[1], p[2],
                a == (u8*)Lp1MissionPlayer() ? ", YOU" : "");
    return b;
}

struct Watch { float life = 0; bool dead = false; int seen = 0; };
std::map<u8*, Watch> g_watch;
int g_frames;

void WatchHumans() {
    u8* su = Ptr(kPlanetUnit);
    if (!su) return;
    g_frames++;
    for (auto& w : g_watch) w.second.seen = 0;
    for (int line = 0; line < 64; line++) {
        u8* u = nullptr;
        Rd(su + 0x20 + line * 0x18 + 0xC, &u);
        for (int guard = 0; u && guard < 4000; guard++) {
            u8 cat = 0; unsigned fl = 0;
            if (Rd(u + 0x1F, &cat) && cat == 1 && Rd(u + 4, &fl) && ((fl & 7) == 1 || (fl & 7) == 2)) {
                float life = 0;
                if (LifeOf(u, &life)) {
                    auto it = g_watch.find(u);
                    if (it == g_watch.end()) { Watch w; w.life = life; w.dead = life <= 0; it = g_watch.emplace(u, w).first; }
                    Watch& w = it->second;
                    w.seen = 1;
                    if (life < w.life - 0.01f || (life <= 0 && !w.dead)) {
                        DWORD wt = 0;
                        u8* hit = LastHit(u);
                        u8* a = Attacker(hit, &wt);
                        float p[3] = {}; u8 g = 0;
                        Rd(u + 0x30, &p[0]); Rd(u + 0x34, &p[1]); Rd(u + 0x38, &p[2]); Rd(u + 0xCD1, &g);
                        bool me = u == (u8*)Lp1MissionPlayer();
                        std::string vn = EnemyClassName(u), an = Describe(a);   // EnemyClassName: one static buffer
                        if (life <= 0 && !w.dead && g_deathsOn)
                            Event("%s %p%s (group %u) at %.0f %.0f %.0f killed by %s, weapon 0x%08lX (life %.0f -> %.0f)", vn.c_str(), u,
                                  me ? " (YOU)" : "", g, p[0], p[1], p[2], an.c_str(), wt, w.life, life);
                        else if (g_lifeLog)
                            Event("%s %p%s (group %u) life %.1f -> %.1f: hit by %s, weapon 0x%08lX", vn.c_str(), u, me ? " (YOU)" : "",
                                  g, w.life, life, an.c_str(), wt);
                    }
                    if (life <= 0) w.dead = true;
                    w.life = life;
                }
            }
            if (!Rd(u + 0xC, &u)) break;
        }
    }
    if ((g_frames & 255) == 0)
        for (auto it = g_watch.begin(); it != g_watch.end();) it = it->second.seen ? std::next(it) : g_watch.erase(it);
}

// ---------------------------------------------------------------- damage gate (item 4)
// LP1 (measured in game\LP1m, s105 group 23, 2026-11-08): the uAk89 targets the pirates for 26 s (its mpTarget = a
// uHm43) and they shoot it from 7456 to 1872 life, but no pirate loses any life (500 each). LP1 has no power groups:
// pirates and Akrid are all team +0xD86 = 3 (the computer's side; you are 1). LP2 splits that side into power groups
// (+0xCE2: pirates 2, Akrid 3), so in ours LP2's uAk89 hits the pirates for 75 / 112.5 (LP2 uHm43 life 120), and a
// pirate's stray shot hits another pirate for 60: two or three of group 23 die within 15 s.
// So on LP1 stages an enemy human (control status +0xCD0 3, not yours or a partner) takes no damage from another unit
// of the computer's side (a human, VS or Akrid with control status 3, not on your power group): uHuman::vfunc_151
// (0x00C52E90, a 5-byte jump to the damage core uCharacterBase::vfunc_151 0x009D4210, __thiscall(this; a, hit,
// attacker, c), RET 0x10) returns 0 before the core runs, as the core's own "no damage" early return does. Attacker =
// the core's 3rd argument; a shell (category 5) counts as its mpHitParent (+0xCFC), a weapon (4) as its mpParent
// (+0x24), as the core resolves it. Hits from you, partners, friendly NPCs, objects (barrels) and falls are unchanged.
// [LP1Test] SameSideSpare=1.
using HumanDamage_t = float(__fastcall*)(u8* self, void* edx, void* a, u8* hit, u8* attacker, void* c);
HumanDamage_t oHumanDamage;
long g_spared = 0, g_lethal = 0;
u8* RootAttacker(u8* a) {
    __try {
        for (int i = 0; a && i < 3; i++) {
            u8 cat = a[0x1F];
            if (cat == 5) a = *(u8**)(a + 0xCFC);
            else if (cat == 4) a = *(u8**)(a + 0x24);
            else return a;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) { return nullptr; }
    return a;
}
bool IsPartyUnit(u8* u);
void SafeSetLife(u8* u, float v) {   // uCharacterBase::setLife 0x009B6FA0 (thiscall, RET 4; stores it XOR-ed)
    __try { ((void(__fastcall*)(u8*, void*, float))0x009B6FA0)(u, nullptr, v); } __except (EXCEPTION_EXECUTE_HANDLER) {}
}
float __fastcall hkHumanDamage(u8* self, void* edx, void* a, u8* hit, u8* attacker, void* c) {
    if (g_spareOn && g_onLp1 && Lp1MissionOn()) {
        u8* root = RootAttacker(attacker);
        u8* me = (u8*)Lp1MissionPlayer();
        u8 rc = 0, vcs = 0, rcs = 0, rpg = 0, vpg = 0, mpg = 0xFF;
        if (me) Rd(me + 0xCE2, &mpg);
        if (root && Rd(root + 0x1F, &rc) && rc >= 1 && rc <= 3 && Rd(root + 0xCD0, &rcs) && rcs == 3 && Rd(root + 0xCE2, &rpg) &&
            rpg != mpg && Rd(self + 0xCD0, &vcs) && vcs == 3 && Rd(self + 0xCE2, &vpg) && vpg != mpg && !IsPartyUnit(self) &&
            !IsPartyUnit(root)) {
            long n = InterlockedIncrement(&g_spared);
            if (n <= 8 || (n % 100) == 0) {
                DWORD vt = 0, at = 0;
                Rd(self + 0x1C, &vt); Rd(root + 0x1C, &at);
                std::string vn = EnemyClassName(self);   // (one static buffer: copy before the second call)
                Log("odds: %s %p (type 0x%08lX, power group %u) not hurt by %s %p (type 0x%08lX, power group %u): one side in LP1 (%ld so far)",
                    vn.c_str(), self, vt, vpg, EnemyClassName(root), root, at, rpg, n);
            }
            return 0.f;
        }
    }
    if (!g_onLp1 || (!g_lifeLog && !g_lethalOn)) return oHumanDamage(self, edx, a, hit, attacker, c);
    // an LP1 attack volume (Ak10's uAk10 attacks: LP2 shell 0x05A30000 with LP1's converted data block at +0xD54)
    DWORD at = 0;
    u8* data = nullptr;
    bool vol = attacker && Rd(attacker + 0x1C, &at) && (at & 0xFFFF0000) == 0x05A30000 && Rd(attacker + 0xD54, &data) && data;
    if (!vol) return oHumanDamage(self, edx, a, hit, attacker, c);
    float before = 0, after = 0;
    LifeOf(self, &before);
    float r = oHumanDamage(self, edx, a, hit, attacker, c);
    LifeOf(self, &after);
    DWORD w[24] = {};
    for (int i = 0; i < 24; i++) Rd(data + 4 * i, &w[i]);
    // item 2: LP1 kills with these (measured in game\LP1m, s223 Normal: the group-10 lunge took 1000 of 1000 life and,
    // with life raised to 100000, 100000 of 100000; standing 7 m from it for 18 s while it idles / stomps took 0).
    // LP1's damage core 0x00716950 sets the damage to the whole life for a human when the hit's flags carry 0x10000000
    // or 0x40000000 (data +0x18: the catwalk hits 0x00CA4248 / 0x00CA42C8 = 0x90000000); the lunge (0x00CA4288: +0x18
    // 0x00010131, +0x1C 0x200, all damage words 0) kills the same way. LP2's core reads neither (life unchanged, only the
    // knock-down), so we take the whole life after it, as LP1 does. Stomps (no flag, damage 0) stay as they are.
    bool lethal = (w[6] & 0x50000000u) || (w[6] == 0x00010131u && w[7] == 0x200u);
    bool god = CheatGet("god") && self == (u8*)Lp1MissionPlayer();
    if (g_lethalOn && lethal && !god && after > 0 && Lp1MissionOn() && !Lp1SquadGuarded(self)) {   // Tough4: LP1's squad guard
        SafeSetLife(self, 0.f);
        LifeOf(self, &after);
        long n = InterlockedIncrement(&g_lethal);
        std::string vn = EnemyClassName(self);
        u8* owner = RootAttacker(attacker);
        Event("%s %p%s: LP1 lethal hit from %s's attack volume (data +0x18 0x%08lX +0x1C 0x%08lX): life %.1f -> %.1f (LP1 takes the whole life; %ld so far)",
              vn.c_str(), self, IsPartyUnit(self) ? " (party)" : "", owner ? EnemyClassName(owner) : "?", w[6], w[7], before, after, n);
    }
    if (g_lifeLog)
        Log("odds: LP1 attack volume %p hit %s %p: core returned %.2f, life %.1f -> %.1f; data %p: %08lX %08lX %08lX %08lX %08lX %08lX %08lX %08lX | %08lX %08lX %08lX %08lX | %08lX %08lX %08lX %08lX | %08lX %08lX %08lX %08lX",
            attacker, EnemyClassName(self), self, r, before, after, data, w[0], w[1], w[2], w[3], w[4], w[5], w[6], w[7], w[8], w[9], w[10],
            w[11], w[12], w[13], w[14], w[15], w[16], w[17], w[18], w[19]);
    return r;
}
// the player and the AI partners (sGameManager player records 0x01852080[16] -> +0x480 controller -> +0x40 unit)
bool IsPartyUnit(u8* u) {
    for (int r = 0; r < 16; r++) {
        u8* rec = nullptr, *ctrl = nullptr, *pu = nullptr;
        if (!Rd(&((u8**)0x01852080)[r], &rec) || !rec || !Rd(rec + 0x480, &ctrl) || !ctrl || !Rd(ctrl + 0x40, &pu)) continue;
        if (pu == u) return true;
    }
    return u == (u8*)Lp1MissionPlayer();
}

// ---------------------------------------------------------------- test: an LP1 attack volume on you (door "mission odds strike
// <lunge|stomp|catwalk>"): the same LP2 shell Ak10's uAk10 spawns (ctor 0x00E2BB50 on 0x1470 bytes from the allocator
// *(0x0184FBDC) vtable +0x14, +0xCD0 = owner's control status, sPlanetUnit 0x004A1900 line 0x2A), owned by the
// nearest live Akrid, with LP1's data block converted as lp1_ak10.cpp does (LP1 0x40 -> LP2 0x60). Game thread only.
std::atomic<int> g_strikeReq{0};
std::string g_strikeLast;
int g_strikeKind = 9, g_strikeP7 = 0;   // LP1's uAk10 uses kind 9, p7 0 (0x00778690); LP2's uAk15 2 / 2
__declspec(align(16)) unsigned char g_strikeData[3][0x60];
const unsigned char kLp1Lunge[0x40] = {0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0, 0,0,0,0,0,0,0,0,0x31,1,1,0,0,2,0,0, 0x10,0,0,0,0,0,0,0,0,0,0,0x41,0,0xA0,0x8C,0x45, 0};
const unsigned char kLp1Stomp[0x40] = {0,0,0,0,0,0,0,0,1,0,3,0,0,0,0x40,0x40, 0,0,0,0,0,0,0,0,0x31,1,0,1,0,0,0,0, 0x10,0,0,0,0,0,0,0,0,0,0xA0,0x41,0,0x60,0xEA,0x46, 0};
const unsigned char kLp1Catwalk[0x40] = {0xE8,3,0,0,0x88,0x13,0x88,0x13,2,0,2,0,0,0,0xA0,0x40, 0,0,0,0,0,0,0,0,0,0,0,0x90,0,0,0,0, 0x10,0,0,0,0,0,0,0,0,0,0xC8,0x42,0,0,0x2A,0x43, 0,0,0x16,0x43,0};
void ConvertLp1Data(const unsigned char* b, unsigned char* o) {   // lp1_ak10.cpp Lp2AttackData's rule
    memset(o, 0, 0x60);
    memcpy(o, b, 0x20);
    memcpy(o + 0x28, b + 0x20, 8);
    float one = 1.f;
    memcpy(o + 0x30, &one, 4); memcpy(o + 0x34, &one, 4);
    memcpy(o + 0x40, b + 0x28, 0x18);
}
u8* NearestAkrid(const float* at) {
    u8* su = Ptr(kPlanetUnit);
    u8* best = nullptr; float bd = 1e30f;
    for (int line = 0; su && line < 64; line++) {
        u8* u = nullptr;
        Rd(su + 0x20 + line * 0x18 + 0xC, &u);
        for (int guard = 0; u && guard < 4000; guard++) {
            u8 cat = 0; unsigned fl = 0; float q[3];
            if (Rd(u + 0x1F, &cat) && cat == 3 && Rd(u + 4, &fl) && (fl & 7) == 2 && Rd(u + 0x30, &q[0]) && Rd(u + 0x34, &q[1]) && Rd(u + 0x38, &q[2])) {
                float d = (q[0] - at[0]) * (q[0] - at[0]) + (q[2] - at[2]) * (q[2] - at[2]);
                if (d < bd) { bd = d; best = u; }
            }
            if (!Rd(u + 0xC, &u)) break;
        }
    }
    return best;
}
u8* SpawnVolume(u8* owner, const float* at, const void* data, int kind, int p7) {
    __declspec(align(16)) float a[4] = {at[0], at[1], at[2], 0.f};
    Lp2LockSnap lp2snap296;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try {
        void* al = *(void**)0x0184FBDC;
        if (!al) return nullptr;
        void* mem = ((void*(__fastcall*)(void*, void*, unsigned, unsigned))(*(void***)al)[0x14 / 4])(al, nullptr, 0x1470, 0x10);
        if (!mem) return nullptr;
        u8* sh = ((u8*(__fastcall*)(void*, void*, const float*, const float*, void*, void*, const void*, int, int, int, float))0x00E2BB50)(
            mem, nullptr, a, a, owner, owner, data, kind, p7, 0, -1.f);
        if (!sh) return nullptr;
        u8 cs = owner[0xCD0];
        sh[0xCD0] = cs;
        if (!cs) ((void(__fastcall*)(u8*, void*, DWORD, DWORD))(*(void***)sh)[0x114 / 4])(sh, nullptr, 0x80000000u, 0);
        else *(DWORD*)(sh + 0xCC0) |= 0x80000000u;
        ((int(__fastcall*)(void*, void*, unsigned, void*))0x004A1900)(*(void**)0x018D0CD0, nullptr, 0x2A, sh);
        return sh;
    } __except (Lp2LockFault(GetExceptionCode(), lp2snap296, "lp1_odds.cpp:296")) { return nullptr; }
}
void DoStrike(int kind) {
    u8* me = (u8*)Lp1MissionPlayer();
    float p[3] = {};
    if (!me || !Rd(me + 0x30, &p[0]) || !Rd(me + 0x34, &p[1]) || !Rd(me + 0x38, &p[2])) { g_strikeLast = "no player"; return; }
    u8* owner = NearestAkrid(p);
    if (!owner) { g_strikeLast = "no live Akrid to own the volume"; return; }
    const unsigned char* src = kind == 1 ? kLp1Lunge : kind == 2 ? kLp1Stomp : kLp1Catwalk;
    ConvertLp1Data(src, g_strikeData[kind - 1]);   // the shell keeps a pointer to it: static
    float at[3] = {p[0], p[1] + 100.f, p[2]};
    float before = 0;
    LifeOf(me, &before);
    u8* sh = SpawnVolume(owner, at, g_strikeData[kind - 1], g_strikeKind, g_strikeP7);
    char b[200];
    _snprintf_s(b, _TRUNCATE, "strike %s: volume %p owned by %s %p at %.0f %.0f %.0f, your life %.1f", kind == 1 ? "lunge" : kind == 2 ? "stomp" : "catwalk",
                sh, EnemyClassName(owner), owner, at[0], at[1], at[2], before);
    g_strikeLast = b;
    Event("%s", b);
}

// ---------------------------------------------------------------- enemy anchors (item 3)
// LP2 gives every human the anchor uWp00 (type 0x04000000) in hand slot 6 (uHuman +0x16A0, ai-and-think.md); LP1's
// enemy soldiers have none (Mirror's / Fence's compares: every ours uHm43 adds a uWp00 unit to its group; LP1's
// soldiers carry only their uWp30 / uWp31 / uWp33 / uWp08). It is never drawn (cUnit +4 bit 0x800 off; checked in
// s124), so the visible difference is none; but with Squad2's anchor links in the nav mesh LP2's soldier brain could
// grapple, which LP1's never do. On LP1 stages an enemy human's anchor is taken out of its slot and the weapon unit
// removed (state 3, cUnit::vfunc_12 = vtable +0x30, as lp1_doors.cpp's SafeKill; a weapon has no AI blackboard
// entry). [LP1Test] EnemyAnchors=0 (default: removed; 1 = LP2's anchor kept).
// Pirate2 2026-12-24: except the ones that come down on it. LP1's uHm40::vfunc_52 0x00826C00 (uHm40 / 42 / 43) makes a
// uWp00 for kind 0x20 (unit +0xB88; LP2 +0x1C) and for no other: s121-s124 groups 54 / 55, s221-s224 group 21, s411-s413
// group 4. Their start script (0x01785370) walks to the edge and asks for act (0, 0x45), the descent on the wire, and
// LP2's act calls the anchor without a check: with the gun taken away the game crashed (0x00C264E2, s121's hall) once
// the placements kept LP1's kinds (routemarks, 2026-12-23). [LP1Test] EnemyWireGun=1 (0 = taken from them too).
bool ComesDownOnWire(u8* u) {
    DWORD t = 0;
    if (!Rd(u + 0x1C, &t) || (t & 0xFF) != 0x20) return false;
    t >>= 16;
    return t == 0x0140 || t == 0x0142 || t == 0x0143;
}
// LP1's motion for the act (lp1_wiremot.py -> lpc\motion\lp1_hm40.lmt): he steps over the edge, drops and fires at frame
// 50. LP2's own 0x350 is a tumble on the spot without that event. Hung on him as bank 0xC while he still walks (LP1 0x350 =
// our 0xC50); his uModel releases it when it goes, so one getResource reference per body, as lp1_leadermot.cpp.
constexpr const char* kWireList = "lpc\\motion\\lp1_hm40";
constexpr int kWireBankOff = 0xAD4 + 0xC * 4;
void* g_wireList = nullptr;     // the list as the last load gave it
bool g_wireListMissing = false;
bool HasWireMotion(u8* u) { void* l = nullptr; return g_wireList && Rd(u + kWireBankOff, &l) && l == g_wireList; }
void* LoadWireList() {
    u8* sr = Ptr(0x018D0CCC);   // g_sPlanetResource; 0x018E2F00 = rMotionList's DTI
    Lp2LockSnap snap;
    __try { return sr ? ((void*(__fastcall*)(u8*, void*, DWORD, const char*, unsigned))0x0049FE10)(sr, nullptr, 0x018E2F00, kWireList, 1) : nullptr; }
    __except (Lp2LockFault(GetExceptionCode(), snap, "lp1_odds.cpp LoadWireList")) { return nullptr; }
}
void HangWireMotion(u8* u) {
    void* cur = nullptr;
    if (g_wireListMissing || !Rd(u + kWireBankOff, &cur) || cur) return;
    DWORD a = GetFileAttributesW((g_gameDir + L"\\nativePC\\lpc\\motion\\lp1_hm40.lmt").c_str());
    if (a == INVALID_FILE_ATTRIBUTES) {
        g_wireListMissing = true;
        Event("%s.lmt missing (python lp1-port\\lp1_wiremot.py --out <copy>\\nativePC\\lpc): the wire pirates fall instead", kWireList);
        return;
    }
    void* r = LoadWireList();
    if (!r) { g_wireListMissing = true; Event("getResource(%s) failed", kWireList); return; }
    Wr<void*>(u + kWireBankOff, r);
    g_wireList = r;
}
long g_anchorsRemoved = 0;
long g_wireKept = 0;     // the unit checks of the last pass that found a wire pirate with his gun
long g_wireDone = 0;     // guns taken after the landing
// Once he is down he loses it like the others: LP2's soldier brain could grapple with it, LP1's never does. passes: 0 =
// not yet on the wire, then 1 + the checks in a row (every 8th mission frame) with him off the wire and the anchor in.
struct WireUse { int passes; bool seen; };
std::map<u8*, WireUse> g_wireUse;
bool WireDone(u8* u) {
    u8 mode = 0, act = 0;
    if (!Rd(u + 0x19, &mode) || !Rd(u + 0x1A, &act)) return false;
    WireUse& w = g_wireUse[u];
    w.seen = true;
    if (mode == 0 && ((act >= 0x42 && act <= 0x44) || act == 0x47)) { w.passes = 1; return false; }   // hangs: only then can he land
    if (!w.passes || (mode == 0 && (act == 0x45 || act == 0x46))) return false;
    if (((u8(__fastcall*)(u8*, void*))0x009B60B0)(u, nullptr)) { w.passes = 1; return false; }   // anchorIsOut
    return ++w.passes > 8;
}
long g_wireDeaths = 0;   // killed on the wire: let fall
long g_wireFalls = 0;    // descents asked for without a gun: he falls (GuardWireAct)
void DropAnchor(u8* u) {
    u8* w = nullptr; DWORD wt = 0;
    if (!Rd(u + 0x16A0, &w) || !w || !Rd(w + 0x1C, &wt) || (wt & 0xFFFF0000) != 0x04000000) return;
    u8* parent = nullptr;
    if (!Rd(w + 0x24, &parent) || parent != u) return;   // only its own anchor
    if (g_wireGun && !g_wireListMissing && ComesDownOnWire(u)) {   // without the motion he has nothing to step off with: he falls
        DWORD jump = 0;
        if (u[0x19] == 4) {   // killed: on the wire (cJump state +0x17C0 = 4) the body would lie in the air until it fades, as real LP1's
            if (Rd(u + 0x17C0, &jump) && jump == 4) { Wr<DWORD>(u + 0x17C0, 3); g_wireDeaths++; }   // 3 = falling: down to the floor
        } else if (!WireDone(u)) {
            HangWireMotion(u);
            if (!g_wireListMissing) { g_wireKept++; return; }
        } else g_wireDone++;
        g_wireUse.erase(u);
    }
    Lp2LockSnap lp2snap345;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try {
        *(u8**)(u + 0x16A0) = nullptr;
        ((void(__fastcall*)(u8*, void*))(*(void***)w)[0x30 / 4])(w, nullptr);
    } __except (Lp2LockFault(GetExceptionCode(), lp2snap345, "lp1_odds.cpp:345")) { return; }
    long n = InterlockedIncrement(&g_anchorsRemoved);
    if (n <= 3 || (n % 50) == 0) Event("enemy anchor uWp00 %p of %s %p removed (LP1's soldiers have none; %ld so far)", w, EnemyClassName(u), u, n);
}
void DropEnemyAnchors() {
    if (g_anchorsKeep) return;
    u8* su = Ptr(kPlanetUnit);
    if (!su) return;
    g_wireKept = 0;
    for (auto& w : g_wireUse) w.second.seen = false;
    u8* me = (u8*)Lp1MissionPlayer();
    u8 mpg = 0xFF;
    if (me) Rd(me + 0xCE2, &mpg);
    for (int line = 0; line < 64; line++) {
        u8* u = nullptr;
        Rd(su + 0x20 + line * 0x18 + 0xC, &u);
        for (int guard = 0; u && guard < 4000; guard++) {
            u8 cat = 0, cs = 0, pg = 0; unsigned fl = 0;
            if (Rd(u + 0x1F, &cat) && cat == 1 && Rd(u + 4, &fl) && (fl & 7) == 2 && Rd(u + 0xCD0, &cs) && cs == 3 &&
                Rd(u + 0xCE2, &pg) && pg != mpg && !IsPartyUnit(u))
                DropAnchor(u);   // every 8th mission frame: a new soldier (or a slot given an anchor again) loses it
            if (!Rd(u + 0xC, &u)) break;
        }
    }
    for (auto it = g_wireUse.begin(); it != g_wireUse.end();) it = it->second.seen ? std::next(it) : g_wireUse.erase(it);
}

// The safety net: LP2's wire acts call the anchor without a look whether there is one (thiscall, no arguments, plain RET;
// the player's fire act 0x00C46840 looks). Without a gun he falls instead, act (0, 0x0A), as walking off an edge.
typedef void(__fastcall* WireAct_t)(u8* u, void*);
WireAct_t oWireAct[4];
// (0, 0x45) fire: uHm40's, uHuman's; (0, 0x46) the wire flies; (0, 0x44) down the wire
const DWORD kWireAct[4] = {0x00C26470, 0x00C20D70, 0x00C5E840, 0x00C5E650};
template <int N> void __fastcall hkWireAct(u8* u, void* edx) {
    if (!((u8*(__fastcall*)(u8*, void*))0x009B6060)(u, nullptr)) {   // getAnchor
        const long n = InterlockedIncrement(&g_wireFalls);   // on LP2's move workers: no g_lock here, the mission frame calls LP2 while it holds it
        if (n <= 5 || (n % 50) == 0) Event("%s %p was to come down on a wire without a grapple gun: falls instead (%ld so far)", EnemyClassName(u), u, n);
        ((void(__fastcall*)(u8*, void*, int, int))(*(void***)u)[0xE8 / 4])(u, nullptr, 0, 0x0A);
        return;
    }
    // the wire hooks on at the ledge point (+0x1630, the edge at his feet). LP1's brain has it in the shoot target too, which
    // the flight act copies to the anchor (LP1 +0xD20 = +0xD50, measured); LP2's leaves his aim there: 14 m off, at a wall.
    if (N == 2 && g_wireGun && u[0x1B] == 0 && ComesDownOnWire(u)) {
        const float* e = (const float*)(u + 0x1630);
        if (e[0] != 0.f || e[1] != 0.f || e[2] != 0.f) memcpy(u + 0x1600, e, 12);
    }
    // the act fires at event bit 0 of motion 0x350: LP1's list has it at frame 50, LP2's own (hmf8_3000) has no event at all
    const bool starts = N < 2 && u[0x1B] == 0;
    oWireAct[N](u, edx);
    if (starts && g_wireGun && HasWireMotion(u))
        ((void(__fastcall*)(u8*, void*, int, float, float, float, int))(*(void***)u)[0x38C / 4])(u, nullptr, 0xC50, 5.f, 0.f, *(float*)(u + 0xD4C), 4);
}
// And the brain: LP2's cThink::humanStep 0x00929EF0 orders the fall (0, 0x0A) for whoever is off the ground with the
// anchor not stuck yet. LP1 has that rule in the player's brain only (cThinkPlHm 0x006D9430); LP2 runs the step for
// soldiers too (cThinkEmHm40 0x00970B89, answer unused), and it took the pirate out of his start script between the
// shot and the hang. Left out for him while he fires and hangs.
typedef int(__fastcall* HumanStep_t)(void* step, void*, int mode, void* think, u8* u);
HumanStep_t oHumanStep;
long g_wireSteps = 0;
int __fastcall hkHumanStep(void* step, void* edx, int mode, void* think, u8* u) {
    if (u && g_wireGun && u[0x19] == 0 && u[0x1A] >= 0x42 && u[0x1A] <= 0x47 && ComesDownOnWire(u) &&
        ((u8*(__fastcall*)(u8*, void*))0x009B6060)(u, nullptr)) {
        InterlockedIncrement(&g_wireSteps);
        return 0;
    }
    return oHumanStep(step, edx, mode, think, u);
}

// After the start (all kinds with one): cThinkEmHm40::vfunc_128_wake 0x00970BF0 ends it and hands the pirate to the fighting
// brain, but in s121 (groups 54 / 55; not in s221 / s413, why is open) he then stood where he was for good, for two
// reasons (LP1: he walks or shoots the next frame):
//   - the script's last op is ACT 0xB502 / 0xB602, which leaves the script's mIsActRequested (+0xF98) set. The next script
//     run clears it, but the plan brain (mode 0x86) runs no script: cThink::mIsActionRequested (+0x9E) stayed set and the
//     plan's moves and shots were ignored. Cleared here, when the start is over;
//   - kinds 0x10 / 0x50 (they jump down, act (0, 4) / (0, 0xD)) are waited for until status bit 0x100 is clear. LP2 is back
//     in act (0, 0) and has set the bit again before the wake looks, so it never ended. Cleared for that one look.
// The thinks may run on several threads: own lock.
typedef void(__fastcall* Wake_t)(u8* think, void*, u8* u);
Wake_t oWake;
SRWLOCK g_startLock = SRWLOCK_INIT;
std::map<u8*, u8*> g_jumpers;   // unit in its start jump -> its think
long g_startEnds = 0, g_startJumps = 0;
void __fastcall hkWake(u8* think, void* edx, u8* u) {
    if (!u || !g_onLp1 || !g_startEnd) { oWake(think, edx, u); return; }
    const u8 kind = u[0x1C], mode = u[0x19], act = u[0x1A];
    if (kind == 0x10 || kind == 0x50) {
        bool landed = false;
        AcquireSRWLockExclusive(&g_startLock);
        auto it = g_jumpers.find(u);
        if (mode == 0 && act == (kind == 0x10 ? 4 : 0x0D)) g_jumpers[u] = think;
        else if (it != g_jumpers.end() && (it->second != think || (mode == 0 && act == 0))) {
            landed = it->second == think;
            g_jumpers.erase(it);
        }
        ReleaseSRWLockExclusive(&g_startLock);
        if (landed) { *(DWORD*)(u + 0xCC0) &= ~0x100u; InterlockedIncrement(&g_startJumps); }
    }
    oWake(think, edx, u);
    if (think[0x220] != 0x82 && think[0x11BC]) {   // cThinkEnemy::mThinkScript +0x224, its mIsActRequested
        think[0x11BC] = 0;
        InterlockedIncrement(&g_startEnds);
    }
}

// ---------------------------------------------------------------- invisible damage zones (item 5)
// LP1 uOm8303 mode 4 (s124): 7 capsules from collision\om\om8303\om8303_s122, armed again every 30 frames with attack
// data 0x00CB2698 (damage 10; vfunc_59 0x00887730). Measured in game\LP1m: stepping in takes 10 of 1000 life and knocks
// you out of it (act 0x0303). work\lp1-port\lp1_hazard.py -> lpc\<stage>\hazards.txt. Ours, for you and the
// partners (humans): once per arming (1 s) a human inside a capsule loses damage / lifemax of its own mLifeMax
// (+0x18D4; LP2 setLife), staggers (action request vtable +0xE8 (3, 0x13), what LP2's own hits play) and is pushed
// out sideways over 0.25 s to the capsule's radius + 60 cm. Not with cheat god (LP1's invincibility ignores hits too).
// [LP1Test] Hazards=1.
struct Capsule { float a[3], b[3], r; };
struct Hazard {
    int n = 0;
    std::string cls, rec;
    float period = 1.f, damage = 10.f, lifemax = 1000.f;
    std::vector<Capsule> caps;
    double timer = 0;
    int hits = 0;
};
struct Push { u8* u; float to[3]; float left; };
std::vector<Hazard> g_haz;
std::vector<Push> g_pushes;
long g_hazHits = 0;

void LoadHazards(const std::string& stage) {
    g_haz.clear(); g_pushes.clear();
    std::wstring file = g_gameDir + L"\\nativePC\\lpc\\" + std::wstring(stage.begin(), stage.end()) + L"\\hazards.txt";
    FILE* f = _wfopen(file.c_str(), L"rb");
    if (!f) return;
    char line[1024];
    while (fgets(line, sizeof(line), f)) {
        std::string s(line);
        while (!s.empty() && (s.back() == '\r' || s.back() == '\n')) s.pop_back();
        if (!s.compare(0, 7, "hazard ")) {
            Hazard h;
            h.n = atoi(s.c_str() + 7);
            size_t a = 7;
            while (a < s.size()) {
                size_t b = s.find(' ', a);
                if (b == std::string::npos) b = s.size();
                std::string tok = s.substr(a, b - a);
                a = b + 1;
                size_t eq = tok.find('=');
                if (eq == std::string::npos) continue;
                std::string k = tok.substr(0, eq), v = tok.substr(eq + 1);
                if (k == "cls") h.cls = v;
                else if (k == "rec") h.rec = v;
                else if (k == "period") h.period = (float)atof(v.c_str());
                else if (k == "damage") h.damage = (float)atof(v.c_str());
                else if (k == "lifemax") h.lifemax = (float)atof(v.c_str());
            }
            if (h.n > 0 && h.period > 0.05f && h.lifemax > 0) g_haz.push_back(h);
        } else if (!s.compare(0, 6, "shape ")) {
            int n = 0; Capsule c{};
            if (sscanf_s(s.c_str() + 6, "%d %f,%f,%f,%f,%f,%f,%f", &n, &c.a[0], &c.a[1], &c.a[2], &c.b[0], &c.b[1], &c.b[2], &c.r) == 8)
                for (auto& h : g_haz) if (h.n == n) h.caps.push_back(c);
        }
    }
    fclose(f);
    for (auto& h : g_haz)
        Event("%s: LP1 damage zone %d (%s %s): %zu capsules, %.0f of %.0f life every %.1f s", stage.c_str(), h.n, h.cls.c_str(), h.rec.c_str(),
              h.caps.size(), h.damage, h.lifemax, h.period);
}
// distance from p to segment a-b; *axis = the nearest point on it
float SegDist(const float* p, const float* a, const float* b, float* axis) {
    float ab[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, ap[3] = {p[0] - a[0], p[1] - a[1], p[2] - a[2]};
    float l2 = ab[0] * ab[0] + ab[1] * ab[1] + ab[2] * ab[2];
    float t = l2 > 0 ? (ap[0] * ab[0] + ap[1] * ab[1] + ap[2] * ab[2]) / l2 : 0.f;
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    for (int i = 0; i < 3; i++) axis[i] = a[i] + ab[i] * t;
    float d[3] = {p[0] - axis[0], p[1] - axis[1], p[2] - axis[2]};
    return sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
}
bool SafeAction(u8* u, int mode, int act) {   // vtable +0xE8 (vfunc_58): action request (mode, act), as lp1_doors.cpp's board
    Lp2LockSnap lp2snap444;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try { ((void(__fastcall*)(u8*, void*, int, int))(*(void***)u)[0xE8 / 4])(u, nullptr, mode, act); return true; }
    __except (Lp2LockFault(GetExceptionCode(), lp2snap444, "lp1_odds.cpp:444")) { return false; }
}
std::vector<u8*> PartyHumans() {
    std::vector<u8*> out;
    for (int r = 0; r < 16; r++) {
        u8* rec = nullptr, *ctrl = nullptr, *pu = nullptr; u8 cat = 0; unsigned fl = 0;
        if (!Rd(&((u8**)0x01852080)[r], &rec) || !rec || !Rd(rec + 0x480, &ctrl) || !ctrl || !Rd(ctrl + 0x40, &pu) || !pu) continue;
        if (Rd(pu + 0x1F, &cat) && cat == 1 && Rd(pu + 4, &fl) && (fl & 7) == 2) out.push_back(pu);
    }
    return out;
}
void StepHazards(float dt) {
    for (auto it = g_pushes.begin(); it != g_pushes.end();) {   // the knock: slide out over a few frames
        float p[3];
        if (!Rd(it->u + 0x30, &p[0]) || !Rd(it->u + 0x34, &p[1]) || !Rd(it->u + 0x38, &p[2]) || it->left <= 0) { it = g_pushes.erase(it); continue; }
        float k = dt >= it->left ? 1.f : dt / it->left;
        Wr(it->u + 0x30, p[0] + (it->to[0] - p[0]) * k);
        Wr(it->u + 0x38, p[2] + (it->to[2] - p[2]) * k);
        it->left -= dt;
        ++it;
    }
    if (!g_hazOn || g_haz.empty()) return;
    bool god = CheatGet("god");
    for (auto& h : g_haz) {
        h.timer -= dt;
        if (h.timer > 0) continue;
        h.timer += h.period;
        if (h.timer < 0) h.timer = h.period;
        for (u8* u : PartyHumans()) {
            if (god && u == (u8*)Lp1MissionPlayer()) continue;
            float p[3], c[3], axis[3];
            if (!Rd(u + 0x30, &p[0]) || !Rd(u + 0x34, &p[1]) || !Rd(u + 0x38, &p[2])) continue;
            c[0] = p[0]; c[1] = p[1] + 85.f; c[2] = p[2];   // the body's middle (feet + 85 cm)
            for (auto& cap : h.caps) {
                float d = SegDist(c, cap.a, cap.b, axis);
                if (d > cap.r + 45.f) continue;   // + body radius (LP2 human ~45 cm, as lp1_doors.cpp's push)
                float life = 0, lmax = 0;
                LifeOf(u, &life); Rd(u + 0x18D4, &lmax);
                if (!(lmax > 0) || life <= 0) break;
                float dmg = h.damage / h.lifemax * lmax, after = life - dmg > 0 ? life - dmg : 0.f;
                SafeSetLife(u, after);
                SafeAction(u, 3, 0x13);
                float dx = p[0] - axis[0], dz = p[2] - axis[2], hl = sqrtf(dx * dx + dz * dz);
                if (hl < 1.f) {   // on the axis: push across it
                    float ax = cap.b[0] - cap.a[0], az = cap.b[2] - cap.a[2], al = sqrtf(ax * ax + az * az);
                    dx = al > 0 ? -az / al : 1.f; dz = al > 0 ? ax / al : 0.f; hl = 1.f;
                }
                float want = cap.r + 45.f + 60.f;
                Push q{u, {axis[0] + dx / hl * want, p[1], axis[2] + dz / hl * want}, 0.25f};
                g_pushes.push_back(q);
                h.hits++;
                long n = InterlockedIncrement(&g_hazHits);
                std::string vn = EnemyClassName(u);
                Event("damage zone %d (%s): %s %p%s inside capsule (%.0f cm from its axis, radius %.0f): life %.1f -> %.1f (LP1 %.0f of %.0f), "
                      "stagger, pushed out (%ld so far)", h.n, h.cls.c_str(), vn.c_str(), u, u == (u8*)Lp1MissionPlayer() ? " (YOU)" : "", d, cap.r,
                      life, after, h.damage, h.lifemax, n);
                break;
            }
        }
    }
}

// ---------------------------------------------------------------- turning rotors (item 1)
// LP1 uOm8207::vfunc_53 0x0087B460: roll (angle z) += 0.2 deg x the frame factor (sPlanetMain +0x68; 1 = 1/30 s)
// = 6 deg/s, from the record's angle + userData[0] x 19 deg. A scenery uScr can't take a transform (lp1_doors.cpp), so
// work\lp1-port\lp1_spin.py bakes each rotor at every whole degree (lpc\<stage>\spin.txt + spin\rotor<n>_<k>.mod) and
// we swap our uScr's model by the angle. We hold a reference to every frame (loaded a few per frame after the stage
// load, nearest loaded frame shown until then) so a swap never reads a file; released when the stage goes away.
// [LP1Test] Spin=1 (0 = rotors not drawn at all; the doors table no longer has them).
constexpr DWORD kPlanetResource = 0x018D0CCC;
u8* const kModelDti = (u8*)0x018E16D0;
u8* const kTexDti = (u8*)0x018E16B0;
u8* const kScrDti = (u8*)0x018927BC;
constexpr int kScrLine = 35;
using GetResource_t = void*(__fastcall*)(void* self, void* edx, void* dti, const char* path, uint32_t flags);
using Release_t = void(__fastcall*)(void* self, void* edx, void* res);
using NewInstance_t = void*(__fastcall*)(void* dti, void* edx);
using AddUnit_t = int(__fastcall*)(void* su, void* edx, unsigned line, void* unit);
using SetModel_t = void(__fastcall*)(void* self, void* edx, void* model);
int g_spinPerFrame = 4;

struct Spin {
    int n = 0;
    std::string cls, rec, frames;
    int nframes = 0;
    float step = 1.f, rate = 6.f, start = 0.f;
    std::vector<void*> models;   // our references (rModel), nullptr = not loaded yet
    std::vector<void*> texHeld;
    int next = 0;                // next frame to load
    bool texDone = false, failed = false;
    u8* unit = nullptr;
    int shown = -1, swaps = 0;
    double angle = 0;            // degrees, LP1's start + rate x time
    double loadMs = 0;
    std::string why;
};
std::vector<Spin> g_spins;
int g_spinFrames;

void* SafeGetRes(void* dti, const char* path) {
    Lp2LockSnap lp2snap545;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try {
        u8* sr = Ptr(kPlanetResource);
        if (!sr) return nullptr;
        return ((GetResource_t)0x0049FE10)(sr, nullptr, dti, path, 1);
    } __except (Lp2LockFault(GetExceptionCode(), lp2snap545, "lp1_odds.cpp:545")) { return nullptr; }
}
void SafeRelease(void* res) {
    Lp2LockSnap lp2snap552;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try {
        u8* sr = Ptr(kPlanetResource);
        if (sr && res) ((Release_t)0x0049E4A0)(sr, nullptr, res);
    } __except (Lp2LockFault(GetExceptionCode(), lp2snap552, "lp1_odds.cpp:552")) {}
}
void SetDrawOff(u8* u) { unsigned f = 0; if (Rd(u + 4, &f) && (f & 0x800u)) Wr(u + 4, f & ~0x800u); }   // cUnit +4 bit 0x800 = Draw
bool SafeSetModel(u8* u, void* m) {
    Lp2LockSnap lp2snap559;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try { ((SetModel_t)(*(void***)u)[0x44 / 4])(u, nullptr, m); return true; } __except (Lp2LockFault(GetExceptionCode(), lp2snap559, "lp1_odds.cpp:559")) { return false; }
}
u8* SafeNewScr(void* model, std::string* why) {
    Lp2LockSnap lp2snap562;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try {
        u8* u = (u8*)((NewInstance_t)0x00DD2B20)(kScrDti, nullptr);
        if (!u) { *why = "uScr newInstance returned null"; return nullptr; }
        ((SetModel_t)(*(void***)u)[0x44 / 4])(u, nullptr, model);
        u8* su = Ptr(kPlanetUnit);
        if (!su || !((AddUnit_t)0x004A1900)(su, nullptr, kScrLine, u)) { *why = "addUnitToLine failed"; return nullptr; }
        return u;
    } __except (Lp2LockFault(GetExceptionCode(), lp2snap562, "lp1_odds.cpp:562")) { *why = "faulted while creating the uScr (caught)"; return nullptr; }
}
bool OnLine(int line, u8* unit) {
    u8* su = Ptr(kPlanetUnit);
    u8* u = nullptr;
    if (!su || !unit || !Rd(su + 0x20 + line * 0x18 + 0xC, &u)) return false;
    for (int guard = 0; u && guard < 20000; guard++) {
        if (u == unit) return true;
        if (!Rd(u + 0xC, &u)) return false;
    }
    return false;
}
// the .mod's texture list (header +0x1C count, +0x2C offset, 64-byte paths): loaded first, the model asks cache-only
std::vector<std::string> ModelTextures(const std::string& model) {
    std::vector<std::string> out;
    std::wstring file = g_gameDir + L"\\nativePC\\" + std::wstring(model.begin(), model.end()) + L".mod";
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
std::string FramePath(const Spin& s, int k) {
    char b[300];
    _snprintf_s(b, _TRUNCATE, s.frames.c_str(), k);
    return b;
}

void LoadSpinTable(const std::string& stage) {
    g_spins.clear();
    std::wstring file = g_gameDir + L"\\nativePC\\lpc\\" + std::wstring(stage.begin(), stage.end()) + L"\\spin.txt";
    FILE* f = _wfopen(file.c_str(), L"rb");
    if (!f) return;
    char line[1024];
    while (fgets(line, sizeof(line), f)) {
        std::string s(line);
        while (!s.empty() && (s.back() == '\r' || s.back() == '\n')) s.pop_back();
        if (s.compare(0, 5, "spin ")) continue;
        Spin p;
        p.n = atoi(s.c_str() + 5);
        size_t a = 5;
        while (a < s.size()) {
            size_t b = s.find(' ', a);
            if (b == std::string::npos) b = s.size();
            std::string tok = s.substr(a, b - a);
            a = b + 1;
            size_t eq = tok.find('=');
            if (eq == std::string::npos) continue;
            std::string k = tok.substr(0, eq), v = tok.substr(eq + 1);
            if (k == "cls") p.cls = v;
            else if (k == "rec") p.rec = v;
            else if (k == "frames") p.frames = v;
            else if (k == "nframes") p.nframes = atoi(v.c_str());
            else if (k == "step") p.step = (float)atof(v.c_str());
            else if (k == "rate") p.rate = (float)atof(v.c_str());
            else if (k == "start") p.start = (float)atof(v.c_str());
        }
        // the frame path must hold exactly one %03d and nothing else printf would read
        size_t pc = p.frames.find('%');
        bool fmtOk = pc != std::string::npos && p.frames.compare(pc, 4, "%03d") == 0 && p.frames.find('%', pc + 1) == std::string::npos;
        if (p.n > 0 && fmtOk && p.nframes > 0 && p.nframes <= 3600 && p.step > 0) {
            p.models.assign(p.nframes, nullptr);
            p.angle = p.start;
            g_spins.push_back(p);
        }
    }
    fclose(f);
    if (!g_spins.empty())
        Event("%s: %zu turning rotor(s) (lpc\\%s\\spin.txt): %d frames each, %.0f deg/s", stage.c_str(), g_spins.size(), stage.c_str(),
              g_spins[0].nframes, g_spins[0].rate);
}

void ReleaseSpins() {
    for (auto& s : g_spins) {
        for (void* m : s.models) SafeRelease(m);
        for (void* t : s.texHeld) SafeRelease(t);
        s.models.clear(); s.texHeld.clear();
    }
    g_spins.clear();
}

void StepSpin(Spin& s, float dt) {
    if (s.failed) return;
    if (!s.texDone) {   // textures once (all frames share them): the model then takes its own references
        for (auto& t : ModelTextures(FramePath(s, 0)))
            if (void* r = SafeGetRes(kTexDti, t.c_str())) s.texHeld.push_back(r);
            else Event("rotor %d: texture %s didn't load", s.n, t.c_str());
        s.texDone = true;
    }
    // load a few frames per mission frame, starting at the one we need now
    s.angle = fmod(s.angle + (double)s.rate * dt, 360.0);
    if (s.angle < 0) s.angle += 360.0;
    int want = (int)floor(s.angle / s.step + 0.5) % s.nframes;
    if (!s.models[want]) {
        s.models[want] = SafeGetRes(kModelDti, FramePath(s, want).c_str());
        if (!s.models[want] && !s.unit) { s.failed = true; s.why = "model " + FramePath(s, want) + " not loaded (run work\\lp1-port\\lp1_spin.py, relink)"; Event("rotor %d: %s", s.n, s.why.c_str()); return; }
    }
    for (int i = 0; i < g_spinPerFrame && s.next < s.nframes; s.next++) {
        if (s.models[s.next]) continue;
        LARGE_INTEGER t0, t1, fq;
        QueryPerformanceCounter(&t0);
        s.models[s.next] = SafeGetRes(kModelDti, FramePath(s, s.next).c_str());
        QueryPerformanceCounter(&t1); QueryPerformanceFrequency(&fq);
        s.loadMs += 1000.0 * (double)(t1.QuadPart - t0.QuadPart) / (double)fq.QuadPart;
        if (!s.models[s.next]) Event("rotor %d: frame %d didn't load (%s)", s.n, s.next, FramePath(s, s.next).c_str());
        i++;
        if (s.next + 1 == s.nframes)
            Event("rotor %d (%s %s): all %d frames loaded (%.1f ms per model)", s.n, s.cls.c_str(), s.rec.c_str(), s.nframes, s.loadMs / s.nframes);
    }
    int show = want;
    for (int d = 0; d < s.nframes && !s.models[show]; d++) show = (want - d + s.nframes) % s.nframes;
    if (!s.models[show]) return;
    if (s.unit && (g_spinFrames & 31) == 0 && !OnLine(kScrLine, s.unit)) {
        Event("rotor %d: our uScr %p is gone (area reloaded?); placing it again", s.n, s.unit);
        s.unit = nullptr; s.shown = -1;
    }
    if (!s.unit) {
        std::string why;
        s.unit = SafeNewScr(s.models[show], &why);
        if (!s.unit) { s.failed = true; s.why = why; Event("rotor %d: %s", s.n, why.c_str()); return; }
        s.shown = show;
        Event("rotor %d (%s %s) placed: uScr %p, frame %d (%.1f deg), turning %.1f deg/s as LP1's 0x0087B460", s.n, s.cls.c_str(),
              s.rec.c_str(), s.unit, show, s.angle, s.rate);
        return;
    }
    if (show != s.shown && SafeSetModel(s.unit, s.models[show])) { s.shown = show; s.swaps++; }
}

// ---------------------------------------------------------------- hook
void OnLoad(const char* stage) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    ReadIni();
    // a reload of the same stage without an area reload (restart, mission reload) keeps our uScr: reuse it
    std::map<int, u8*> keep;
    std::string old = g_stage;
    for (auto& s : g_spins) if (s.unit && OnLine(kScrLine, s.unit)) keep[s.n] = s.unit;
    ReleaseSpins();
    g_stage = stage ? stage : "";
    g_onLp1 = !g_stage.empty();
    g_watch.clear();
    if (g_spinOn) LoadSpinTable(g_stage);
    LoadHazards(g_stage);
    if (old == g_stage)
        for (auto& s : g_spins) if (keep.count(s.n)) { s.unit = keep[s.n]; keep.erase(s.n); }
    for (auto& k : keep) SetDrawOff(k.second);   // another stage's rotor that is somehow still up: hide it
}
void OnFrame(const char* stage, double now, float dt) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    if (g_deathsOn || g_lifeLog) WatchHumans();
    if (int k = g_strikeReq.exchange(0)) DoStrike(k);
    if ((g_spinFrames & 7) == 0) DropEnemyAnchors();
    g_spinFrames++;
    float sdt = dt > 0.f && dt < 0.25f ? dt : 0.f;
    for (auto& s : g_spins) StepSpin(s, sdt);
    StepHazards(sdt);
}
void OnUnload(const char*) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    g_watch.clear();
    ReleaseSpins();   // LP2 already deleted our uScr with the area's units; drop our model references
    g_haz.clear(); g_pushes.clear(); g_wireUse.clear(); g_wireListMissing = false;
    AcquireSRWLockExclusive(&g_startLock); g_jumpers.clear(); ReleaseSRWLockExclusive(&g_startLock);
    g_stage.clear();
    g_onLp1 = false;
}
const Lp1StageHook kHook = {"odds", nullptr, OnLoad, OnFrame, nullptr, OnUnload};

}  // namespace

void Lp1OddsInstall() {
    static bool done;
    if (done) return;
    done = true;
    ReadIni();
    Lp1MissionAddHook(&kHook);
    HookCode((void*)kWireAct[0], (void*)hkWireAct<0>, (void**)&oWireAct[0], "uHm40::vfunc_379 wire descent 0x00C26470 (no gun: he falls)");
    HookCode((void*)kWireAct[1], (void*)hkWireAct<1>, (void**)&oWireAct[1], "uHuman::vfunc_379 wire descent 0x00C20D70 (no gun: he falls)");
    HookCode((void*)kWireAct[2], (void*)hkWireAct<2>, (void**)&oWireAct[2], "uHuman::vfunc_468 wire flight 0x00C5E840 (no gun: he falls)");
    HookCode((void*)kWireAct[3], (void*)hkWireAct<3>, (void**)&oWireAct[3], "uHuman::vfunc_377 down the wire 0x00C5E650 (no gun: he falls)");
    HookCode((void*)0x00929EF0, (void*)hkHumanStep, (void**)&oHumanStep, "cThink::humanStep 0x00929EF0 (left out for a pirate on his wire)");
    HookCode((void*)0x00970BF0, (void*)hkWake, (void**)&oWake, "cThinkEmHm40::vfunc_128 end of the start 0x00970BF0 (Pirate2)");
    HookCode((void*)0x00C52E90, (void*)hkHumanDamage, (void**)&oHumanDamage, "uHuman::vfunc_151 damage 0x00C52E90 (Odds: LP1 enemies do not hurt each other)");
    Log("odds: installed ([LP1Test] OddsDeaths=%d OddsLifeLog=%d SameSideSpare=%d)", g_deathsOn, g_lifeLog, g_spareOn);
}

Json Lp1OddsCommand(const std::vector<std::string>& args) {
    if (args.size() >= 3 && args[1] == "strike") {   // test only: mission odds strike lunge|stomp|catwalk
        int k = args[2] == "lunge" ? 1 : args[2] == "stomp" ? 2 : args[2] == "catwalk" ? 3 : 0;
        Json j = Json::Object();
        j["ok"] = k != 0;
        if (k) {
            g_strikeKind = args.size() >= 4 ? atoi(args[3].c_str()) : 9;
            g_strikeP7 = args.size() >= 5 ? atoi(args[4].c_str()) : 0;
            g_strikeReq = k; j["queued"] = args[2]; j["last"] = g_strikeLast;
        } else j["error"] = "strike lunge|stomp|catwalk [kind p7]";
        return j;
    }
    return Lp1OddsJson();
}

Json Lp1OddsJson() {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    Json j = Json::Object();
    j["ok"] = true;
    j["stage"] = g_stage;
    j["spin_on"] = g_spinOn > 0;
    j["same_side_spare"] = g_spareOn > 0;
    j["spared_hits"] = (double)g_spared;
    j["ak10_lethal"] = g_lethalOn > 0;
    j["lethal_hits"] = (double)g_lethal;
    j["enemy_anchors_removed"] = (double)g_anchorsRemoved;
    j["enemy_anchors_kept"] = g_anchorsKeep > 0;
    j["enemy_wire_gun"] = g_wireGun > 0;
    j["wire_pirates"] = (double)g_wireKept;
    j["wire_falls"] = (double)g_wireFalls;
    j["wire_done"] = (double)g_wireDone;
    j["wire_deaths"] = (double)g_wireDeaths;
    j["wire_steps"] = (double)g_wireSteps;
    j["start_ends"] = (double)g_startEnds;
    j["start_jumps"] = (double)g_startJumps;
    j["hazards_on"] = g_hazOn > 0;
    j["hazard_hits"] = (double)g_hazHits;
    Json hz = Json::Array();
    for (auto& h : g_haz) { Json e = Json::Object(); e["n"] = h.n; e["cls"] = h.cls; e["rec"] = h.rec; e["capsules"] = (int)h.caps.size(); e["hits"] = h.hits; hz.push(e); }
    j["hazards"] = hz;
    Json r = Json::Array();
    for (auto& s : g_spins) {
        Json e = Json::Object();
        int loaded = 0;
        for (void* m : s.models) if (m) loaded++;
        char b[32];
        _snprintf_s(b, _TRUNCATE, "%p", s.unit);
        e["n"] = s.n; e["cls"] = s.cls; e["rec"] = s.rec; e["unit"] = b; e["frames"] = s.nframes; e["loaded"] = loaded;
        e["shown"] = s.shown; e["angle"] = s.angle; e["rate"] = (double)s.rate; e["swaps"] = s.swaps;
        e["drawn"] = s.unit != nullptr && OnLine(kScrLine, s.unit);
        if (s.failed) e["error"] = s.why;
        r.push(e);
    }
    j["rotors"] = r;
    Json ev = Json::Array();
    std::vector<std::string> evs;
    { LpcHold h(g_evLock); evs = g_events; }
    for (auto& s : evs) ev.push(Json(s));
    j["events"] = ev;
    return j;
}
