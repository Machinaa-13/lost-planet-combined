// Host side of the seam (split build only): the module functions host files call, forwarded to lpc_game.dll by
// name. Each call is counted (the swap waits for none in flight) and guarded (an exception switches the module off
// and counts as a severe door error); with no module running, each returns a neutral default. Add a line here and
// in module_main.cpp's kSyms when a host file starts calling another module function; the linker names it.
#include "../lpc.h"
#include "../rebuild/rebuild.h"
#include "../feel/feel.h"
#include <deque>
#include <string>

void* ModuleSymForward(const char* name);  // modhost.cpp
void ModuleForwardEnter();
void ModuleForwardLeave();
void ModuleForwardFault(const char* name);

namespace {
struct InFlight {
    InFlight() { ModuleForwardEnter(); }
    ~InFlight() { ModuleForwardLeave(); }
};
}  // namespace

#define FWD(R, DEF, KEY, SIG, CALL)                                   \
    {                                                                 \
        InFlight g_;                                                  \
        auto f = (R(*) SIG)ModuleSymForward(KEY);                     \
        if (!f) return DEF;                                           \
        try { return f CALL; } catch (...) { ModuleForwardFault(KEY); } \
        return DEF;                                                   \
    }
#define FWDV(KEY, SIG, CALL)                                          \
    {                                                                 \
        InFlight g_;                                                  \
        auto f = (void(*) SIG)ModuleSymForward(KEY);                  \
        if (!f) return;                                               \
        try { f CALL; } catch (...) { ModuleForwardFault(KEY); }      \
    }

bool DevPosition(float out[3]) FWD(bool, false, "DevPosition", (float*), (out))
bool DevFly() FWD(bool, false, "DevFly", (), ())
void DevSetFly(bool on) FWDV("DevSetFly", (bool), (on))
int DevSpeedLevel() FWD(int, 0, "DevSpeedLevel", (), ())
void DevSetSpeedLevel(int level) FWDV("DevSetSpeedLevel", (int), (level))
void DevTeleported(const float p[3]) FWDV("DevTeleported", (const float*), (p))
int PartyRead(PartyMember* out, int max) FWD(int, 0, "PartyRead", (PartyMember*, int), (out, max))
float PartyEngageGet() FWD(float, 1.f, "PartyEngageGet", (), ())                 // Squad 2026-11-02: door coop.engage
bool PartyEngageSet(float m) FWD(bool, false, "PartyEngageSet", (float), (m))
int PartyGatherAcross(const float o[3], const float n[3], float back, float halfWidth, float ahead, const char* why)
    FWD(int, 0, "PartyGatherAcross", (const float*, const float*, float, float, float, const char*), (o, n, back, halfWidth, ahead, why))   // Roar4 2026-12-22: lp1_final.cpp, s111 dome hull

bool DevEnabled() {  // Warp's LPC.warp poll asks this every frame: answer from LPC.ini when no module runs
    {
        InFlight g_;
        if (auto f = (bool (*)())ModuleSymForward("DevEnabled")) {
            try { return f(); } catch (...) { ModuleForwardFault("DevEnabled"); }
        }
    }
    static int fromIni = -1;
    if (fromIni < 0) fromIni = GetPrivateProfileIntW(L"Dev", L"Enabled", 0, (g_gameDir + L"\\LPC.ini").c_str()) != 0;
    return fromIni != 0;
}

namespace rb {
void* CameraIfFresh() FWD(void*, nullptr, "rb::CameraIfFresh", (), ())
void* Camera() FWD(void*, nullptr, "rb::Camera", (), ())
void LogCameraState() FWDV("rb::LogCameraState", (), ())
void NoteFrame() FWDV("rb::NoteFrame", (), ())   // Turbo3 2026-12-23

std::vector<SwitchInfo> Switches() {
    std::vector<SwitchInfo> v(256);
    int n = 0;
    {
        InFlight g_;
        if (auto f = (int (*)(SwitchInfo*, int))ModuleSymForward("rb::SwitchList")) {
            try { n = f(v.data(), (int)v.size()); } catch (...) { ModuleForwardFault("rb::SwitchList"); n = 0; }
        }
    }
    v.resize(n < 256 ? n : 256);
    // the names live in the module: copy them, the module may be swapped right after
    static std::deque<std::string> pool;
    static CRITICAL_SECTION lock;
    static bool init = (InitializeCriticalSection(&lock), true);
    (void)init;
    EnterCriticalSection(&lock);
    for (auto& s : v) {
        pool.emplace_back(s.name);
        s.name = pool.back().c_str();
        pool.emplace_back(s.group);
        s.group = pool.back().c_str();
    }
    while (pool.size() > 4096) pool.pop_front();
    LeaveCriticalSection(&lock);
    return v;
}

bool Switch(const char* nameOrGroup, bool use, std::string* before, std::string* why) {
    char b[2048] = "", w[512] = "";
    bool ok = false;
    {
        InFlight g_;
        auto f = (bool (*)(const char*, bool, char*, int, char*, int))ModuleSymForward("rb::SwitchSet");
        if (!f) { *why = "lpc_game.dll is not running"; return false; }
        try { ok = f(nameOrGroup, use, b, sizeof(b), w, sizeof(w)); } catch (...) { ModuleForwardFault("rb::SwitchSet"); }
    }
    *before = b;
    *why = w;
    return ok;
}
}  // namespace rb

namespace feel {
// feel.cpp is in the host (it owns g_set and LoadSettings); its FeelInstall is never called in the split host, the
// module runs its own. These keep the host linking.
void MouseInstall() {}
void VsTurnInstall() {}  // Mods1 2026-12-24
void QuickTurnInstall() {}
void BlurInstall() {}
void SwapMoveInstall() {}
void SprintInstall() {}  // Stride 2026-11-02
void FirstPersonInstall() {}  // Visor 2026-11-05
void DataPostInstall() {}  // Post2 2026-11-06
void HoldMashInstall() {}  // Mods1 2026-12-23
uint64_t HoldMashBrain(uint8_t*, uint8_t*) { return 0; }
void HoldMashBrainEnd(uint64_t) {}
void Lp1CameraInstall() {}  // Optic 2026-11-08
}  // namespace feel
