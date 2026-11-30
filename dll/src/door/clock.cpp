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

double g_idleRevert = 600.0;  // s without a door command from the agent that changed time ([Dev] DoorTimeIdle)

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
    std::string owner;                 // agent of the last time change
    std::string pauseArea;             // CurrentArea() when paused
    volatile bool revertReq = false;   // release all / release time from the owner
    std::string revertWhy;
    double rateT0 = 0; unsigned long long rateN0 = 0; volatile double updatesPerS = 0;
    double lastIdleCheck = 0;
};
State g;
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

void RevertAll(const char* why) {  // game thread
    bool any = g.paused || g.scale != 1.f || g.uncapped;
    if (!any) return;
    Resume(nullptr);
    g.scale = 1.f;
    if (g.uncapped) { g.uncapped = false; SetInterval(false); }
    Log("time: back to normal: pause off, scale 1, frame cap on (%s)", why);
}

// ---- hooks
void __fastcall hkFrameTimer(void* self, void* edx) {
    uint8_t* m = (uint8_t*)self;
    if (g.uncapped) {
        float mf;
        if (Rd(m + 0x3C, &mf) && mf < 9999.f) g.gameMaxFps = mf;
        Wr(m + 0x3C, 10000.f);  // the limiter waits until dt >= mFps / mMaxFps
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
            if (g.paused || g.scale != 1.f || g.uncapped) {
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
        if (g.uncapped) SetInterval(true);

        float dt = 0.f;
        Rd(m + 0x68, &dt);
        g.naturalDt = dt;
        bool frozen = false;
        if (g.paused) {
            if (g.stepLeft > 0) {
                InterlockedDecrement(&g.stepLeft);
                if (g.stepDt > 0.f) dt = g.stepDt; else dt *= g.scale;
            } else {
                frozen = true;
                dt = 0.f;
            }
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
    return s;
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
    if (g.uncapped) j["game_max_fps"] = (double)g.gameMaxFps;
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
    std::string a1 = args.size() > 1 ? Lower(args[1]) : "";
    const char* usage = "time pause [all] | resume | step [N] [dt] | scale <0.05..8> | uncap on|off | read";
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
    if (mine && (g.paused || g.scale != 1.f || g.uncapped)) g.revertReq = true;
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
    Log("time: %s (door time pause|resume|step|scale|uncap)", ok ? "hooks in" : "ERROR: a hook failed");
}
