// LP1's lost-target rule for enemy brains on LP1 stages (Crumble6, 2026-11-30). Notes: notes\engine\ai-and-think.md
// "Lost targets: LP1 drops them, LP2 keeps them (Crumble6)", notes\lp1-rules\squad-ai.md / havok-physics.md.
//
// Both games run the same enemy state machine (think state 0x83 re-pick, 0x84 lost, 0x85 engaged):
//   - engaged (LP1 cThinkEnemy::vfunc_39 0x006FE8D0 = LP2 vfunc_131 0x0098D790): target not seen -> "not seen" flag
//     (LP1 think +0x1C1 = LP2 +0x210), a lost counter against cCharParam's lost limit (500); past it -> state 0x84.
//   - lost (LP1 vfunc_38 0x006FE870 = LP2 vfunc_130 0x0098D730): target gone -> dropTarget; else, unless the unit's
//     +0xBEC / +0xCC0 bit 0x100 is set, LP1 drops the target when it is still not seen (`dropTarget` 0x006FDDB0:
//     state 0x83, target cleared, a wander point) and goes back to 0x85 only when it is seen. LP2 clears the
//     "not seen" flag and goes back to 0x85 every time: the counter starts again and the target is never given up.
// Effect on LP1 stages: every Akrid you passed comes after you across the map (s104 tour: four uAk09s with homes up to
// 190 m away in the warehouse, LP1 none; they bit the drums by the uOm8653 panels, the drums blew up and broke the
// panels, more drums, roof pieces and the uAk0Bs: s104-WC03 / AU06).
// Ours: LP2's vfunc_130 hooked (thiscall (think; unit), RET 4); on an LP1 stage a lost brain whose target is still
// not seen gets LP2's own dropTarget 0x0098C690 (= LP1 0x006FDDB0: state 0x83, mLostTimer 0, unit mpTarget +0x1194 = 0,
// wander point +0x1480). `[LP1Test] Lp1LostTarget=1` (0 = LP2's rule). Door `mission lost` (count, last drops).
#include "../lpc.h"
#include "../door/door_internal.h"
#include "../door/json.h"
#include "../ui/enemy_names.h"
#include "../lp2_locks.h"
#include "mission.h"
#include <mutex>
#include <string>
#include <vector>

using door::Json;

namespace {

typedef unsigned char u8;
constexpr uintptr_t kLost130 = 0x0098D730, kDropTarget = 0x0098C690;
using V130_t = void(__fastcall*)(u8* think, void* edx, u8* unit);
using Drop_t = void(__thiscall*)(u8* think, u8* unit);
V130_t o130;

template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

int g_on = 1;
volatile bool g_stage;
long g_drops, g_kept;
std::mutex g_lock;
struct Drop { double t; std::string cls; float pos[3]; };
std::vector<Drop> g_last;
double g_now;

bool CallDrop(u8* think, u8* unit) {   // no C++ objects here: __try with LP2's lock guard
    Lp2LockSnap snap;
    __try { ((Drop_t)kDropTarget)(think, unit); return true; }
    __except (Lp2LockFault(GetExceptionCode(), snap, "lp1_lost.cpp:drop")) { return false; }
}

void __fastcall hk130(u8* think, void* edx, u8* unit) {
    if (g_on && g_stage && think && unit) {
        u8 notSeen = 0, mode = 0;
        unsigned flags = 0;
        u8* target = nullptr;
        if (Rd(think + 0x210, &notSeen) && Rd(think + 0x220, &mode) && Rd(unit + 0xCC0, &flags) &&
            Rd(unit + 0x1194, &target) && mode == 0x84 && notSeen == 1 && !(flags & 0x100) && target) {
            if (CallDrop(think, unit)) {
                std::lock_guard<std::mutex> l(g_lock);
                g_drops++;
                Drop d{g_now, EnemyClassName(unit), {}};
                Rd(unit + 0x30, &d.pos[0]); Rd(unit + 0x34, &d.pos[1]); Rd(unit + 0x38, &d.pos[2]);
                g_last.push_back(d);
                if (g_last.size() > 40) g_last.erase(g_last.begin());
                return;
            }
        }
        if (mode == 0x84) { std::lock_guard<std::mutex> l(g_lock); g_kept++; }
    }
    o130(think, edx, unit);
}

void OnLoad(const char*) { g_stage = true; }
void OnFrame(const char*, double now, float) { g_now = now; }
void OnUnload(const char*) { g_stage = false; }
const Lp1StageHook kHook = {"lost target", nullptr, OnLoad, OnFrame, nullptr, OnUnload};

}  // namespace

void Lp1LostInstall() {
    static bool done;
    if (done) return;
    done = true;
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    g_on = GetPrivateProfileIntW(L"LP1Test", L"Lp1LostTarget", 1, ini.c_str());
    bool h = HookCode((void*)kLost130, (void*)hk130, (void**)&o130,
                      "cThinkEnemy::vfunc_130 0x0098D730 (LP1: a lost target still unseen is dropped, Crumble6)");
    if (h) Lp1MissionAddHook(&kHook);
    Log("lp1 lost: LP1's lost-target rule %s ([LP1Test] Lp1LostTarget=%d; door 'mission lost')",
        g_on && h ? "on" : "off", g_on);
}

namespace door {
// mission lost [on|off]: drops so far, lost states left to LP2 (target seen again / flagged), the last 40 drops
Json LostCommand(const std::vector<std::string>& args, const std::string&) {
    if (args.size() >= 2 && (Lower(args[1]) == "on" || Lower(args[1]) == "off")) g_on = Lower(args[1]) == "on";
    Json j = Json::Object();
    j["ok"] = true;
    j["on"] = g_on != 0;
    j["stage"] = (bool)g_stage;
    std::lock_guard<std::mutex> l(g_lock);
    j["drops"] = (double)g_drops;
    j["kept"] = (double)g_kept;
    Json a = Json::Array();
    for (auto& d : g_last) {
        Json e = Json::Object();
        e["t"] = d.t;
        e["class"] = d.cls;
        Json p = Json::Array();
        for (int i = 0; i < 3; i++) p.push(Json((double)(int)d.pos[i]));
        e["pos"] = p;
        a.push(e);
    }
    j["last"] = a;
    return j;
}
}  // namespace door
