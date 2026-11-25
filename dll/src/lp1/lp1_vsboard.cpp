// Board 2026-11-25: getting into a VS on LP1 stages as LP1 does it (Chris, 11-24: "the entering VS animation in the first
// mission doesn't work properly"). Real LP1 (game\LP1u, s223's bay uVs00, work\scratch\board\lp1_b / lp1_d):
//   - E next to the VS: the human walks to it (act 0x0002), then human and VS play act 0x0E02 together for 1.8 s (the
//     pilot climbs up the front into the open canopy, the canopy closes); the camera stays the normal follow camera
//     behind the VS the whole time (nothing scripted);
//   - then the VS is yours (act 0x0105, VS camera), and only then does uOm8318 see "your unit is a VS" (and 1/5's hint).
// Ours (LP2's ride, cThink::commandRideVs): the control switches to the VS at once, human and VS play LP2's ride-in
// (mode 0x22 step 1, 2.2 s), and LP2's camera reactions (uCtrlPlayer::cameraReactions 0x008FBAF0) play a camera motion
// for that VS (camera mode 0x0E, from in front of the VS, orbiting round it) and blend back after 3.85 s. The gate and the
// hint fired at the first frame of the ride-in.
// Here, LP1 stages only, [LP1Test] VsBoardLp1=1 (0 = LP2's way):
//   - FUN_00B24360 (thiscall(out cameraMotion, out flag, out byte, human), RET 0x10; its one caller is cameraReactions)
//     answers "no camera motion" for the ride-in: cameraReactions then turns the follow camera behind the VS
//     (turnCameraBehindModel 15 frames), as LP1 keeps it;
//   - Lp1VsRideIn() is true while your VS still plays the ride-in (act mode 0x22): lp1_doors.cpp's vsgate waits for it,
//     so the gate's 1.5 s counts from the moment the VS is yours (LP1: uOm8318 sees it 1.81 s after the climb starts);
//   - Lp1VsSettling() also covers the VS's act 0x0105 after it (1.25 s in both games): LP1 sets 1/5 (the PTX-140 hint
//     page) when that ends (real time, lp1_e: VS yours 58.251, act 0 59.515, 1/5 59.508), so lp1_hints.cpp waits for it.
#include "../lpc.h"
#include "mission.h"
#include "lp1_vsboard.h"
#include <string>

namespace {
typedef unsigned char u8;
template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

int g_on = 1;
int g_rides = 0;
double g_rideAt = -1;

using CamMot_t = void(__fastcall*)(void* self, void* edx, int* motion, char* flag, u8* b, void* human);
CamMot_t oCamMot = nullptr;
void __fastcall hkCamMot(void* self, void* edx, int* motion, char* flag, u8* b, void* human) {
    oCamMot(self, edx, motion, flag, b, human);
    if (!g_on || !Lp1MissionOn() || !motion || !*motion) return;
    int was = *motion;
    *motion = 0;
    if (flag) *flag = 0;
    g_rides++;
    Lp1MissionLog("vs board: LP1 keeps the follow camera behind the VS (LP2's ride-in camera motion %d skipped)", was);
}

// s104's uVs05 (Map, 11-25: "boards but won't move"): LP2's uVs04 / uVs05 / uVsf0 constructors set uVitalSuit +0x2398
// = 1. For such a VS cThinkPlayer::vfunc_161 0x00939940 (thiscall, RET; "the ride-in may finish") answers yes only when
// its mRideWaitType (+0x1794) is 2 or, in co-op, a partner holds a button (think mActObjFlag bit 14 + cPlayer +0x3C4
// & 0x40). Offline that never happens: the think never calls the ride's end (FUN_009026F0 -> VS act (5, 1)), the VS
// stays in act (0x22, 4) and every move request is ignored (W / S / A: 2-4 cm). LP1 has no such wait (real LP1 s104:
// uVs05 is yours 1.8 s after E, like s223's uVs00). On LP1 stages we answer yes for it once the ride-in is in step 1 / 4.
using Think161_t = unsigned(__fastcall*)(void* think, void* edx);
Think161_t oThink161 = nullptr;
int g_waitSkips = 0;
unsigned __fastcall hkThink161(void* think, void* edx) {
    unsigned r = oThink161(think, edx);
    if ((r & 0xFF) || !g_on || !Lp1MissionOn() || !think) return r;
    u8* vs = nullptr;
    unsigned kind = 0;
    u8 wait = 0, rno = 0, mode = 0, step = 0;
    if (!Rd((u8*)think + 0xBC, &vs) || !vs || !Rd(vs + 4, &kind) || ((kind & 7) != 1 && (kind & 7) != 2)) return r;
    if (!Rd(vs + 0x2398, &wait) || !wait || !Rd(vs + 0x18, &rno) || !Rd(vs + 0x19, &mode) || !Rd(vs + 0x1A, &step)) return r;
    if (rno != 1 || mode != 0x22 || (step != 1 && step != 4)) return r;
    if (g_waitSkips++ < 8) Lp1MissionLog("vs board: VS %p (+0x2398 ride wait) ends its ride-in as in LP1 (LP2 waits for a co-op partner)", vs);
    return (r & ~0xFFu) | 1;
}

u8* RideVs(bool settle = false) {   // your VS while it still plays LP2's ride-in (act mode 0x22) [or its 0x0105], else null
    u8* me = (u8*)Lp1MissionPlayer();
    u8 cat = 0;
    unsigned short act = 0;
    if (!me || !Rd(me + 0x1F, &cat) || cat != 2 || !Rd(me + 0xB78, &act)) return nullptr;
    return (act & 0xFF) == 0x22 || (settle && act == 0x0105) ? me : nullptr;
}

void OnLoad(const char*) { g_rideAt = -1; }
void OnFrame(const char*, double now, float) {
    if (!g_on) return;
    bool ride = RideVs() != nullptr;
    if (ride && g_rideAt < 0) g_rideAt = now;
    if (!ride && g_rideAt >= 0) {
        Lp1MissionLog("vs board: the ride-in took %.2f s; the VS is yours now (LP1: 1.8 s, act 0x0E02)", now - g_rideAt);
        g_rideAt = -1;
    }
}
const Lp1StageHook kHook = {"vs board: LP1's VS entry (Board)", nullptr, OnLoad, OnFrame, nullptr, nullptr};
}  // namespace

bool Lp1VsRideIn() { return g_on && Lp1MissionOn() && RideVs() != nullptr; }
bool Lp1VsSettling() { return g_on && Lp1MissionOn() && RideVs(true) != nullptr; }

void Lp1VsBoardInstall() {
    static bool done;
    if (done) return;
    done = true;
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    g_on = GetPrivateProfileIntW(L"LP1Test", L"VsBoardLp1", 1, ini.c_str());
    if (g_on) HookCode((void*)0x00B24360, (void*)hkCamMot, (void**)&oCamMot, "ride-in camera motion 0x00B24360 (LP1 VS entry, Board)");
    if (g_on) HookCode((void*)0x00939940, (void*)hkThink161, (void**)&oThink161, "cThinkPlayer::vfunc_161 0x00939940 (ride-in end without a co-op wait, Board)");
    Lp1MissionAddHook(&kHook);
    Log("lp1 vs board: %s ([LP1Test] VsBoardLp1=%d): LP1 stages keep the follow camera at VS entry; gate / hint after the ride-in", g_on ? "on" : "off", g_on);
}
