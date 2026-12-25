// Dev door gatekeeper: one queue, applied one job at a time on the game thread at the safe point; the change log
// (game\<instance>\door-log.csv) with undo; area claims; the error watch that rolls a change back when errors start
// right after it; one module swap at a time with a stability wait. See notes\door.md "Safety rules".
#include "door_internal.h"
#include <deque>
#include <map>
#include <memory>

namespace door {

namespace {

CRITICAL_SECTION g_lock;   // everything below
bool g_init;
DWORD g_gameThread;

struct Pending {
    Job job;
    int id = 0;
    HANDLE done = nullptr;
    Json result;
    bool waited = true;          // somebody waits for the answer
    volatile bool abandoned = false;  // the waiter gave up (timeout)
    bool started = false;
};
std::deque<std::shared_ptr<Pending>> g_queue;
std::shared_ptr<Pending> g_current;  // a multi-frame job in progress (module swap)
int g_nextId = 1;

struct Change {
    int id = 0;
    double t = 0;
    std::string clock, agent, area, kind, target, desc, oldv, newv, status, note;
    std::function<bool(std::string*)> undo;
    double watchUntil = 0;
    bool moduleSwap = false;
    double baseline = 0;         // errors per second in the 30 s before the change
};
std::vector<Change> g_changes;

struct ErrorEvent { double t; std::string source, what; bool severe; };
std::deque<ErrorEvent> g_errors;
unsigned long long g_errorTotal;
double g_errorsConsumedUntil;    // errors up to here already caused a rollback
bool g_sanityFailing;
double g_lastSanityNote;

struct ClaimRec { std::string agent; double expires; double since; };
std::map<std::string, ClaimRec> g_claims;

double g_lastSwapDone = -1e9;
bool g_swapRunning;
double g_stabilityWait = 10.0;

// frame rates
volatile LONG64 g_safePoints, g_presents;
double g_rateT0;
LONG64 g_rateSp0, g_rateP0;
double g_spRate, g_pRate, g_lastSp;
std::string g_session;

std::string ClockNow() {
    SYSTEMTIME t;
    GetLocalTime(&t);
    char b[32];
    _snprintf_s(b, _TRUNCATE, "%02d:%02d:%02d.%03d", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
    return b;
}

std::string CsvField(const std::string& s) {
    std::string o = "\"";
    for (char c : s) { if (c == '"') o += "\"\""; else if (c == '\r' || c == '\n') o += ' '; else o += c; }
    return o + "\"";
}

void LogRow(const Change& c) {  // under g_lock
    std::wstring path = g_gameDir + L"\\door-log.csv";
    bool fresh = GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES;
    FILE* f = nullptr;
    if (_wfopen_s(&f, path.c_str(), L"ab") || !f) return;
    if (fresh) fprintf(f, "session,id,time,agent,area,kind,target,old,new,status,note\r\n");
    fprintf(f, "%s,%d,%s,%s,%s,%s,%s,%s,%s,%s,%s\r\n", g_session.c_str(), c.id, c.clock.c_str(), CsvField(c.agent).c_str(),
            CsvField(c.area).c_str(), c.kind.c_str(), CsvField(c.target).c_str(), CsvField(c.oldv).c_str(),
            CsvField(c.newv).c_str(), c.status.c_str(), CsvField(c.note).c_str());
    fclose(f);
}

bool Overlaps(const std::string& a, const std::string& b) {  // "lp1" covers "lp1:s211"; "*" covers everything
    if (a == "*" || b == "*") return true;
    if (a == b) return true;
    auto prefix = [](const std::string& p, const std::string& s) { return s.size() > p.size() && s.compare(0, p.size(), p) == 0 && s[p.size()] == ':'; };
    return prefix(a, b) || prefix(b, a);
}

void ExpireClaims(double now) {  // under g_lock
    for (auto it = g_claims.begin(); it != g_claims.end();) {
        if (it->second.expires < now) {
            Log("door: claim %s by %s expired", it->first.c_str(), it->second.agent.c_str());
            it = g_claims.erase(it);
        } else ++it;
    }
}

bool ConflictLocked(const std::string& area, const std::string& agent, std::string* holder) {
    if (area.empty()) return false;
    for (auto& [a, c] : g_claims)
        if (Overlaps(a, area) && c.agent != agent) {
            if (holder) *holder = c.agent + " holds '" + a + "'";
            return true;
        }
    return false;
}

Json ChangeJson(const Change& c) {
    Json j = Json::Object();
    j["id"] = c.id;
    j["time"] = c.clock;
    j["agent"] = c.agent;
    j["area"] = c.area;
    j["kind"] = c.kind;
    j["target"] = c.target;
    j["old"] = c.oldv;
    j["new"] = c.newv;
    j["status"] = c.status;
    if (!c.note.empty()) j["note"] = c.note;
    j["undoable"] = (bool)c.undo;
    return j;
}

Change* FindChange(int id) {
    for (auto& c : g_changes) if (c.id == id) return &c;
    return nullptr;
}

double ErrorsBetween(double t0, double t1, bool* severe) {  // under g_lock
    double n = 0;
    for (auto& e : g_errors)
        if (e.t >= t0 && e.t < t1) { n += 1; if (severe && e.severe) *severe = true; }
    return n;
}

// The error watch: newest watched change first; one rollback per safe point.
void WatchErrors(double now) {  // game thread, under g_lock
    for (auto it = g_changes.rbegin(); it != g_changes.rend(); ++it) {
        Change& c = *it;
        if (c.watchUntil <= 0) continue;
        if (c.status != "applied") { c.watchUntil = 0; continue; }
        double from = c.t > g_errorsConsumedUntil ? c.t : g_errorsConsumedUntil;
        bool severe = false;
        double n = ErrorsBetween(from, now + 1, &severe);
        double expected = c.baseline * (now - c.t);
        bool bad = severe || (n >= 3 && n > 3 * expected + 2);
        if (bad) {
            std::string reason;
            for (auto& e : g_errors) if (e.t >= from) { reason = e.source + ": " + e.what; break; }
            Log("door: errors right after change %d (%s %s by %s): %s -> rolling it back", c.id, c.kind.c_str(),
                c.target.c_str(), c.agent.c_str(), reason.c_str());
            std::string why;
            bool ok = false;
            if (c.undo) {
                try { ok = c.undo(&why); } catch (...) { why = "undo raised an exception"; }  // /EHa: SEH too
            } else {
                why = "not undoable";
            }
            c.status = ok ? "rolled-back" : "bad";
            c.note = "errors after it: " + reason + (ok ? "" : " | rollback failed: " + why);
            c.watchUntil = 0;
            c.clock = ClockNow();
            LogRow(c);
            g_errorsConsumedUntil = Now();  // not `now`: this frame's errors were noted a moment after it
            if (c.moduleSwap) g_lastSwapDone = now;  // stability wait restarts after a module rollback
            return;
        }
        if (now >= c.watchUntil) {
            c.watchUntil = 0;
            if (c.moduleSwap) Log("door: module swap %d stable for %.0f s", c.id, g_stabilityWait);
        }
    }
}

void Finish(const std::shared_ptr<Pending>& p, Json result) {
    p->result = result;
    if (p->done) SetEvent(p->done);
}

void RunJob(const std::shared_ptr<Pending>& p, double now) {  // game thread, under g_lock
    Job& j = p->job;
    if (!p->started) {
        p->started = true;
        std::string holder;
        if (ConflictLocked(j.area, j.agent, &holder)) {
            Json r = Json::Object();
            r["ok"] = false;
            r["id"] = p->id;
            r["error"] = "area '" + j.area + "' is claimed: " + holder;
            Change c;
            c.id = p->id; c.t = now; c.clock = ClockNow(); c.agent = j.agent; c.area = j.area; c.kind = j.kind;
            c.target = j.target; c.status = "refused"; c.note = r.str("error");
            LogRow(c);
            g_current.reset();
            Finish(p, r);
            return;
        }
    }
    Applied a;
    std::string why;
    Step s = Step::Failed;
    LeaveCriticalSection(&g_lock);  // the job may take locks of its own (Warp, module host)
    try {  // /EHa: access violations land here too
        s = j.apply(a, &why);
    } catch (...) {
        s = Step::Failed;
        why = "the change raised an exception";
    }
    EnterCriticalSection(&g_lock);
    if (s == Step::Again) { g_current = p; return; }
    g_current.reset();
    Change c;
    c.id = p->id; c.t = now; c.clock = ClockNow(); c.agent = j.agent; c.area = j.area; c.kind = j.kind;
    c.target = j.target; c.desc = j.desc; c.oldv = a.oldv; c.newv = a.newv;
    Json r = Json::Object();
    r["ok"] = s == Step::Done;
    r["id"] = p->id;
    r["kind"] = j.kind;
    r["target"] = j.target;
    if (s == Step::Done) {
        c.status = "applied";
        c.undo = a.undo;
        c.moduleSwap = a.isModuleSwap;
        double w = a.isModuleSwap ? (a.watchSeconds > g_stabilityWait ? a.watchSeconds : g_stabilityWait) : a.watchSeconds;
        c.watchUntil = w > 0 ? now + w : 0;
        c.baseline = ErrorsBetween(now - 30.0, now, nullptr) / 30.0;
        if (a.isModuleSwap) { g_lastSwapDone = now; g_swapRunning = false; }
        r["old"] = a.oldv;
        r["new"] = a.newv;
        r["status"] = "applied";
        r["undoable"] = (bool)a.undo;
        if (w > 0) r["error_watch_s"] = w;
        if (!why.empty()) r["note"] = why;
        c.note = why;
    } else {
        c.status = "failed";
        c.note = why;
        if (a.isModuleSwap) g_swapRunning = false;
        r["error"] = why;
    }
    for (auto& [k, v] : a.extra.o) r[k] = v;
    g_changes.push_back(c);
    if (g_changes.size() > 2000) {   // Guns 2026-12-24: say so, their undo is gone (a long scenario left [Rules] changed)
        int n = 0;
        for (int i = 0; i < 500; i++) n += g_changes[i].status == "applied" && g_changes[i].undo;
        Log("door: more than 2000 changes: the oldest 500 (#%d..#%d) are forgotten, %d of them can no longer be undone",
            g_changes[0].id, g_changes[499].id, n);
        g_changes.erase(g_changes.begin(), g_changes.begin() + 500);
    }
    LogRow(c);
    Log("door: #%d %s %s %s by %s: %s%s%s", c.id, c.kind.c_str(), c.target.c_str(),
        s == Step::Done ? (c.oldv + " -> " + c.newv).c_str() : "", c.agent.c_str(), c.status.c_str(),
        c.note.empty() ? "" : " - ", c.note.c_str());
    Finish(p, r);
}

}  // namespace

// ================================================================ API
double Now() {
    static LARGE_INTEGER f;
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return (double)c.QuadPart / (double)f.QuadPart;
}

void GateInit() {
    InitializeCriticalSection(&g_lock);
    SYSTEMTIME t;
    GetLocalTime(&t);
    char b[32];
    _snprintf_s(b, _TRUNCATE, "%04d%02d%02d-%02d%02d%02d", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    g_session = b;
    g_stabilityWait = GetPrivateProfileIntW(L"Dev", L"DoorStabilityWait", 10, (g_gameDir + L"\\LPC.ini").c_str());
    g_init = true;
}

bool OnGameThread() { return g_gameThread && GetCurrentThreadId() == g_gameThread; }
DWORD GameThreadId() { return g_gameThread; }   // Squad7 2026-12-24: hooks.cpp [Dev] HookThreads

Json Submit(Job job, bool wait) {
    auto p = std::make_shared<Pending>();
    p->job = std::move(job);
    p->waited = wait;
    if (wait) p->done = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    EnterCriticalSection(&g_lock);
    p->id = g_nextId++;
    std::string holder;
    ExpireClaims(Now());
    bool conflict = ConflictLocked(p->job.area, p->job.agent, &holder);
    if (!conflict) g_queue.push_back(p);
    size_t ahead = g_queue.size() - 1;
    LeaveCriticalSection(&g_lock);
    if (conflict) {
        if (p->done) CloseHandle(p->done);
        Json r = Json::Object();
        r["ok"] = false;
        r["error"] = "area '" + p->job.area + "' is claimed: " + holder;
        r["refused"] = true;
        EnterCriticalSection(&g_lock);
        Change c;
        c.id = p->id; c.t = Now(); c.clock = ClockNow(); c.agent = p->job.agent; c.area = p->job.area;
        c.kind = p->job.kind; c.target = p->job.target; c.status = "refused"; c.note = r.str("error");
        LogRow(c);
        LeaveCriticalSection(&g_lock);
        return r;
    }
    if (!wait) {
        Json r = Json::Object();
        r["ok"] = true;
        r["id"] = p->id;
        r["status"] = "queued";
        return r;
    }
    DWORD w = WaitForSingleObject(p->done, (DWORD)(p->job.timeout * 1000));
    Json r;
    EnterCriticalSection(&g_lock);
    if (w == WAIT_OBJECT_0) {
        r = p->result;
    } else {
        p->abandoned = true;
        bool notStarted = !p->started;
        if (notStarted)
            for (auto it = g_queue.begin(); it != g_queue.end(); ++it)
                if (*it == p) { g_queue.erase(it); break; }
        r = Json::Object();
        r["ok"] = false;
        r["id"] = p->id;
        char b[200];
        _snprintf_s(b, _TRUNCATE, "%s: the game thread didn't reach the safe point within %.0f s (last safe point %.1f s ago, scene %s, %u jobs ahead)",
                    notStarted ? "not applied" : "still running", p->job.timeout, LastSafePointAge(), CurrentScene(), (unsigned)ahead);
        r["error"] = b;
        if (!notStarted) r["status"] = "running";
    }
    LeaveCriticalSection(&g_lock);
    CloseHandle(p->done);
    return r;
}

void GateSafePoint() {
    double now = Now();
    if (!g_gameThread) g_gameThread = GetCurrentThreadId();
    InterlockedIncrement64(&g_safePoints);
    g_lastSp = now;
    if (now - g_rateT0 >= 1.0) {
        LONG64 sp = g_safePoints, pr = g_presents;
        if (g_rateT0 > 0) {
            g_spRate = (sp - g_rateSp0) / (now - g_rateT0);
            g_pRate = (pr - g_rateP0) / (now - g_rateT0);
        }
        g_rateT0 = now; g_rateSp0 = sp; g_rateP0 = pr;
    }
    std::string bad;
    if (!SanityCheck(&bad)) {
        if (!g_sanityFailing || now - g_lastSanityNote > 1.0) {
            NoteErrorInternal(g_sanityFailing ? "sanity-repeat" : "sanity", bad.c_str());
            g_lastSanityNote = now;
        }
        g_sanityFailing = true;
    } else {
        g_sanityFailing = false;
    }
    WatchSafePoint();
    EnterCriticalSection(&g_lock);
    ExpireClaims(now);
    WatchErrors(now);
    std::shared_ptr<Pending> p = g_current;
    while (!p && !g_queue.empty()) {
        p = g_queue.front();
        g_queue.pop_front();
        if (p->abandoned && !p->started) { p.reset(); continue; }
    }
    if (p) RunJob(p, now);
    LeaveCriticalSection(&g_lock);
}

void NotePresentInternal() { InterlockedIncrement64(&g_presents); }
double SafePointRate() { return g_spRate; }
double PresentRate() { return g_pRate; }
unsigned long long SafePointCount() { return (unsigned long long)g_safePoints; }
double LastSafePointAge() { return g_lastSp > 0 ? Now() - g_lastSp : -1; }

void NoteErrorInternal(const char* source, const char* what) {
    if (!g_init) return;
    bool severe = !strcmp(source, "module-fault") || !strcmp(source, "guard") || !strcmp(source, "sanity");
    EnterCriticalSection(&g_lock);
    g_errors.push_back(ErrorEvent{Now(), source, what ? what : "", severe});
    if (g_errors.size() > 400) g_errors.pop_front();
    g_errorTotal++;
    LeaveCriticalSection(&g_lock);
}

Json ErrorsJson() {
    Json j = Json::Object();
    EnterCriticalSection(&g_lock);
    j["total"] = g_errorTotal;
    double now = Now();
    j["last_60s"] = ErrorsBetween(now - 60, now + 1, nullptr);
    Json list = Json::Array();
    size_t start = g_errors.size() > 20 ? g_errors.size() - 20 : 0;
    for (size_t i = start; i < g_errors.size(); i++) {
        Json e = Json::Object();
        e["ago_s"] = now - g_errors[i].t;
        e["source"] = g_errors[i].source;
        e["what"] = g_errors[i].what;
        list.push(e);
    }
    j["recent"] = list;
    LeaveCriticalSection(&g_lock);
    return j;
}

bool ClaimConflict(const std::string& area, const std::string& agent, std::string* holder) {
    EnterCriticalSection(&g_lock);
    ExpireClaims(Now());
    bool r = ConflictLocked(area, agent, holder);
    LeaveCriticalSection(&g_lock);
    return r;
}

Json Claim(const std::string& agent, const std::string& area, double ttl) {
    Json r = Json::Object();
    if (area.empty()) { r["ok"] = false; r["error"] = "no area"; return r; }
    if (ttl <= 0) ttl = 600;
    double now = Now();
    EnterCriticalSection(&g_lock);
    ExpireClaims(now);
    std::string holder;
    if (ConflictLocked(area, agent, &holder)) {
        r["ok"] = false;
        r["error"] = "already claimed: " + holder;
    } else {
        bool renew = g_claims.count(area) != 0;
        ClaimRec& c = g_claims[area];
        if (!renew) c.since = now;
        c.agent = agent;
        c.expires = now + ttl;
        r["ok"] = true;
        r["area"] = area;
        r["agent"] = agent;
        r["expires_in_s"] = ttl;
        r["renewed"] = renew;
        Log("door: %s %s area '%s' for %.0f s", agent.c_str(), renew ? "renewed" : "claimed", area.c_str(), ttl);
    }
    LeaveCriticalSection(&g_lock);
    return r;
}

Json Release(const std::string& agent, const std::string& area) {
    Json r = Json::Object();
    EnterCriticalSection(&g_lock);
    Json released = Json::Array();
    for (auto it = g_claims.begin(); it != g_claims.end();) {
        if (it->second.agent == agent && (area == "all" || it->first == area)) {
            released.push(it->first);
            it = g_claims.erase(it);
        } else ++it;
    }
    LeaveCriticalSection(&g_lock);
    r["ok"] = !released.a.empty();
    r["released"] = released;
    if (released.a.empty()) r["error"] = "no such claim held by " + agent;
    else Log("door: %s released %s", agent.c_str(), released.dump().c_str());
    return r;
}

Json Claims() {
    Json list = Json::Array();
    EnterCriticalSection(&g_lock);
    double now = Now();
    ExpireClaims(now);
    for (auto& [a, c] : g_claims) {
        Json j = Json::Object();
        j["area"] = a;
        j["agent"] = c.agent;
        j["held_s"] = now - c.since;
        j["expires_in_s"] = c.expires - now;
        list.push(j);
    }
    LeaveCriticalSection(&g_lock);
    Json r = Json::Object();
    r["ok"] = true;
    r["claims"] = list;
    return r;
}

Json LogTail(int n, const std::string& agent) {
    Json list = Json::Array();
    EnterCriticalSection(&g_lock);
    std::vector<const Change*> pick;
    for (auto it = g_changes.rbegin(); it != g_changes.rend() && (int)pick.size() < n; ++it)
        if (agent.empty() || it->agent == agent) pick.push_back(&*it);
    for (auto it = pick.rbegin(); it != pick.rend(); ++it) list.push(ChangeJson(**it));
    LeaveCriticalSection(&g_lock);
    Json r = Json::Object();
    r["ok"] = true;
    r["changes"] = list;
    r["file"] = "door-log.csv";
    return r;
}

Json Undo(int id, const std::string& agent, bool force) {
    EnterCriticalSection(&g_lock);
    Change* c = FindChange(id);
    std::string err;
    if (!c && !g_changes.empty() && id > 0 && id < g_changes.front().id)
        err = "change #" + std::to_string(id) + " is no longer remembered (the door keeps the last 2000)";
    else if (!c) err = "no change #" + std::to_string(id) + " in this session";
    else if (c->status != "applied") err = "change #" + std::to_string(id) + " is " + c->status;
    else if (!c->undo) err = "change #" + std::to_string(id) + " (" + c->kind + ") can't be undone";
    else if (c->agent != agent && !force) {
        std::string holder;
        if (ConflictLocked(c->area, agent, &holder)) err = "area claimed: " + holder;
    }
    std::string area = c ? c->area : "", target = c ? c->target : "", kind = c ? c->kind : "";
    LeaveCriticalSection(&g_lock);
    if (!err.empty()) { Json r = Json::Object(); r["ok"] = false; r["error"] = err; return r; }
    Job j;
    j.agent = agent;
    j.area = area;
    j.kind = "undo";
    j.target = "#" + std::to_string(id) + " " + kind + " " + target;
    j.apply = [id, agent](Applied& a, std::string* why) -> Step {
        EnterCriticalSection(&g_lock);
        Change* c = FindChange(id);
        if (!c || c->status != "applied" || !c->undo) {
            LeaveCriticalSection(&g_lock);
            *why = "change is no longer applied";
            return Step::Failed;
        }
        auto undo = c->undo;
        std::string oldv = c->oldv, newv = c->newv;
        LeaveCriticalSection(&g_lock);
        if (!undo(why)) return Step::Failed;
        EnterCriticalSection(&g_lock);
        if ((c = FindChange(id)) != nullptr) {
            c->status = "undone";
            c->note = "undone by " + agent;
            c->watchUntil = 0;
            c->clock = ClockNow();
            LogRow(*c);
        }
        LeaveCriticalSection(&g_lock);
        a.oldv = newv;
        a.newv = oldv;
        a.watchSeconds = 0;
        return Step::Done;
    };
    if (area == "module") j.timeout = 60;
    return Submit(j);
}

Json UndoLast(const std::string& agent, const std::string& byAgent) {
    int id = 0;
    EnterCriticalSection(&g_lock);
    for (auto it = g_changes.rbegin(); it != g_changes.rend(); ++it)
        if (it->agent == byAgent && it->status == "applied" && it->undo && it->kind != "undo") { id = it->id; break; }
    LeaveCriticalSection(&g_lock);
    if (!id) { Json r = Json::Object(); r["ok"] = false; r["error"] = "no undoable change by " + byAgent; return r; }
    return Undo(id, agent, agent == byAgent);
}

bool ModuleSwapAllowed(std::string* why) {
    EnterCriticalSection(&g_lock);
    double left = g_stabilityWait - (Now() - g_lastSwapDone);
    bool ok = true;
    if (g_swapRunning) { ok = false; if (why) *why = "a module swap is already running"; }
    else if (left > 0) {
        ok = false;
        if (why) { char b[96]; _snprintf_s(b, _TRUNCATE, "stability wait after the last swap: %.1f s left", left); *why = b; }
    }
    if (ok) g_swapRunning = true;
    LeaveCriticalSection(&g_lock);
    return ok;
}

void ModuleSwapAbort() {  // a swap that ModuleSwapAllowed let through never ran (refused, timed out before start)
    EnterCriticalSection(&g_lock);
    g_swapRunning = false;
    LeaveCriticalSection(&g_lock);
}

std::string CrashSummaryInternal() {
    if (!g_init) return "";
    std::string s;
    // no lock wait in a crash: try once
    if (!TryEnterCriticalSection(&g_lock)) return "dev door: (busy; change log in door-log.csv)\r\n";
    s += "dev door: last changes (door-log.csv has all):\r\n";
    size_t start = g_changes.size() > 10 ? g_changes.size() - 10 : 0;
    double now = Now();
    for (size_t i = start; i < g_changes.size(); i++) {
        const Change& c = g_changes[i];
        char line[512];
        _snprintf_s(line, _TRUNCATE, "  #%d %s (%.1f s ago) %s %s %s: %s -> %s [%s]\r\n", c.id, c.clock.c_str(), now - c.t,
                    c.agent.c_str(), c.kind.c_str(), c.target.c_str(), c.oldv.c_str(), c.newv.c_str(), c.status.c_str());
        s += line;
    }
    if (g_changes.empty()) s += "  (none)\r\n";
    s += "dev door: claims:";
    for (auto& [a, c] : g_claims) s += " " + a + "=" + c.agent;
    if (g_claims.empty()) s += " (none)";
    s += "\r\n";
    if (g_current) s += "dev door: job in progress: " + g_current->job.kind + " " + g_current->job.target + " by " + g_current->job.agent + "\r\n";
    LeaveCriticalSection(&g_lock);
    return s;
}

}  // namespace door
