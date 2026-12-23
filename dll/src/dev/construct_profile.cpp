// Construct's runtime profile (Forge9m, 2026-12-22). Header: construct_profile.h (the contract Forge1's Construct mode
// codes against). Notes: notes\construct.md "Profiles (Forge9m)"; engine facts in notes\engine\lp1.md,
// areas-and-loading.md, game-state.md, save.md under "Forge9m, 2026-12-22".
//
// The profile is latched per area instance: ConstructProfileSet() changes Next; Now() takes Next when a campaign area
// has exited since the last latch (AreaExitCount, dev\warp.cpp hkAreaExit) or when an area scene comes up after menus
// (CurrentArea() not aArea_ at the last latch: the first area after the title). Outside areas Now() follows Next.
//
// Where the profile acts (every place checks Now().kind; Off = untouched):
//   LP1 stages (aArea_1_08 + LP1 tables; our mission runtime, src\lp1):
//     EMPTY:   lp1_match.cpp hkSpawn refuses ObjSet records of humans / Akrid / manned VS (and pickups / parked VS
//              unless switched on); group 127 (Construct's own and dev spawns) always passes. No LP1 record has a parent
//              link (lp1_objwake.cpp's offline scan), so a refused record never leaves a hole a child needs.
//              mission.cpp: no zones, radio, data post / boss watch, clear, cut-scene frames, hints, checkpoint move;
//              the stage hooks run except the mission ones (CProfileLp1HookAllowed: events, squad, cut-scenes,
//              objectives, hints, bosses, tutorial scripts ...). lp1_doors.cpp: flag / lift / sink / VS-gate doors
//              open. lp1_teng.cpp: LP1 T-ENG drain held. ui_lp1continue.cpp: no MISSION FAILED screen.
//     MISSION: mission.cpp: every load is a mission start (checkpoint / flags forgotten); the clear and a stage
//              crossing call the end callback instead of the Action Report / the next stage; the Battle Gauge is held
//              (deaths: LP2's respawn in place, then the checkpoint move, no MISSION FAILED screen).
//   LP2 chapters (aArea_<ep>_<ch>):
//     EMPTY:   the chapter's own script is skipped (vtable slot 7 of each campaign aArea_ class -> only
//              aAreaEpisodeBase::vfunc_07 0x0087B8C0, as lp1_area_script.cpp does for 1-08); rAreaSetLayout /
//              rAreaHitLayout come from the dev room's inert files (lp1_redirect.cpp); parked VS / pickups refused at
//              the spawner unless switched on (unlinked records only: LP2 OSFs have cross-file parent links); awake
//              enemies and mission NPCs (side +0xCD0 3 / 2: humans, Akrid, manned VS) leave quietly (LP1's delete request, as
//              mission.cpp Despawn); aEvent switches dropped.
//     both:    clearArea 0x0084DBC0 bits 0 / 1, requestGameOver 0x007F3060 (1 / 0xC), a requestArea 0x0083B7A0 from
//              LP2's own code while in an area, and the scene switches to aCampaignResult / aGameOver are dropped
//              (MISSION: the end callback); the Battle Gauge is held.
//   Progress (both profiles, and while ConstructProgressBlocked()): the LP2 save request 0x008646C0 (from LP2's code,
//   in an area, any mode but 4 = load) and storeChapterBestRank 0x00EC3540 refused; mCampaignProgressNo
//   (sGameManager +0xF4) put back to its value at the area's start; our own writers (LPCStats.ini, LPCUnlocks.ini,
//   [UI] Last*, [LP1Test] Redirect, hints seen) refuse (CProfileNoProgress()).
// Door (dev builds): cprofile set empty|mission|off [pickups] [vs] | status | block on|off | endtest on|off.
#include "../lpc.h"
#include "../lp2_locks.h"
#include "../door/door_internal.h"
#include "../rebuild/rebuild.h"   // rb::CameraIfFresh
#include "construct_profile.h"
#include "warp.h"
#include <intrin.h>
#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <deque>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <vector>

bool Lp1BossStageUp();   // lp1\lp1_boss.cpp: an LP1 stage is up (aArea_1_08 + an LP1 table set)

namespace {

typedef unsigned char u8;

constexpr DWORD kGameManager = 0x018520C0;   // sGameManager*: +0xF4 mCampaignProgressNo, +0x88 rObjSet*[8]
constexpr DWORD kInfoManager = 0x01852238;   // sInfoManager*: +0x1080 Battle Gauge (cInfoGame mGame +0xCA0)
constexpr DWORD kPlanetUnit = 0x018D0CD0;    // sPlanetUnit: move lines
constexpr int kBattleGauge = 0x1080;
constexpr int kRecSize[5] = {0x130, 0x140, 0x120, 0x120, 0x120};
const char* const kKind[5] = {"Hm", "Vs", "Ak", "Om", "Wp"};

template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
u8* Ptr(DWORD a) { u8* p = nullptr; Rd((void*)a, &p); return p; }
bool WrInt(u8* p, int v) { __try { *(int*)p = v; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; } }
bool FromExe(DWORD ret) { return ret >= 0x00400000 && ret < 0x00400000 + kExeSizeOfImage; }
bool StartsWith(const char* s, const char* p) { return s && !strncmp(s, p, strlen(p)); }
bool InArea() { return StartsWith(CurrentArea(), "aArea_"); }   // aEvent cut-scenes keep the area (intro.cpp)

const char* Name(CProfile k) { return k == CProfile::Empty ? "empty" : k == CProfile::Mission ? "mission" : "off"; }

// ---------------------------------------------------------------- the profile and its latch
std::mutex g_lock;
ConstructProfile g_next, g_now;
unsigned g_latchExit = ~0u;
bool g_latchInArea;
unsigned g_instance;                 // +1 per latch inside an area (a new area instance)
std::atomic<bool> g_blocked{false};
ConstructEndFn g_endFn;

ConstructProfile Latch() {   // under g_lock
    const bool inArea = InArea();
    const unsigned ex = AreaExitCount();
    if (!inArea) {   // menus / title / results: follow Next, so the first area after them latches again
        g_now = g_next;
        g_latchInArea = false;
        g_latchExit = ex;
    } else if (ex != g_latchExit || !g_latchInArea) {
        if (g_now.kind != CProfile::Off || g_next.kind != CProfile::Off)
            Log("construct profile: area instance %u (%s, exits %u): %s%s%s", g_instance + 1, CurrentArea(), ex,
                Name(g_next.kind), g_next.pickups ? " +pickups" : "", g_next.vs ? " +vs" : "");
        g_now = g_next;
        g_latchExit = ex;
        g_latchInArea = true;
        g_instance++;
    }
    return g_now;
}

// ---------------------------------------------------------------- counters (status)
std::atomic<long> g_spawnRefused[5], g_swept, g_clears, g_gameOvers, g_areaReqs, g_scenes, g_saves, g_ranks,
    g_progressPutBack, g_gaugeHolds, g_scriptSkips, g_layouts, g_endsSeen, g_endsCalled;
std::mutex g_cntLock;
std::map<std::string, long> g_refusedBy;   // our own writers: "stats", "unlocks", "rank", "ini", "hints" ...
std::deque<std::string> g_endLog;          // last ends ("clear (instance 3, delivered)")
std::deque<std::string> g_endQueue;        // waiting for the game thread
std::set<std::string> g_endsThisInstance;
unsigned g_endsInstance = ~0u;
std::string g_lastEnd;

void EndLog(const std::string& s) {   // under g_cntLock
    g_endLog.push_back(s);
    while (g_endLog.size() > 12) g_endLog.pop_front();
}

// ---------------------------------------------------------------- LP2 hooks: game over, save, best rank
using ReqGameOver_t = void(__fastcall*)(void* gm, void* edx, int bit);                       // 0x007F3060, RET 4
using SaveReq_t = void(__fastcall*)(void* storage, void* edx, int mode, int kind);            // 0x008646C0, RET 8
using StoreRank_t = void(__fastcall*)(void* im, void* edx, int ep, int part, int diff, int rank);   // 0x00EC3540, RET 0x10
ReqGameOver_t oReqGameOver;
SaveReq_t oSaveReq;
StoreRank_t oStoreRank;

void __fastcall hkReqGameOver(void* gm, void* edx, int bit) {
    DWORD caller = (DWORD)(uintptr_t)_ReturnAddress();
    if ((bit == 1 || bit == 0xC) && FromExe(caller) && InArea() && CProfileActive()) {
        g_gameOvers++;
        DWORD off = 0;
        const char* fn = SymbolNear(caller, &off);
        Log("construct profile: requestGameOver(0x%X) from 0x%08X %s+0x%X dropped", bit, (unsigned)caller, fn ? fn : "?", (unsigned)off);
        CProfileEnd(bit == 1 ? "game over" : "clear");
        return;
    }
    oReqGameOver(gm, edx, bit);
}

void __fastcall hkSaveReq(void* storage, void* edx, int mode, int kind) {
    DWORD caller = (DWORD)(uintptr_t)_ReturnAddress();
    const char* sc = CurrentScene();
    bool inGame = InArea() || (sc && (!strcmp(sc, "aCampaignResult") || !strcmp(sc, "aGameOver")));
    if (mode != 4 && FromExe(caller) && inGame && CProfileNoProgress()) {
        g_saves++;
        Log("construct profile: LP2 save request 0x008646C0(%d, %d) from 0x%08X refused (Construct: no progress is saved)", mode, kind, (unsigned)caller);
        return;
    }
    oSaveReq(storage, edx, mode, kind);
}

void __fastcall hkStoreRank(void* im, void* edx, int ep, int part, int diff, int rank) {
    DWORD caller = (DWORD)(uintptr_t)_ReturnAddress();
    if (FromExe(caller) && CProfileNoProgress()) {
        g_ranks++;
        Log("construct profile: storeChapterBestRank(%d, %d, %d, %d) refused", ep + 1, part + 1, diff, rank & 0xFF);
        return;
    }
    oStoreRank(im, edx, ep, part, diff, rank);
}

// ---------------------------------------------------------------- LP2 chapter scripts (EMPTY)
// Every campaign aArea_<ep>_<ch> class (all derive straight from aAreaEpisodeBase) overrides vtable slot 7, the area's
// per-frame update; each ends by calling aAreaEpisodeBase::vfunc_07 0x0087B8C0 (the base: clear / failure sequence,
// schedulers). EMPTY skips the chapter's own part (opening event, timers, scripted partners, chapter FSM steps) and
// runs only the base, as lp1_area_script.cpp does for 1-08 on LP1 stages. Table: work\function-map\dti_vfuncs.csv
// (class vtable, slot 7 target); each entry is checked before it is patched. [Construct] Lp2SkipScript=1.
struct AreaVt { DWORD vtable, update; };
const AreaVt kAreas[] = {
    {0x0137D998, 0x00888AD0},   // aArea_1_00PROLOGUE
    {0x0137D9D4, 0x00888B80},   // aArea_1_01
    {0x0137DA10, 0x00888D30},   // aArea_1_02
    {0x0137DA4C, 0x00888E70},   // aArea_1_03
    {0x0137DA88, 0x00888FD0},   // aArea_1_04
    {0x0137DAC4, 0x00889020},   // aArea_1_05
    {0x0137DB00, 0x00889070},   // aArea_1_06
    {0x0137DB3C, 0x00889280},   // aArea_1_07
    {0x0137DB78, 0x00889360},   // aArea_1_08
    {0x0137DBB4, 0x0088A9F0},   // aArea_1_09
    {0x0137DBF0, 0x00889A30},   // aArea_1_10
    {0x0137DC2C, 0x0088AD20},   // aArea_1_11
    {0x0137DC68, 0x0088AE50},   // aArea_1_12
    {0x0137DCA4, 0x0087D600},   // aArea_1_13
    {0x0137DCE0, 0x00889E20},   // aArea_1_14
    {0x0137DD1C, 0x0088A8D0},   // aArea_1_99EPILOGUE
    {0x0137DD58, 0x0088B2A0},   // aArea_2_00PROLOGUE
    {0x0137DD94, 0x0088B370},   // aArea_2_01
    {0x0137DDD0, 0x0088B440},   // aArea_2_02
    {0x0137DE0C, 0x0087D600},   // aArea_2_03
    {0x0137DE48, 0x0088BD20},   // aArea_2_04
    {0x0137DE84, 0x0087D600},   // aArea_2_05
    {0x0137DEC0, 0x0087D600},   // aArea_2_06
    {0x0137DEFC, 0x0087D600},   // aArea_2_07
    {0x0137DF38, 0x0087D600},   // aArea_2_08
    {0x0137DF74, 0x0087D600},   // aArea_2_09
    {0x0137DFB0, 0x0088B560},   // aArea_2_10
    {0x0137DFEC, 0x0088B840},   // aArea_2_11
    {0x0137E028, 0x0088B920},   // aArea_2_12
    {0x0137E064, 0x0088C090},   // aArea_2_13
    {0x0137E0A0, 0x0088BA00},   // aArea_2_14
    {0x0137E0DC, 0x0087D600},   // aArea_2_15
    {0x0137E118, 0x0087D600},   // aArea_2_16
    {0x0137E154, 0x0087D600},   // aArea_2_17
    {0x0137E190, 0x0088BBE0},   // aArea_2_18
    {0x0137E1CC, 0x0088BC70},   // aArea_2_99EPILOGUE
    {0x0137E208, 0x0088C460},   // aArea_3_00PROLOGUE
    {0x0137E244, 0x0088C5E0},   // aArea_3_01
    {0x0137E280, 0x0088C8E0},   // aArea_3_02
    {0x0137E2BC, 0x0088C9F0},   // aArea_3_03
    {0x0137E2F8, 0x0088CDE0},   // aArea_3_04
    {0x0137E334, 0x0088CC50},   // aArea_3_05
    {0x0137E370, 0x0087D600},   // aArea_3_06
    {0x0137E3AC, 0x0087D600},   // aArea_3_07
    {0x0137E3E8, 0x0088CD30},   // aArea_3_99EPILOGUE
    {0x0137E424, 0x0088D410},   // aArea_4_00PROLOGUE
    {0x0137E460, 0x0088D530},   // aArea_4_01
    {0x0137E49C, 0x0088D730},   // aArea_4_02
    {0x0137E4D8, 0x0088D7B0},   // aArea_4_03
    {0x0137E514, 0x0088D850},   // aArea_4_04
    {0x0137E550, 0x0088D8F0},   // aArea_4_05
    {0x0137E58C, 0x0088DA10},   // aArea_4_06
    {0x0137E5C8, 0x0088E340},   // aArea_4_07
    {0x0137E604, 0x0088DAA0},   // aArea_4_08
    {0x0137E640, 0x0088DCA0},   // aArea_4_09
    {0x0137E67C, 0x0088DE10},   // aArea_4_10
    {0x0137E6B8, 0x0087D600},   // aArea_4_11
    {0x0137E6F4, 0x0088E5D0},   // aArea_4_12
    {0x0137E730, 0x0088DF80},   // aArea_4_13
    {0x0137E76C, 0x0087D600},   // aArea_4_14
    {0x0137E7A8, 0x0087D600},   // aArea_4_15
    {0x0137E7E4, 0x0088E290},   // aArea_4_99EPILOGUE
    {0x0137E820, 0x0088E970},   // aArea_5_00PROLOGUE
    {0x0137E85C, 0x0088EF70},   // aArea_5_01
    {0x0137E898, 0x0088F910},   // aArea_5_02
    {0x0137E8D4, 0x0088FD30},   // aArea_5_03
    {0x0137E910, 0x00890270},   // aArea_5_04
    {0x0137E94C, 0x008908F0},   // aArea_5_05
    {0x0137E988, 0x0088EE30},   // aArea_5_06
    {0x0137E9C4, 0x0088EE60},   // aArea_5_99EPILOGUE
    {0x0137EA00, 0x00891670},   // aArea_6_00PROLOGUE
    {0x0137EA3C, 0x00894650},   // aArea_6_01
    {0x0137EA78, 0x00891810},   // aArea_6_02
    {0x0137EAB4, 0x008918A0},   // aArea_6_03
    {0x0137EAF0, 0x00891920},   // aArea_6_04
    {0x0137EB2C, 0x008919C0},   // aArea_6_05
    {0x0137EB68, 0x008922C0},   // aArea_6_06
    {0x0137EBA4, 0x00892440},   // aArea_6_07
    {0x0137EBE0, 0x0087D600},   // aArea_6_08
    {0x0137EC1C, 0x00892550},   // aArea_6_09
    {0x0137EC58, 0x00892680},   // aArea_6_10
    {0x0137EC94, 0x008928F0},   // aArea_6_11
    {0x0137ECD0, 0x00892AD0},   // aArea_6_12
    {0x0137ED0C, 0x00892BC0},   // aArea_6_13
    {0x0137ED48, 0x00892CF0},   // aArea_6_14
    {0x0137ED84, 0x00892EE0},   // aArea_6_15
    {0x0137EDC0, 0x00893010},   // aArea_6_16
    {0x0137EDFC, 0x00893280},   // aArea_6_17
    {0x0137EE38, 0x00893480},   // aArea_6_18
    {0x0137EE74, 0x00893960},   // aArea_6_19
    {0x0137EEB0, 0x00893C90},   // aArea_6_20
    {0x0137EEEC, 0x00893E40},   // aArea_6_21
    {0x0137EF28, 0x00893F80},   // aArea_6_22
    {0x0137EF64, 0x00894060},   // aArea_6_23
    {0x0137EFA0, 0x00894140},   // aArea_6_24
    {0x0137EFDC, 0x008941E0},   // aArea_6_25
    {0x0137F018, 0x008942C0},   // aArea_6_26
    {0x0137F054, 0x00894440},   // aArea_6_27
    {0x0137F090, 0x00894520},   // aArea_6_28
    {0x0137F0CC, 0x008945B0},   // aArea_6_99EPILOGUE
};
using AreaUpdate_t = void(__fastcall*)(u8* self, void* edx);
const AreaUpdate_t kBaseUpdate = (AreaUpdate_t)0x0087B8C0;
int g_skipScript = 1, g_inertLayouts = 1;
std::atomic<unsigned> g_skipLoggedFor{~0u};

void __fastcall hkAreaUpdate(u8* self, void* edx) {
    DWORD vt = 0;
    Rd(self, &vt);
    AreaUpdate_t orig = nullptr;
    for (const AreaVt& a : kAreas) if (a.vtable == vt) { orig = (AreaUpdate_t)a.update; break; }
    if (!orig) { kBaseUpdate(self, edx); return; }   // can't happen (only patched vtables call here)
    if (g_skipScript > 0 && CProfileEmptyNow()) {
        unsigned inst = 0;
        { std::lock_guard<std::mutex> l(g_lock); inst = g_instance; }
        if (g_skipLoggedFor.exchange(inst) != inst) {
            g_scriptSkips++;
            Log("construct profile: EMPTY: %s's own script skipped (aAreaEpisodeBase::vfunc_07 0x0087B8C0 only)", CurrentArea());
        }
        kBaseUpdate(self, edx);
        return;
    }
    orig(self, edx);
}

int PatchAreaVtables() {
    int n = 0, bad = 0;
    for (const AreaVt& a : kAreas) {
        DWORD* slot = (DWORD*)(a.vtable + 7 * 4);
        DWORD cur = 0;
        if (!Rd(slot, &cur) || cur != a.update) { bad++; continue; }
        DWORD old = 0;
        if (!VirtualProtect(slot, 4, PAGE_READWRITE, &old)) { bad++; continue; }
        *slot = (DWORD)(uintptr_t)&hkAreaUpdate;
        VirtualProtect(slot, 4, old, &old);
        n++;
    }
    Log("construct profile: %d campaign area update(s) routed through the EMPTY script gate (%d not as expected, left alone)", n, bad);
    return n;
}

// ---------------------------------------------------------------- loaded ObjSet records (LP2 parent links)
template <class F> void EachRecord(F f) {   // as dev\spawn.cpp: every used record of every loaded rObjSet (guarded)
    u8* gm = Ptr(kGameManager);
    if (!gm) return;
    for (int i = 0; i < 8; i++) {
        u8* os = Ptr((DWORD)(uintptr_t)(gm + 0x88 + i * 4));
        if (!os) continue;
        u8* base[5] = {};
        for (int k = 0; k < 5; k++) base[k] = Ptr((DWORD)(uintptr_t)(os + 0x68 + k * 4));
        if (!base[0]) continue;
        u8* hdr = base[0] - 0x30;
        DWORD magic = 0;
        if (!Rd(hdr, &magic) || magic != 0x0046534F) continue;   // "OSF\0"
        for (int k = 0; k < 5; k++) {
            unsigned short cnt = 0;
            if (!base[k] || !Rd(hdr + 8 + k * 2, &cnt)) continue;
            for (int r = 0; r < cnt && r < 512; r++) {
                u8* rec = base[k] + r * kRecSize[k];
                int used = 0;
                if (!Rd(rec, &used)) break;
                if (used == -1 || used == -2) continue;
                f(k, rec);
            }
        }
    }
}
// a record with a parent link, or one a loaded record names as its parent (kind + id): LP2's spawnGroup parent pass
// looks those up, so they are never refused (an awake enemy among them leaves through the sweep instead)
bool Linked(int kind, const u8* rec) {
    u8 hasParent = 0;
    int id = 0;
    if (!Rd(rec + 0x20, &hasParent) || hasParent) return true;
    if (!Rd(rec + 0x110, &id)) return true;
    bool named = false;
    EachRecord([&](int, u8* r) {
        u8 en = 0;
        int ok = -1, no = -1;
        if (!named && Rd(r + 0x20, &en) && en && Rd(r + 0x24, &ok) && Rd(r + 0x28, &no) && ok == kind && no == id) named = true;
    });
    return named;
}

// ---------------------------------------------------------------- the game-thread frame
template <class F> void EachUnit(F f) {   // sPlanetUnit move lines, as mission.cpp
    u8* su = Ptr(kPlanetUnit);
    if (!su) return;
    for (int line = 0; line < 48; line++) {
        u8* u = nullptr;
        Rd(su + 0x20 + line * 0x18 + 0xC, &u);
        for (int n = 0; u && n < 8192; n++) {
            f(u, line);
            u8* next = nullptr;
            if (!Rd(u + 0xC, &next)) break;
            u = next;
        }
    }
}
u8* Me() {   // the unit the camera follows
    u8* cam = (u8*)rb::CameraIfFresh();
    u8* m = nullptr;
    if (cam) Rd(cam + 0x200, &m);
    return m;
}
bool QuietLeave(u8* u) {   // LP1's group delete request (mission.cpp QuietDelete): the unit removes itself in its update
    __try {
        *(u8*)(u + 0x1939) = 0;   // uCharacterBase mDeleteUnitRno
        *(u8*)(u + 0x1938) = 1;   // uCharacterBase mIsDeleteUnitReq
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
std::set<u8*> g_sweptUnits;   // this area instance (cleared at the area exit: LiveUnit rule, no stale pointers kept)
void ProfileAreaExit() { g_sweptUnits.clear(); }

// EMPTY on LP2 chapters: awake enemies / mission NPCs of the level leave (dormant ones stay asleep: nothing wakes them)
void Sweep() {
    u8* me = Me();
    std::vector<u8*> go;
    EachUnit([&](u8* u, int line) {
        if (u == me || line == 13 || g_sweptUnits.count(u)) return;
        DWORD fl = 0;
        u8 cat = 0, act = 0, grp = 0, side = 0;
        unsigned short grp2 = 0;
        if (!Rd(u + 4, &fl) || ((fl & 7) != 1 && (fl & 7) != 2)) return;   // alive
        if (!Rd(u + 0x1F, &cat) || cat < 1 || cat > 3 || !Rd(u + 0x18, &act) || act != 1) return;
        if (!Rd(u + 0xCD1, &grp) || grp == 127 || (Rd(u + 0x1160, &grp2) && grp2 == 127)) return;   // ours / dev spawns
        // side +0xCD0 (LP2: 1 player / partner, 2 NPC, 3 enemy, 5 object, 0 an empty VS). Not +0xD86: that is LP1's
        // team byte; in LP2 units it reads 0x30 for everyone (measured 2026-12-22 in 1-3)
        if (!Rd(u + 0xCD0, &side)) return;
        if (side == 2 || side == 3) go.push_back(u);
    });
    int n = 0;
    for (u8* u : go) if (QuietLeave(u)) { g_sweptUnits.insert(u); n++; }
    if (n) {
        g_swept += n;
        Log("construct profile: EMPTY: %d of the level's own unit(s) leave quietly (%ld so far)", n, (long)g_swept);
    }
}

unsigned g_frameInstance = ~0u;
int g_progressBase = -1;   // mCampaignProgressNo at the start of this area instance (while progress is blocked)
int g_gaugeHold;           // LP2 chapters: Battle Gauge held at (0 = take it)

void PutBackProgress(u8* gm, unsigned v) {
    Lp2LockSnap snap;
    __try { ((void(__thiscall*)(void*, unsigned))0x007DDEB0)(gm, v); }   // mCampaignProgressNo setter (as Warp)
    __except (Lp2LockFault(GetExceptionCode(), snap, "construct_profile.cpp:PutBackProgress")) {}
}

}  // namespace

// ================================================================ contract
void ConstructProfileSet(const ConstructProfile& p) {
    std::lock_guard<std::mutex> l(g_lock);
    if (p.kind != g_next.kind || p.pickups != g_next.pickups || p.vs != g_next.vs)
        Log("construct profile: next = %s%s%s (from the next area load)", Name(p.kind), p.pickups ? " +pickups" : "", p.vs ? " +vs" : "");
    g_next = p;
}
ConstructProfile ConstructProfileNow() { std::lock_guard<std::mutex> l(g_lock); return Latch(); }
ConstructProfile ConstructProfileNext() { std::lock_guard<std::mutex> l(g_lock); return g_next; }
void ConstructProfileOnEnd(ConstructEndFn fn) { std::lock_guard<std::mutex> l(g_lock); g_endFn = fn; }
void ConstructProgressBlock(bool on) {
    if (g_blocked.exchange(on) != on) Log("construct profile: campaign progress %s", on ? "BLOCKED (Construct session)" : "unblocked");
}
bool ConstructProgressBlocked() { return g_blocked; }

// ================================================================ gates
bool CProfileActive() { return ConstructProfileNow().kind != CProfile::Off; }
bool CProfileEmptyNow() { return ConstructProfileNow().kind == CProfile::Empty; }
bool CProfileMissionNow() { return ConstructProfileNow().kind == CProfile::Mission; }
// the profile set for the coming load counts too: Warp / the menu write their progress lines before the area loads
bool CProfileNoProgress() { return g_blocked || CProfileActive() || ConstructProfileNext().kind != CProfile::Off; }

void CProfileRefused(const char* what) {
    long n;
    { std::lock_guard<std::mutex> l(g_cntLock); n = ++g_refusedBy[what ? what : "?"]; }
    if (n <= 3 || n % 100 == 0) Log("construct profile: %s not written (Construct: no campaign progress; %ld so far)", what ? what : "?", n);
}

bool CProfileSpawnRefuse(int kind, const void* recp) {
    if (kind < 0 || kind > 4 || !recp) return false;
    ConstructProfile p = ConstructProfileNow();
    if (p.kind != CProfile::Empty) return false;
    const u8* rec = (const u8*)recp;
    int group = 0;
    if (!Rd(rec + 4, &group) || group == 127) return false;   // ours (Construct / dev spawns) and never-triggered records
    bool refuse = false;
    if (kind == 0 || kind == 2) refuse = true;                    // humans, Akrid: the level's enemies / NPCs
    else if (kind == 4) refuse = !p.pickups;                      // weapon pickups
    else if (kind == 1) {                                         // VS: manned = an enemy; parked = the vs switch
        unsigned status = 0;
        u8 ctrl = 0;
        int rider = -1;
        Rd(rec + 0x08, &status);
        Rd(rec + 0x0C, &ctrl);
        Rd(rec + 0x134, &rider);
        bool manned = status != 0 || ctrl != 0 || rider != -1;
        refuse = manned || !p.vs;
    }
    if (!refuse) return false;
    // LP1 stages: no record has a parent link (offline scan, lp1_objwake.cpp). LP2: never a linked record, and humans /
    // Akrid not at all (a parent in an OSF loaded before its child's can't be told apart): the sweep takes them
    if (!Lp1BossStageUp() && (kind == 0 || kind == 2 || Linked(kind, rec))) return false;
    g_spawnRefused[kind]++;
    return true;
}

void CProfileEnd(const char* why) {
    g_endsSeen++;
    std::lock_guard<std::mutex> l(g_cntLock);
    g_endQueue.push_back(why ? why : "?");
    while (g_endQueue.size() > 32) g_endQueue.pop_front();
}

bool CProfileLp1HookAllowed(const char* name) {
    if (!name || !CProfileEmptyNow()) return true;
    // the mission's own hooks (Lp1StageHook::name: "squad" exactly, the rest by prefix); scenery, look, sound, movement,
    // VS and enemy-feel hooks keep running (they also serve Construct's placed units)
    if (!strcmp(name, "squad")) return false;
    static const char* const kMission[] = {
        "events", "s223 extra", "s223 tutorial", "uAk10", "ak09run", "akfix", "squaddrop", "squad aim",
        "leader gestures", "audit", "final", "hints", "objectives", "LP1 cut-scenes", "vs-only rule", "hive boss",
        "greeneye", "voices", "loadout"};
    for (const char* m : kMission)
        if (!strncmp(name, m, strlen(m))) return false;
    return true;
}

bool CProfileGateClearArea(int bit, bool fromExe) {
    if (!fromExe || (bit != 0 && bit != 1) || !InArea() || !CProfileActive()) return false;
    g_clears++;
    CProfileEnd(bit == 0 ? "clear" : "game over");
    return true;
}

bool CProfileGateRequestArea(unsigned episode, unsigned chapter, bool fromExe) {
    const char* sc = CurrentScene();
    if (!fromExe || !(InArea() || (sc && !strcmp(sc, "aEvent"))) || !CProfileActive()) return false;
    g_areaReqs++;
    Log("construct profile: LP2's own requestArea(%u, %u) dropped (Construct stays on this map)", episode, chapter);
    CProfileEnd("area change");
    return true;
}

bool CProfileGateScene(const char* name, bool fromExe) {
    (void)fromExe;   // scene switches always run from LP2's code (requestArea, the area update)
    if (!name || !InArea()) return false;
    bool result = !strcmp(name, "aCampaignResult"), over = !strcmp(name, "aGameOver"), event = !strcmp(name, "aEvent");
    if (!result && !over && !event) return false;
    ConstructProfile p = ConstructProfileNow();
    if (p.kind == CProfile::Off || (event && p.kind != CProfile::Empty)) return false;
    g_scenes++;
    Log("construct profile: scene switch to %s dropped (%s)", name, Name(p.kind));
    if (!event) CProfileEnd(result ? "clear" : "game over");
    return true;
}

const char* CProfileRedirect(const char* cls, const char* path) {
    if (!cls || !path || g_inertLayouts <= 0) return nullptr;
    bool set = !strcmp(cls, "rAreaSetLayout"), hit = !strcmp(cls, "rAreaHitLayout");
    if (!set && !hit) return nullptr;
    if (!_strnicmp(path, "lpc\\", 4) || !InArea() || Lp1BossStageUp() || !CProfileEmptyNow()) return nullptr;   // LP1 stages: the mission prefix's own
    g_layouts++;
    Log("construct profile: EMPTY: %s %s -> the dev room's inert layout", cls, path);
    return set ? "lpc\\dev\\AreaSet_off" : "lpc\\dev\\AreaHit_off";
}

void ConstructProfileFrame() {
    ConstructProfile p = ConstructProfileNow();
    unsigned inst;
    ConstructEndFn fn;
    { std::lock_guard<std::mutex> l(g_lock); inst = g_instance; fn = g_endFn; }
    const bool inArea = InArea();
    if (inst != g_frameInstance && inArea) {   // a new area instance
        g_frameInstance = inst;
        g_progressBase = -1;
        g_gaugeHold = 0;
        std::lock_guard<std::mutex> l(g_cntLock);
        g_endsThisInstance.clear();
        g_endsInstance = inst;
    }
    // the ends, on the game thread: once per reason per area instance
    std::vector<std::string> ends;
    {
        std::lock_guard<std::mutex> l(g_cntLock);
        while (!g_endQueue.empty()) {
            std::string w = g_endQueue.front();
            g_endQueue.pop_front();
            if (!g_endsThisInstance.insert(w).second) continue;
            ends.push_back(w);
            g_lastEnd = w;
            EndLog(w + " (" + Name(p.kind) + ", area instance " + std::to_string(inst) + (p.kind == CProfile::Mission ? ", callback" : ", no callback: not MISSION") + ")");
        }
    }
    for (auto& w : ends) {
        Log("construct profile: level end '%s' (%s)%s", w.c_str(), Name(p.kind), p.kind == CProfile::Mission && fn ? ": end callback" : "");
        if (p.kind == CProfile::Mission) {
            g_endsCalled++;
            if (fn) fn(w.c_str());
        }
    }
    if (!inArea) return;
    // campaign progress: never above its value at the area's start while blocked
    if (CProfileNoProgress()) {
        u8* gm = Ptr(kGameManager);
        unsigned prog = 0;
        if (gm && Rd(gm + 0xF4, &prog)) {
            if (g_progressBase < 0) g_progressBase = (int)prog;
            else if ((int)prog > g_progressBase) {
                PutBackProgress(gm, (unsigned)g_progressBase);
                g_progressPutBack++;
                Log("construct profile: campaign progress %u put back to %d", prog, g_progressBase);
            }
        }
    }
    if (p.kind == CProfile::Off) return;
    // LP2 chapters: the Battle Gauge is held (deaths respawn in place, never MISSION FAILED). LP1 stages: mission.cpp.
    if (!Lp1BossStageUp()) {
        u8* im = Ptr(kInfoManager);
        int gauge = 0;
        if (im && Rd(im + kBattleGauge, &gauge)) {
            if (!g_gaugeHold) g_gaugeHold = gauge < 1500 ? 1500 : gauge;
            if (gauge < g_gaugeHold && WrInt(im + kBattleGauge, g_gaugeHold)) g_gaugeHolds++;
        }
        if (p.kind == CProfile::Empty) Sweep();
    }
}

// ================================================================ door: cprofile ...
// global (door.cpp declares it at its dispatch line)
door::Json CProfileCommand(const std::vector<std::string>& args, const std::string& agent) {
    using door::Json;
    using door::Lower;
    (void)agent;
    auto arg = [&](size_t i) { return i < args.size() ? Lower(args[i]) : std::string(); };
    std::string sub = arg(0);
    auto ok = [] { Json j = Json::Object(); j["ok"] = true; return j; };
    auto err = [](const std::string& e) { Json j = Json::Object(); j["ok"] = false; j["error"] = e; return j; };
    if (sub == "set") {
        ConstructProfile p;
        std::string k = arg(1);
        if (k == "empty") p.kind = CProfile::Empty;
        else if (k == "mission") p.kind = CProfile::Mission;
        else if (k != "off") return err("cprofile set empty|mission|off [pickups] [vs]");
        for (size_t i = 2; i < args.size(); i++) {
            if (arg(i) == "pickups") p.pickups = true;
            else if (arg(i) == "vs") p.vs = true;
            else return err("unknown switch '" + arg(i) + "' (pickups, vs)");
        }
        ConstructProfileSet(p);
        Json j = ok();
        j["next"] = Name(p.kind);
        return j;
    }
    if (sub == "block") {
        std::string v = arg(1);
        if (v != "on" && v != "off") return err("cprofile block on|off");
        ConstructProgressBlock(v == "on");
        Json j = ok();
        j["blocked"] = v == "on";
        return j;
    }
    if (sub == "endtest") {   // a logging end callback (tests; Forge1's Construct registers its own)
        std::string v = arg(1);
        if (v != "on" && v != "off") return err("cprofile endtest on|off");
        ConstructEndFn fn = [](const char* why) { Log("construct profile: endtest callback: '%s'", why); };
        ConstructProfileOnEnd(v == "on" ? fn : nullptr);
        return ok();
    }
    if (sub == "simulate") {   // tests: feed a gate as if LP2's own code had called it (the gate's answer; nothing of LP2 runs)
        std::string w = arg(1);
        bool took;
        if (w == "clear") took = CProfileGateClearArea(0, true);
        else if (w == "gameover") took = CProfileGateClearArea(1, true);
        else if (w == "area") took = CProfileGateRequestArea(1, 2, true);
        else if (w == "results") took = CProfileGateScene("aCampaignResult", true);
        else return err("cprofile simulate clear|gameover|area|results");
        Json j = ok();
        j["intercepted"] = took;
        return j;
    }
    if (sub != "status" && !sub.empty()) return err("cprofile set empty|mission|off [pickups] [vs] | status | block on|off | endtest on|off | simulate clear|gameover|area|results");
    ConstructProfile now = ConstructProfileNow(), next = ConstructProfileNext();
    Json j = ok();
    j["now"] = Name(now.kind);
    j["now_pickups"] = now.pickups;
    j["now_vs"] = now.vs;
    j["next"] = Name(next.kind);
    j["next_pickups"] = next.pickups;
    j["next_vs"] = next.vs;
    j["blocked"] = ConstructProgressBlocked();
    j["no_progress"] = CProfileNoProgress();
    { std::lock_guard<std::mutex> l(g_lock); j["instance"] = (double)g_instance; j["callback"] = g_endFn != nullptr; }
    j["area"] = std::string(CurrentArea() ? CurrentArea() : "");
    j["lp1_stage"] = Lp1BossStageUp();
    Json sr = Json::Object();
    long total = 0;
    for (int k = 0; k < 5; k++) { sr[kKind[k]] = (double)g_spawnRefused[k].load(); total += g_spawnRefused[k]; }
    j["spawns_refused"] = sr;
    j["spawns_refused_total"] = (double)total;
    j["swept"] = (double)g_swept.load();
    j["clears_intercepted"] = (double)g_clears.load();
    j["gameovers_intercepted"] = (double)g_gameOvers.load();
    j["area_requests_intercepted"] = (double)g_areaReqs.load();
    j["scenes_dropped"] = (double)g_scenes.load();
    j["saves_refused"] = (double)g_saves.load();
    j["ranks_refused"] = (double)g_ranks.load();
    j["progress_put_back"] = (double)g_progressPutBack.load();
    j["gauge_holds_lp2"] = (double)g_gaugeHolds.load();
    j["scripts_skipped"] = (double)g_scriptSkips.load();
    j["inert_layouts"] = (double)g_layouts.load();
    j["ends_seen"] = (double)g_endsSeen.load();
    j["ends_called"] = (double)g_endsCalled.load();
    {
        std::lock_guard<std::mutex> l(g_cntLock);
        Json w = Json::Object();
        for (auto& kv : g_refusedBy) w[kv.first] = (double)kv.second;
        j["writers_refused"] = w;
        Json e = Json::Array();
        for (auto& s : g_endLog) e.push(Json(s));
        j["ends"] = e;
        j["last_end"] = g_lastEnd;
    }
    u8* gm = Ptr(kGameManager);
    unsigned prog = 0;
    if (gm && Rd(gm + 0xF4, &prog)) j["campaign_progress"] = (double)prog;
    return j;
}

void ConstructProfileInstall() {
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    g_skipScript = GetPrivateProfileIntW(L"Construct", L"Lp2SkipScript", 1, ini.c_str());
    g_inertLayouts = GetPrivateProfileIntW(L"Construct", L"Lp2InertLayouts", 1, ini.c_str());
    HookCode((void*)0x007F3060, (void*)hkReqGameOver, (void**)&oReqGameOver, "sGameManager::requestGameOver 0x007F3060 (Construct profile)");
    HookCode((void*)0x008646C0, (void*)hkSaveReq, (void**)&oSaveReq, "sPlanetStorage save request 0x008646C0 (Construct: no progress saved)");
    HookCode((void*)0x00EC3540, (void*)hkStoreRank, (void**)&oStoreRank, "storeChapterBestRank 0x00EC3540 (Construct: no progress saved)");
    if (g_skipScript > 0) PatchAreaVtables();
    AreaExitAddHook(&ProfileAreaExit, "construct profile");
    Log("construct profile: installed ([Construct] Lp2SkipScript=%d Lp2InertLayouts=%d); profile off until Construct sets one",
        g_skipScript, g_inertLayouts);
}
