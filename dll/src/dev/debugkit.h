// DebugKit (2026-11-29): debugging aids that run inside every build. Notes: notes\first-dll.md "DebugKit",
// notes\door.md "DebugKit: memory, first-chance faults, frame spikes, LP2 net log".
//
//   memory watch     address space every [Dev] MemWatchSeconds (30) into LPC.log, mem_low warning / event   debugkit.cpp
//   first-chance     vectored handler: faults the game (or we) swallow, named, rate-limited                   debugkit.cpp
//   CRT hooks        LP2's _purecall / terminate / _invalid_parameter / gs failure + ours -> crash report      debugkit.cpp
//   spike watch      frames > [Dev] SpikeMs (100): stack samples of the late frame, IO / loads / D3D counts,
//                    time in each of our per-frame entry points (DK_SCOPE)                                      spikewatch.cpp
//   net log          LP2's network library print methods -> LPC.log ([Dev] NetLog=1)                           netlog.cpp
//
// Defaults: memory watch + first-chance + CRT hooks on everywhere (log-only); spike watch on in test copies
// ([Dev] NoActivate=1) and off in Chris's game; net log off.
#pragma once
#include "door/json.h"
#include <string>
#include <vector>

struct IDXGISwapChain;

void DebugKitInstall();                 // main.cpp, after SymbolsLoad (exe matched)
std::string DebugKitCrashTail();        // crash.cpp: the last first-chance faults + a memory line, for crash reports
door::Json DebugKitCommand(const std::string& cmd, const std::vector<std::string>& args);  // door: memory / faults / spikes / netlog / debugkit
bool DebugKitWants(const std::string& cmd);

// ---- spike watch (spikewatch.cpp)
void SpikeInstall();                    // DebugKitInstall
bool DkSpikeOn();                       // cheap (a bool); every DK_SCOPE checks it first
void DkFrameBoundary();                 // frametimes.cpp FrameTimesPresentBegin (every Present, before its own off check)
unsigned long long DkFrameSeq();        // the frame that is running now (frametimes keeps it with each spike)
door::Json DkBlameFor(unsigned long long seq);  // frametimes.cpp: the blame of a spike frame (null when none)
void DkGameThread();                    // dev\warp.cpp hkAreaMove: marks the game thread (sampled during late frames)
void SpikeAttachDevice(IDXGISwapChain* sc);  // window.cpp: D3D11 Create* counters (spike watch on only)
void DkNoteResource(const char* cls, const char* path, unsigned flags, double ms);  // lp1_redirect.cpp hkGetResource (outermost call)
bool DkResourceTiming();                // lp1_redirect.cpp: time getResource at all (spike watch on)
door::Json SpikeRead(int n);            // door: read spikes
door::Json SpikeCommand(const std::vector<std::string>& args);  // door: spikes [read|test <ms>|reset|selftest [N]]
void SpikeSafePoint();                  // dev\warp.cpp hkAreaMove: a queued forced spike (door spikes test <ms>)
unsigned long long DkGameTid();         // the game thread (0 before the first area update)

// Named per-frame cost scopes: the time spent in one of our per-frame entry points, summed per frame (any thread).
int DkScopeId(const char* name);        // registers a name once (static storage); up to 96
void DkScopeAdd(int id, double ms);
double FtNowMs();                       // dev\frametimes.cpp
struct DkScope {
    int id;
    double t0;
    explicit DkScope(int i) : id(i), t0(DkSpikeOn() ? FtNowMs() : 0.0) {}
    ~DkScope() { if (t0 != 0.0) DkScopeAdd(id, FtNowMs() - t0); }
};
#define DK_CAT2(a, b) a##b
#define DK_CAT(a, b) DK_CAT2(a, b)
#define DK_SCOPE(name) static const int DK_CAT(dkId_, __LINE__) = DkScopeId(name); DkScope DK_CAT(dkScope_, __LINE__)(DK_CAT(dkId_, __LINE__))
// the same around one call, with a name that is only known at run time (an Lp1StageHook's name)
void DkScopeNamed(const char* name, double ms, const char* prefix = "ours: ");  // keyed by the name pointer

// ---- net log (netlog.cpp)
void NetLogInstall();                   // DebugKitInstall
door::Json NetLogCommand(const std::vector<std::string>& args);  // door: netlog [status|on|off|tail N]
void NetLogSafePoint();                 // SpikeSafePoint (game thread): door netlog test
