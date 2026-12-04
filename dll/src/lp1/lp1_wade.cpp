// LP1's deep-snow wading for the player (Crumble7, 2026-12-02; parity m01-PF08). Notes: notes\engine\
// units-and-characters.md "Deep-snow wading (Crumble7)".
//
// LP1 (LostPlanetDX10.exe): every uHuman builds its walk / run as a 4-layer directional blend from a table of
// 8 directions x 4 layers (walk uHuman::vfunc_436, run vfunc_437 0x0082FF20). On deep snow (unit +0xB8E bit 3 = Havok
// material 1) and not crouched it reads the deep-snow tables instead (walk 0x00BA0810, run 0x00BA0A10): Wayne wades
// (walk 0x1A..0x1C, 202 cm per 35-frame cycle = 173 cm/s instead of 135; run 0x1D..0x1F, same 378 cm/s, high knees).
// LP2 ported the same functions with its own ids (uHuman::vfunc_429_walkMotions 0x00C423D0 table 0x014D6088,
// vfunc_431_runMotions 0x00C426C0 table 0x014D6408; heavy-weapon tables 0x014D6288 / 0x014D6308 / 0x014D6708) and no
// deep-snow tables. Its tables have LP1's exact layout, so every LP2 id maps 1:1 onto LP1's deep-snow id at the same
// (direction, layer).
//
// Ours: LP1's 30 deep-snow motions (bank 0 + bank 2), retargeted onto LP2's skeleton like the leader's
// (lp1-port\lp1_wademot.py -> lpc\motion\lp1_hm00_wade.lmt), hang on the player's uModel as bank 0xC (LP1 0x0NN /
// 0x2NN = our 0xCNN). Both functions are hooked for the player only. While he stands on LP1 deep snow (lp1_fx's
// snow.bin: material 1 under him) and is not crouched (mStatus 0x200): before LP2's function the layers we replaced
// get LP2's id back (so it sees its own motion and only sets the weights), after it every layer holding a mapped LP2 id
// gets ours: replayed with LP2's own arguments when LP2 just switched it (blend 10, the frame LP2 gave it, mBaseMotSpd),
// else only the number is written back. Off deep snow LP2's function sees our id differ from its table and plays its
// own: LP2's blend back, as in LP1. [LP1Test] DeepSnowWade=1 (0 = off); log lines "wade: ...".
#include "../lpc.h"
#include "../lp2_locks.h"
#include "mission.h"
#include <cstdio>
#include <cstring>
#include <map>
#include <string>

int Lp1FxSnowAt(const float p[3]);   // lp1_fx.cpp: -1 none, 0 snow, 1 deep snow (LP1 Havok material 1)

namespace {
typedef unsigned char u8;
template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
template <class T> bool Wr(void* p, T v) {
    __try { *(T*)p = v; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

constexpr const char* kPath = "lpc\\motion\\lp1_hm00_wade";   // lp1_wademot.py
constexpr int kBank = 0xC;   // 0xD = lp1_vspilot.cpp (VS climb / get-off, same body), 0xE = the leader
constexpr int kBankOff = 0xAD4 + kBank * 4;                     // uModel motion banks +0xAD4[16]
constexpr int kLayer = 0x2A0, kLayerSize = 0x100;               // uModel layers: +4 motion no (u16), +0x18 frame
constexpr int kStatus = 0xCC0, kBaseSpd = 0xD4C;
BYTE* const kDtiMotionList = (BYTE*)0x018E2F00;
BYTE** const kPlanetResource = (BYTE**)0x018D0CCC;

// LP1's deep-snow tables (8 directions x 4 layers; 0x2NN = bank 2): walk 0x00BA0810, run 0x00BA0A10
const unsigned kDeepWalk[32] = {0x1A, 0xF6, 0x2AA, 0x2AC, 0x1A, 0xF6, 0x2AB, 0x2AD, 0x1A, 0xF7, 0x2AA, 0x2AE, 0x1A, 0xF7, 0x2AB, 0x2AF,
                                0x1B, 0xF6, 0x2B0, 0x2AC, 0x1B, 0xF6, 0x2B1, 0x2AD, 0x1C, 0xF7, 0x2B2, 0x2AE, 0x1C, 0xF7, 0x2B3, 0x2AF};
const unsigned kDeepRun[32] = {0x1D, 0xF8, 0x2B4, 0x2B6, 0x1D, 0xF8, 0x2B5, 0x2B7, 0x1D, 0xF9, 0x2B4, 0x2B8, 0x1D, 0xF9, 0x2B5, 0x2B9,
                               0x1E, 0xF8, 0x2BA, 0x2B6, 0x1E, 0xF8, 0x2BB, 0x2B7, 0x1F, 0xF9, 0x2BC, 0x2B8, 0x1F, 0xF9, 0x2BD, 0x2B9};
const uintptr_t kWalkTables[] = {0x014D6088, 0x014D6288, 0x014D6308};   // normal, heavy weapons (not the crouch ones)
const uintptr_t kRunTables[] = {0x014D6408, 0x014D6708};

using Loco_t = void(__fastcall*)(u8* self, void* edx, int arg);    // thiscall (1 arg), RET 4
using Play_t = void(__fastcall*)(u8* self, void* edx, int layer, int motion, float blend, float frame, float speed, int attr);
Loco_t oWalk, oRun;

int g_on = 1;
std::map<unsigned, unsigned> g_mapWalk, g_mapRun;   // LP2 id -> our 0xCNN
volatile u8* g_player;           // written on the game thread (OnFrame)
volatile LONG g_deep;            // the player stands on LP1 deep snow
u8* g_hungOn;                    // the body our bank hangs on
unsigned g_hungExits = ~0u;
bool g_bankOk;
struct Lay { unsigned ours, lp2; };
Lay g_lay[4];
volatile LONG g_plays, g_keeps, g_frames;   // counters (for a debugger / later door use)

unsigned short LayerMotion(u8* u, int i) { unsigned short m = 0; Rd(u + kLayer + i * kLayerSize + 4, &m); return m; }

void Swap(u8* self, int arg, Loco_t orig, const std::map<unsigned, unsigned>& map) {
    bool restored[4] = {};
    for (int i = 0; i < 4; i++)
        if (g_lay[i].ours && LayerMotion(self, i) == g_lay[i].ours) { Wr<unsigned short>(self + kLayer + i * kLayerSize + 4, (unsigned short)g_lay[i].lp2); restored[i] = true; }
    orig(self, nullptr, arg);
    float spd = 1.f;
    Rd(self + kBaseSpd, &spd);
    for (int i = 0; i < 4; i++) {
        unsigned cur = LayerMotion(self, i);
        auto it = map.find(cur);
        if (it == map.end()) { g_lay[i] = {0, 0}; continue; }
        if (restored[i] && cur == g_lay[i].lp2) { Wr<unsigned short>(self + kLayer + i * kLayerSize + 4, (unsigned short)it->second); InterlockedIncrement(&g_keeps); continue; }
        float frame = 0.f;
        Rd(self + kLayer + i * kLayerSize + 0x18, &frame);   // the frame LP2's switch gave this layer
        Lp2LockSnap snap;
        __try { ((Play_t)(*(void***)self)[0x390 / 4])(self, nullptr, i, (int)it->second, 10.f, frame, spd, 0); }
        __except (Lp2LockFault(GetExceptionCode(), snap, "lp1_wade.cpp Play")) { g_lay[i] = {0, 0}; continue; }
        g_lay[i] = {it->second, cur};
        InterlockedIncrement(&g_plays);
    }
}
bool Active(u8* self) {
    if (!g_on || !g_bankOk || self != (u8*)g_player || !g_deep || self != g_hungOn) return false;
    if (g_hungExits != AreaExitCount()) return false;   // another area instance: the pointer may be someone else now
    DWORD st = 0;
    return Rd(self + kStatus, &st) && !(st & 0x200);   // crouched: LP1 keeps its crouch tables
}
void __fastcall hkWalk(u8* self, void* edx, int arg) {
    if (!Active(self)) { if (self == (u8*)g_player) memset(g_lay, 0, sizeof g_lay); oWalk(self, edx, arg); return; }
    InterlockedIncrement(&g_frames);
    Swap(self, arg, oWalk, g_mapWalk);
}
void __fastcall hkRun(u8* self, void* edx, int arg) {
    if (!Active(self)) { if (self == (u8*)g_player) memset(g_lay, 0, sizeof g_lay); oRun(self, edx, arg); return; }
    InterlockedIncrement(&g_frames);
    Swap(self, arg, oRun, g_mapRun);
}

void BuildMap(const uintptr_t* tabs, int n, const unsigned* deep, std::map<unsigned, unsigned>& out, const char* what) {
    int clash = 0;
    for (int t = 0; t < n; t++)
        for (int k = 0; k < 32; k++) {
            unsigned id = 0;
            if (!Rd((void*)(tabs[t] + k * 4), &id) || !id) continue;
            unsigned ours = (kBank << 8) | (deep[k] & 0xFF);
            auto it = out.find(id);
            if (it == out.end()) out[id] = ours;
            else if (it->second != ours) clash++;
        }
    Log("lp1 wade: %s map: %zu LP2 ids -> LP1 deep-snow motions (%d clashes kept first)", what, out.size(), clash);
}

bool NativeFile() {
    std::wstring p = g_gameDir + L"\\nativePC\\" + std::wstring(kPath, kPath + strlen(kPath)) + L".lmt";
    return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES;
}
void HangBank(u8* u) {
    if (u == g_hungOn && g_hungExits == AreaExitCount()) return;
    g_hungOn = u; g_hungExits = AreaExitCount(); g_bankOk = false;
    memset(g_lay, 0, sizeof g_lay);
    void* cur = nullptr;
    if (!Rd(u + kBankOff, &cur)) return;
    if (cur) { Lp1MissionLog("wade: the player's bank 0x%X already holds %p: LP2's walk / run stay", kBank, cur); return; }
    if (!NativeFile()) { Lp1MissionLog("wade: %s.lmt missing (python lp1-port\\lp1_wademot.py --out <copy>\\nativePC\\lpc)", kPath); return; }
    BYTE* r = nullptr;
    Lp2LockSnap snap;
    __try { BYTE* sr = *kPlanetResource; r = sr ? ((BYTE*(__fastcall*)(BYTE*, void*, BYTE*, const char*, uint32_t))0x0049FE10)(sr, nullptr, kDtiMotionList, kPath, 1) : nullptr; }
    __except (Lp2LockFault(GetExceptionCode(), snap, "lp1_wade.cpp getResource")) { r = nullptr; }
    if (!r) { Lp1MissionLog("wade: getResource(%s) failed", kPath); return; }
    Wr<void*>(u + kBankOff, r);   // one reference per body: its uModel releases its banks when it goes
    g_bankOk = true;
    Lp1MissionLog("wade: LP1's deep-snow walk / run on the player %p as bank 0x%X (%p)", u, kBank, r);
}

LONG g_lastDeep = -1;
void OnLoad(const char*) { g_player = nullptr; g_deep = 0; g_hungOn = nullptr; g_bankOk = false; g_lastDeep = -1; memset(g_lay, 0, sizeof g_lay); }
void OnUnload(const char*) { OnLoad(nullptr); }
// Warp2 2026-12-03: the player / bank body pointers go when an area exits, BEFORE LP2 frees the old area's units
// (OnLoad / OnUnload run only after the next stage's load: crash_warploop's sweep found g_hungOn / g_player pointing at
// the freed uHm22). The next OnFrame hangs the bank on the new body again (HangBank: g_hungOn != the new player).
void AreaExit() { OnLoad(nullptr); }
void OnFrame(const char*, double, float) {
    if (!g_on) return;
    u8* p = (u8*)Lp1MissionPlayer();
    DWORD type = 0;
    if (!p || !Rd(p + 0x1C, &type) || (type >> 24) != 0x01) { g_player = nullptr; g_deep = 0; return; }   // a human (not in a VS)
    HangBank(p);
    float pos[3];
    LONG deep = 0;
    if (Rd(p + 0x30, &pos[0]) && Rd(p + 0x34, &pos[1]) && Rd(p + 0x38, &pos[2])) deep = Lp1FxSnowAt(pos) == 1;
    g_player = p;
    g_deep = deep;
    if (deep != g_lastDeep) { g_lastDeep = deep; Lp1MissionLog("wade: player %s deep snow", deep ? "on" : "off"); }
}
const Lp1StageHook kHook = {"wade: LP1 deep-snow walk / run (player)", nullptr, OnLoad, OnFrame, nullptr, OnUnload};
}  // namespace

void Lp1WadeInstall() {
    static bool done;
    if (done) return;
    done = true;
    g_on = GetPrivateProfileIntW(L"LP1Test", L"DeepSnowWade", 1, (g_gameDir + L"\\LPC.ini").c_str());
    if (!g_on) { Log("lp1 wade: off ([LP1Test] DeepSnowWade=0)"); return; }
    BuildMap(kWalkTables, 3, kDeepWalk, g_mapWalk, "walk");
    BuildMap(kRunTables, 2, kDeepRun, g_mapRun, "run");
    bool a = HookCode((void*)0x00C423D0, (void*)hkWalk, (void**)&oWalk, "uHuman::vfunc_429_walkMotions 0x00C423D0 (LP1 deep-snow wading, Crumble7)");
    bool b = HookCode((void*)0x00C426C0, (void*)hkRun, (void**)&oRun, "uHuman::vfunc_431_runMotions 0x00C426C0 (LP1 deep-snow wading, Crumble7)");
    Lp1MissionAddHook(&kHook);
    AreaExitAddHook(&AreaExit, "lp1_wade");   // Warp2 2026-12-03
    Log("lp1 wade: %s ([LP1Test] DeepSnowWade=1; %s.lmt as the player's bank 0x%X)", a && b ? "on" : "NOT HOOKED", kPath, kBank);
}
