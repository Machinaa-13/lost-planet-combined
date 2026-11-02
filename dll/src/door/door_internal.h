// Dev door internals shared by door.cpp (pipe + commands), gate.cpp (queue, change log, claims, rollback),
// fields.cpp (named fields), watch.cpp (call recorder) and the module host (module\modhost.cpp).
#pragma once
#include "door.h"
#include "json.h"
#include <functional>
#include <string>
#include <vector>

namespace door {

double Now();  // seconds (QPC)
std::string Lower(std::string s);
std::vector<std::string> Split(const std::string& line);  // whitespace, "quoted strings" kept together

// ---------------------------------------------------------------- gatekeeper (gate.cpp)
enum class Step { Done, Failed, Again };  // Again: call the job again at the next safe point (multi-frame work)

// What a job hands back so the change can be logged and undone.
struct Applied {
    std::string oldv, newv;          // as text, for the log
    std::function<bool(std::string*)> undo;  // runs on the game thread; empty = can't be undone
    double watchSeconds = 5.0;       // error watch after the change (0 = none, e.g. pure actions)
    bool isModuleSwap = false;       // one swap at a time, stability wait (gate.cpp)
    Json extra;                      // extra fields for the answer
};

struct Job {
    std::string agent, area, kind, target, desc;
    std::function<Step(Applied&, std::string* why)> apply;  // game thread, at the safe point
    double timeout = 20.0;           // how long the caller waits
};

// Queue a job and wait for it (pipe threads). Returns the answer (ok, id, old, new, status...).
Json Submit(Job job, bool wait = true);
// claims
bool ClaimConflict(const std::string& area, const std::string& agent, std::string* holder);
Json Claim(const std::string& agent, const std::string& area, double ttl);
Json Release(const std::string& agent, const std::string& area);
Json Claims();
// change log
Json LogTail(int n, const std::string& agent);
Json Undo(int id, const std::string& agent, bool force);
Json UndoLast(const std::string& agent, const std::string& byAgent);
Json ErrorsJson();
void GateSafePoint();     // game thread: rollback watch, claim expiry, next job
void GateInit();
bool OnGameThread();
double SafePointRate();   // safe points (game updates) per second, last second
double PresentRate();     // presents per second, last second
void NotePresentInternal();
unsigned long long SafePointCount();
double LastSafePointAge();  // seconds since the last safe point
std::string CrashSummaryInternal();
void NoteErrorInternal(const char* source, const char* what);
bool ModuleSwapAllowed(std::string* why);  // one swap at a time + stability wait
void ModuleSwapAbort();                    // the allowed swap never ran

// ---------------------------------------------------------------- named fields (fields.cpp)
Json FieldsList();
bool FieldRead(const std::string& name, Json& out, std::string* why);
// builds a job that writes the field (type and range checks done here, on the calling thread)
bool FieldWriteJob(const std::string& name, const std::string& value, bool unsafe, Job& job, std::string* why);
std::string FieldArea(const std::string& name);
Json ReadComposite(const std::string& what, bool* found);  // "player", "camera", "scene", "fps", "status", "party"
void* CtrlCamera();       // the gameplay uCtrlCamera (null outside gameplay)
void* PlayerUnit();       // the unit the camera follows
bool SanityCheck(std::string* what);  // game thread: camera / player values finite (rollback trigger)
// ini values
bool IniRead(const std::string& sectionKey, Json& out, std::string* why);
bool IniWriteJob(const std::string& sectionKey, const std::string& value, Job& job, std::string* why);
std::string IniArea(const std::string& section);

// ---------------------------------------------------------------- watch (watch.cpp)
Json WatchStart(const std::string& agent, const Json& req, std::string* why);  // queues the hook, waits
Json WatchList();
Json WatchStop(int id);
void WatchSafePoint();    // game thread: stops expired watches, writes their files

// ---------------------------------------------------------------- module host (module\modhost.cpp; split build only)
Json ModuleStatus();
Json ModuleReload(const std::string& agent, const std::string& path, std::string* why);
bool ModuleRecoverFault(EXCEPTION_POINTERS* ep);  // crash.cpp's filter: a fault inside a module call -> resume in the original

}  // namespace door
