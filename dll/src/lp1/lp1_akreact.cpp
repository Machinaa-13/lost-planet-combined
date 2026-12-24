// LP1's Akrid don't react to the Green Eye's 0-damage volumes (Foes, 2026-12-02; MissionDiff s223, lead's item 1).
// Notes: notes\engine\lp1.md "Green Eye's 0-damage volumes and the Akrid (Foes)", shared Foes.md.
//
// The Green Eye's stomp / rear-up knock and its lunge's stagger ring (Tough4) use LP1's data 0x00CA4188 (damage 0,
// target 0x10, lifetime 20 LP1 frames) on an LP2 shell. LP2's Akrid take such a hit as a hit reaction: s223's uAk01
// swarm entered (3, 0) 35 times per tour around the first lunge and 12 more at group 100's stomps (MissionDiff s223,
// LP2e: work\scratch\missiondiff\s223\20261202-165441; with ENEMY HIT REACTIONS = LP2, i.e. no ring, the lunge burst
// went away: -165801). LP1 never puts an Akrid into mode 3 there (2 LP1 references). So, on LP1 stages, while such a
// volume is live, a mode-3 request for an Akrid (type byte 3, not the Green Eye's own host) is dropped. The request
// filter: feel\swapmove.cpp's one hook on uCharacter::vfunc_58 / 59 asks HostSetActVeto (below; in the split build
// through module_shim.cpp / modhost.cpp, so the veto stays in the host across module swaps).
// Humans (you, the squad) still stagger: that is LP1's (3, 0x0B) and Tough4's host rule. [LP1Test] Lp1AkridNoKnock=1.
#include "../lpc.h"
#include "mission.h"
#include <atomic>
#include <cstring>

bool Lp1BossStageUp();   // lp1_boss.cpp

bool Lp1RouteVeto(BYTE* unit, int mode, int step);   // Squad7 2026-12-23: lp1_akai.cpp (route marks)
namespace {

using u8 = uint8_t;
std::atomic<double> g_until{0.0};
int g_on = 1;
volatile LONG g_dropped, g_logged;
constexpr uint32_t kGreenEyeHostType = 0x0320;   // the Green Eye runs on an LP2 uAk20 host

template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

bool Filter(BYTE* unit, int mode, int step, void* caller) {
    if (Lp1RouteVeto(unit, mode, step)) return true;   // Squad7 2026-12-23: a marked-node run LP2's foot step would cancel
    if (g_on <= 0 || (mode & 0xFF) != 3 || !unit) return false;
    double until = g_until.load(std::memory_order_relaxed);
    if (until <= 0.0 || LpcTestNow() > until) return false;
    uint32_t type = 0;
    if (!Rd(unit + 0x1C, &type) || (type >> 24) != 3 || ((type >> 16) & 0xFFFF) == kGreenEyeHostType) return false;
    if (!Lp1BossStageUp()) return false;
    InterlockedIncrement(&g_dropped);
    if (InterlockedIncrement(&g_logged) <= 8) {
        DWORD off = 0;
        const char* sym = SymbolNear((DWORD)(uintptr_t)caller, &off);
        Log("lp1 akreact: Akrid %p (type %04X) hit reaction (3, 0x%02X) dropped: a Green Eye 0-damage volume is live "
            "(LP1's Akrid don't react to it); from %s+0x%lX", unit, (type >> 16) & 0xFFFF, step & 0xFF, sym ? sym : "?", off);
    }
    return true;
}

void OnLoad(const char* stage) {
    g_until.store(0.0);
    Lp1MissionLog("akreact: %s: Akrid hit reactions to Green Eye 0-damage volumes dropped so far %ld", stage, (long)g_dropped);
}
const Lp1StageHook kHook = {"akreact: no Akrid reactions to Green Eye knocks (Foes)", nullptr, OnLoad, nullptr, nullptr, nullptr};

}  // namespace

// lp1_ak10.cpp: a 0-damage knock / stagger volume (LP1 data 0x00CA4188) was spawned; it lives `seconds`
void Lp1AkridKnockVolume(double seconds) {
    double until = LpcTestNow() + seconds;
    double cur = g_until.load();
    while (until > cur && !g_until.compare_exchange_weak(cur, until)) {}
}

long Lp1AkridKnocksDropped() { return g_dropped; }

// swapmove.cpp's action-request hook asks this (any thread): true = drop the request. Other vetoes go here too.
bool HostSetActVeto(BYTE* unit, int mode, int step, void* caller) { return Filter(unit, mode, step, caller); }

void Lp1AkReactInstall() {
    static bool done;
    if (done) return;
    done = true;
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    g_on = GetPrivateProfileIntW(L"LP1Test", L"Lp1AkridNoKnock", 1, ini.c_str());
    Lp1MissionAddHook(&kHook);
    Log("lp1 akreact: [LP1Test] Lp1AkridNoKnock=%d", g_on);
}
