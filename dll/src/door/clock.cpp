// Dev door: time control (Clock, 2026-11-06). notes\door.md "Time control (Clock, 2026-11-06)",
// notes\engine\game-state.md "Frame timer, pause and time scale (Clock)".
//
//   time pause [all]      freeze the game simulation; rendering, the door, shot / shot burst and reads keep going.
//                         The two camera units (uCtrlCamera, uPlanetCamera) still run with delta time 0, so the
//                         free camera can move and `read player` stays available; `all` freezes them too.
//   time resume
//   time step [N] [dt]    while paused: run exactly N game updates (default 1), then pause again; answers after they
//                         ran. dt = time units per update (1.0 = 1/29.97 s); default = the real frame's delta x scale.
//   time scale <x>        0.05..8: game time runs x times as fast (sMain mDeltaTime after the frame timer)
//   time uncap on|off     no frame limiter (sMain mMaxFps forced to 10000 before the timer) and no vsync
//                         (sRender PresentInterval +0x418FEC = 0)
//   read time             paused, scale, uncapped, updates, frames, render fps, ...
//
// How the freeze works (game code, notes\engine\game-state.md): every frame sPlanetMain::vfunc_06 (0x00854720) runs
// sMain::vfunc_06 (0x0045BD50, the frame timer: limiter, mDeltaTime = QPC x mFps, clamp, x mGlobalSpeed), then
// FUN_00854280 (0x00854280: move-line stop bits from the stop levels), ..., sUnit's three per-line passes (0x004A1380 /
// 0x004A14C0 / 0x004A1460, every one skips a line whose flags +8 have bit 2), ..., sHavok::vfunc_06 (0x00806740,
// hkpWorld step with mDeltaTime x const). A frozen frame = mDeltaTime 0 (so mTrueDeltaTime, area / mission timers,
// effects and GPU particles get 0), every move line stopped with the game's own stop bit (the camera units run by hand), the
// Havok step skipped. Drawing never looks at those: units draw from their frozen state.
//
// Every change is a door job in area `time` (logged, undoable, rolled back on errors). Safety: a warp or an area change
// resumes; if the agent that made the last time change sends no door command for 10 min, or does `release all` /
// `release time`, everything goes back to normal (pause off, scale 1, cap on).
//
// Also here: the door command ring (the last 50 commands of every agent, reads too; a crash report ends with it).
#include "door_internal.h"
#include "../dev/debugkit.h"  // DebugKit 2026-11-29: DK_SCOPE
#include "../dev/warp.h"
#include "../dev/frametimes.h"  // Smooth 2026-11-06: limiter wait per frame
#include "../dev/bgcopy.h"      // Smooth 2026-11-06: BgCopyYieldFps
#include "../liveunit.h"
#include <cmath>
#include <map>
#include <memory>

namespace door {
namespace {

constexpr DWORD kMainG = 0x018D08AC;    // g_sMain (sPlanetMain)
constexpr DWORD kUnitG = 0x018D0CD0;    // g_sPlanetUnit
constexpr DWORD kRenderG = 0x018D0CC8;  // g_sPlanetRender
constexpr DWORD kHavokG = 0x01852190;   // g_sPlanetHavok

constexpr DWORD kFrameTimer = 0x0045BD50;  // sMain::vfunc_06 (thiscall, RET)
constexpr DWORD kStopBits = 0x00854280;    // move-line stop bits from the stop levels (fastcall ecx = sPlanetMain, RET)
constexpr DWORD kHavokStep = 0x00806740;   // sHavok::vfunc_06 (thiscall, RET)

double g_idleRevert = 600.0;
float g_turboStep = 0.25f;  // Turbo 2026-11-29: `time speed` default fixed step ([Dev] TurboStep, time units per update)  // s without a door command from the agent that changed time ([Dev] DoorTimeIdle)

// ---- state (written on the game thread; read from pipe threads)
struct State {
    volatile bool paused = false;
    volatile bool camLive = true;      // the camera units keep running while paused (frozen dt 0)
    volatile LONG stepLeft = 0;
    volatile float stepDt = 0.f;       // 0 = the frame's own delta
    volatile float scale = 1.f;
    volatile bool uncapped = false;
    volatile bool frozenNow = false;   // this frame is frozen
    volatile bool bitsOn = false;      // our stop bits are on the lines
    volatile bool savedInterval = false;
    DWORD oldInterval = 1;
    volatile float gameMaxFps = 0.f;   // what the game had put in mMaxFps before we forced it
    volatile float naturalDt = 0.f;    // the timer's delta this frame, before us
    volatile float appliedDt = 0.f;    // what we left in mDeltaTime
    volatile unsigned long long updates = 0;  // game updates that ran (not frozen)
    volatile unsigned long long frozenFrames = 0;
    volatile unsigned long long clampedFrames = 0;  // scaled deltas cut to stay under LP2's 2-frame clamp
    // Turbo 2026-11-29: `time speed <x>` = a fixed game step per update (fixedDt time units, default 0.25 = the
    // 120 fps step) with the frame limiter at 119.88 x speed and no vsync: x times as fast where the PC keeps up, and
    // every update the same size whatever the frame time (same simulation granularity at 1x and 3x).
    volatile float speed = 0.f;        // 0 = off (normal frame timer)
    volatile float fixedDt = 0.f;      // time units per update while speed is on
    alignas(8) volatile double gameSec = 0;   // game seconds since the door opened (sum of applied deltas / mFps)
    alignas(8) volatile double achieved = 0;  // game seconds per wall second over the last second
    double achT0 = 0, achG0 = 0;
    unsigned long long seed = 0;       // the last `time seed` (0 = none)
    volatile int drawEvery = 1;        // `time draw <k>`: while speed is on, draw 1 frame of k (sRender skip flag)
    unsigned long long drawCount = 0, skipped = 0;
    std::string owner;                // agent of the last time change
    std::string pauseArea;             // CurrentArea() when paused
    volatile bool revertReq = false;   // release all / release time from the owner
    std::string revertWhy;
    double rateT0 = 0; unsigned long long rateN0 = 0; volatile double updatesPerS = 0;
    double lastIdleCheck = 0;
};
State g;

// ---- the test clock (Turbo 2026-11-29): LpcTestNow() = raw QPC seconds until `time speed` first runs, then
// base + (game seconds | wall seconds) since the last mode change, so it never jumps or runs backwards.
SRWLOCK g_tcLock = SRWLOCK_INIT;
double g_tcBase = 0, g_tcMarkWall = 0, g_tcMarkGame = 0;
bool g_tcGame = false;
double QpcNow() {
    static LARGE_INTEGER f;
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return (double)c.QuadPart / (double)f.QuadPart;
}
double TestClockLocked() { return g_tcBase + (g_tcGame ? g.gameSec - g_tcMarkGame : QpcNow() - g_tcMarkWall); }
void TestClockMode(bool game) {  // game thread (a speed job's apply / undo / RevertAll)
    AcquireSRWLockExclusive(&g_tcLock);
    if (g_tcGame != game) {
        g_tcBase = TestClockLocked();
        g_tcMarkWall = QpcNow();
        g_tcMarkGame = g.gameSec;
        g_tcGame = game;
    }
    ReleaseSRWLockExclusive(&g_tcLock);
}

CRITICAL_SECTION g_cs;  // owner / pauseArea / revertWhy strings, agent last-seen, command ring
bool g_csInit;
std::map<std::string, double> g_seen;  // agent -> Now() of its last command

using FrameTimer_t = void(__fastcall*)(void* self, void* edx);
using StopBits_t = void(__fastcall*)(void* self);
using HavokStep_t = void(__fastcall*)(void* self, void* edx);
FrameTimer_t oFrameTimer;
StopBits_t oStopBits;
HavokStep_t oHavokStep;
bool g_hooked;

uint8_t* G(DWORD a) { __try { return *(uint8_t**)a; } __except (EXCEPTION_EXECUTE_HANDLER) { return nullptr; } }
template <class T> bool Rd(const uint8_t* p, T* v) { __try { *v = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; } }
template <class T> bool Wr(uint8_t* p, T v) { __try { *(T*)p = v; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; } }

void Lock() { EnterCriticalSection(&g_cs); }
void Unlock() { LeaveCriticalSection(&g_cs); }

// ---- the move-line stop bits (game thread)
int LineCount(uint8_t* su) { int n = 0; Rd(su + 0x620, &n); return n > 0 && n <= 64 ? n : 0; }

void ApplyStopBits() {
    uint8_t* su = G(kUnitG);
    if (!su) return;
    int n = LineCount(su);
    for (int i = 0; i < n; i++) {
        uint8_t* f = su + 0x28 + i * 0x18;
        DWORD v;
        if (Rd(f, &v) && !(v & 2)) Wr(f, v | 2);
    }
    g.bitsOn = true;
}

// Put every line's stop bit back to what the game's stop levels say (the same rule FUN_00854280 uses).
void RestoreStopBits() {
    uint8_t* su = G(kUnitG);
    uint8_t* m = G(kMainG);
    g.bitsOn = false;
    if (!su || !m) return;
    DWORD mix[2] = {};
    Rd(m + 0x1459C, &mix[0]);
    Rd(m + 0x145A0, &mix[1]);
    int n = LineCount(su);
    for (int i = 0; i < n; i++) {
        uint8_t* f = su + 0x28 + i * 0x18;
        DWORD v;
        if (!Rd(f, &v)) continue;
        bool stop = (mix[i >> 5] & (0x80000000u >> (i & 31))) != 0;
        DWORD nv = stop ? (v | 2) : (v & ~2u);
        if (nv != v) Wr(f, nv);
    }
}

void SetInterval(bool uncap) {
    uint8_t* r = G(kRenderG);
    if (!r) return;
    DWORD* p = (DWORD*)(r + 0x418FEC);
    if (uncap) {
        DWORD cur = 1;
        if (!Rd((uint8_t*)p, &cur)) return;
        if (!g.savedInterval) { g.oldInterval = cur; g.savedInterval = true; }
        if (cur != 0) Wr((uint8_t*)p, (DWORD)0);
    } else if (g.savedInterval) {
        Wr((uint8_t*)p, g.oldInterval);
        g.savedInterval = false;
    }
}

void Resume(const char* why) {  // game thread
    g.paused = false;
    g.stepLeft = 0;
    if (g.bitsOn) RestoreStopBits();
    if (why) Log("time: resumed (%s)", why);
}

bool Changed() { return g.paused || g.scale != 1.f || g.uncapped || g.speed > 0.f; }

void SpeedOff() {  // game thread
    g.drawEvery = 1;
    if (g.speed <= 0.f) return;
    g.speed = 0.f;
    g.fixedDt = 0.f;
    if (!g.uncapped) SetInterval(false);
    TestClockMode(false);
}

void RevertAll(const char* why) {  // game thread
    bool any = Changed();
    if (!any) return;
    Resume(nullptr);
    g.scale = 1.f;
    SpeedOff();
    if (g.uncapped) { g.uncapped = false; SetInterval(false); }
    Log("time: back to normal: pause off, scale 1, speed off, frame cap on (%s)", why);
}

// ---- hooks
void __fastcall hkFrameTimer(void* self, void* edx) {
    uint8_t* m = (uint8_t*)self;
    if (g.uncapped) {
        float mf;
        if (Rd(m + 0x3C, &mf) && mf < 9999.f) g.gameMaxFps = mf;
        Wr(m + 0x3C, 10000.f);  // the limiter waits until dt >= mFps / mMaxFps
    } else if (g.speed > 0.f) {  // Turbo 2026-11-29: frames at (one fixed step) / speed of wall time, at most
        float mf, fps = 29.97f;
        Rd(m + 0x38, &fps);
        float want = fps / (g.fixedDt > 0.f ? g.fixedDt : 0.25f) * g.speed;
        if (want > 10000.f) want = 10000.f;
        if (Rd(m + 0x3C, &mf) && mf < 9999.f && mf != want) g.gameMaxFps = mf;
        Wr(m + 0x3C, want);
    }
    if (int cap = BgCopyYieldFps()) {  // Smooth 2026-11-06: a copy yields to Chris's game (bgcopy.cpp), uncapped too
        float mf;
        if (Rd(m + 0x3C, &mf) && mf > (float)cap) Wr(m + 0x3C, (float)cap);
    }
    double ftT0 = FtNowMs();  // Smooth 2026-11-06
    oFrameTimer(self, edx);
    FrameTimesAdd(FT_LIMITER, FtNowMs() - ftT0);  // Smooth 2026-11-06: the game's frame timer = limiter Sleep + spin
    try {  // /EHa: faults land here too
        double now = Now();
        // safety: release / idle owner / level change
        if (g.revertReq) {
            g.revertReq = false;
            Lock(); std::string w = g.revertWhy; Unlock();
            RevertAll(w.c_str());
        }
        if (now - g.lastIdleCheck > 1.0) {
            g.lastIdleCheck = now;
            if (Changed()) {
                Lock();
                double seen = 0;
                auto it = g_seen.find(g.owner);
                if (it != g_seen.end()) seen = it->second;
                std::string owner = g.owner;
                Unlock();
                if (seen > 0 && now - seen > g_idleRevert) {
                    char b[160];
                    _snprintf_s(b, _TRUNCATE, "no door command from %s for %.0f s", owner.c_str(), now - seen);
                    RevertAll(b);
                }
            }
            if (g.paused) {
                WarpState ws = WarpStatus();
                Lock(); bool areaChanged = g.pauseArea != CurrentArea(); Unlock();
                if (ws == WarpState::Menus || ws == WarpState::Loading) Resume("a warp started");
                else if (areaChanged) Resume("the area changed");
            }
        }
        if (g.uncapped || g.speed > 0.f) SetInterval(true);

        float dt = 0.f;
        Rd(m + 0x68, &dt);
        g.naturalDt = dt;
        bool frozen = false;
        if (g.paused) {
            if (g.stepLeft > 0) {
                InterlockedDecrement(&g.stepLeft);
                if (g.stepDt > 0.f) dt = g.stepDt; else if (g.speed > 0.f) dt = g.fixedDt; else dt *= g.scale;
            } else {
                frozen = true;
                dt = 0.f;
            }
        } else if (g.speed > 0.f) {
            dt = g.fixedDt;   // Turbo 2026-11-29: the fixed step (whatever the frame took)
        } else if (g.scale != 1.f) {
            dt *= g.scale;
        }
        // FUN_008535E0 (right after the timer) clamps mDeltaTime to mFakeDeltaTimeMax (+0x14824, 2.0 = two 30 fps
        // frames) when mIsFakeVariableFrame (+0x14891) is set, and a run of clamped frames starts LP2's "limit break"
        // (0x0084DFD0(1)). A scaled delta stays just under that clamp: at 120 fps scale 8 fits (1.998); slower frame
        // rates get less (read time: clamped_frames).
        if (dt > g.naturalDt) {
            uint8_t fake = 0;
            float fmax = 0.f;
            if (Rd(m + 0x14891, &fake) && fake && Rd(m + 0x14824, &fmax) && fmax > 0.f && dt >= fmax) {
                dt = fmax * 0.999f;
                g.clampedFrames++;
            }
        }
        if (dt != g.naturalDt) Wr(m + 0x68, dt);
        g.appliedDt = dt;
        {   // Turbo 2026-11-29: game seconds (event `gt`, time.gameSeconds, the test clock)
            float fps = 29.97f;
            Rd(m + 0x38, &fps);
            if (!(fps > 1.f && fps < 1000.f)) fps = 29.97f;
            AcquireSRWLockExclusive(&g_tcLock);
            g.gameSec = g.gameSec + dt / fps;
            ReleaseSRWLockExclusive(&g_tcLock);
            if (now - g.achT0 >= 1.0) {
                if (g.achT0 > 0) g.achieved = (g.gameSec - g.achG0) / (now - g.achT0);
                g.achT0 = now;
                g.achG0 = g.gameSec;
            }
        }
        g.frozenNow = frozen;
        if (frozen) g.frozenFrames++;
        else g.updates++;
        if (now - g.rateT0 >= 1.0) {
            if (g.rateT0 > 0) g.updatesPerS = (g.updates - g.rateN0) / (now - g.rateT0);
            g.rateT0 = now;
            g.rateN0 = g.updates;
        }
    } catch (...) {}
}

// The camera units share their move lines with everyone else (units: uCtrlCamera on CONTROL 22 with the enemy / object
// controllers, uPlanetCamera on CHARACTER 23 with the Akrid), so a frozen frame runs just those two by hand, with their
// unit delta time 0: the follow camera holds still, the free camera's pose (written in the uCtrlCamera update hook)
// still applies, and the door's player / camera reads stay fresh.
// LiveUnit 2026-11-30: a LiveUnit. A freeze right after a stage change ran the OLD area's uCtrlCamera (its vtable slots
// 6 / 8, i.e. LP2 code on a freed unit) when this frame's camera was not taken yet: get() is null once it went.
LiveUnit g_lastCtrl;
bool Active(uint8_t* u) { DWORD st = 0; return Rd(u + 4, &st) && (st & 7) == 2 && (st & 0x400); }
void RunUnit(uint8_t* u, int slot) {
    using Fn = void(__thiscall*)(void*);
    uint8_t** vt = nullptr;
    if (!Rd(u, &vt) || !vt) return;
    Wr(u + 0x14, 0.f);  // cUnit::mDeltaTime
    ((Fn)vt[slot])(u);
}
void RunCameraUnits() {
    uint8_t* c = g_lastCtrl.get();
    if (!c || !Active(c)) return;
    uint8_t* pc = nullptr;
    Rd(c + 0x50, &pc);  // uControl::mpCam: the uPlanetCamera it drives
    RunUnit(c, 6);      // +0x18 move (uCtrlCamera::vfunc_06 0x008F82E0 -> the update 0x008EA630)
    if (pc && Active(pc)) RunUnit(pc, 6);  // uPlanetCamera::vfunc_06 0x008D7300
    RunUnit(c, 8);      // +0x20 (sUnit::vfunc_11's pass; 0x008E5920)
}

void __fastcall hkStopBits(void* self) {
    oStopBits(self);
    __try {
        if (g.frozenNow) {
            ApplyStopBits();
            if (g.camLive) RunCameraUnits();
        } else {
            if (g.bitsOn) RestoreStopBits();
            g_lastCtrl.set(CtrlCamera());  // fresh this frame (null outside gameplay)
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

void __fastcall hkHavokStep(void* self, void* edx) {
    if (g.frozenNow) return;  // no hkpWorld step, no release timer while frozen
    DK_SCOPE("lp2: havok step");  // DebugKit 2026-11-29: spike watch (dev\spikewatch.cpp)
    oHavokStep(self, edx);
}

bool EnsureHooks(std::string* why) {
    if (g_hooked) return true;
    *why = "the time hooks are not installed (exe version check failed?)";
    return false;
}

std::string F(double v) { char b[32]; _snprintf_s(b, _TRUNCATE, "%g", v); return b; }

std::string Desc() {
    std::string s = g.paused ? (g.camLive ? "paused" : "paused all") : "running";
    s += " scale " + F(g.scale);
    s += g.uncapped ? " uncapped" : " capped";
    if (g.speed > 0.f) s += " speed " + F(g.speed) + " (fixed step " + F(g.fixedDt) + ")";
    return s;
}

// Turbo 2026-11-29: `time draw <k>` while `time speed` runs: on k-1 of k frames set sRender +0x419014 (the game's own
// per-frame "don't draw" word, recomputed every frame before our safe point; sRender::vfunc_06_buildFrame 0x0049A5B0
// and the render thread 0x0049A010 both skip their work while it is set), so a GPU-bound copy simulates faster.
void SkipDrawThisFrame() {
    if (g.speed <= 0.f || g.drawEvery <= 1 || g.paused) return;
    if ((g.drawCount++ % (unsigned)g.drawEvery) == 0) return;   // a drawn frame
    uint8_t* r = G(kRenderG);
    DWORD v = 0;
    if (r && Rd(r + 0x419014, &v) && v == 0 && Wr(r + 0x419014, (DWORD)1)) g.skipped++;
}

// ---- the command ring
struct Cmd {
    unsigned long long seq = 0;
    SYSTEMTIME at{};
    double t = 0;
    std::string agent, line, result;
    int repeats = 0;
};
constexpr int kRing = 50;
Cmd g_ring[kRing];
unsigned long long g_seq;

}  // namespace

// ================================================================ door commands
Json ClockRead() {
    Json j = Json::Object();
    j["ok"] = true;
    j["paused"] = (bool)g.paused;
    j["paused_all"] = g.paused && !g.camLive;
    j["frozen_this_frame"] = (bool)g.frozenNow;
    j["step_left"] = (double)g.stepLeft;
    j["scale"] = (double)g.scale;
    j["uncapped"] = (bool)g.uncapped;
    j["game_updates"] = (double)g.updates;
    j["frozen_frames"] = (double)g.frozenFrames;
    j["clamped_frames"] = (double)g.clampedFrames;
    j["game_updates_per_s"] = (double)g.updatesPerS;
    j["render_fps"] = PresentRate();
    j["safe_points_per_s"] = SafePointRate();
    j["natural_delta"] = (double)g.naturalDt;
    j["applied_delta"] = (double)g.appliedDt;
    j["speed"] = (double)g.speed;                 // Turbo 2026-11-29: `time speed` (0 = off)
    j["fixed_step"] = (double)g.fixedDt;
    j["game_seconds"] = (double)g.gameSec;        // since the door opened (event `gt`)
    j["achieved_speed"] = (double)g.achieved;     // game seconds per wall second, last second
    j["test_clock"] = LpcTestNow();
    j["draw_every"] = (double)g.drawEvery;
    j["frames_not_drawn"] = (double)g.skipped;
    if (g.seed) j["seed"] = (double)g.seed;
    uint8_t* m = G(kMainG);
    float f;
    DWORD u;
    if (m) {
        if (Rd(m + 0x14800, &u)) j["frames"] = (double)u;          // sPlanetMain mSystemTimer: +1 every frame
        if (Rd(m + 0x14804, &f)) j["game_time"] = (double)f;       // mSystemTimerVF: sum of mTrueDeltaTime
        if (Rd(m + 0x38, &f)) j["time_unit_fps"] = (double)f;      // mFps
        if (Rd(m + 0x3C, &f)) j["max_fps"] = (double)f;            // mMaxFps (10000 while uncapped)
        if (Rd(m + 0x74, &f)) j["global_speed"] = (double)f;       // mGlobalSpeed (dev time <x>)
        bool p;
        if (Rd(m + 0x64, &p)) j["mt_debug_pause"] = p;             // sMain::mPause (MT's own; not used by us)
    }
    if (g.uncapped || g.speed > 0.f) j["game_max_fps"] = (double)g.gameMaxFps;
    uint8_t* r = G(kRenderG);
    if (r && Rd(r + 0x418FEC, &u)) j["present_interval"] = (double)u;
    uint8_t* h = G(kHavokG);
    if (h && Rd(h + 0x3C, &u)) j["havok_steps"] = (double)u;       // sHavok mHavokSystemTimer: +1 per world step
    Lock();
    j["owner"] = g.owner;
    auto it = g_seen.find(g.owner);
    if (!g.owner.empty() && it != g_seen.end()) j["owner_idle_s"] = Now() - it->second;
    Unlock();
    return j;
}

extern "C" bool LpcClockField(const char* name, double* v) {  // fields.cpp: time.* (read-only)
    if (!strcmp(name, "paused")) *v = g.paused ? 1 : 0;
    else if (!strcmp(name, "scale")) *v = g.scale;
    else if (!strcmp(name, "uncapped")) *v = g.uncapped ? 1 : 0;
    else if (!strcmp(name, "updates")) *v = (double)g.updates;
    else if (!strcmp(name, "stepLeft")) *v = (double)g.stepLeft;
    else if (!strcmp(name, "speed")) *v = (double)g.speed;              // Turbo 2026-11-29
    else if (!strcmp(name, "gameSeconds")) *v = (double)g.gameSec;      // Turbo 2026-11-29
    else if (!strcmp(name, "achieved")) *v = (double)g.achieved;        // Turbo 2026-11-29
    else if (!strcmp(name, "frames")) {
        uint8_t* m = G(kMainG);
        DWORD u = 0;
        if (!m || !Rd(m + 0x14800, &u)) return false;
        *v = (double)u;
    } else if (!strcmp(name, "gameTime")) {
        uint8_t* m = G(kMainG);
        float f = 0;
        if (!m || !Rd(m + 0x14804, &f)) return false;
        *v = f;
    } else return false;
    return true;
}

Json ClockCommand(const std::vector<std::string>& args, const std::string& agent, bool unsafe) {
    auto err = [](const std::string& e) { Json j = Json::Object(); j["ok"] = false; j["error"] = e; return j; };
    std::string sub = args.size() ? Lower(args[0]) : "";
    if (sub == "freeze") sub = "pause"; else if (sub == "unfreeze") sub = "resume"; else if (sub == "slow") sub = "scale";  // Rewind aliases
    std::string a1 = args.size() > 1 ? Lower(args[1]) : "";
    const char* usage = "time pause [all] | resume | step [N] [dt] | scale <0.05..8> | uncap on|off | "
                        "speed <0.25..8> [step dt] | speed off | draw <1..8> | seed <n> | read";
    if (sub.empty() || sub == "read" || sub == "status") return ClockRead();
    std::string why;
    if (!EnsureHooks(&why)) return err(why);

    Job j;
    j.agent = agent;
    j.kind = "time";
    j.area = "time";
    j.target = sub + (a1.empty() ? "" : " " + a1);
    auto own = [agent]() { Lock(); g.owner = agent; Unlock(); };

    if (sub == "pause") {
        bool all = a1 == "all";
        j.apply = [all, own](Applied& ap, std::string* why) -> Step {
            WarpState ws = WarpStatus();
            if (ws == WarpState::Menus || ws == WarpState::Loading) { *why = "a warp is running (wait load first)"; return Step::Failed; }
            bool wasPaused = g.paused, wasCam = g.camLive;
            ap.oldv = Desc();
            g.camLive = !all;
            g.stepLeft = 0;
            Lock(); g.pauseArea = CurrentArea(); Unlock();
            g.paused = true;
            own();
            ap.newv = Desc();
            ap.extra["note"] = all ? "everything frozen, camera too (read player / camera are unavailable after 0.5 s)"
                                   : "frozen from the next frame on; the camera units still run (dt 0; free camera works)";
            ap.undo = [wasPaused, wasCam](std::string*) {
                g.camLive = wasCam;
                if (!wasPaused) Resume(nullptr);
                return true;
            };
            return Step::Done;
        };
        return Submit(j);
    }
    if (sub == "resume") {
        j.apply = [own](Applied& ap, std::string*) -> Step {
            bool wasPaused = g.paused, wasCam = g.camLive;
            ap.oldv = Desc();
            Resume(nullptr);
            own();
            ap.newv = Desc();
            ap.undo = [wasPaused, wasCam](std::string*) {
                if (wasPaused) { g.camLive = wasCam; Lock(); g.pauseArea = CurrentArea(); Unlock(); g.paused = true; }
                return true;
            };
            return Step::Done;
        };
        return Submit(j);
    }
    if (sub == "step") {
        int n = args.size() > 1 ? atoi(args[1].c_str()) : 1;
        float dt = args.size() > 2 ? (float)atof(args[2].c_str()) : 0.f;
        if (n < 1 || n > 3600) return err("time step [N 1..3600] [dt]");
        if (args.size() > 2 && !(dt > 0.f && dt <= 4.f)) return err("dt: time units per update, 0 < dt <= 4 (1.0 = 1/29.97 s)");
        if (!g.paused) return err("not paused (time pause first)");
        struct Ctx { unsigned long long target = 0; bool started = false; double t0 = 0; std::string oldv; };
        auto c = std::make_shared<Ctx>();
        j.target = "step " + std::to_string(n);
        j.timeout = 20.0 + n * 0.1;
        j.apply = [n, dt, c, own](Applied& ap, std::string* why) -> Step {
            if (!c->started) {
                if (!g.paused) { *why = "not paused"; return Step::Failed; }
                c->started = true;
                c->t0 = Now();
                c->target = g.updates + n;
                c->oldv = std::to_string(g.updates);
                g.stepDt = dt;
                g.stepLeft = n;
                own();
                return Step::Again;
            }
            // done when the N updates ran and this frame is frozen again (its unit pass hasn't run yet: safe point)
            if (!g.paused) { *why = "resumed while stepping"; return Step::Failed; }
            if (g.updates < c->target || g.stepLeft > 0 || !g.frozenNow) {
                if (Now() - c->t0 > 15.0 + n * 0.05) { g.stepLeft = 0; *why = "the steps didn't finish (no frames?)"; return Step::Failed; }
                return Step::Again;
            }
            ap.oldv = c->oldv;  // (a fresh Applied each call: the gate keeps the last one)
            ap.newv = std::to_string(g.updates);
            ap.extra["updates_run"] = (double)n;
            ap.extra["game_updates"] = (double)g.updates;
            ap.extra["dt"] = dt > 0 ? (double)dt : -1.0;
            ap.watchSeconds = 2.0;
            return Step::Done;  // not undoable: time ran
        };
        return Submit(j);
    }
    if (sub == "scale") {
        float s = (float)atof(a1.c_str());
        if (!(s >= 0.05f && s <= 8.f)) return err("time scale <0.05..8> (1 = normal)");
        j.target = "scale " + F(s);
        j.apply = [s, own](Applied& ap, std::string*) -> Step {
            float old = g.scale;
            ap.oldv = F(old);
            g.scale = s;
            own();
            ap.newv = F(s);
            ap.undo = [old](std::string*) { g.scale = old; return true; };
            return Step::Done;
        };
        return Submit(j);
    }
    // Turbo 2026-11-29: `time speed <x> [step <dt>]` / `time speed off` (test copies: fast, fixed-step test runs;
    // notes\door.md "Fast test loop"). Every update gets exactly dt time units (default 0.25 = the 120 fps step,
    // [Dev] TurboStep), the frame limiter lets 119.88 x speed frames through, vsync off. A slower PC just gets less
    // than x, never a different step. Our gameplay timers (LpcTestNow) follow game time while it runs.
    if (sub == "speed") {
        if (a1 == "off" || a1 == "0") {
            j.target = "speed off";
            j.apply = [own](Applied& ap, std::string*) -> Step {
                float os = g.speed, od = g.fixedDt;
                ap.oldv = Desc();
                SpeedOff();
                own();
                ap.newv = Desc();
                ap.undo = [os, od](std::string*) {
                    if (os > 0.f) { g.fixedDt = od; g.speed = os; TestClockMode(true); }
                    return true;
                };
                return Step::Done;
            };
            return Submit(j);
        }
        float x = (float)atof(a1.c_str());
        if (!(x >= 0.25f && x <= 8.f)) return err("time speed <0.25..8> [step <dt>] | time speed off");
        float dt = g_turboStep;
        if (args.size() > 3 && Lower(args[2]) == "step") dt = (float)atof(args[3].c_str());
        if (!(dt >= 0.05f && dt <= 1.f)) return err("time speed <x> step <dt>: 0.05 <= dt <= 1 time units (0.25 = 120 fps)");
        j.target = "speed " + F(x) + " step " + F(dt);
        j.apply = [x, dt, own](Applied& ap, std::string*) -> Step {
            float os = g.speed, od = g.fixedDt;
            ap.oldv = Desc();
            g.fixedDt = dt;
            g.speed = x;
            TestClockMode(true);
            own();
            ap.newv = Desc();
            ap.extra["note"] = "fixed step " + F(dt) + " time units per update, limiter " + F(119.88 * x * 0.25 / dt) +
                               " fps; read time: achieved_speed";
            ap.undo = [os, od](std::string*) {
                if (os > 0.f) { g.fixedDt = od; g.speed = os; } else SpeedOff();
                return true;
            };
            return Step::Done;
        };
        return Submit(j);
    }
    // Turbo 2026-11-29: `time draw <1..8>`: while `time speed` runs, draw only every k-th frame (a GPU-bound copy then
    // simulates faster). 1 = every frame. Shots / views: set 1 first (and wait a few frames).
    if (sub == "draw") {
        int k = atoi(a1.c_str());
        if (k < 1 || k > 8) return err("time draw <1..8> (1 = every frame; only while time speed runs)");
        j.target = "draw " + a1;
        j.apply = [k, own](Applied& ap, std::string* why) -> Step {
            if (g.speed <= 0.f && k > 1) { *why = "time speed is off (time draw only works with it)"; return Step::Failed; }
            int old = g.drawEvery;
            ap.oldv = std::to_string(old);
            g.drawEvery = k;
            own();
            ap.newv = std::to_string(k);
            ap.undo = [old](std::string*) { g.drawEvery = old; return true; };
            return Step::Done;
        };
        return Submit(j);
    }
    // Turbo 2026-11-29: `time seed <n>`: LP2's game random state (xorshift128 at sMain +0x147D0, gameRandom 0x007DD700
    // and most of mt_rand_xorshift128's 247 callers) and our DLL's C rand() from n, on the game thread. Same seed +
    // same fixed step = the same rolls in the same order (threads and wall-time code aside).
    if (sub == "seed") {
        if (a1.empty()) return err("time seed <n> (n >= 1)");
        unsigned long long n = _strtoui64(a1.c_str(), nullptr, 0);
        if (!n) return err("time seed <n> (n >= 1)");
        j.target = "seed " + a1;
        j.apply = [n, own](Applied& ap, std::string* why) -> Step {
            uint8_t* m = G(kMainG);
            if (!m) { *why = "no sMain"; return Step::Failed; }
            DWORD st[4];
            unsigned long long z = n;
            for (int i = 0; i < 4; i++) {   // splitmix64: never an all-zero xorshift state
                z += 0x9E3779B97F4A7C15ull;
                unsigned long long r = z;
                r = (r ^ (r >> 30)) * 0xBF58476D1CE4E5B9ull;
                r = (r ^ (r >> 27)) * 0x94D049BB133111EBull;
                st[i] = (DWORD)((r ^ (r >> 31)) | 1);
            }
            DWORD old[4] = {};
            for (int i = 0; i < 4; i++) Rd(m + 0x147D0 + i * 4, &old[i]);
            for (int i = 0; i < 4; i++) Wr(m + 0x147D0 + i * 4, st[i]);
            srand((unsigned)n);
            g.seed = n;
            own();
            char b[96];
            _snprintf_s(b, _TRUNCATE, "%08X %08X %08X %08X", old[0], old[1], old[2], old[3]);
            ap.oldv = b;
            _snprintf_s(b, _TRUNCATE, "%08X %08X %08X %08X (seed %llu)", st[0], st[1], st[2], st[3], n);
            ap.newv = b;
            return Step::Done;   // not undoable: rolls were drawn from it
        };
        return Submit(j);
    }
    // tests for the safety rules (in a test copy): `time test guard` notes a severe error (the error watch rolls the
    // newest change back, e.g. a pause); `time test crash --unsafe` faults on a new thread in 0.5 s (crash report +
    // minidump, the 50-command tail)
    if (sub == "test") {
        if (a1 == "guard") {
            NoteErrorInternal("guard", "time test: a deliberate severe error");
            Json r = Json::Object(); r["ok"] = true; r["noted"] = "guard error"; return r;
        }
        if (a1 == "crash") {
            if (!unsafe) return err("time test crash --unsafe (crashes this game copy on purpose)");
            Log("time: test crash requested by %s: faulting a new thread in 0.5 s", agent.c_str());
            HANDLE t = CreateThread(nullptr, 0, [](void*) -> DWORD {
                Sleep(500);
                *(volatile int*)nullptr = 0x4C5043;  // deliberate: the crash test
                return 0;
            }, nullptr, 0, nullptr);
            if (t) CloseHandle(t);
            Json r = Json::Object(); r["ok"] = true; r["note"] = "crashing in 0.5 s"; return r;
        }
        return err("time test guard | time test crash --unsafe");
    }
    if (sub == "uncap" || sub == "uncapped") {
        if (a1 != "on" && a1 != "off" && a1 != "1" && a1 != "0") return err("time uncap on|off");
        bool on = a1 == "on" || a1 == "1";
        j.apply = [on, own](Applied& ap, std::string*) -> Step {
            bool old = g.uncapped;
            ap.oldv = old ? "uncapped" : "capped";
            g.uncapped = on;
            if (!on) SetInterval(false);
            own();
            ap.newv = on ? "uncapped (no limiter, present interval 0)" : "capped";
            ap.undo = [old](std::string*) { g.uncapped = old; if (!old) SetInterval(false); return true; };
            return Step::Done;
        };
        return Submit(j);
    }
    return err(usage);
}

// `release all` / `release time` from the agent that made the last time change: back to normal (pipe thread)
void ClockOnRelease(const std::string& agent, const std::string& area) {
    if (!g_csInit) return;
    std::string a = Lower(area);
    if (a != "all" && a != "time" && a != "*") return;
    Lock();
    bool mine = !g.owner.empty() && g.owner == agent;
    if (mine) g.revertWhy = agent + " released " + a;
    Unlock();
    if (mine && Changed()) g.revertReq = true;
}

// ---- command ring (door.cpp HandleLine): every request, reads too
unsigned long long ClockNoteCommand(const std::string& agent, const std::string& line) {
    if (!g_csInit) return 0;
    SYSTEMTIME st;
    GetLocalTime(&st);
    double now = Now();
    Lock();
    g_seen[agent] = now;
    // the same command again from the same agent among the last 4 entries (wait polls, which alternate reads):
    // count it on that entry (its time = the latest)
    for (unsigned long long q = g_seq; q && q + 4 > g_seq; q--) {
        Cmd& e = g_ring[q % kRing];
        if (e.seq != q || e.agent != agent || e.line != line) continue;
        e.repeats++;
        e.at = st;
        e.t = now;
        Unlock();
        return q;
    }
    g_seq++;
    Cmd& c = g_ring[g_seq % kRing];
    c.seq = g_seq;
    c.at = st;
    c.t = now;
    c.agent = agent;
    c.line = line.size() > 200 ? line.substr(0, 200) + "..." : line;
    c.result = "(running)";
    c.repeats = 0;
    unsigned long long s = g_seq;
    Unlock();
    return s;
}

void ClockNoteResult(unsigned long long seq, const std::string& result) {
    if (!g_csInit || !seq) return;
    Lock();
    Cmd& c = g_ring[seq % kRing];
    if (c.seq == seq) c.result = result.size() > 120 ? result.substr(0, 120) + "..." : result;
    Unlock();
}

}  // namespace door

// HudScale2 2026-12-24: the door's time pause is on (ui_hud.cpp keeps our HUD up on a paused frame for tests)
bool DoorClockPaused() { return door::g.paused; }

// crash.cpp: the last 50 door commands, oldest first (no waiting on a lock in a crash)
std::string DoorCommandTail() {
    using namespace door;
    if (!g_csInit) return "";
    std::string s;
    bool locked = TryEnterCriticalSection(&g_cs) != 0;
    s += locked ? "dev door: last 50 commands (all agents, reads too; xN = sent N more times in a row):\r\n"
                : "dev door: last 50 commands (lock busy: read without it):\r\n";
    double now = Now();
    unsigned long long first = g_seq > (unsigned long long)kRing ? g_seq - kRing + 1 : 1;
    int shown = 0;
    for (unsigned long long q = first; q <= g_seq; q++) {
        const Cmd& c = g_ring[q % kRing];
        if (c.seq != q) continue;
        char line[512];
        _snprintf_s(line, _TRUNCATE, "  %02d:%02d:%02d.%03d (%.1f s ago) %s: %s%s -> %s\r\n", c.at.wHour, c.at.wMinute,
                    c.at.wSecond, c.at.wMilliseconds, now - c.t, c.agent.c_str(), c.line.c_str(),
                    c.repeats ? (" x" + std::to_string(c.repeats + 1)).c_str() : "", c.result.c_str());
        s += line;
        shown++;
    }
    if (!shown) s += "  (none)\r\n";
    char t[160];
    _snprintf_s(t, _TRUNCATE, "dev door: time: %s, %llu updates, owner %s\r\n", door::Desc().c_str(),
                (unsigned long long)g.updates, g.owner.c_str());
    s += t;
    if (locked) LeaveCriticalSection(&g_cs);
    return s;
}

void ClockInstall() {  // door.cpp DoorInstall (door on only)
    using namespace door;
    if (!g_csInit) { InitializeCriticalSection(&g_cs); g_csInit = true; }
    // the exe check: same build as every address here
    auto nt = (IMAGE_NT_HEADERS*)((BYTE*)GetModuleHandleW(nullptr) + ((IMAGE_DOS_HEADER*)GetModuleHandleW(nullptr))->e_lfanew);
    if (nt->FileHeader.TimeDateStamp != kExeTimestamp || nt->OptionalHeader.SizeOfImage != kExeSizeOfImage) {
        Log("time: not installed (unknown exe)");
        return;
    }
    bool ok = HookCode((void*)kFrameTimer, (void*)hkFrameTimer, (void**)&oFrameTimer, "sMain::vfunc_06 frame timer (door time)") &&
              HookCode((void*)kStopBits, (void*)hkStopBits, (void**)&oStopBits, "move-line stop bits 0x00854280 (door time)") &&
              HookCode((void*)kHavokStep, (void*)hkHavokStep, (void**)&oHavokStep, "sHavok::vfunc_06 world step (door time)");
    g_hooked = ok;
    int idle = GetPrivateProfileIntW(L"Dev", L"DoorTimeIdle", 600, (g_gameDir + L"\\LPC.ini").c_str());
    g_idleRevert = idle >= 10 ? idle : 600;
    {   // Turbo 2026-11-29
        wchar_t b[32] = {};
        GetPrivateProfileStringW(L"Dev", L"TurboStep", L"0.25", b, 32, (g_gameDir + L"\\LPC.ini").c_str());
        float v = (float)_wtof(b);
        if (v >= 0.05f && v <= 1.f) g_turboStep = v;
    }
    Log("time: %s (door time pause|resume|step|scale|uncap|speed|seed)", ok ? "hooks in" : "ERROR: a hook failed");
}

void ClockSafePoint() { door::SkipDrawThisFrame(); }   // Turbo 2026-11-29: door.cpp DoorSafePoint (game thread)

// Turbo 2026-11-29: lpc.h. Raw QPC seconds (what our timers used before) until `time speed` runs; then it follows game
// time while the speed mode is on and wall time again after, continuing from where it was.
extern "C" double LpcTestNow() {
    using namespace door;
    AcquireSRWLockShared(&g_tcLock);
    double v = TestClockLocked();
    ReleaseSRWLockShared(&g_tcLock);
    return v;
}
