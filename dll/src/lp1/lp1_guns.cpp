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
// back. LP1's third row per gun (enemies: gatling interval 6, shotgun pellets 120 / 50) is not used: enemies keep LP2's.
// [LP1Test] GunsLp1=1 (0 = LP2's guns). Door `mission guns [on|off] | log on|off | shots [since N] | vsfire <bits> | kick lp1|lp2|none`.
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
};
bool g_on = true, g_hooked;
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
    t_sg = t_gat = false;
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

struct Shot { unsigned seq; double t; int type; float from[3], to[3], reach, frames, speed; int shrink, blown; float radius; };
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
int __fastcall hkSetup(u8* sh, void* edx, float* from, float* to, void* owner, void* a4, int type, int a6) {
    const int ty = type & 0xFF, k = ty - 9;
    if (g_on && g_stage && t_gat && (ty == 0x18 || ty == 0x19)) { from = t_gatFrom; t_gat = false; }
    const int r = g_on && g_stage && t_sg && (k == 0 || k == 1) ? PelletSetup(sh, from, to, owner, a4, type, a6, k)
                                                                : oSetup(sh, edx, from, to, owner, a4, type, a6);
    if (g_log && (ty <= 2 || (ty >= 9 && ty <= 11) || (ty >= 0x18 && ty <= 0x1A))) {
        Shot s{};
        s.type = ty; s.t = g_now;
        for (int i = 0; i < 3; i++) Rd(sh + 0x13E0 + 4 * i, &s.from[i]);
        for (int i = 0; i < 3; i++) Rd(sh + 0x1430 + 4 * i, &s.to[i]);
        Rd(sh + 0x1484, &s.reach); Rd(sh + 0x1454, &s.frames); Rd(sh + 0x141C, &s.speed);
        u8* p = nullptr; WORD a = 0, b = 0;
        if (Rd(sh + kShellRowPtr, &p) && p) { Rd(p + 4, &a); Rd(p + 6, &b); Rd(p + 0x44, &s.radius); }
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

void OnLoad(const char* stage) { g_stage = stage && *stage; }
void OnFrame(const char*, double now, float) { g_now = now; }
void OnUnload(const char*) { g_stage = false; g_vsFire = 0; }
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
    Lp1MissionAddHook(&kHook);
    HookCode((void*)0x00C834B0, (void*)hkRecoil, (void**)&oRecoil, "uWeapon::applyRecoil 0x00C834B0 (LP1 camera kick, Tank)");
    HookCode((void*)0x00C77A30, (void*)hkStartRecoil, (void**)&oStartRecoil, "uCtrlCamera::startRecoil 0x00C77A30 (LP1 camera kick, Tank)");
    HookCode((void*)0x00BDAB20, (void*)hkRange, (void**)&oRange, "uWeapon::vfunc_379 0x00BDAB20 (LP1 gun reach, Guns1)");
    HookCode((void*)0x00C81C00, (void*)hkDir, (void**)&oDir, "uWeapon::shotDirection 0x00C81C00 (LP1 gun scatter, Guns1)");
    HookCode((void*)0x00DEE220, (void*)hkSetup, (void**)&oSetup, "uShell00::vfunc_99 0x00DEE220 (LP1 shotgun pellets, Guns1)");
    HookCode((void*)0x00942000, (void*)hkVsThink, (void**)&oVsThink, "cThinkPlVs::vfunc_07 0x00942000 (test input: VS fire, Guns1)");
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
    if (v == "log") g_log = args.size() > 2 && args[2] == "on";
    Json j = Json::Object();
    j["ok"] = true; j["on"] = g_on; j["hooked"] = g_hooked; j["stage"] = (bool)g_stage; j["log"] = g_log;
    j["dirs"] = (double)g_dirs; j["pellets"] = (double)g_pellets; j["next"] = (double)g_seq;
    j["kick"] = g_kick > 0 ? "lp1" : g_kick < 0 ? "none" : "lp2"; j["kicks"] = (double)g_kicks;
    if (v == "shots") {
        const unsigned since = args.size() > 3 && args[2] == "since" ? (unsigned)strtoul(args[3].c_str(), nullptr, 0) : 0;
        Json a = Json::Array();
        for (auto& s : g_shots) {
            if (s.seq < since) continue;
            Json x = Json::Object(), f = Json::Array(), d = Json::Array();
            for (int i = 0; i < 3; i++) { f.push(s.from[i]); d.push(s.to[i]); }
            x["seq"] = (double)s.seq; x["t"] = s.t; x["type"] = (double)s.type; x["from"] = f; x["dir"] = d; x["reach"] = s.reach;
            x["frames"] = s.frames; x["speed"] = s.speed; x["shrink"] = (double)s.shrink; x["blown"] = (double)s.blown; x["radius"] = s.radius;
            a.push(x);
        }
        j["shots"] = a;
    }
    return j;
}
}  // namespace door
