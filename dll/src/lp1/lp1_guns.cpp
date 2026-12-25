// LP1's machine gun, shotgun and Vital Suit gatling on LP1 stages (Guns, 2026-12-23).
// Notes: notes\lp1-rules\damage.md "Weapons", notes\engine\weapons.md "LP1's guns on LP1 stages (Guns1)".
//
// Real LP1 (LP1b, s104, work\scratch\guns\lp1\*) against LP2's own values:
//                       LP1                                      LP2
//   machine gun reach   38 m                                     70 m
//   machine gun scatter none standing, +-80 cm at 38 m walking   none for you
//   shotgun             15 pellets +-400 cm at 16 m, reach 16 m  +-200 cm at 30 m, reach 30 m
//                       (a second set of the game's own data:    stagger 80, knock-back 60
//                       stagger 110, knock-back 135)
//   VS gatling          one shot per 0.142 s, reach 100 m,       0.167 s, 180 m, +-200 cm at 180 m always
//                       no scatter standing, +-80 cm walking     (+100 walking)
//
// How: both games aim a shot at the point <weapon range> cm along the muzzle -> aim line, move that point by the
// scatter box, and let the bullet fly exactly that far (uShell00 +0x1484 = |to - from|; speed = that / MoveFrame when the
// row's Speed is 0). So on LP1 stages, for a gun of your side only (control status +0xCD0 != 3: you, partners, squad):
//   - uWeapon slot 379 (the row's Range, 0x00BDAB20) answers LP1's range: reach, the scatter point and the aim help;
//   - uWeapon::shotDirection 0x00C81C00 runs with a copy of the weapon's row that has LP1's two scatter numbers;
//   - a shotgun pellet's set-up (0x00DEE220) gets LP1's wider pellet cone and a copy of its shot row with LP1's numbers;
//   - a gatling bullet starts in the middle of the muzzle (LP2: one of four spots around it);
//   - the gatling's rate is lp1_tough.cpp's MgRate (per unit, as the machine gun's).
// Nothing is written into LP2's tables beyond one call, so LP2's stages and enemies keep LP2's values with nothing to put
// back. Enemies' guns (LP1's third row per gun) have their own part and switch: see "EnemyGuns" below.
// [LP1Test] GunsLp1=1 (0 = LP2's guns). Door `mission guns [on|off] | log on|off | shots [since N] | vsfire <bits> | kick lp1|lp2|none | enemy on|off`.
#include "../lpc.h"
#include "../door/json.h"
#include "mission.h"
#include "lp1_guns.h"
#include <cmath>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

using door::Json;

namespace {
using u8 = unsigned char;
template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
template <class T> bool Wr(void* p, T v) {
    __try { *(T*)p = v; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

constexpr DWORD kMg = 0x04300000, kSg = 0x04310000, kGat = 0x04410000;   // unit type ids (+0x1C): uWp30 / uWp31 / uWp41
constexpr DWORD kRifle = 0x04320000, kRocket = 0x04330000;   // uWp32 / uWp33
constexpr int kRow = 0x2184, kRowSize = 0x54, kSide = 0xCD0;             // uWeapon: parameter row in use; control status
constexpr uintptr_t kShellRows = 0x018946E8;                             // uShell00 shot rows, 0x58 each
constexpr int kShellRowSize = 0x58, kShellRowPtr = 0xD54;

struct Gun { DWORD type; float range; WORD area, areaMove; };
constexpr Gun kGuns[] = {
    // LP1 uWp01 0x00CAF678 has 80 while walking, but LP2's walk already moves the aim (sideways sd 0.48 deg without any of
    // this); 80 on top gave 1.1, real LP1 has 0.66 (LP1b, 19 shots). 40 = LP1's spread, not its number.
    {kMg, 3800.f, 0, 40},
    {kSg, 1600.f, 0, 40},     // LP1 uWp05 0x00CAFDD8
    {kGat, 10000.f, 0, 80},   // LP1 uWp41 0x00CB0748
    {kRifle, 20000.f, 0, 10}, // LP1 uWp02 0x00CAF850 (LP2 400 m)
};
bool g_on = true, g_hooked;
bool g_enemy = true;   // [LP1Test] EnemyGunsLp1
volatile bool g_stage;
double g_now;   // mission time of the last frame (shot log)
long g_dirs, g_pellets;

const Gun* GunOf(const u8* w) {
    if (!g_on || !g_stage || !w) return nullptr;
    DWORD ty = 0; u8 cs = 0;
    if (!Rd(w + 0x1C, &ty) || !Rd(w + kSide, &cs) || cs == 3) return nullptr;
    for (auto& g : kGuns) if (g.type == ty) return &g;
    return nullptr;
}

using Range_t = float(__fastcall*)(u8* w, void* edx);
Range_t oRange;
float __fastcall hkRange(u8* w, void* edx) {
    const float r = oRange(w, edx);
    if (r <= 0.f) return r;   // no row yet
    const Gun* g = GunOf(w);
    return g ? g->range : r;
}

// the last shotgun shot: where its middle pellet goes (the others are +-200 cm around that point)
thread_local float t_sgMid[3];
thread_local bool t_sg;
// the gatling's: LP2 starts each bullet at one of four spots around the muzzle, up to ~35 cm off (+-0.2 deg toward the aim
// point), LP1's come out of the middle (standing: 0.02 deg over 15 shots)
thread_local float t_gatFrom[4];
thread_local bool t_gat;

using Dir_t = float*(__fastcall*)(u8* w, void* edx, float* out, float* from, void* target, int jnt, int a5, char scatter);
Dir_t oDir;
float* __fastcall hkDir(u8* w, void* edx, float* out, float* from, void* target, int jnt, int a5, char scatter) {
    const Gun* g = GunOf(w);
    u8* row = nullptr;
    DWORD ety = 0;
    t_sg = t_gat = false;
    if (!g && g_enemy && g_stage && Rd(w + 0x1C, &ety) && ety == kSg) {   // an enemy's shotgun: only where its middle pellet goes
        float* e = oDir(w, edx, out, from, target, jnt, a5, scatter);
        if (e) { for (int i = 0; i < 3; i++) t_sgMid[i] = e[i]; t_sg = true; }
        return e;
    }
    if (!g || !Rd(w + kRow, &row) || !row) return oDir(w, edx, out, from, target, jnt, a5, scatter);
    thread_local u8 t_row[kRowSize];
    bool ok = false;
    __try { memcpy(t_row, row, kRowSize); ok = true; } __except (EXCEPTION_EXECUTE_HANDLER) {}
    if (!ok) return oDir(w, edx, out, from, target, jnt, a5, scatter);
    *(WORD*)(t_row + 0x3E) = g->area;       // AccuracyArea
    *(WORD*)(t_row + 0x40) = g->areaMove;   // AccuracyAreaM: added while the holder walks
    float* r = nullptr;
    Wr<u8*>(w + kRow, t_row);
    __try { r = oDir(w, edx, out, from, target, jnt, a5, 1); }
    __finally { Wr<u8*>(w + kRow, row); }
    g_dirs++;
    if (g->type == kSg && r) { for (int i = 0; i < 3; i++) t_sgMid[i] = r[i]; t_sg = true; }
    if (g->type == kGat && from) { for (int i = 0; i < 3; i++) t_gatFrom[i] = from[i]; t_gat = true; }
    return r;
}

struct Shot { float dmg; float at[3]; bool hasAt; unsigned seq; double t; int type; float from[3], to[3], reach, frames, speed; int shrink, blown; float radius; };
std::vector<Shot> g_shots;
unsigned g_seq = 1;
bool g_log;
std::mutex g_lock;

using Setup_t = int(__fastcall*)(u8* sh, void* edx, float* from, float* to, void* owner, void* a4, int type, int a6);
Setup_t oSetup;
u8 g_sgRow[2][kShellRowSize];   // our copies of rows 9 / 10 (offline / online), LP1's numbers in
bool RowIn(u8* live, u8* mine, u8* save) {   // LP1's pellet numbers into the live row; false = nothing written
    __try {
        memcpy(save, live, kShellRowSize);
        memcpy(mine, live, kShellRowSize);   // LP2's damage 8 = LP1's 80 / 10, falloff 0.15: the same
        *(WORD*)(mine + 0x04) = 110;         // ShrinkPoint (stagger): LP1 110, LP2 80
        *(WORD*)(mine + 0x06) = 135;         // BlownPoint (knock-back): LP1 135, LP2 60
        *(float*)(mine + 0x40) = 5.f;        // MoveFrame: LP1 5, LP2 3
        *(float*)(mine + 0x44) = 30.f;       // HitRadius: LP1 30, LP2 45
        *(float*)(mine + 0x48) = 0.f;        // Speed: LP1 0 = the weapon's range in MoveFrame; LP2 1000 a frame = 30 m
        memcpy(live, mine, kShellRowSize);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
void RowOut(u8* live, const u8* save) { __try { memcpy(live, save, kShellRowSize); } __except (EXCEPTION_EXECUTE_HANDLER) {} }
int PelletSetup(u8* sh, float* from, float* to, void* owner, void* a4, int type, int a6, int k) {
    // LP1 spreads the pellets +-400 cm around the middle one, LP2's shotgun +-200: the same point, twice as far out
    float to2[4] = {};
    for (int i = 0; i < 3; i++) to2[i] = t_sgMid[i] + (to[i] - t_sgMid[i]) * 2.f;
    u8* live = (u8*)(kShellRows + (type & 0xFF) * kShellRowSize);
    u8* mine = g_sgRow[k];
    u8 save[kShellRowSize];
    const bool in = RowIn(live, mine, save);   // the set-up copies the hit numbers out of the table: LP1's in it for this call only
    int r = 0;
    __try { r = oSetup(sh, nullptr, from, to2, owner, a4, type, a6); }
    __finally { if (in) RowOut(live, save); }
    u8* p = nullptr;
    if (in && Rd(sh + kShellRowPtr, &p) && p == live) Wr<u8*>(sh + kShellRowPtr, mine);   // for the flight and the hit
    g_pellets++;
    return r;
}
// EnemyGuns 2026-12-24: the guns of enemy soldiers and enemy Vital Suits (control status 3) get LP1's enemy numbers on LP1
// stages. Both games keep three rows per gun (you / online / enemy); read out of LP1's exe (weapon rows + 0x98, shot rows
// 2 / 5 / 9 / 12 of 0x00CB5018) against LP2's own (tuning-values.md names):
//                      damage / 10   stagger    knock-back  time between shots   reach / scatter
//   machine gun        5.5 (LP2 4)   40 (60)    30 (10)     the same             38 m, none standing (LP2 80 m, +-3 m)
//   rifle              35 (30)       350 (350)  200 (20)    18 (120), 6 shots a magazine (2)
//   shotgun, pellet    8 (2.5)       120 (50)   50 (50)     the same             pellets +-4 m at 16 m (+-2 at 30)
//   rocket launcher    the same      the same   the same    90 (180)
//   VS gatling         7 (3.5)       50 (20)    100 (20)    6 (5)                none standing (+-80 cm, muzzle +-80)
//   VS shotgun         18 (13)       the same   the same    the same             the same
//   VS rockets uWp43   300 + 100 (250 + 100), blast 3 m (2.5), start speed 70 (40)
//   VS missiles uWp4E  100 + 40 (100 + 30), blast 2.5 m (2), start speed 70 (10)
// LP1 has no extra damage for a head hit; LP2's enemy rifle has x5, its machine gun x1.2.
// How: the weapon's row pointer +0x2184 goes to our copy of LP2's enemy row with LP1's numbers in (LP2's row itself is never
// written; put back on switching off and on leaving; only the missiles' enemy rows are, for the time on the stage), and the shell's set-up runs with LP1's shot numbers as the shotgun's does.
// [LP1Test] EnemyGunsLp1=1 (0 = LP2's). Door `mission guns enemy on|off|list`.
struct EnemyGun { DWORD type; uintptr_t row; WORD interval, mag, reload; float range; WORD area, areaMove, muzzle; bool yours; };   // 0xFFFF = LP2's stays
constexpr WORD kKeep = 0xFFFF;
constexpr EnemyGun kEnemyGuns[] = {
    {kMg,     0x0187B778, kKeep, kKeep, kKeep, 3800.f,  0, 80, 0},     // LP1 0x00CAF710; its rate comes from lp1_tough.cpp MgRate
    {kSg,     0x01886B68, kKeep, 80,    kKeep, 1600.f,  0, 40, 0},     // 0x00CAFE70: 8 shells (ShotCost 10)
    {kRifle,  0x0187DFB0, 18,    60,    kKeep, 20000.f, 0, 10, 0},     // 0x00CAF8E8: 6 rounds
    {kRocket, 0x01883C70, 90,    kKeep, kKeep, 15000.f, 0, 80, 0},     // 0x00CAFC98
    {kGat,    0x01884C68, 6,     kKeep, 25,    10000.f, 0, 80, 0},     // 0x00CB07E0
    // your own rifle (Guns 2026-12-24): a shot every 18 ticks (LP2 25), 6 rounds in the magazine (3). Switch: GunsLp1
    {kRifle,  0x0187DF08, 18,    60,    40,    20000.f, 0, 10, 0, true},   // 0x00CAF850 offline
    {kRifle,  0x0187DF5C, 18,    60,    40,    20000.f, 0, 10, 0, true},   // LP2's online row, the same numbers (co-op = the campaign)
};
struct EnemyShot { int type; float dmg; WORD shrink, blown; float k, frames, radius, speed; };
constexpr EnemyShot kEnemyShots[] = {
    {2,    5.5f, 40,  30,  0.1f,  8.f, 8.f,  800.f},
    {5,    35.f, 350, 200, 0.f,   8.f, 0.5f, 800.f},
    {11,   8.f,  120, 50,  0.15f, 8.f, 10.f, 800.f},
    {0x1A, 7.f,  50,  100, 0.05f, 8.f, 10.f, 800.f},
    {0x1D, 18.f, 500, 200, 0.2f,  8.f, 20.f, 800.f},    // VS shotgun uWp44 (LP2 13)
    {3,    48.f, 1000, 200, 0.f,  1.f, 0.5f, 0.f},      // your rifle: LP2 75, x10 to a head; LP1's head hits: hkHumanHit below
    {4,    75.f, 500,  200, 0.f,  1.f, 1.f,  0.f},      // the online row (LP2 60, x3)
};
constexpr bool YourShot(int type) { return type == 3 || type == 4; }
constexpr int kNGuns = sizeof(kEnemyGuns) / sizeof(kEnemyGuns[0]), kNShots = sizeof(kEnemyShots) / sizeof(kEnemyShots[0]);
u8* g_enemyMem;   // our rows; never freed: a weapon or a shell in flight may still point here
long g_enemyGuns, g_enemyShots;
u8* EnemyRow(int i) { return g_enemyMem + i * 0x60; }
u8* EnemyShotRow(int i) { return g_enemyMem + 0x400 + i * 0x60; }
void EnemyRows() {   // LP2's rows as they are now, LP1's numbers over them
    if (!g_enemyMem) g_enemyMem = (u8*)VirtualAlloc(nullptr, 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!g_enemyMem) return;
    __try {
        for (int i = 0; i < kNGuns; i++) {
            const EnemyGun& e = kEnemyGuns[i];
            u8* r = EnemyRow(i);
            memcpy(r, (void*)e.row, kRowSize);
            if (e.interval != kKeep) *(WORD*)(r + 0x1A) = e.interval;
            *(float*)(r + 0x1C) = e.range;
            if (e.mag != kKeep) *(WORD*)(r + 0x32) = e.mag;
            if (e.reload != kKeep) *(WORD*)(r + 0x36) = e.reload;
            *(WORD*)(r + 0x3E) = e.area;
            *(WORD*)(r + 0x40) = e.areaMove;
            *(WORD*)(r + 0x52) = e.muzzle;
        }
        for (int i = 0; i < kNShots; i++) {
            const EnemyShot& e = kEnemyShots[i];
            u8* r = EnemyShotRow(i);
            memcpy(r, (void*)(kShellRows + e.type * kShellRowSize), kShellRowSize);
            *(float*)r = e.dmg;
            *(WORD*)(r + 0x04) = e.shrink;
            *(WORD*)(r + 0x06) = e.blown;
            *(float*)(r + 0x2C) = e.k;
            *(float*)(r + 0x30) = 1.f;   // HeadRate
            if (YourShot(e.type)) *(float*)(r + 0x34) = 1.f;   // PartsRate (LP2's rifle 2): LP1 has only the victim's own weak-spot factor
            *(float*)(r + 0x40) = e.frames;
            *(float*)(r + 0x44) = e.radius;
            *(float*)(r + 0x48) = e.speed;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}
// the missiles (uShell40): LP2's enemy rows hold LP1's numbers while an LP1 stage runs, LP2's own come back after it
struct EnemyMissile { uintptr_t row; float dmg; WORD shrink, blown; float radius, speed, accel; };
constexpr EnemyMissile kMissiles[] = {   // LP1 0x00CB7F08, 7F48, 8088, 80C8
    {0x018934B0, 300.f, 5000, 4500, 20.f,  70.f, 2.f},
    {0x01893508, 100.f, 5000, 4000, 300.f, 0.f,  0.f},
    {0x018936C0, 100.f, 5000, 4500, 30.f,  70.f, 1.f},
    {0x01893718, 40.f,  1000, 4000, 250.f, 0.f,  0.f},
};
u8 g_missileWas[4][kShellRowSize];
bool g_missilesIn;
void EnemyMissiles(bool on) {
    if (on == g_missilesIn) return;
    g_missilesIn = on;
    for (int i = 0; i < 4; i++) {
        const EnemyMissile& e = kMissiles[i];
        u8* r = (u8*)e.row;
        __try {
            if (!on) { memcpy(r, g_missileWas[i], kShellRowSize); continue; }
            memcpy(g_missileWas[i], r, kShellRowSize);
            *(float*)r = e.dmg;
            *(WORD*)(r + 0x04) = e.shrink;
            *(WORD*)(r + 0x06) = e.blown;
            *(float*)(r + 0x44) = e.radius;
            *(float*)(r + 0x48) = e.speed;
            *(float*)(r + 0x4C) = e.accel;
        } __except (EXCEPTION_EXECUTE_HANDLER) {}
    }
}
// Single values in LP2's own tables that hold LP1's while an LP1 stage runs (Guns 2026-12-24); LP2's come back after it.
//  - a walking suit's legs (hit row 0 of uVs04 / uVs05 / uVs06): LP1 350 / 300 / 200 (0x00CACD50, CACEB8, CACFF8), LP2 0. The
//    other suits' legs, the ram, the stomp and the landing are the same in both games.
//  - VS missiles uWp4E of an enemy: 105 ticks between shots (LP1 0x00CB1820), LP2's reload takes 135
//  - plasma gun: LP1 600 / 450 every 30 ticks (0x00CB5D58 rows 6 / 7, 0x00CAFFB0), LP2 65 / 45 every 25 and x3 on weak spots
//    of its own (LP1 has only the victim's factor, as for the rifle)
//  - VS laser uWp42 (LP1 0x00CB5658, three levels x you / online / enemy): uncharged 1000 / 900 / 900 (LP2 50 / 50 / 40), full
//    2000 / 1800 / 900 (180 / 150 / 120); the middle level is the same in both. No enemy of Mission 2 has one
struct TableFix { uintptr_t at; int size; float v; bool yours; };   // size 2 = a whole number, 4 = float
constexpr TableFix kFixes[] = {
    {0x0186E140, 4, 35.f, false}, {0x0186DD10, 4, 30.f, false}, {0x01870C30, 4, 20.f, false},
    {0x0187A308 + 0x36, 2, 105.f, false},
    {0x01897340, 4, 60.f, true}, {0x01897340 + 0x34, 4, 1.f, true}, {0x018973A8 + 0x34, 4, 1.f, true},
    {0x01880668 + 0x1A, 2, 30.f, true}, {0x018806BC + 0x1A, 2, 30.f, true},
    {0x01898520, 4, 100.f, true}, {0x01898578, 4, 90.f, true}, {0x018985D0, 4, 90.f, false},
    {0x01898730, 4, 200.f, true}, {0x01898788, 4, 180.f, true}, {0x018987E0, 4, 90.f, false},
};
constexpr int kNFixes = sizeof(kFixes) / sizeof(kFixes[0]);
u8 g_fixWas[kNFixes][4];
bool g_fixIn[2];   // [0] the enemies' (EnemyGunsLp1), [1] yours (GunsLp1)
void TableFixes(bool yours, bool on) {
    if (on == g_fixIn[yours]) return;
    g_fixIn[yours] = on;
    for (int i = 0; i < kNFixes; i++) {
        const TableFix& f = kFixes[i];
        if (f.yours != yours) continue;
        __try {
            if (!on) { memcpy((void*)f.at, g_fixWas[i], f.size); continue; }
            memcpy(g_fixWas[i], (void*)f.at, f.size);
            if (f.size == 2) *(WORD*)f.at = (WORD)f.v; else *(float*)f.at = f.v;
        } __except (EXCEPTION_EXECUTE_HANDLER) {}
    }
}
// a rifle nobody has touched holds LP2's 20 rounds: LP1's has 25, 6 of them in the magazine. Only when its row changes for the
// first time and the count is still the table's: a dropped one keeps the rounds left in it
void RifleRounds(u8* w, const u8* lp2Row) {
    short all = 0, fresh = 0, mag = 0, freshMag = 0;
    if (!Rd(w + 0x20FE, &all) || !Rd(w + 0x20FC, &mag) || !Rd(lp2Row + 0x30, &fresh) || !Rd(lp2Row + 0x32, &freshMag)) return;
    if (mag != freshMag) return;
    if (all == fresh) Wr<short>(w + 0x20FE, all = 250);
    if (all >= 60) Wr<short>(w + 0x20FC, 60);   // LP2 fills its own 3 again when you pick one up; the total stays
}
void EnemyFrame(bool on) {   // every weapon in the world: an enemy's one points at our row (on) or LP2's (off)
    u8* su = nullptr;
    EnemyMissiles(on);
    TableFixes(false, on);
    TableFixes(true, g_stage && g_on);
    if (!g_enemyMem || !Rd((void*)0x018D0CD0, &su) || !su) return;
    for (int line = 0; line < 64; line++) {
        u8* u = nullptr;
        Rd(su + 0x20 + line * 0x18 + 0xC, &u);
        for (int guard = 0; u && guard < 4000; guard++) {
            DWORD ty = 0; u8 cs = 0; u8* row = nullptr;
            if (Rd(u + 0x1C, &ty) && (ty >> 24) == 4) {
                for (int i = 0; i < kNGuns; i++) {
                    if (kEnemyGuns[i].type != ty || !Rd(u + kRow, &row)) continue;
                    const bool side = Rd(u + kSide, &cs);
                    const bool mine = kEnemyGuns[i].yours ? g_stage && g_on && side && cs != 3 : on && side && cs == 3;
                    if (mine && row == (u8*)kEnemyGuns[i].row) {
                        if (kEnemyGuns[i].yours) RifleRounds(u, row);
                        Wr<u8*>(u + kRow, EnemyRow(i));
                        g_enemyGuns++;
                    }
                    if (!mine && row == EnemyRow(i)) Wr<u8*>(u + kRow, (u8*)kEnemyGuns[i].row);
                }
            }
            u8* n = nullptr;
            if (!Rd(u + 0xC, &n) || n == u) break;
            u = n;
        }
    }
}
int EnemySetup(u8* sh, float* from, float* to, void* owner, void* a4, int type, int a6, int i) {
    float to2[4] = {};
    if (kEnemyShots[i].type == 11 && t_sg) {   // pellets: LP1's +-4 m box round the middle one, LP2's is +-2
        for (int n = 0; n < 3; n++) to2[n] = t_sgMid[n] + (to[n] - t_sgMid[n]) * 2.f;
        to = to2;
    }
    u8* live = (u8*)(kShellRows + kEnemyShots[i].type * kShellRowSize);
    u8 save[kShellRowSize];
    bool in = false;
    __try { memcpy(save, live, kShellRowSize); memcpy(live, EnemyShotRow(i), kShellRowSize); in = true; } __except (EXCEPTION_EXECUTE_HANDLER) {}
    int r = 0;
    __try { r = oSetup(sh, nullptr, from, to, owner, a4, type, a6); }
    __finally { if (in) RowOut(live, save); }
    u8* p = nullptr;
    if (in && Rd(sh + kShellRowPtr, &p) && p == live) Wr<u8*>(sh + kShellRowPtr, EnemyShotRow(i));   // for the flight and the hit
    g_enemyShots++;
    return r;
}
int EnemyShotOf(int ty) {
    if ((YourShot(ty) ? g_on : g_enemy) && g_stage && g_enemyMem) for (int i = 0; i < kNShots; i++) if (kEnemyShots[i].type == ty) return i;
    return -1;
}
int __fastcall hkSetup(u8* sh, void* edx, float* from, float* to, void* owner, void* a4, int type, int a6) {
    const int ty = type & 0xFF, k = ty - 9;
    if (g_on && g_stage && t_gat && (ty == 0x18 || ty == 0x19)) { from = t_gatFrom; t_gat = false; }
    const int en = EnemyShotOf(ty);
    const int r = en >= 0 ? EnemySetup(sh, from, to, owner, a4, type, a6, en)
                : g_on && g_stage && t_sg && (k == 0 || k == 1) ? PelletSetup(sh, from, to, owner, a4, type, a6, k)
                                                                : oSetup(sh, edx, from, to, owner, a4, type, a6);
    if (g_log && (ty <= 2 || ty == 5 || (ty >= 9 && ty <= 11) || (ty >= 0x18 && ty <= 0x1D))) {
        Shot s{};
        s.type = ty; s.t = g_now;
        for (int i = 0; i < 3; i++) Rd(sh + 0x13E0 + 4 * i, &s.from[i]);
        for (int i = 0; i < 3; i++) Rd(sh + 0x1430 + 4 * i, &s.to[i]);
        Rd(sh + 0x1484, &s.reach); Rd(sh + 0x1454, &s.frames); Rd(sh + 0x141C, &s.speed);
        u8* p = nullptr; WORD a = 0, b = 0;
        if (Rd(sh + kShellRowPtr, &p) && p) { Rd(p + 4, &a); Rd(p + 6, &b); Rd(p + 0x44, &s.radius); Rd(p, &s.dmg); }
        if (u8* me = (u8*)Lp1MissionPlayer()) { s.hasAt = true; for (int i = 0; i < 3; i++) Rd(me + 0x30 + 4 * i, &s.at[i]); }
        s.shrink = a; s.blown = b;
        // LP2: a row with a Speed flies MoveFrame x Speed, whatever the weapon's range
        float sp = 0.f;
        if (p && Rd(p + 0x48, &sp) && sp > 0.f) s.reach = sp * s.frames;
        std::lock_guard<std::mutex> l(g_lock);
        s.seq = g_seq++;
        if (g_shots.size() > 5000) g_shots.erase(g_shots.begin(), g_shots.begin() + 1000);
        g_shots.push_back(s);
    }
    return r;
}

// LP1's head shots (Guns 2026-12-24). uHuman::vfunc_146_damageFilter 0x0083BBF0: a hit with attribute 0x20 (rifle, plasma gun)
// on an enemy soldier's head shape goes to his head part (life 200, both guns do 300 and more); a broken head sets his life
// to 0, whatever it was. Real LP1 (LP1b, s106): 480 of 675 in the body, dead from any hit at 150-159 cm, also with 50000
// life. LP2's port 0x00C6B6F0 only knocks the helmet off and leaves the rest to the shot row's head factor (rifle x10).
long g_headKills;
using HumanHit_t = unsigned(__fastcall*)(u8* hm, void* edx, int shape, float* dmg, u8* attr, u8* att);   // RET 0x10
HumanHit_t oHumanHit;
using HumanLife_t = float(__thiscall*)(u8*);
const HumanLife_t HumanLife = (HumanLife_t)0x009B6F80;   // uCharacterBase::mLife
unsigned __fastcall hkHumanHit(u8* hm, void* edx, int shape, float* dmg, u8* attr, u8* att) {
    DWORD fl = 0; u8 cs = 0, head = 0; float life = 0.f, d = 0.f;
    const bool kill = g_on && g_stage && attr && dmg && Rd(attr + 4, &fl) && (fl & 0x20) && Rd(hm + kSide, &cs) && cs == 3 &&
                      Rd(hm + 0x24DB, &head) && (u8)shape == head && Rd(dmg, &d) && d >= 20.f;
    const unsigned r = oHumanHit(hm, edx, shape, dmg, attr, att);
    if (kill && (r & 0xFF) && Rd(dmg, &d) && d > 0.f) { life = HumanLife(hm); if (life > d) Wr<float>(dmg, life); g_headKills++; }
    return r;
}

// test input (door `mission guns vsfire <bits>`): fire buttons held for you in a Vital Suit, as dev.fire does on foot
// (player record 0x01852080[mPlNo], held +0x3B8, pressed +0x3C0). cThinkPlVs::vfunc_07 0x00942000, RET 8.
DWORD g_vsFire, g_vsFireWas;
using VsThink_t = int(__fastcall*)(u8* think, void* edx, void* ctx, u8* u);
VsThink_t oVsThink;
int __fastcall hkVsThink(u8* think, void* edx, void* ctx, u8* u) {
    const DWORD bits = g_vsFire;
    if ((bits || g_vsFireWas) && u && u == (u8*)Lp1MissionPlayer()) {
        u8 no = 0xFF; u8* rec = nullptr; DWORD v = 0;
        if (bits && Rd(think + 0x84, &no) && no < 16 && Rd((void*)(0x01852080 + no * 4), &rec) && rec) {
            if (Rd(rec + 0x3B8, &v)) Wr<DWORD>(rec + 0x3B8, v | bits);
            if (!g_vsFireWas && Rd(rec + 0x3C0, &v)) Wr<DWORD>(rec + 0x3C0, v | bits);
        }
        g_vsFireWas = bits;
    }
    return oVsThink(think, edx, ctx, u);
}

// Tank 2026-12-23: the camera kick of your own shot on foot (NamesZ5 read LP1's: uWeapon::shotShakeAndVib 0x008476A0 ->
// uCtrlCamera::startBlowBack). LP1: the point you look at moves up by random 0..1 cm (x3 for the shotgun, the rifle and the
// rocket launcher: row byte +0x48) and sideways by random +-0.5 cm, time 4, added on 3 ticks with 1 + 0.75 + 0.5 = 2.25 of it, never taken back. LP2's twin
// applyRecoil 0x00C834B0 -> startRecoil 0x00C77A30 (its only caller) never kicks up by less than 0.6 and scales with the
// row's TargetShake +0x38. LP2 adds the kick by frame time, so its sum depends on the frame rate: scaled to LP1's 2.25.
// Measured on the camera (LP1b, s104, single shots): machine gun 0.19 deg a shot (0.02..0.40), sideways sd 0.11; shotgun 0.70
// (0.06..1.17), sideways sd 0.12. The rifle's and
// launcher's x3 is read in their rows only (0x00CAF850 "Rifle", 0x00CAFC00 "Anti-VS Gun").
// [LP1Test] KickLp1=1 (0 = LP2's). Door `mission guns kick lp1|lp2|none` (none: test only).
int g_kick = 1;
long g_kicks;
thread_local u8* t_kickGun;
using Recoil_t = void(__fastcall*)(u8* w, void* edx);
Recoil_t oRecoil;
void __fastcall hkRecoil(u8* w, void* edx) {
    t_kickGun = w;
    oRecoil(w, edx);
    t_kickGun = nullptr;
}
float Rnd01() {   // our own: the game's random numbers stay as they were
    static DWORD s = 0x2545F491u;
    s ^= s << 13; s ^= s >> 17; s ^= s << 5;
    return (float)(s >> 8) / 16777216.f;
}
using StartRecoil_t = void(__fastcall*)(u8* cam, void* edx, float time, float* kick);
StartRecoil_t oStartRecoil;
void __fastcall hkStartRecoil(u8* cam, void* edx, float time, float* kick) {
    DWORD ty = 0;
    const bool mine = g_kick != 0 && g_on && g_stage && t_kickGun && Rd(t_kickGun + 0x1C, &ty) &&
                      (ty == kMg || ty == kSg || ty == kRifle || ty == kRocket);
    if (!mine) { oStartRecoil(cam, edx, time, kick); return; }
    g_kicks++;
    if (g_kick < 0) return;
    float dt = 0.f, sum = 0.f;
    if (!Rd(cam + 0x14, &dt) || !(dt > 0.05f)) dt = 0.05f;
    if (dt > 1.f) dt = 1.f;
    for (float t = 4.f; t > 1.f; t -= dt) sum += t / 4.f * dt;
    const float k = 2.25f / sum;
    alignas(16) float v[4] = {(Rnd01() - 0.5f) * k, Rnd01() * (ty == kMg ? 1.f : 3.f) * k, 0.f, 0.f};
    oStartRecoil(cam, edx, 4.f, v);
}

void OnLoad(const char* stage) { g_stage = stage && *stage; if (g_stage) EnemyRows(); }
void OnFrame(const char*, double now, float) { g_now = now; EnemyFrame(g_enemy); }
void OnUnload(const char*) { g_stage = false; EnemyFrame(false); g_vsFire = 0; }
const Lp1StageHook kHook = {"guns (Guns1)", nullptr, OnLoad, OnFrame, nullptr, OnUnload};
}  // namespace

bool Lp1GunsOn() { return g_on && g_hooked; }

void Lp1GunsInstall() {
    static bool done;
    if (done) return;
    done = true;
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    g_on = GetPrivateProfileIntW(L"LP1Test", L"GunsLp1", 1, ini.c_str()) != 0;
    g_kick = GetPrivateProfileIntW(L"LP1Test", L"KickLp1", 1, ini.c_str()) != 0;
    g_enemy = GetPrivateProfileIntW(L"LP1Test", L"EnemyGunsLp1", 1, ini.c_str()) != 0;
    Lp1MissionAddHook(&kHook);
    HookCode((void*)0x00C834B0, (void*)hkRecoil, (void**)&oRecoil, "uWeapon::applyRecoil 0x00C834B0 (LP1 camera kick, Tank)");
    HookCode((void*)0x00C77A30, (void*)hkStartRecoil, (void**)&oStartRecoil, "uCtrlCamera::startRecoil 0x00C77A30 (LP1 camera kick, Tank)");
    HookCode((void*)0x00BDAB20, (void*)hkRange, (void**)&oRange, "uWeapon::vfunc_379 0x00BDAB20 (LP1 gun reach, Guns1)");
    HookCode((void*)0x00C81C00, (void*)hkDir, (void**)&oDir, "uWeapon::shotDirection 0x00C81C00 (LP1 gun scatter, Guns1)");
    HookCode((void*)0x00DEE220, (void*)hkSetup, (void**)&oSetup, "uShell00::vfunc_99 0x00DEE220 (LP1 shotgun pellets, Guns1)");
    HookCode((void*)0x00942000, (void*)hkVsThink, (void**)&oVsThink, "cThinkPlVs::vfunc_07 0x00942000 (test input: VS fire, Guns1)");
    HookCode((void*)0x00C6B6F0, (void*)hkHumanHit, (void**)&oHumanHit, "uHuman::vfunc_153_damageFilter 0x00C6B6F0 (LP1 head shots, Guns)");
    g_hooked = oRange && oDir && oSetup;
    Log("lp1 guns: [LP1Test] GunsLp1=%d (machine gun, shotgun, VS gatling as LP1's on LP1 stages)", g_on);
}

namespace door {
Json GunsCommand(const std::vector<std::string>& args) {
    std::lock_guard<std::mutex> l(g_lock);
    const std::string v = args.size() > 1 ? args[1] : "";
    if (v == "on") g_on = true;
    if (v == "off") g_on = false;
    if (v == "vsfire") g_vsFire = args.size() > 2 ? strtoul(args[2].c_str(), nullptr, 0) : 0;
    if (v == "kick" && args.size() > 2) g_kick = args[2] == "none" ? -1 : args[2] == "lp1";
    if (v == "enemy" && args.size() > 2 && args[2] != "list") g_enemy = args[2] == "on";
    if (v == "log") g_log = args.size() > 2 && args[2] == "on";
    Json j = Json::Object();
    j["ok"] = true; j["on"] = g_on; j["hooked"] = g_hooked; j["stage"] = (bool)g_stage; j["log"] = g_log;
    j["dirs"] = (double)g_dirs; j["pellets"] = (double)g_pellets; j["next"] = (double)g_seq;
    j["kick"] = g_kick > 0 ? "lp1" : g_kick < 0 ? "none" : "lp2"; j["kicks"] = (double)g_kicks;
    j["head_kills"] = (double)g_headKills;
    j["enemy"] = g_enemy; j["enemy_guns"] = (double)g_enemyGuns; j["enemy_shots"] = (double)g_enemyShots;
    if (v == "shots") {
        const unsigned since = args.size() > 3 && args[2] == "since" ? (unsigned)strtoul(args[3].c_str(), nullptr, 0) : 0;
        Json a = Json::Array();
        for (auto& s : g_shots) {
            if (s.seq < since) continue;
            Json x = Json::Object(), f = Json::Array(), d = Json::Array();
            for (int i = 0; i < 3; i++) { f.push(s.from[i]); d.push(s.to[i]); }
            x["seq"] = (double)s.seq; x["t"] = s.t; x["type"] = (double)s.type; x["from"] = f; x["dir"] = d; x["reach"] = s.reach;
            x["frames"] = s.frames; x["speed"] = s.speed; x["shrink"] = (double)s.shrink; x["blown"] = (double)s.blown; x["radius"] = s.radius; x["damage"] = s.dmg;
            if (s.hasAt) { Json w = Json::Array(); for (int i = 0; i < 3; i++) w.push(s.at[i]); x["player"] = w; }
            a.push(x);
        }
        j["shots"] = a;
    }
    return j;
}
}  // namespace door
