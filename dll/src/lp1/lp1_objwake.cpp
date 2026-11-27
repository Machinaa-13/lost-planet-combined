// LP1 makes an ObjSet group's OBJECTS at the group's wake, not at the stage load (Objects, 2026-11-26; parity s223-OB15,
// Play's "two data posts at the group-60 post").
//
// LP1's own s223 ObjSet has two uOm7100 data posts at (13200, 72, -55138): record 25 group 60 (ud 2000,1,1,0: the first
// run, woken by zone s4) and record 30 group 70 (ud 2000,3,3,2: the restart variant, woken only by the load script's
// 14/3 on a restart after 13/10). LP1 creates a group's units when the group wakes, so only one post ever exists (LP1
// `units --class uOm7100`: 3 posts). LP2's scrList_loadObjSet 0x008798F0 calls cObjSetControl::spawnGroup 0x00F84180 for
// all 128 groups at the load: every record becomes a unit at once and groups > 0 sleep (+0xD80 bit 21). For characters
// that is invisible (dormant ones aren't drawn, think or collide), but objects are just there: ours had 4 posts (the
// group-70 one dormant, hidden by lp1_viscull's wake gate and skipped by lp1_postgate, still a unit in the world and in
// every unit list). Not a converter double: the record is LP1's.
//
// Here: LP2's per-kind spawners are hooked by lp1_match.cpp (cdecl, plain RET; Om 0x00F82970, Wp 0x00F82BD0). On an LP1
// stage with the mission runtime on, an object (Om) or pickup (Wp) record of a group > 0 whose LP2 group bit (g_sMain
// mEnemySetFlag +0x14680) isn't set is not made: it is remembered (record, its cObjSetControl slot, the record array
// base) and spawnOm / spawnWp make it in the first mission frame after the group's bit comes on (any wake path: our
// zones, the event interpreter, LP2's own AreaSet), with sGameManager +0x2B0 (group being spawned) set to its group as
// spawnGroup does. Before it is made the record is checked against the same live cObjSetControl (slot, ObjSet data,
// record base) and the area instance (AreaExitCount), so a stale record after an area change is dropped, never used.
// Not deferred: group 0 (made at the load in LP1 too), 42 (s104's roof pieces: lp1_final.cpp makes LP2's load-time units
// wait for 13/1), 127 (dev spawns / never-triggered records), Hm / Vs / Ak (LP2's dormant characters already behave like
// LP1's not-yet-made ones). No LP1 record in any converted ObjSet has a parent link (offline scan, all 37 stages), so
// spawnGroup's parent pass never meets the empty slot a deferred record leaves.
// [LP1Test] ObjWakeSpawn=1 (0 = LP2's way: every object made at the load). Door: lp1_log "objwake: ..." lines.
#include "../lpc.h"
#include "../lp2_locks.h"
#include "mission.h"
#include <cstdio>
#include <mutex>
#include <string>
#include <vector>

bool Lp1BossStageUp();                                     // lp1_boss.cpp: an LP1 stage is up
int Lp1MatchSpawnOriginal(int kind, void* rec, void** unit);   // lp1_match.cpp: LP2's own spawner (no gates)

namespace {

typedef unsigned char u8;
constexpr DWORD kGameManager = 0x018520C0;   // sGameManager*: +0x68 cObjSetControl*[8], +0x2B0 group being spawned
constexpr DWORD kPlanetMain = 0x018D08AC;    // g_sMain: mEnemySetFlag[4] at +0x14680 (bit 0x80000000 >> (g & 31))
constexpr int kKindOm = 3, kKindWp = 4;
constexpr int kRecSize = 0x120;              // Om and Wp records (spawnGroup: index * 0x120)

template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

struct Deferred {
    int kind;
    u8* rec;
    int group;
    int slot;          // sGameManager +0x68 slot of its cObjSetControl
    u8* ctrl;
    u8* data;          // cObjSetControl +4 (the rObjSet's data)
    u8* base;          // data +0x74 (Om) / +0x78 (Wp): the record array
    int index;
    unsigned exits;    // AreaExitCount() when deferred: an entry of an area that has exited since is dropped
};
std::mutex g_l;
std::vector<Deferred> g_def;
int g_on = -1;      // [LP1Test] ObjWakeSpawn (read on first use: lp1_match.cpp asks before our install runs)
long g_deferred = 0, g_made = 0, g_dropped = 0;

bool GroupWoken(int g) {
    u8* pm = nullptr; unsigned w = 0;
    return Rd((void*)kPlanetMain, &pm) && pm && Rd(pm + 0x14680 + (g >> 5) * 4, &w) && (w & (0x80000000u >> (g & 31))) != 0;
}

// which live cObjSetControl owns this record (false = none: don't defer, LP2 makes it as before)
bool Locate(int kind, u8* rec, Deferred* d) {
    u8* gm = nullptr;
    if (!Rd((void*)kGameManager, &gm) || !gm) return false;
    for (int i = 0; i < 8; i++) {
        u8 *ctrl = nullptr, *data = nullptr, *base = nullptr;
        if (!Rd(gm + 0x68 + i * 4, &ctrl) || !ctrl || !Rd(ctrl + 4, &data) || !data) continue;
        if (!Rd(data + (kind == kKindOm ? 0x74 : 0x78), &base) || !base || rec < base) continue;
        uintptr_t off = (uintptr_t)(rec - base);
        if (off % kRecSize || off / kRecSize >= 4096) continue;
        d->slot = i; d->ctrl = ctrl; d->data = data; d->base = base; d->index = (int)(off / kRecSize);
        return true;
    }
    return false;
}
bool StillLive(const Deferred& d) {
    u8 *gm = nullptr, *ctrl = nullptr, *data = nullptr, *base = nullptr;
    return Rd((void*)kGameManager, &gm) && gm && Rd(gm + 0x68 + d.slot * 4, &ctrl) && ctrl == d.ctrl &&
           Rd(ctrl + 4, &data) && data == d.data && Rd(data + (d.kind == kKindOm ? 0x74 : 0x78), &base) && base == d.base;
}

void* Make(const Deferred& d) {
    u8* gm = nullptr;
    if (!Rd((void*)kGameManager, &gm) || !gm) return nullptr;
    unsigned old = 0;
    Rd(gm + 0x2B0, &old);
    void* unit = nullptr;
    Lp2LockSnap snap;
    __try {
        *(unsigned*)(gm + 0x2B0) = (unsigned)d.group;   // createOm: unit +0x1160 mEnemySetFlagNo, as spawnGroup sets it
        if (!Lp1MatchSpawnOriginal(d.kind, d.rec, &unit)) unit = nullptr;
        *(unsigned*)(gm + 0x2B0) = old;
    } __except (Lp2LockFault(GetExceptionCode(), snap, "lp1_objwake.cpp:Make")) {
        __try { *(unsigned*)(gm + 0x2B0) = old; } __except (EXCEPTION_EXECUTE_HANDLER) {}
        unit = nullptr;
    }
    return unit;
}

void Frame(const char* stage, double, float) {
    std::vector<Deferred> due;
    {
        std::lock_guard<std::mutex> l(g_l);
        for (size_t i = 0; i < g_def.size();) {
            if (g_def[i].exits != AreaExitCount()) { g_def.erase(g_def.begin() + i); g_dropped++; continue; }
            if (GroupWoken(g_def[i].group)) { due.push_back(g_def[i]); g_def.erase(g_def.begin() + i); }
            else i++;
        }
    }
    for (const Deferred& d : due) {
        if (!StillLive(d)) {
            g_dropped++;
            Lp1MissionLog("objwake: %s: %s record %d (group %d) dropped: its ObjSet is gone", stage, d.kind == kKindOm ? "Om" : "Wp",
                          d.index, d.group);
            continue;
        }
        void* u = Make(d);
        if (u) g_made++;
        float x = 0.f, y = 0.f, z = 0.f;
        DWORD type = 0;
        if (u) { Rd((u8*)u + 0x1C, &type); Rd((u8*)u + 0x30, &x); Rd((u8*)u + 0x34, &y); Rd((u8*)u + 0x38, &z); }
        Lp1MissionLog("objwake: %s: group %d woke: %s record %d made at its wake as LP1 does (%s, type %08X at %.0f %.0f %.0f)",
                      stage, d.group, d.kind == kKindOm ? "Om" : "Wp", d.index, u ? "unit made" : "FAILED", (unsigned)type, x, y, z);
    }
}
void Load(const char* stage) {
    std::lock_guard<std::mutex> l(g_l);
    // the area load ran before this: drop what belongs to an ObjSet that's gone (an earlier area), report the rest
    size_t before = g_def.size();
    for (size_t i = 0; i < g_def.size();) {
        if (g_def[i].exits != AreaExitCount() || !StillLive(g_def[i])) g_def.erase(g_def.begin() + i);
        else i++;
    }
    g_dropped += (long)(before - g_def.size());
    if (!g_def.empty()) {
        std::string what;
        for (auto& d : g_def) {
            char b[48];
            snprintf(b, sizeof b, "%s%s %d (group %d)", what.empty() ? "" : ", ", d.kind == kKindOm ? "Om" : "Wp", d.index, d.group);
            what += b;
        }
        Lp1MissionLog("objwake: %s: %d object record(s) of sleeping groups not made at the load (LP1 makes them at the wake): %s",
                      stage, (int)g_def.size(), what.c_str());
    }
}
const Lp1StageHook kHook = {"objwake: LP1 objects made at their group's wake", nullptr, Load, Frame, nullptr, nullptr};

}  // namespace

bool Lp1ObjWakeOn() {
    if (g_on < 0) g_on = GetPrivateProfileIntW(L"LP1Test", L"ObjWakeSpawn", 1, (g_gameDir + L"\\LPC.ini").c_str());
    return g_on > 0;
}

// lp1_match.cpp's spawner hooks (any thread the area load runs on): true = don't make this record now
bool Lp1ObjWakeDefer(int kind, void* recp) {
    if (!Lp1ObjWakeOn() || (kind != kKindOm && kind != kKindWp) || !recp) return false;
    u8* rec = (u8*)recp;
    int group = 0;
    if (!Rd(rec + 0x04, &group) || group <= 0 || group == 42 || group >= 127) return false;
    if (!Lp1MissionOn() || !Lp1BossStageUp() || GroupWoken(group)) return false;
    Deferred d{kind, rec, group};
    if (!Locate(kind, rec, &d)) return false;
    d.exits = AreaExitCount();
    std::lock_guard<std::mutex> l(g_l);
    for (size_t i = 0; i < g_def.size();) {   // a new area instance: the last one's records are gone
        if (g_def[i].exits != d.exits) { g_def.erase(g_def.begin() + i); g_dropped++; }
        else i++;
    }
    for (auto& x : g_def) if (x.rec == rec) return true;   // already waiting (a re-arm made the group again)
    g_def.push_back(d);
    g_deferred++;
    return true;
}

void Lp1ObjWakeInstall() {
    static bool done;
    if (done) return;
    done = true;
    if (Lp1ObjWakeOn()) Lp1MissionAddHook(&kHook);
    Log("lp1 objwake: [LP1Test] ObjWakeSpawn=%d (LP1 objects / pickups of groups > 0 made at the wake)", g_on);
}
