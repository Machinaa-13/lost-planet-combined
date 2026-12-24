// LP1 door lamps (Hive2, 2026-11-24; parity s223-OB01, WP-K). Data: work\lp1-port\lp1_doorlamps.py.
//
// LP1's uOm8317::update 0x0087CF70 lights the door's warning lamps while a door moves: FUN_0067C1C0(id, 0, 0, door,
// joint 0xFF, synchro bit, ..) with 0x5000161 / 0x5000162 = effect\sl_OM\om831700 group 0 / 1 (synchro bits 2 / 1) and
// 0x5000163 / 0x5000164 = om831701 group 0 / 1 (bits 8 / 4). A synchro effect lives while its bit is set in the door's
// mSynchroFlag. LP2's uOm8317::vfunc_53 0x00D0CE60 is the same code minus the effect (and SE) calls, but it still sets
// the bits (uCharacter mSynchroFlag +0x1120, class_fields.csv). So: every mission frame, for each uOm8317 (vtable
// 0x0156C2A8) and bit, a set bit spawns our converted list (lpc\fx\unit\lamp_<set>_g<group>.efl, elements relative to the
// emitter) at the door (position +0x30, rotation quaternion +0x40 copied to the effect unit each frame, so it rides
// with a rising door), and a bit that stays clear for 3 frames kills it. [LP1Test] DoorLamps=1 (0 = off).
//
// Lock screens (Map223b 2026-12-04, parity s223-WC01): the open state's blue quad over the lock panel's screen. The panel
// is LP1 level geometry, not the door; lp1_doorlamps.py finds each screen in the level mesh and writes
// lpc\<stage>\lockscreens.txt (door record position, the door's open synchro bit, screen centre + yaw, list). While a
// door's bit is set its screens' lists live at the screen (fixed in the world: never follow the door, which rises), killed
// as the lamps are. [LP1Test] LockScreens=1 (0 = off; the converter's LP1FX_LOCKSCREENS=0 puts the quads back as sprites).
#include "../lpc.h"
#include "mission.h"
#include "../lp2_locks.h"   // Hang 2026-11-25: Lp2LockSnap / Lp2LockFault
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace {

typedef unsigned char u8;
using GetResource_t = void*(__fastcall*)(void* self, void* edx, void* dti, const char* path, uint32_t flags);
using Spawn_t = u8*(__thiscall*)(void* mgr, void* efl, const float* pos, const float* rot, uint32_t p4, float loopFrame);
using Kill_t = void(__thiscall*)(u8* unit);
constexpr uintptr_t kGetResource = 0x0049FE10, kResMgr = 0x018D0CCC, kPlanetUnit = 0x018D0CD0;
constexpr uintptr_t kEflGetDTI = 0x0067FA10, kTexGetDTI = 0x00544790, kEanGetDTI = 0x00756080;   // lp1_fx.cpp
constexpr uintptr_t kSpawn = 0x008424A0, kEffectMgr = 0x018DE7F0;
constexpr int kEffectLine = 0x30;
constexpr DWORD kOm8317Vtable = 0x0156C2A8;
constexpr int kSynchro = 0x1120;

struct Lamp { int bit; const char* efl; };
const Lamp kLamps[4] = {{2, "lpc\\fx\\unit\\lamp_om831700_g0"}, {1, "lpc\\fx\\unit\\lamp_om831700_g1"},
                        {8, "lpc\\fx\\unit\\lamp_om831701_g0"}, {4, "lpc\\fx\\unit\\lamp_om831701_g1"}};

template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
int g_on = -1, g_light = 0;
bool g_loaded;
void* g_efl[4];
std::vector<void*> g_res;
// exits: AreaExitCount() at the spawn. Effects (and doors) come back at the same addresses after a stage change, so an
// entry of an earlier area instance is never killed or moved (Crash.md; GreenEye2 2026-11-29).
struct Live { u8* fx = nullptr; int quiet = 0; unsigned exits = AreaExitCount(); };
std::map<std::pair<u8*, int>, Live> g_live;   // (door, lamp index) -> effect unit
int g_spawned, g_failed;

struct Screen { float door[3]; int bit; float pos[3]; float yaw; std::string efl; };
std::vector<Screen> g_screens;            // this stage's lock panel screens (lpc\<stage>\lockscreens.txt)
std::map<std::string, void*> g_screenEfl; // list path -> resource (held for the session, as the lamp lists)
int g_screensOn = 1, g_screenSpawned;
constexpr int kScreenKey = 16;            // g_live key: lamp index 0..3, screens kScreenKey + n

bool FileThere(const std::string& rel, const wchar_t* ext) {
    std::wstring w(rel.begin(), rel.end());
    DWORD a = GetFileAttributesW((g_gameDir + L"\\nativePC\\" + w + ext).c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}
void* DtiFrom(uintptr_t getDti) {   // the getDTI stub is "mov eax, imm32; ret"
    __try { const u8* q = (const u8*)getDti; return q[0] == 0xB8 ? *(void**)(q + 1) : nullptr; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return nullptr; }
}
void* LoadRes(uintptr_t getDti, const std::string& path) {
    const wchar_t* ext = getDti == kTexGetDTI ? L".tex" : getDti == kEanGetDTI ? L".ean" : L".efl";
    if (!FileThere(path, ext)) return nullptr;   // a missing file is fatal to LP2's loader
    void* dti = DtiFrom(getDti);
    void* mgr = nullptr;
    if (!dti || !Rd((void*)kResMgr, &mgr) || !mgr) return nullptr;
    Lp2LockSnap lp2snap63;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try { return ((GetResource_t)kGetResource)(mgr, nullptr, dti, path.c_str(), 1); }
    __except (Lp2LockFault(GetExceptionCode(), lp2snap63, "lp1_doorlamps.cpp:63")) { return nullptr; }
}
void LoadAll() {
    g_loaded = true;
    std::wstring file = g_gameDir + L"\\nativePC\\lpc\\fx\\unit\\lamps_fx.txt";
    int ok = 0, n = 0;
    if (FILE* f = _wfopen(file.c_str(), L"rb")) {   // textures / anims first: the list asks for them cache-only
        char line[512], cls[32], path[300];
        while (fgets(line, sizeof(line), f))
            if (sscanf_s(line, "res %31s %299s", cls, (unsigned)sizeof(cls), path, (unsigned)sizeof(path)) == 2) {
                n++;
                if (void* r = LoadRes(!strcmp(cls, "rTexture") ? kTexGetDTI : kEanGetDTI, path)) { g_res.push_back(r); ok++; }
            }
        fclose(f);
    }
    int lists = 0;
    for (int i = 0; i < 4; i++) if ((g_efl[i] = LoadRes(kEflGetDTI, kLamps[i].efl))) lists++;
    Lp1MissionLog("hive2: LP1 door lamps: %d / 4 effect lists, %d / %d textures + anims (lpc\\fx\\unit\\lamps_fx.txt; "
                  "work\\lp1-port\\lp1_doorlamps.py)", lists, ok, n);
}
bool FxAlive(u8* fx, unsigned exits) {
    u8* su = nullptr;
    u8* e = nullptr;
    if (!fx || exits != AreaExitCount() || !Rd((void*)kPlanetUnit, &su) || !su || !Rd(su + 0x20 + kEffectLine * 0x18 + 0xC, &e)) return false;
    for (int guard = 0; e && guard < 16384; guard++) {
        if (e == fx) return true;
        if (!Rd(e + 0xC, &e)) break;
    }
    return false;
}
void FxKill(u8* fx, unsigned exits) {
    if (!FxAlive(fx, exits)) return;
    Lp2LockSnap lp2snap96;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try { ((Kill_t)(*(void***)fx)[12])(fx); } __except (Lp2LockFault(GetExceptionCode(), lp2snap96, "lp1_doorlamps.cpp:96")) {}
}
void FxFollow(u8* fx, u8* door) {
    __try { memcpy(fx + 0x30, door + 0x30, 12); memcpy(fx + 0x40, door + 0x40, 16); } __except (EXCEPTION_EXECUTE_HANDLER) {}
}
u8* FxSpawn(void* efl, u8* door) {
    void* mgr = nullptr;
    float p[4] = {}, r[4] = {};
    if (!Rd((void*)kEffectMgr, &mgr) || !mgr || !efl || !Rd(door + 0x30, &p[0]) || !Rd(door + 0x34, &p[1]) || !Rd(door + 0x38, &p[2])) return nullptr;
    u8* u = nullptr;
    Lp2LockSnap lp2snap106;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try { u = ((Spawn_t)kSpawn)(mgr, efl, p, r, 0, 0.f); } __except (Lp2LockFault(GetExceptionCode(), lp2snap106, "lp1_doorlamps.cpp:106")) { u = nullptr; }
    if (u) FxFollow(u, door);
    return u;
}

void LoadScreens(const char* stage) {
    g_screens.clear();
    if (g_screensOn <= 0 || !stage || !*stage) return;
    std::string st(stage);
    std::wstring file = g_gameDir + L"\\nativePC\\lpc\\" + std::wstring(st.begin(), st.end()) + L"\\lockscreens.txt";
    FILE* f = _wfopen(file.c_str(), L"rb");
    if (!f) return;
    char line[512], efl[300];
    while (fgets(line, sizeof(line), f)) {
        Screen s{};
        if (sscanf_s(line, "screen %f %f %f %d %f %f %f %f %299s", &s.door[0], &s.door[1], &s.door[2], &s.bit, &s.pos[0],
                     &s.pos[1], &s.pos[2], &s.yaw, efl, (unsigned)sizeof(efl)) == 9) {
            s.efl = efl;
            g_screens.push_back(s);
        }
    }
    fclose(f);
    Lp1MissionLog("map223b: %s: %d lock panel screen(s) (lpc\\%s\\lockscreens.txt; work\\lp1-port\\lp1_doorlamps.py)", stage,
                  (int)g_screens.size(), stage);
}
void* ScreenList(const std::string& path) {
    auto it = g_screenEfl.find(path);
    if (it != g_screenEfl.end()) return it->second;
    if (!g_loaded) LoadAll();   // the lists' textures / anims first (lamps_fx.txt)
    void* r = LoadRes(kEflGetDTI, path);
    g_screenEfl[path] = r;
    if (!r) Lp1MissionLog("map223b: lock screen list %s didn't load", path.c_str());
    return r;
}
void ScreenPlace(u8* fx, const Screen& s) {
    // the list's quad stands upright facing z (its own +0x170 rotation); the unit turns it to the screen's yaw
    const float q[4] = {0.f, sinf(s.yaw * 0.5f), 0.f, cosf(s.yaw * 0.5f)};
    __try { memcpy(fx + 0x30, s.pos, 12); memcpy(fx + 0x40, q, 16); } __except (EXCEPTION_EXECUTE_HANDLER) {}
}
u8* ScreenSpawn(const Screen& s) {
    void* mgr = nullptr;
    void* efl = ScreenList(s.efl);
    float p[4] = {s.pos[0], s.pos[1], s.pos[2], 0.f}, r[4] = {0.f, s.yaw, 0.f, 0.f};   // spawn euler (lp1_fx.cpp's footprints)
    if (!efl || !Rd((void*)kEffectMgr, &mgr) || !mgr) return nullptr;
    u8* u = nullptr;
    Lp2LockSnap lp2snapScr;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try { u = ((Spawn_t)kSpawn)(mgr, efl, p, r, 0, 0.f); } __except (Lp2LockFault(GetExceptionCode(), lp2snapScr, "lp1_doorlamps.cpp:ScreenSpawn")) { u = nullptr; }
    if (u) ScreenPlace(u, s);
    return u;
}
// the screens of this door: its LP1 record position (x / z within 30 cm: a rising LP2 door moves its unit's y)
bool ScreenOfDoor(const Screen& s, u8* door) {
    float p[3];
    if (!Rd(door + 0x30, &p[0]) || !Rd(door + 0x34, &p[1]) || !Rd(door + 0x38, &p[2])) return false;
    float dx = p[0] - s.door[0], dz = p[2] - s.door[2];
    return dx * dx + dz * dz < 30.f * 30.f && p[1] > s.door[1] - 100.f && p[1] < s.door[1] + 700.f;
}

template <class F> void EachDoor(F f) {
    u8* su = nullptr;
    if (!Rd((void*)kPlanetUnit, &su) || !su) return;
    for (int line = 0; line < 48; line++) {
        u8* u = nullptr;
        Rd(su + 0x20 + line * 0x18 + 0xC, &u);
        for (int n = 0; u && n < 8192; n++) {
            DWORD vt = 0, fl = 0;
            if (Rd(u, &vt) && vt == kOm8317Vtable && Rd(u + 4, &fl) && ((fl & 7) == 1 || (fl & 7) == 2)) f(u);
            if (!Rd(u + 0xC, &u)) break;
        }
    }
}

void OnFrame(const char*, double, float) {
    if (g_on <= 0) return;
    bool any = false;
    EachDoor([&](u8* door) {
        any = true;
        DWORD sync = 0;
        if (!Rd(door + kSynchro, &sync)) return;
        if (g_light > 0) {   // see Lp1DoorLampsInstall: the stage light group 0x2000 draws LP2's door panel pale white
            DWORD grp = 0;
            if (Rd(door + 0x14C, &grp) && (grp & 0x2000)) { __try { *(DWORD*)(door + 0x14C) = (grp & ~0x2000u) | 0x10000u; } __except (EXCEPTION_EXECUTE_HANDLER) {} }
        }
        for (int i = 0; i < 4; i++) {
            auto key = std::make_pair(door, i);
            auto it = g_live.find(key);
            bool on = (sync & kLamps[i].bit) != 0;
            if (on) {
                if (!g_loaded) LoadAll();
                if (it == g_live.end() || !FxAlive(it->second.fx, it->second.exits)) {
                    bool fresh = it == g_live.end();   // log a lamp coming on, not its re-spawns (a set ends after ~0.33 s)
                    u8* fx = FxSpawn(g_efl[i], door);
                    if (fx) { g_live[key] = Live{fx, 0, AreaExitCount()}; g_spawned++; if (fresh) Lp1MissionLog("hive2: door %p lamp %s on (synchro bit %d)", door, kLamps[i].efl + 12, kLamps[i].bit); }
                    else if (g_failed++ < 3) Lp1MissionLog("hive2: door %p lamp %s didn't spawn (list %p)", door, kLamps[i].efl + 12, g_efl[i]);
                } else {
                    it->second.quiet = 0;
                    FxFollow(it->second.fx, door);   // alive = this area instance's (FxAlive above)
                }
            } else if (it != g_live.end()) {
                if (++it->second.quiet >= 3) { FxKill(it->second.fx, it->second.exits); g_live.erase(it); Lp1MissionLog("hive2: door %p lamp %s off", door, kLamps[i].efl + 12); }
                else if (FxAlive(it->second.fx, it->second.exits)) FxFollow(it->second.fx, door);
            }
        }
        for (size_t n = 0; n < g_screens.size(); n++) {
            const Screen& s = g_screens[n];
            if (!ScreenOfDoor(s, door)) continue;
            auto key = std::make_pair(door, kScreenKey + (int)n);
            auto it = g_live.find(key);
            if (sync & s.bit) {
                if (it == g_live.end() || !FxAlive(it->second.fx, it->second.exits)) {
                    bool fresh = it == g_live.end();
                    if (u8* fx = ScreenSpawn(s)) {
                        g_live[key] = Live{fx, 0, AreaExitCount()};
                        g_screenSpawned++;
                        if (fresh) Lp1MissionLog("map223b: door %p lock screen %s on at (%.0f %.0f %.0f) (synchro bit %d)", door,
                                                 s.efl.c_str() + 12, s.pos[0], s.pos[1], s.pos[2], s.bit);
                    } else if (g_failed++ < 3) Lp1MissionLog("map223b: door %p lock screen %s didn't spawn", door, s.efl.c_str() + 12);
                } else {
                    it->second.quiet = 0;
                    ScreenPlace(it->second.fx, s);
                }
            } else if (it != g_live.end()) {
                if (++it->second.quiet >= 3) { FxKill(it->second.fx, it->second.exits); g_live.erase(it); Lp1MissionLog("map223b: door %p lock screen %s off", door, s.efl.c_str() + 12); }
            }
        }
    });
    (void)any;
}
void OnLoad(const char* stage) { LoadScreens(stage); }
void OnUnload(const char*) {
    if (g_spawned) Lp1MissionLog("hive2: door lamps: %d effect(s) spawned this stage", g_spawned);   // Map223 2026-12-02: LP1 makes one per door state
    if (g_screenSpawned) Lp1MissionLog("map223b: lock screens: %d effect(s) spawned this stage", g_screenSpawned);
    g_spawned = g_screenSpawned = 0;
    g_screens.clear();
    g_live.clear();   // the area's units (and our effects) are gone with it
}
const Lp1StageHook kHook = {"hive2: LP1 door lamps", nullptr, OnLoad, OnFrame, nullptr, OnUnload};

}  // namespace

void Lp1DoorLampsInstall() {
    static bool done;
    if (done) return;
    done = true;
    g_on = GetPrivateProfileIntW(L"LP1Test", L"DoorLamps", 1, (g_gameDir + L"\\LPC.ini").c_str());
    // Hive2 2026-11-24 (Parity s223-WC01: "door panel drawn pale white"): LP2's uOm8317 doors are lit by the LP1 stage's
    // light group 0x2000 (LP1's hemisphere x 1.5, env_mod.py), which washes their object shader out; LP2's character rig
    // 0x10000 instead, as Kin2's frozen Akrid (lp1_akrid.cpp). [LP1Test] DoorLight=1.
    // Doors1 2026-12-22: default 0. That fit was against a stage light we no longer write (x 1.5); the rig itself was later cut to
    // x 0.3 (lp1_look.txt charlight), which left the doors near black. With LP1's own light values (env_mod.py) the
    // stage group 0x2000 draws them as LP1.
    g_light = GetPrivateProfileIntW(L"LP1Test", L"DoorLight", 0, (g_gameDir + L"\\LPC.ini").c_str());
    g_screensOn = GetPrivateProfileIntW(L"LP1Test", L"LockScreens", 1, (g_gameDir + L"\\LPC.ini").c_str());   // Map223b 2026-12-04
    Lp1MissionAddHook(&kHook);
    Log("lp1 door lamps: %s, lock screens %s ([LP1Test] DoorLamps / LockScreens; lpc\\fx\\unit\\lamp_*.efl, lockscreen_*.efl from "
        "work\\lp1-port\\lp1_doorlamps.py)", g_on > 0 ? "on" : "off", g_screensOn > 0 ? "on" : "off");
}
