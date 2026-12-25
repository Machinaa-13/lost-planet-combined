// Dev door "watch": record a game function's calls for N seconds through a temporary hook, for any calling
// convention: ecx / edx, N stack arguments, the caller, the return value (eax, edx, and st(0) when the x87 stack
// holds a result), and optional bytes of *ecx before and after the call. Output: game\<copy>\door-watch\*.jsonl,
// one call per line, plus a summary in the answer. Recorded calls are test cases for rebuilt code (notes\door.md).
//
// How: MinHook sends the target to a 10-byte stub per watched function (push slot; jmp WatchEntry). WatchEntry saves
// every register, records the call and swaps the return address for WatchLeave, keeping the real one in a
// per-thread shadow stack; the original then runs on the untouched stack through the MinHook trampoline. WatchLeave
// records the result and returns to the real caller. Stubs and records are never freed, so a call still in flight
// when the watch ends returns safely. Frames abandoned by an exception unwinding past them are dropped by comparing
// stack addresses. The hook is installed and removed on the game thread at the safe point (gatekeeper job).
// Tracer 2026-11-29: --if <cond> (up to 4, all must hold; only matching calls are recorded; `calls` still counts every
// call, `matched` the recorded ones): ecx|edx|argN (N = 0.. the stack argument as in the line's args[]) with =, != or
// ~ (the argument points to text containing it: an MT resource path at +4, or a plain string), the value hex / decimal
// / float ("arg1=12", "arg0~om_860ep", "ecx!=0"). --stack N (1..8): the caller chain (return addresses scanned from the
// stack, as memwatch / the tracer do) in each line as "stack", named with LPC.sym / our PDB.
#include "door_internal.h"
#include "MinHook.h"
#include "hooklock.h"  // Starthang 2026-12-24
#include <cstdio>
#include <algorithm>
#include <map>

void* HostSlotTrampoline(void* target);  // module\modhost.cpp (split build) / door\later.cpp (single: null)
int TracerScanStack(const DWORD* sp, DWORD first, DWORD* out, int max);   // Tracer 2026-11-29: dev\tracer.cpp (--stack)
std::string TracerFrameName(DWORD a);                                    // Tracer 2026-11-29

namespace door {

namespace {

constexpr int kMaxArgs = 8, kMaxThis = 64, kMaxSlots = 64;

struct Rec {
    double t;
    DWORD tid, ecx, edx, caller;
    DWORD args[kMaxArgs];
    DWORD stack[8];   // Tracer 2026-11-29: --stack N
    int nstack;
    DWORD eax, edxOut;
    double st0;
    bool hasSt0, done;
    uint8_t thisBefore[kMaxThis], thisAfter[kMaxThis];
};

struct Cond { int what = 0; int op = 0; DWORD v = 0; bool isFloat = false; float f = 0; char text[64] = ""; };   // Tracer: --if
struct Watch {
    int id = 0;
    Cond conds[4];      // Tracer 2026-11-29: what 0 ecx, 1 edx, 2 + N arg N; op 0 =, 1 !=, 2 ~ (text)
    int ncond = 0, stackN = 0;
    volatile LONG matched = 0;
    std::string condText;
    int slot = 0;
    DWORD target = 0;
    std::string agent, name;
    int nargs = 4, thisBytes = 0, max = 2000;
    double seconds = 5, started = 0, until = 0;
    Rec* recs = nullptr;
    volatile LONG count = 0, stored = 0, returned = 0;
    volatile bool active = false, finished = false, written = false, failed = false, viaTrampoline = false;
    std::string file;
    Json summary;
};

struct Slot { DWORD target, hookAt; uint8_t* stub; void* tramp; Watch* volatile current; bool created; };  // hookAt: target or its host trampoline
Slot g_slots[kMaxSlots];
int g_slotCount;
std::vector<Watch*> g_watches;  // all, never freed
CRITICAL_SECTION g_lock;
bool g_init;
DWORD g_tls = TLS_OUT_OF_INDEXES;
int g_nextId = 1;

struct Frame { DWORD entryEsp, origRet; Watch* w; Rec* rec; };
struct Shadow { int depth; Frame f[64]; };

Shadow* MyShadow() {
    auto s = (Shadow*)TlsGetValue(g_tls);
    if (!s) {
        s = (Shadow*)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(Shadow));
        TlsSetValue(g_tls, s);
    }
    return s;
}

void CopyGuarded(void* dst, const void* src, int n) {
    __try { memcpy(dst, src, n); } __except (EXCEPTION_EXECUTE_HANDLER) { memset(dst, 0xCD, n); }
}

// Tracer 2026-11-29: --if
bool TextHas(DWORD p, const char* want) {   // want is lower case
    char b[128];
    for (int pass = 0; pass < 2; pass++) {
        const char* s = (const char*)(uintptr_t)(pass == 0 ? p + 4 : p);
        int n = 0;
        __try { for (; n < 127 && s[n]; n++) b[n] = (char)tolower((unsigned char)s[n]); } __except (EXCEPTION_EXECUTE_HANDLER) { n = 0; }
        b[n] = 0;
        if (n && strstr(b, want)) return true;
    }
    return false;
}
bool CondsHold(const Watch* w, const DWORD* st) {
    for (int i = 0; i < w->ncond; i++) {
        const Cond& c = w->conds[i];
        DWORD v = c.what == 0 ? st[7] : c.what == 1 ? st[6] : st[11 + (c.what - 2)];
        bool eq;
        if (c.op == 2) eq = TextHas(v, c.text);
        else if (c.isFloat) { float f; memcpy(&f, &v, 4); eq = f - c.f < 1e-4f && c.f - f < 1e-4f; }
        else eq = v == c.v;
        if (c.op == 1 ? eq : !eq) return false;
    }
    return true;
}

}  // namespace

void WatchLeave();  // below (naked)

// st: [0] eflags [1] edi [2] esi [3] ebp [4] esp [5] ebx [6] edx [7] ecx [8] eax [9] slot [10] return address [11..] args
extern "C" void* __cdecl WatchEnterC(DWORD* st) {
    DWORD le = GetLastError();
    Slot& sl = g_slots[st[9]];
    Watch* w = sl.current;
    void* tramp = sl.tramp;
    if (!w || !w->active) { SetLastError(le); return tramp; }
    InterlockedIncrement(&w->count);
    if (w->ncond && !CondsHold(w, st)) { SetLastError(le); return tramp; }   // Tracer 2026-11-29: --if
    if (w->ncond) InterlockedIncrement(&w->matched);
    if (w->stored < w->max) {
        LONG i = InterlockedIncrement(&w->stored) - 1;
        if (i < w->max) {
            Rec* r = &w->recs[i];
            r->t = Now() - w->started;
            r->tid = GetCurrentThreadId();
            r->ecx = st[7];
            r->edx = st[6];
            r->caller = st[10];
            for (int k = 0; k < w->nargs; k++) r->args[k] = st[11 + k];
            r->nstack = w->stackN ? TracerScanStack(&st[11], st[10], r->stack, w->stackN) : 0;   // Tracer 2026-11-29
            if (w->thisBytes && r->ecx) CopyGuarded(r->thisBefore, (void*)r->ecx, w->thisBytes);
            Shadow* s = MyShadow();
            DWORD entryEsp = (DWORD)&st[10];
            while (s && s->depth > 0 && s->f[s->depth - 1].entryEsp <= entryEsp) s->depth--;  // stale (unwound) frames
            if (s && s->depth < 64) {
                s->f[s->depth++] = Frame{entryEsp, st[10], w, r};
                st[10] = (DWORD)&WatchLeave;
            }
        }
    }
    SetLastError(le);
    return tramp;
}

// st: [0..1] st0 [2] st0 valid [3] eflags [4] edi [5] esi [6] ebp [7] esp [8] ebx [9] edx [10] ecx [11] eax [12] return slot
extern "C" DWORD __cdecl WatchLeaveC(DWORD* st) {
    DWORD le = GetLastError();
    Shadow* s = MyShadow();
    DWORD here = (DWORD)&st[12];
    Frame f{};
    bool found = false;
    while (s->depth > 0 && s->f[s->depth - 1].entryEsp <= here) { f = s->f[--s->depth]; found = true; }
    if (!found) { SetLastError(le); return 0; }  // can't happen: we only come here through a swapped return address
    Rec* r = f.rec;
    r->eax = st[11];
    r->edxOut = st[9];
    r->hasSt0 = st[2] != 0;
    if (r->hasSt0) memcpy(&r->st0, st, 8);
    if (f.w->thisBytes && r->ecx) CopyGuarded(r->thisAfter, (void*)r->ecx, f.w->thisBytes);
    r->done = true;
    InterlockedIncrement(&f.w->returned);
    SetLastError(le);
    return f.origRet;
}

__declspec(naked) void WatchEntry() {
    __asm {
        pushad
        pushfd
        mov eax, esp
        push eax
        call WatchEnterC
        add esp, 4
        mov [esp + 36], eax  // the slot number's place now holds the trampoline: `ret` jumps there
        popfd
        popad
        ret
    }
}

__declspec(naked) void WatchLeave() {
    __asm {
        push 0               // becomes the real return address
        pushad
        pushfd
        sub esp, 12          // [esp] st(0) as double, [esp+8] valid flag
        mov dword ptr [esp + 8], 0
        fxam                 // empty register: C3=1 C2=0 C0=1 (never raises)
        fnstsw ax
        and ax, 0x4500
        cmp ax, 0x4100
        je no_st0
        fst qword ptr [esp]  // store without popping: the caller still gets its result
        mov dword ptr [esp + 8], 1
    no_st0:
        mov eax, esp
        push eax
        call WatchLeaveC
        add esp, 16
        mov [esp + 36], eax
        popfd
        popad
        ret
    }
}

namespace {

std::string Hex(DWORD v) { char b[16]; _snprintf_s(b, _TRUNCATE, "0x%08lX", v); return b; }
std::string Where(DWORD a) {  // exe addresses by LPC.sym name, others by module name + offset
    DWORD off = 0;
    char b[256];
    const char* n = (a >= 0x00400000 && a < 0x00400000 + kExeSizeOfImage) ? SymbolNear(a, &off) : nullptr;
    HMODULE m = nullptr;
    char mod[MAX_PATH] = "";
    if (n) _snprintf_s(b, _TRUNCATE, "0x%08lX %s+0x%lX", a, n, off);
    else if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)a, &m) &&
             GetModuleFileNameA(m, mod, MAX_PATH)) {
        const char* slash = strrchr(mod, '\\');
        _snprintf_s(b, _TRUNCATE, "0x%08lX %s+0x%lX", a, slash ? slash + 1 : mod, a - (DWORD)m);
    } else _snprintf_s(b, _TRUNCATE, "0x%08lX", a);
    return b;
}
std::string Bytes(const uint8_t* p, int n) {
    std::string s;
    char b[4];
    for (int i = 0; i < n; i++) { _snprintf_s(b, _TRUNCATE, "%02x", p[i]); s += b; }
    return s;
}
double AsFloat(DWORD v) { float f; memcpy(&f, &v, 4); return f; }

Json RecJson(const Watch& w, const Rec& r) {
    Json j = Json::Object();
    j["t"] = r.t;
    j["tid"] = (unsigned long)r.tid;
    j["caller"] = Where(r.caller);
    j["ecx"] = Hex(r.ecx);
    j["edx"] = Hex(r.edx);
    Json a = Json::Array(), af = Json::Array();
    for (int k = 0; k < w.nargs; k++) { a.push(Hex(r.args[k])); af.push(AsFloat(r.args[k])); }
    j["args"] = a;
    j["args_f"] = af;
    if (r.done) {
        j["ret"] = Hex(r.eax);
        j["ret_f"] = AsFloat(r.eax);
        j["edx_out"] = Hex(r.edxOut);
        if (r.hasSt0) j["st0"] = r.st0;
        if (w.thisBytes) j["this_after"] = Bytes(r.thisAfter, w.thisBytes);
    } else {
        j["returned"] = false;
    }
    if (w.thisBytes) j["this_before"] = Bytes(r.thisBefore, w.thisBytes);
    if (r.nstack) {   // Tracer 2026-11-29: --stack N
        Json s = Json::Array();
        for (int k = 0; k < r.nstack; k++) s.push(TracerFrameName(r.stack[k]));
        j["stack"] = s;
    }
    return j;
}

// worker: file + summary (keeps the game thread free)
DWORD WINAPI WriteThread(void* p) {
    Watch* w = (Watch*)p;
    Sleep(200);  // calls still in flight finish their return
    int n = w->stored < w->max ? w->stored : w->max;
    CreateDirectoryW((g_gameDir + L"\\door-watch").c_str(), nullptr);
    SYSTEMTIME t;
    GetLocalTime(&t);
    wchar_t name[96];
    swprintf_s(name, L"%08lX_%02d%02d%02d_w%d.jsonl", w->target, t.wHour, t.wMinute, t.wSecond, w->id);
    std::wstring path = g_gameDir + L"\\door-watch\\" + name;
    FILE* f = nullptr;
    std::map<DWORD, int> callers;
    std::map<std::string, int> tuples;
    int returned = 0;
    if (!_wfopen_s(&f, path.c_str(), L"wb") && f) {
        for (int i = 0; i < n; i++) {
            const Rec& r = w->recs[i];
            std::string line = RecJson(*w, r).dump();
            fprintf(f, "%s\n", line.c_str());
            callers[r.caller]++;
            std::string key = Hex(r.ecx) + Hex(r.edx);
            for (int k = 0; k < w->nargs; k++) key += Hex(r.args[k]);
            tuples[key]++;
            if (r.done) returned++;
        }
        fclose(f);
    }
    char a[MAX_PATH * 2];
    WideCharToMultiByte(CP_UTF8, 0, path.c_str(), -1, a, sizeof(a), nullptr, nullptr);
    Json s = Json::Object();
    s["ok"] = true;
    s["id"] = w->id;
    s["target"] = Where(w->target);
    s["seconds"] = w->seconds;
    if (w->viaTrampoline) s["note"] = "the module hooks this function: recorded on the game's original code (its trampoline)";
    s["calls"] = (long)w->count;
    if (w->ncond) { s["matched"] = (long)w->matched; s["if"] = w->condText; }   // Tracer 2026-11-29
    s["recorded"] = n;
    s["returned"] = returned;
    s["per_second"] = w->seconds > 0 ? w->count / w->seconds : 0;
    s["distinct_arg_tuples"] = (unsigned)tuples.size();
    Json top = Json::Array();
    std::vector<std::pair<int, DWORD>> cs;
    for (auto& [c, k] : callers) cs.push_back({k, c});
    std::sort(cs.rbegin(), cs.rend());
    for (size_t i = 0; i < cs.size() && i < 8; i++) {
        Json e = Json::Object();
        e["caller"] = Where(cs[i].second);
        e["calls"] = cs[i].first;
        top.push(e);
    }
    s["callers"] = top;
    Json first = Json::Array();
    for (int i = 0; i < n && i < 3; i++) first.push(RecJson(*w, w->recs[i]));
    s["first_calls"] = first;
    s["file"] = a;
    EnterCriticalSection(&g_lock);
    w->summary = s;
    w->file = a;
    w->written = true;
    LeaveCriticalSection(&g_lock);
    Log("watch %d: %s, %ld calls in %.1f s, %d recorded -> %s", w->id, Where(w->target).c_str(), (long)w->count,
        w->seconds, n, a);
    return 0;
}

void Finish(Watch* w) {  // game thread
    if (!w->active) return;
    w->active = false;
    Slot& sl = g_slots[w->slot];
    LpcMhDisable((void*)sl.hookAt);  // kept created: the next watch of this function re-enables it
    sl.current = nullptr;
    w->finished = true;
    w->seconds = Now() - w->started;
    CloseHandle(CreateThread(nullptr, 0, WriteThread, w, 0, nullptr));
}

void Init() {
    if (g_init) return;
    InitializeCriticalSection(&g_lock);
    g_tls = TlsAlloc();
    g_init = true;
}

bool Executable(DWORD a) {
    MEMORY_BASIC_INFORMATION mi;
    if (!VirtualQuery((void*)a, &mi, sizeof(mi)) || mi.State != MEM_COMMIT) return false;
    return (mi.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY)) != 0;
}

}  // namespace

static INIT_ONCE g_once = INIT_ONCE_STATIC_INIT;

Json WatchStart(const std::string& agent, const Json& req, std::string* why) {
    InitOnceExecuteOnce(&g_once, [](PINIT_ONCE, void*, void**) -> BOOL { Init(); return TRUE; }, nullptr, nullptr);
    std::vector<std::string> args;
    if (const Json* a = req.get("args")) for (auto& v : a->a) args.push_back(v.type == Json::Str ? v.s : v.dump());
    if (args.empty()) { *why = "watch <address|function name> [seconds] [--nargs=N] [--this=BYTES] [--max=N] [--wait=0]"; return Json(); }
    DWORD target = 0;
    const std::string& t = args[0];
    if (t.size() > 2 && t[0] == '0' && (t[1] == 'x' || t[1] == 'X')) target = strtoul(t.c_str(), nullptr, 16);
    else if (!(target = SymbolFind(t.c_str()))) target = strtoul(t.c_str(), nullptr, 16);
    if (!target || !Executable(target)) { *why = "not a function address (or name from LPC.sym): " + t; return Json(); }
    double seconds = args.size() > 1 && args[1].rfind("--", 0) != 0 ? atof(args[1].c_str()) : 5.0;   // (Tracer: "--if" right after the target)
    if (seconds <= 0 || seconds > 300) { *why = "seconds: 0 .. 300"; return Json(); }
    auto w = new Watch;
    w->target = target;
    w->agent = agent;
    w->seconds = seconds;
    w->nargs = (int)req.num("nargs", 4);
    w->thisBytes = (int)req.num("this", 0);
    w->max = (int)req.num("max", 2000);
    if (w->nargs < 0 || w->nargs > kMaxArgs) { *why = "nargs: 0 .. 8"; delete w; return Json(); }
    if (w->thisBytes < 0 || w->thisBytes > kMaxThis) { *why = "this: 0 .. 64 bytes"; delete w; return Json(); }
    if (w->max < 1 || w->max > 20000) { *why = "max: 1 .. 20000"; delete w; return Json(); }
    // Tracer 2026-11-29: --if <cond> (also --if=<cond>) and --stack N (also --stack=N)
    std::vector<std::string> conds;
    if (!req.str("if").empty()) conds.push_back(req.str("if"));
    if (req.num("stack", 0) > 0) w->stackN = (int)req.num("stack", 0);
    for (size_t i = 1; i < args.size(); i++) {
        if (args[i] == "--if" && i + 1 < args.size()) conds.push_back(args[++i]);
        else if (args[i] == "--stack" && i + 1 < args.size()) w->stackN = atoi(args[++i].c_str());
    }
    if (w->stackN < 0 || w->stackN > 8) { *why = "stack: 1 .. 8 frames"; delete w; return Json(); }
    for (auto& c : conds) {
        if (w->ncond >= 4) { *why = "at most 4 --if conditions"; delete w; return Json(); }
        Cond& C = w->conds[w->ncond];
        std::string l = Lower(c);
        size_t p = l.find_first_of("!=~");
        std::string what = l.substr(0, p);
        if (p == std::string::npos) { *why = "--if <ecx|edx|argN><=|!=|~><value>: " + c; delete w; return Json(); }
        C.op = l[p] == '~' ? 2 : l[p] == '!' ? 1 : 0;
        std::string val = l.substr(p + (C.op == 1 ? 2 : 1));
        if (C.op == 1 && (p + 1 >= l.size() || l[p + 1] != '=')) { *why = "--if: use != for not-equal: " + c; delete w; return Json(); }
        if (what == "ecx") C.what = 0;
        else if (what == "edx") C.what = 1;
        else if (what.rfind("arg", 0) == 0 && what.size() > 3 && isdigit((unsigned char)what[3]) && atoi(what.c_str() + 3) < 16) C.what = 2 + atoi(what.c_str() + 3);
        else { *why = "--if: ecx, edx or arg0..arg15: " + c; delete w; return Json(); }
        if (C.op == 2) strncpy_s(C.text, val.c_str(), _TRUNCATE);
        else if (val.find('.') != std::string::npos) { C.isFloat = true; C.f = (float)atof(val.c_str()); }
        else C.v = (DWORD)strtoll(val.c_str(), nullptr, 0);
        w->condText += (w->condText.empty() ? "" : " and ") + c;
        w->ncond++;
    }
    w->recs = (Rec*)VirtualAlloc(nullptr, sizeof(Rec) * w->max, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!w->recs) { *why = "out of memory"; delete w; return Json(); }

    EnterCriticalSection(&g_lock);
    int slot = -1;
    for (int i = 0; i < g_slotCount; i++) if (g_slots[i].target == target) slot = i;
    if (slot >= 0 && g_slots[slot].current) {
        LeaveCriticalSection(&g_lock);
        *why = "this function is already being watched";
        return Json();
    }
    if (slot < 0) {
        if (g_slotCount >= kMaxSlots) { LeaveCriticalSection(&g_lock); *why = "too many watched functions this session (64)"; return Json(); }
        slot = g_slotCount++;
        Slot& sl = g_slots[slot];
        sl.target = target;
        sl.stub = (uint8_t*)VirtualAlloc(nullptr, 16, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
        sl.stub[0] = 0x68;  // push slot
        *(DWORD*)(sl.stub + 1) = (DWORD)slot;
        sl.stub[5] = 0xE9;  // jmp WatchEntry
        *(DWORD*)(sl.stub + 6) = (DWORD)&WatchEntry - (DWORD)(sl.stub + 10);
        FlushInstructionCache(GetCurrentProcess(), sl.stub, 16);
    }
    w->slot = slot;
    w->id = g_nextId++;
    g_watches.push_back(w);
    LeaveCriticalSection(&g_lock);

    Job j;
    j.agent = agent;
    j.kind = "watch";
    j.target = Where(target);
    j.area = "watch:" + Hex(target);
    j.apply = [w](Applied& a, std::string* why) -> Step {
        Slot& sl = g_slots[w->slot];
        if (!sl.created) {
            sl.hookAt = sl.target;
            MH_STATUS s = MH_CreateHook((void*)sl.target, sl.stub, &sl.tramp);
            if (s == MH_ERROR_ALREADY_CREATED) {
                // split build: the host owns the hook (a module slot); watch its trampoline = the game's original code,
                // which every call reaches unless the module's detour replaces the function
                if (void* t = HostSlotTrampoline((void*)w->target)) {
                    s = MH_CreateHook(t, sl.stub, &sl.tramp);
                    if (s == MH_OK) sl.hookAt = (DWORD)t;
                }
            }
            if (s != MH_OK) {
                *why = s == MH_ERROR_ALREADY_CREATED ? "this function is hooked by our DLL already (watch its callers, or the "
                                                       "rebuilt function with the rebuild switch off)"
                                                     : std::string("hook failed: ") + MH_StatusToString(s);
                return Step::Failed;
            }
            sl.created = true;
        }
        w->started = Now();
        w->until = w->started + w->seconds;
        sl.current = w;
        w->active = true;
        w->viaTrampoline = sl.hookAt != sl.target;
        MH_STATUS s = LpcMhEnable((void*)sl.hookAt);
        if (s != MH_OK) { w->active = false; sl.current = nullptr; *why = std::string("enable failed: ") + MH_StatusToString(s); return Step::Failed; }
        char b[64];
        _snprintf_s(b, _TRUNCATE, "recording %.1f s", w->seconds);
        a.oldv = "-";
        a.newv = b;
        a.watchSeconds = w->seconds + 2;  // a crash or errors while hooked roll it back (stops the watch)
        a.undo = [w](std::string*) { Finish(w); return true; };
        a.extra["watch_id"] = w->id;
        return Step::Done;
    };
    Json r = Submit(j);
    if (!r.flag("ok")) { w->failed = true; return r; }
    if (req.get("wait") && !req.flag("wait")) { r["watch_id"] = w->id; r["note"] = "running; 'watches' shows it, the file comes when it ends"; return r; }
    double deadline = Now() + seconds + 20;
    while (!w->written && Now() < deadline) Sleep(100);
    EnterCriticalSection(&g_lock);
    Json s = w->written ? w->summary : Json();
    LeaveCriticalSection(&g_lock);
    if (!w->written) { r["note"] = "still recording (game paused or loading?): see 'watches'"; return r; }
    s["change_id"] = r["id"];
    return s;
}

Json WatchList() {
    Json list = Json::Array();
    if (!g_init) return list;
    EnterCriticalSection(&g_lock);
    for (Watch* w : g_watches) {
        Json j = Json::Object();
        j["id"] = w->id;
        j["target"] = Where(w->target);
        j["agent"] = w->agent;
        j["state"] = w->failed ? "failed" : w->active ? "recording" : w->written ? "done" : w->finished ? "writing" : "queued";
        j["calls"] = (long)w->count;
        if (w->written) j["file"] = w->file;
        list.push(j);
    }
    LeaveCriticalSection(&g_lock);
    return list;
}

Json WatchStop(int id) {
    Json r = Json::Object();
    Watch* found = nullptr;
    if (g_init) {
        EnterCriticalSection(&g_lock);
        for (Watch* w : g_watches) if (w->id == id) found = w;
        LeaveCriticalSection(&g_lock);
    }
    if (!found || !found->active) { r["ok"] = false; r["error"] = "no recording watch " + std::to_string(id); return r; }
    found->until = 0;  // the next safe point ends it
    r["ok"] = true;
    r["note"] = "ends at the next frame; 'watches' shows the file";
    return r;
}

void WatchSafePoint() {
    if (!g_init) return;
    double now = Now();
    EnterCriticalSection(&g_lock);
    for (Watch* w : g_watches)
        if (w->active && now >= w->until) Finish(w);
    LeaveCriticalSection(&g_lock);
}

}  // namespace door
