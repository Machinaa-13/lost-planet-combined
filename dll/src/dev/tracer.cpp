// "Who started this" for sounds and effects, and the stale-pointer sweep (Tracer, 2026-11-29). Dev copies only:
// hooked when the door is on in a test copy ([Dev] Door=1 + NoActivate=1, as make_game_copy.ps1 sets them) or with
// [Dev] Tracer=1; [Dev] Tracer=0 = never. Chris's copy (no NoActivate) gets no hook. Notes: notes\door.md
// "Who started this: who, sound / effect origins, the stale-pointer sweep (Tracer)", Tracer.md (shared folder).
//
// 1. Origins. Every sound and effect start is recorded with a short caller chain (return addresses found on the stack
//    the way memwatch scans it; LP2 frames named with LPC.sym, ours with our PDB through dbghelp: module, function,
//    source file and line):
//    * SE: sSound::queueSe 0x0057D670 (EAX = rSoundRequest*, 9 stack args, RET 0x24), the one function every SE wrapper
//      ends in (0x00577010 plain, 0x00577060 at a position, 0x00577090 attached, uEffect::vfunc_75's effect sounds,
//      ... 25 wrappers; lp1_cuelog / lp1_unitsfx hook three of the wrappers, so this sits under all of them). Queue
//      entry: arg1 request, arg2 owner, arg3 -> 16 bytes (position, or unit + joint for attached), arg5 type
//      (1 = play; 2 stop, 3/4 pause/resume, 5 parameters), arg6 sub (0 plain, 1 position, 2 attached), arg8 unit.
//    * streams: the stream queue 0x0057D740 (same layout; stream request 0x005778F0 is ui_music's hook): type 1 = start.
//    * effects: uEffect::uEffect 0x005B17D0 (thiscall, RET; every uEffect / uPlanetEffect* is built through it). Its
//      EFL (mpEffectList +0xF0, path at +4) is read 50 ms later. (uEffect::vfunc_44 0x005B62A0, the "set-up" Toolsmith
//      named, runs per element per frame: 4,200 calls/s from uEffect::updateElementsFollow in quiet s104.)
//    Records go into two lock-free rings (8,192 sounds, 4,096 effects; VirtualAlloc'd, so the sweep never sees them).
//    The game thread (door safe point) binds each new SE / stream voice to the oldest unbound request of the same
//    rSoundRequest + owner from the last second. "by" = the first frame that is not LP2's sound / effect plumbing and
//    not one of our pass-through detours (a DLL frame right above an exe function whose entry is patched).
//    Door: `who <addr|u<ref>|BANK:REQ|efl text|last [n] [se|stream|fx]|voices|stats|events on|off>`.
//    Events (opt-in: `who events on` / [Dev] TracerEvents=1; rate-limited: one per path + request + starter per 0.25 s,
//    at most 30 a second): sound_started {path, bank, request, owner, sub, stream, by, seq}, effect_spawned {efl, addr,
//    by, seq}. F11 panel "Sounds & effects": live voices (bank, request, owner, age vs wave length (our banks: Loop's
//    .srq / .spc parser), starter), Stop, live effects.
// 2. Stale-pointer sweep. After each stage change, once the quarantine (dev\quarantine.cpp, `quarantine on`) holds the
//    old area's freed units, every writable section of our DLLs (dinput8.dll, lpc_game.dll) is scanned for dwords that
//    point into a held block; each holder is logged with module + symbol + offset before it can write:
//      "stale sweep: dinput8.dll .data lp1_vsmove.obj g_turnUnit+0x0 (dinput8.dll+0x1A2B0) -> freed uVs05 0x12179920
//       +0x0 (freed 0.4 s ago)"
//    door `quarantine sweep [heap] | plant <u<ref>|0xaddr|player> | unplant | last`, event stale_pointer, LPC.log.
//    `heap` also walks the process heap (our std containers; noisy). A LiveUnit (liveunit.h) holding a freed unit is
//    reported as safe.
#include "../lpc.h"
#include "../door/door_internal.h"
#include "../door/door.h"
#include "../lp2_locks.h"
#include "../liveunit.h"
#include "imgui.h"
#include <dbghelp.h>
#include <intrin.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace door {
void ProbeEvent(const char* kind, const Json& data);   // door\probe.cpp
bool ProbeUnitRef(const std::string& ref, uint8_t** addr, std::string* cls, std::string* why);   // door\probe.cpp
std::string ProbeClassName(const void* obj);
}
bool Lp1SoundLoopBankLengths(const char* path, std::map<int, std::pair<float, bool>>* out);   // lp1\lp1_soundloop.cpp
struct QuarantineBlock { DWORD lo, hi; double freedAgo; char cls[48]; };
int QuarantineSnapshot(QuarantineBlock* out, int max, bool* on, long* heldTotal);   // dev\quarantine.cpp
bool OverlayOpen();

using door::Json;

// the planted stale pointer for the sweep's own test (`quarantine sweep plant`): plain .data, never written through
volatile DWORD g_tracerPlanted = 0;
LiveUnit g_tracerPlantedLive;

// LiveUnit 2026-11-30: data the sweep leaves out (register snapshots of a fault, RNG state ...): words there are copies,
// never pointers anyone keeps to use. Listed in the sweep's JSON as "ignored".
struct SweepIgnore { DWORD lo, hi; const char* why; };
SweepIgnore g_sweepIgnore[32];
volatile LONG g_sweepIgnoreN;
void TracerSweepIgnore(const void* lo, unsigned bytes, const char* why) {
    LONG i = InterlockedIncrement(&g_sweepIgnoreN) - 1;
    if (i >= 32) return;
    g_sweepIgnore[i] = {(DWORD)(uintptr_t)lo, (DWORD)(uintptr_t)lo + bytes, why ? why : "?"};
}

namespace {

typedef unsigned char u8;
BYTE** const kSound = (BYTE**)0x0185289C;   // sPlanet2Sound* (an sSound)
constexpr DWORD kSeVoices = 0x20, kSeVoiceSize = 0x4E0, kSeVoiceN = 128;
constexpr DWORD kStVoices = 0x27020, kStVoiceSize = 0x800, kStVoiceN = 16, kStVoiceCount = 0x3CEEC;

bool g_on, g_events;
double g_spUs, g_spMaxUs;
long g_spN;
volatile bool g_panelUnfold;
DWORD g_gameTid;

double Now() { return door::Now(); }
template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool RdPath(const void* res, char* b, size_t n) {   // MT resource path at +4
    __try {
        const char* s = (const char*)res + 4;
        size_t i = 0;
        for (; i + 1 < n && s[i]; i++) b[i] = s[i];
        b[i] = 0;
        return i > 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) { b[0] = 0; return false; }
}
// MissionDiff 2026-12-02: the name of an effect LP2 had already freed (pooled event / provider effects of
// FUN_00843c40) was read from reused memory: garbage, sometimes not UTF-8, which broke whole door `events` answers.
// Only a live effect's name is read (cUnit alive flags +4 & 7 = 1 / 2, as LiveUnit), and only printable text is kept.
bool FxAlive(DWORD obj) {
    DWORD fl = 0;
    if (!obj || !Rd((const void*)(uintptr_t)(obj + 4), &fl)) return false;
    fl &= 7;
    return fl == 1 || fl == 2;
}
bool PathText(const char* b) {
    if (!b[0]) return false;
    for (const unsigned char* q = (const unsigned char*)b; *q; q++)
        if (*q < 0x20 || *q > 0x7E) return false;
    return true;
}
// Sound12 / MissionDiff 2026-12-02: every game string the tracer puts into a door answer or event (paths read from
// memory, caller names) goes through Clean: bytes outside printable ASCII become '?', so no answer is ever invalid UTF-8.
std::string Clean(const char* b) {
    std::string o(b ? b : "");
    for (char& ch : o) if ((unsigned char)ch < 0x20 || (unsigned char)ch > 0x7E) ch = '?';
    return o;
}
std::string Clean(const std::string& b) { return Clean(b.c_str()); }
bool FxName(DWORD obj, char* b, size_t n) {
    b[0] = 0;
    DWORD e = 0;
    if (!FxAlive(obj) || !Rd((const void*)(uintptr_t)(obj + 0xF0), &e) || !e) return false;
    if (!RdPath((const void*)(uintptr_t)e, b, n) || !PathText(b)) { b[0] = 0; return false; }
    return true;
}
std::string Hex(DWORD v) { char b[16]; _snprintf_s(b, _TRUNCATE, "0x%08X", (unsigned)v); return b; }

// ---------------------------------------------------------------- our modules, stack scan
volatile DWORD g_hostLo, g_hostHi, g_modLo, g_modHi;
void RefreshModules() {
    if (!g_hostLo) {
        HMODULE m = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)&RefreshModules, &m);
        if (m) {
            auto* nt = (IMAGE_NT_HEADERS*)((BYTE*)m + ((IMAGE_DOS_HEADER*)m)->e_lfanew);
            g_hostHi = (DWORD)(uintptr_t)m + nt->OptionalHeader.SizeOfImage;
            g_hostLo = (DWORD)(uintptr_t)m;
        }
    }
    // split build: the host loads a copy of the module (lpc_game.<pid>.<n>.dll, module\modhost.cpp)
    HMODULE g = GetModuleHandleW(L"lpc_game.dll");
    if (!g) { std::string c = door::ModuleStatus().str("copy"); if (!c.empty()) g = GetModuleHandleA(c.c_str()); }
    if (g) {
        auto* nt = (IMAGE_NT_HEADERS*)((BYTE*)g + ((IMAGE_DOS_HEADER*)g)->e_lfanew);
        g_modLo = (DWORD)(uintptr_t)g;
        g_modHi = g_modLo + nt->OptionalHeader.SizeOfImage;
    } else g_modLo = g_modHi = 0;
}
inline bool InExe(DWORD v) { return v >= 0x00401000 && v < 0x01300000; }
inline bool InOurs(DWORD v) { return (v >= g_hostLo && v < g_hostHi) || (v >= g_modLo && v < g_modHi); }
bool AfterCall(DWORD r) {   // a return address: a call instruction ends right before it (memwatch's test)
    const BYTE* p = (const BYTE*)r;
    if (p[-5] == 0xE8) return true;
    if (p[-2] == 0xFF && ((p[-1] >> 3) & 7) == 2) return true;
    if (p[-3] == 0xFF && ((p[-2] >> 3) & 7) == 2) return true;
    if (p[-6] == 0xFF && ((p[-5] >> 3) & 7) == 2) return true;
    if (p[-7] == 0xFF && ((p[-6] >> 3) & 7) == 2) return true;
    return false;
}
int ScanStackRaw(const DWORD* sp, DWORD first, DWORD* out, int max, int depth) {
    int n = 0;
    if (first && max > 0) out[n++] = first;
    DWORD base = (DWORD)(uintptr_t)((NT_TIB*)NtCurrentTeb())->StackBase;
    DWORD lim = ((DWORD)(uintptr_t)sp < base) ? (base - (DWORD)(uintptr_t)sp) / 4 : 0;
    if ((DWORD)depth > lim) depth = (int)lim;
    __try {
        for (int i = 0; i < depth && n < max; i++) {
            DWORD v = sp[i];
            if (!(InExe(v) || InOurs(v)) || !AfterCall(v)) continue;
            if (n && out[n - 1] == v) continue;
            out[n++] = v;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    return n;
}

// ---------------------------------------------------------------- names (LPC.sym for LP2, our PDB for us)
std::mutex g_symM;
bool g_symInit, g_symOk;
DWORD64 g_symHost, g_symMod;
std::unordered_map<DWORD, std::string> g_names;
std::string Narrow(const std::wstring& w) {
    char b[MAX_PATH * 3];
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, b, sizeof b, nullptr, nullptr);
    return b;
}
// Our PDB next to the game: the build's PDB path is in the image's CodeView record. When the game folder has no copy
// of it, or an older / other-sized one, copy it there first (install_build.ps1 does that too, but an install through
// another script, e.g. a train's, may not). The build folder's PDB is only read for the copy, never kept open.
void PdbToGameDir(DWORD base) {
    __try {
        auto* nt = (IMAGE_NT_HEADERS*)((BYTE*)(uintptr_t)base + ((IMAGE_DOS_HEADER*)(uintptr_t)base)->e_lfanew);
        IMAGE_DATA_DIRECTORY dd = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_DEBUG];
        auto* d = (IMAGE_DEBUG_DIRECTORY*)((BYTE*)(uintptr_t)base + dd.VirtualAddress);
        for (DWORD i = 0; dd.VirtualAddress && i < dd.Size / sizeof(IMAGE_DEBUG_DIRECTORY); i++) {
            if (d[i].Type != IMAGE_DEBUG_TYPE_CODEVIEW || !d[i].AddressOfRawData) continue;
            const BYTE* cv = (const BYTE*)(uintptr_t)base + d[i].AddressOfRawData;
            if (memcmp(cv, "RSDS", 4)) continue;
            const char* src = (const char*)cv + 24;   // RSDS, GUID (16), age (4), path
            wchar_t ws[MAX_PATH], dst[MAX_PATH];
            if (!MultiByteToWideChar(CP_UTF8, 0, src, -1, ws, MAX_PATH)) return;
            const wchar_t* name = wcsrchr(ws, L'\\');
            name = name ? name + 1 : ws;
            swprintf_s(dst, L"%s\\%s", g_gameDir.c_str(), name);
            if (!_wcsicmp(ws, dst)) return;
            WIN32_FILE_ATTRIBUTE_DATA a{}, b{};
            if (!GetFileAttributesExW(ws, GetFileExInfoStandard, &a)) return;   // build folder gone: keep what is here
            bool have = GetFileAttributesExW(dst, GetFileExInfoStandard, &b) != 0;
            if (have && a.nFileSizeLow == b.nFileSizeLow && a.nFileSizeHigh == b.nFileSizeHigh &&
                CompareFileTime(&a.ftLastWriteTime, &b.ftLastWriteTime) <= 0) return;
            BOOL ok = CopyFileW(ws, dst, FALSE);
            Log("tracer: %s %ls -> game folder", ok ? "copied" : "could not copy", name);
            return;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}
void SymLoadOne(DWORD lo, DWORD64* loaded) {   // under g_symM
    if (!lo || *loaded == lo) return;
    HANDLE proc = GetCurrentProcess();
    if (*loaded) SymUnloadModule64(proc, *loaded);
    PdbToGameDir(lo);
    wchar_t path[MAX_PATH];
    GetModuleFileNameW((HMODULE)(uintptr_t)lo, path, MAX_PATH);
    auto* nt = (IMAGE_NT_HEADERS*)((BYTE*)(uintptr_t)lo + ((IMAGE_DOS_HEADER*)(uintptr_t)lo)->e_lfanew);
    DWORD64 b = SymLoadModuleExW(proc, nullptr, path, nullptr, lo, nt->OptionalHeader.SizeOfImage, nullptr, 0);
    if (!b && GetLastError() == ERROR_SUCCESS) b = lo;   // already loaded
    *loaded = lo;
    IMAGEHLP_MODULE64 mi = {sizeof mi};
    bool pdb = SymGetModuleInfo64(proc, lo, &mi) && (mi.SymType == SymPdb || mi.SymType == SymDeferred);
    Log("tracer: symbols for %s: %s", Narrow(path).c_str(), pdb ? "PDB" : "none (names show as module+offset)");
}
void SymEnsure() {   // under g_symM
    if (!g_symInit) {
        g_symInit = true;
        HANDLE proc = GetCurrentProcess();
        // the PDB next to the DLL in the game copy (install_build.ps1 copies it), never the build folder's: a PDB
        // dbghelp holds open there would make the next build fail
        SymSetOptions(SymGetOptions() | SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS | SYMOPT_LOAD_LINES | SYMOPT_IGNORE_CVREC |
                      SYMOPT_FAIL_CRITICAL_ERRORS | SYMOPT_NO_PROMPTS);
        std::string sp = Narrow(g_gameDir);
        g_symOk = SymInitialize(proc, sp.c_str(), FALSE) != 0;
        if (!g_symOk) { SymSetSearchPath(proc, sp.c_str()); g_symOk = true; }   // crash.cpp initialised it already
    }
    if (g_hostLo) SymLoadOne(g_hostLo, &g_symHost);
    if (g_modLo && g_symMod != g_modLo) {
        for (auto it = g_names.begin(); it != g_names.end();) it = (it->first >= g_modLo && it->first < g_modHi) ? g_names.erase(it) : std::next(it);
        SymLoadOne(g_modLo, &g_symMod);
    }
}
std::string ShortFn(const char* n) {
    std::string s(n);
    const char* kAnon = "`anonymous namespace'::";
    size_t p;
    while ((p = s.find(kAnon)) != std::string::npos) s.erase(p, strlen(kAnon));
    return s;
}
bool OurSym(DWORD a, std::string* fn, DWORD* disp, std::string* file, DWORD* line) {   // under g_symM
    HANDLE proc = GetCurrentProcess();
    char sbuf[sizeof(SYMBOL_INFO) + 256] = {};
    auto* si = (SYMBOL_INFO*)sbuf;
    si->SizeOfStruct = sizeof(SYMBOL_INFO);
    si->MaxNameLen = 255;
    DWORD64 d = 0;
    if (!SymFromAddr(proc, a, &d, si)) return false;
    IMAGEHLP_MODULE64 mi = {sizeof mi};
    if (!SymGetModuleInfo64(proc, a, &mi) || mi.SymType != SymPdb) return false;   // exports only: not a real name
    *fn = ShortFn(si->Name);
    *disp = (DWORD)d;
    IMAGEHLP_LINE64 li = {sizeof li};
    DWORD ld = 0;
    if (file && SymGetLineFromAddr64(proc, a, &ld, &li) && li.FileName) {
        const char* s = strrchr(li.FileName, '\\');
        *file = s ? s + 1 : li.FileName;
        *line = li.LineNumber;
    }
    return true;
}
const char* ModName(DWORD a) { return (a >= g_modLo && a < g_modHi) ? "lpc_game.dll" : "dinput8.dll"; }
DWORD ModBase(DWORD a) { return (a >= g_modLo && a < g_modHi) ? g_modLo : g_hostLo; }

// "0x00577089 FUN_00577060+0x29" / "dinput8.dll!PlayAt+0x3C (lp1_unitsfx.cpp:281)" / "kernel32.dll+0x1234"
std::string FrameName(DWORD a) {
    if (!a) return "?";
    char b[320];
    if (InExe(a) || (a >= 0x00400000 && a < 0x00400000 + kExeSizeOfImage)) {
        DWORD off = 0;
        const char* n = SymbolNear(a, &off);
        if (n) _snprintf_s(b, _TRUNCATE, "0x%08X %s+0x%X", (unsigned)a, n, (unsigned)off);
        else _snprintf_s(b, _TRUNCATE, "0x%08X", (unsigned)a);
        return b;
    }
    if (!g_hostLo) RefreshModules();
    if (InOurs(a)) {
        std::lock_guard<std::mutex> l(g_symM);
        auto it = g_names.find(a);
        if (it != g_names.end()) return it->second;
        SymEnsure();
        std::string fn, file;
        DWORD disp = 0, line = 0;
        if (OurSym(a, &fn, &disp, &file, &line)) {
            if (!file.empty()) _snprintf_s(b, _TRUNCATE, "%s!%s+0x%X (%s:%u)", ModName(a), fn.c_str(), (unsigned)disp, file.c_str(), (unsigned)line);
            else _snprintf_s(b, _TRUNCATE, "%s!%s+0x%X", ModName(a), fn.c_str(), (unsigned)disp);
        } else _snprintf_s(b, _TRUNCATE, "%s+0x%X", ModName(a), (unsigned)(a - ModBase(a)));
        if (g_names.size() < 20000) g_names[a] = b;
        return b;
    }
    HMODULE m = nullptr;
    char mod[MAX_PATH] = "";
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)(uintptr_t)a, &m) &&
        GetModuleFileNameA(m, mod, MAX_PATH)) {
        const char* s = strrchr(mod, '\\');
        _snprintf_s(b, _TRUNCATE, "%s+0x%X", s ? s + 1 : mod, (unsigned)(a - (DWORD)(uintptr_t)m));
    } else _snprintf_s(b, _TRUNCATE, "0x%08X", (unsigned)a);
    return b;
}

// a data address in our modules: "dinput8.dll .data lp1_vsmove.obj g_turnUnit+0x0 (dinput8.dll+0x1A2B0)"
std::string DataName(DWORD a, const char* section, std::string* key = nullptr) {
    char b[400];
    std::string sym, obj;
    DWORD disp = 0;
    {
        std::lock_guard<std::mutex> l(g_symM);
        SymEnsure();
        HANDLE proc = GetCurrentProcess();
        char sbuf[sizeof(SYMBOL_INFO) + 256] = {};
        auto* si = (SYMBOL_INFO*)sbuf;
        si->SizeOfStruct = sizeof(SYMBOL_INFO);
        si->MaxNameLen = 255;
        DWORD64 d = 0;
        IMAGEHLP_MODULE64 mi = {sizeof mi};
        if (SymFromAddr(proc, a, &d, si) && SymGetModuleInfo64(proc, a, &mi) && mi.SymType == SymPdb && d < 0x10000) {
            sym = ShortFn(si->Name);
            disp = (DWORD)d;
            DWORD parent = 0;   // file statics: the lexical parent is the compiland (the .obj)
            WCHAR* pn = nullptr;
            if (SymGetTypeInfo(proc, si->ModBase, si->Index, TI_GET_LEXICALPARENT, &parent) &&
                SymGetTypeInfo(proc, si->ModBase, parent, TI_GET_SYMNAME, &pn) && pn) {
                std::string o = Narrow(pn);
                LocalFree(pn);
                DWORD tag = 0;
                SymGetTypeInfo(proc, si->ModBase, parent, TI_GET_SYMTAG, &tag);
                if (tag == 5) sym = ShortFn(o.c_str()) + "()::" + sym;   // SymTagFunction: a function's static
                else { size_t s = o.find_last_of("\\/"); obj = s == std::string::npos ? o : o.substr(s + 1); }
            }
        }
    }
    if (key) *key = std::string(ModName(a)) + " " + section + " " + obj + (obj.empty() ? "" : " ") + (sym.empty() ? "?" : sym);
    if (!sym.empty())
        _snprintf_s(b, _TRUNCATE, "%s %s %s%s%s+0x%X (%s+0x%X)", ModName(a), section, obj.c_str(), obj.empty() ? "" : " ", sym.c_str(),
                    (unsigned)disp, ModName(a), (unsigned)(a - ModBase(a)));
    else
        _snprintf_s(b, _TRUNCATE, "%s %s (%s+0x%X)", ModName(a), section, ModName(a), (unsigned)(a - ModBase(a)));
    return b;
}

// ---------------------------------------------------------------- origin records
enum : uint8_t { kSe = 1, kStream = 2, kFx = 3 };
constexpr int kChain = 12;
struct Rec {
    volatile LONG seq;      // index + 1 once complete
    uint8_t kind, sub, n, pad;
    DWORD tid;
    double t;
    DWORD frame;
    DWORD obj;              // rSoundRequest / rSoundStreamRequest / uEffect
    int req, owner;
    DWORD unit;
    DWORD pos[4];
    DWORD chain[kChain];
    uint8_t exact;          // > 0: chain[exact] is the exact caller of a hooked wrapper (TracerNoteCaller), all before it sure
    char path[64];
};
struct Side {               // filled later (helper thread / game thread), keyed by seq
    volatile LONG seq;
    char by[160];
    char efl[96];           // effects: the EFL path (0.1 s after the ctor)
    char cls[40];           // effects: the class then (MtObject = already destroyed)
    DWORD vt;               // effects: the vtable then (the final class)
    bool gone;              // effects: already freed / not alive when the name was read (no name then)
    volatile LONG boundSeq; // game thread: the voice this request was bound to
};
struct Ring {
    int n = 0;              // power of 2
    Rec* rec = nullptr;
    Side* side = nullptr;
    volatile LONG head = 0;
    volatile LONG calls = 0;
    volatile LONG64 ticks = 0;
};
Ring g_snd, g_fx;
LARGE_INTEGER g_qpf;

void RingInit(Ring& r, int n) {
    r.n = n;
    r.rec = (Rec*)VirtualAlloc(nullptr, sizeof(Rec) * n, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    r.side = (Side*)VirtualAlloc(nullptr, sizeof(Side) * n, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
}
Rec* Begin(Ring& r, LONG* idx) {
    LONG i = InterlockedIncrement(&r.head) - 1;
    Rec* x = &r.rec[i & (r.n - 1)];
    x->seq = 0;
    *idx = i;
    return x;
}
void End(Rec* x, LONG i) { MemoryBarrier(); x->seq = i + 1; }
bool Get(const Ring& r, LONG i, Rec* out) {   // copy of record i (0-based), false if overwritten / not complete
    if (i < 0 || !r.rec) return false;
    const Rec* x = &r.rec[i & (r.n - 1)];
    if (x->seq != i + 1) return false;
    *out = *x;
    MemoryBarrier();
    return x->seq == i + 1;
}
const Side* SideOf(const Ring& r, LONG i) {
    const Side* s = &r.side[i & (r.n - 1)];
    return s->seq == i + 1 ? s : nullptr;
}

void CopyGuard(void* d, const void* s, size_t n) {
    __try { memcpy(d, s, n); } __except (EXCEPTION_EXECUTE_HANDLER) { memset(d, 0, n); }
}

// Our detours of the SE / stream wrappers (lp1_cuelog hkSePlay / hkSePlayAt, lp1_unitsfx hkSeAttach, ui_music
// hkStreamRequest) note where their return address sits: their caller is then exact, no stack-scan guess (the words
// between a detour and its caller are often left-overs of earlier calls).
struct NoteT { DWORD* slot; DWORD ret; };
thread_local NoteT t_note;
int ScanOurs(const DWORD* from, const DWORD* to, DWORD* out) {   // the first return address into our DLLs in [from, to)
    __try {
        for (const DWORD* q = from; q < to; q++) if (InOurs(*q) && AfterCall(*q)) { *out = *q; return 1; }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    return 0;
}
int Chain(DWORD* sp, DWORD* out, uint8_t* exact) {   // sp: [0] = the return address into the wrapper
    DWORD* ns = t_note.slot;
    *exact = 0;
    DWORD v = 0;
    if (ns > sp && ns < sp + 2048 && Rd(ns, &v) && v == t_note.ret && v) {
        int n = 0;
        out[n++] = sp[0];
        n += ScanOurs(sp + 1, ns, out + n);   // the detour's own call of the trampoline
        *exact = (uint8_t)n;
        out[n++] = v;
        return n + ScanStackRaw(ns + 1, 0, out + n, kChain - n, 1024);
    }
    return ScanStackRaw(sp + 1, sp[0], out, kChain, 1024);
}

// sp: the queue function's entry stack: [0] return, [1] sSound, [2] request, [3] owner, [4] -> 16 bytes, [5] byte,
// [6] type, [7] sub, [8], [9] unit
extern "C" void __cdecl TrQueued(int which, DWORD res, DWORD* sp) {
    if (!g_on || sp[6] != 1 || !res) return;
    LARGE_INTEGER a, b;
    QueryPerformanceCounter(&a);
    Ring& r = g_snd;
    LONG i;
    Rec* x = Begin(r, &i);
    x->kind = which == 1 ? kSe : kStream;
    x->sub = (uint8_t)sp[7];
    x->tid = GetCurrentThreadId();
    x->t = (double)a.QuadPart / (double)g_qpf.QuadPart;
    x->frame = (DWORD)door::SafePointCount();
    x->obj = res;
    x->req = (int)sp[2];
    x->owner = (int)sp[3];
    x->unit = sp[9];
    CopyGuard(x->pos, (const void*)sp[4], 16);
    RdPath((const void*)res, x->path, sizeof x->path);
    x->n = (uint8_t)Chain(sp, x->chain, &x->exact);
    End(x, i);
    QueryPerformanceCounter(&b);
    InterlockedIncrement(&r.calls);
    InterlockedExchangeAdd64(&r.ticks, b.QuadPart - a.QuadPart);
}
void* oQueueSe;
void* oQueueStream;
__declspec(naked) void hkQueueSe() {
    __asm {
        pushad
        pushfd
        lea ecx, [esp + 36]   // the entry stack (return address)
        push ecx
        push eax              // EAX = the request resource
        push 1
        call TrQueued
        add esp, 12
        popfd
        popad
        jmp [oQueueSe]
    }
}
__declspec(naked) void hkQueueStream() {
    __asm {
        pushad
        pushfd
        lea ecx, [esp + 36]
        push ecx
        push eax
        push 2
        call TrQueued
        add esp, 12
        popfd
        popad
        jmp [oQueueStream]
    }
}

using FxCtor_t = void*(__fastcall*)(void* self, void* edx);
FxCtor_t oFxCtor;
void* __fastcall hkFxCtor(void* self, void* edx) {
    void* ret = oFxCtor(self, edx);
    if (g_on && self) {
        LARGE_INTEGER a, b;
        QueryPerformanceCounter(&a);
        DWORD* sp = (DWORD*)_AddressOfReturnAddress();
        Ring& r = g_fx;
        LONG i;
        Rec* x = Begin(r, &i);
        x->kind = kFx;
        x->sub = 0;
        x->tid = GetCurrentThreadId();
        x->t = (double)a.QuadPart / (double)g_qpf.QuadPart;
        x->frame = (DWORD)door::SafePointCount();
        x->obj = (DWORD)(uintptr_t)self;
        x->req = x->owner = -1;
        x->unit = 0;
        memset(x->pos, 0, sizeof x->pos);
        x->path[0] = 0;
        x->n = (uint8_t)ScanStackRaw(sp + 1, sp[0], x->chain, kChain, 1024);
        x->exact = 0;
        End(x, i);
        QueryPerformanceCounter(&b);
        InterlockedIncrement(&r.calls);
        InterlockedExchangeAdd64(&r.ticks, b.QuadPart - a.QuadPart);
    }
    return ret;
}

// ---------------------------------------------------------------- "by": the starter
bool Patched(DWORD fn) { BYTE c = 0; return fn && Rd((void*)(uintptr_t)fn, &c) && (c == 0xE9 || c == 0xEB); }
bool SoundPlumbing(DWORD a) { return a >= 0x0056C000 && a < 0x00581000; }   // sSound itself
bool FxPlumbing(DWORD a) {
    if (a >= 0x00DDFB80 && a < 0x00DDFCE0) return true;   // FUN_00ddfb80: the uPlanetEffect* base ctor
    DWORD off = 0;
    const char* n = SymbolNear(a, &off);
    if (!n) return false;
    return !strncmp(n, "uEffect::", 9) || !strncmp(n, "uBaseEffect", 11) || !strncmp(n, "uPlanetEffect", 13) ||
           strstr(n, "::MyDTI::newInstance") || !strncmp(n, "MtDTI::", 7) || !strcmp(n, "sPlanetEffectVFR::createEffect");
}
// A scanned stack word can be a stale return address left by an earlier call (seen: sResource::addRef+0x44 between
// hkSePlayAt and its real caller). A direct call (E8) names its target: the frame is kept only if that target is the
// function the frame inside it belongs to (or one we patched, when that frame is our detour). Indirect calls can't be
// checked and are kept.
std::unordered_map<DWORD, DWORD> g_fnStart;   // our frames -> function start (under g_symM)
DWORD FnStart(DWORD a) {
    if (InExe(a)) { DWORD off = 0; return SymbolNear(a, &off) ? a - off : 0; }
    if (!InOurs(a)) return 0;
    std::lock_guard<std::mutex> l(g_symM);
    auto it = g_fnStart.find(a);
    if (it != g_fnStart.end()) return it->second;
    SymEnsure();
    char sbuf[sizeof(SYMBOL_INFO) + 256] = {};
    auto* si = (SYMBOL_INFO*)sbuf;
    si->SizeOfStruct = sizeof(SYMBOL_INFO);
    si->MaxNameLen = 255;
    DWORD64 d = 0;
    DWORD f = SymFromAddr(GetCurrentProcess(), a, &d, si) ? (DWORD)si->Address : 0;
    if (g_fnStart.size() < 20000) g_fnStart[a] = f;
    return f;
}
// 1 = a call whose target we know (E8 rel32, or FF 15 [abs] whose pointer leads into the exe / our DLLs), 2 = FF 15 into
// another module (an import: kernel32, ...; its frame can't be the caller of LP2 / our code), 0 = can't tell (call reg,
// call [reg+x], or a pointer to private memory such as a MinHook trampoline)
int DirectTarget(DWORD r, DWORD* t) {
    BYTE op = 0, op2 = 0;
    int32_t rel = 0;
    if (Rd((void*)(uintptr_t)(r - 5), &op) && op == 0xE8 && Rd((void*)(uintptr_t)(r - 4), &rel)) { *t = r + (DWORD)rel; return 1; }
    DWORD abs = 0, tgt = 0;
    if (Rd((void*)(uintptr_t)(r - 6), &op) && op == 0xFF && Rd((void*)(uintptr_t)(r - 5), &op2) && op2 == 0x15 &&
        Rd((void*)(uintptr_t)(r - 4), &abs) && Rd((void*)(uintptr_t)abs, &tgt) && tgt) {
        if (InExe(tgt) || InOurs(tgt)) { *t = tgt; return 1; }
        HMODULE m = nullptr;
        if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)(uintptr_t)tgt, &m) && m) return 2;
    }
    return 0;
}
DWORD Follow(DWORD t) {   // a patched entry (our MinHook detours: E9 rel32) -> where it jumps
    BYTE op = 0;
    int32_t rel = 0;
    if (Rd((void*)(uintptr_t)t, &op) && op == 0xE9 && Rd((void*)(uintptr_t)(t + 1), &rel)) return t + 5 + (DWORD)rel;
    return t;
}
bool Calls(DWORD t, DWORD inner) {   // a direct call to t can be the caller of the frame at `inner`
    DWORD fs = FnStart(inner), ft = Follow(t);
    return !fs || t == fs || ft == fs || (ft != t && InOurs(inner));
}
// chain[0] is exact. Indirect calls are kept tentatively; a direct call is matched against those (newest first) and
// the last sure frame: the one it calls is kept, the tentative ones between are stale. No match: this one is stale.
void Validate(const Rec& r, bool* valid) {
    if (!r.n) return;
    for (int i = 0; i <= r.exact && i < r.n; i++) valid[i] = true;
    int pending[kChain], np = 0, anchor = r.exact < r.n ? r.exact : 0;
    for (int i = anchor + 1; i < r.n; i++) {
        DWORD t = 0;
        int kind = DirectTarget(r.chain[i], &t);
        if (kind == 0) { valid[i] = true; pending[np++] = i; continue; }
        if (kind == 2) { valid[i] = false; continue; }   // a call into an import: a left-over word
        int hit = -1;
        for (int k = np - 1; k >= 0 && hit < 0; k--) if (Calls(t, r.chain[pending[k]])) hit = k;
        if (hit < 0 && Calls(t, r.chain[anchor])) hit = -2;
        if (hit == -1) { valid[i] = false; continue; }
        for (int k = (hit == -2 ? 0 : hit + 1); k < np; k++) valid[pending[k]] = false;
        valid[i] = true;
        anchor = i;
        np = 0;
    }
}
std::string ByOf(const Rec& r, int* at = nullptr) {
    bool prevPatched = false;
    bool valid[kChain] = {};
    Validate(r, valid);
    for (int i = 0; i < r.n; i++) {
        if (!valid[i]) continue;
        DWORD a = r.chain[i];
        if (InExe(a)) {
            bool plumbing = r.kind == kFx ? FxPlumbing(a) : SoundPlumbing(a);
            DWORD off = 0;
            prevPatched = SymbolNear(a, &off) && Patched(a - off);
            if (plumbing) continue;
            if (at) *at = i;
            return FrameName(a);
        }
        if (prevPatched) { prevPatched = false; continue; }   // our detour of that function passing the call on
        if (at) *at = i;
        return FrameName(a);
    }
    if (at) *at = -1;
    return r.n ? FrameName(r.chain[r.n - 1]) : "?";
}
const char* SubName(const Rec& r) {
    if (r.kind == kStream) return "stream";
    return r.sub == 0 ? "plain" : r.sub == 1 ? "position" : r.sub == 2 ? "attached" : "other";
}
std::string Bank(const char* path) { const char* s = strrchr(path, '\\'); return s ? s + 1 : path; }
std::string ThreadName(DWORD tid) { return tid == g_gameTid ? "game" : "tid " + std::to_string(tid); }

// ---------------------------------------------------------------- voices (game thread, door safe point)
struct VoiceT { DWORD res = 0; int req = -1, owner = 0; double t0 = 0; LONG seq = 0; bool on = false; };
VoiceT g_se[kSeVoiceN], g_st[kStVoiceN];
struct StopReq { DWORD res; int req, owner; };
std::mutex g_stopM;
std::vector<StopReq> g_stops;
long g_voicesBound, g_voicesUnbound;

struct RawV { bool on; DWORD res; int req, owner; };
bool ReadSeVoice(BYTE* snd, DWORD i, RawV* v) {
    __try {
        BYTE* p = snd + kSeVoices + i * kSeVoiceSize;
        DWORD st = *(DWORD*)(p + 0x10), ss = *(DWORD*)(p + 0x14);
        v->on = (st != 0 && ss != 2) || ss == 1 || ss == 5;
        v->res = *(DWORD*)(p + 0x18);
        v->req = *(int*)(p + 0x1C);
        v->owner = *(int*)(p + 0x24);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool ReadStVoice(BYTE* snd, DWORD i, RawV* v) {
    __try {
        BYTE* p = snd + kStVoices + i * kStVoiceSize;
        DWORD st = *(DWORD*)(p + 0x10), ss = *(DWORD*)(p + 0x14);
        v->on = (st != 0 && ss != 2) || ss == 1 || ss == 5;
        v->res = *(DWORD*)(p + 0x4E8);
        v->req = *(int*)(p + 0x20);
        v->owner = -1;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
// the oldest request of this resource (and owner) from the last second that no voice took yet
LONG Bind(uint8_t kind, DWORD res, int owner, int req, double now) {
    Ring& r = g_snd;
    LONG head = r.head, best = 0;
    for (LONG i = head - 1; i >= 0 && i >= head - 1024; i--) {
        Rec x;
        if (!Get(r, i, &x)) continue;
        if (x.t < now - 1.0) break;
        if (x.kind != kind || x.obj != res) continue;
        if (kind == kSe && owner != -1 && x.owner != -1 && x.owner != owner) continue;
        Side* s = &r.side[i & (r.n - 1)];
        if (s->boundSeq == i + 1) continue;
        best = i + 1;
        (void)req;
    }
    if (best) { r.side[(best - 1) & (r.n - 1)].boundSeq = best; g_voicesBound++; }
    else g_voicesUnbound++;
    return best;
}
void PollVoices() {
    BYTE* snd = nullptr;
    if (!Rd(kSound, &snd) || !snd) return;
    double now = Now();
    for (DWORD i = 0; i < kSeVoiceN; i++) {
        RawV v{};
        if (!ReadSeVoice(snd, i, &v)) v.on = false;
        if (v.on && !v.res) v.on = false;
        VoiceT& T = g_se[i];
        if (T.on && (!v.on || v.res != T.res || v.req != T.req || v.owner != T.owner)) T.on = false;
        if (v.on && !T.on) { T.on = true; T.res = v.res; T.req = v.req; T.owner = v.owner; T.t0 = now; T.seq = Bind(kSe, v.res, v.owner, v.req, now); }
    }
    uint32_t cnt = 0;
    Rd(snd + kStVoiceCount, &cnt);
    if (cnt > kStVoiceN) cnt = kStVoiceN;
    for (DWORD i = 0; i < kStVoiceN; i++) {
        RawV v{};
        if (i >= cnt || !ReadStVoice(snd, i, &v)) v.on = false;
        if (v.on && !v.res) v.on = false;
        VoiceT& T = g_st[i];
        if (T.on && (!v.on || v.res != T.res || v.req != T.req)) T.on = false;
        if (v.on && !T.on) { T.on = true; T.res = v.res; T.req = v.req; T.owner = -1; T.t0 = now; T.seq = Bind(kStream, v.res, -1, v.req, now); }
    }
}
using SeStop_t = void(__fastcall*)(BYTE* snd, void* edx, BYTE* res, int req, int owner, int flag);   // RET 0x10
const SeStop_t SeStop = (SeStop_t)0x005776E0;
void StopOne(const StopReq& s) {
    int32_t refs = 0;
    if (!Rd((BYTE*)(uintptr_t)s.res + 0x44, &refs) || refs < 1) return;   // a freed request (Hang)
    Lp2LockSnap snap;
    __try { BYTE* snd = *kSound; if (snd) SeStop(snd, nullptr, (BYTE*)(uintptr_t)s.res, s.req, s.owner, 1); }
    __except (Lp2LockFault(GetExceptionCode(), snap, "tracer.cpp StopOne")) {}
}
void RunStops() {
    std::vector<StopReq> v;
    { std::lock_guard<std::mutex> l(g_stopM); v.swap(g_stops); }
    for (auto& s : v) StopOne(s);
}

// ---------------------------------------------------------------- wave lengths of our banks (Loop's parser)
std::mutex g_waveM;
std::map<std::string, std::map<int, std::pair<float, bool>>> g_waves;   // lower-case path -> request -> seconds, loop
std::vector<std::string> g_waveWant;
std::string LowerS(std::string s) { for (char& c : s) c = (char)tolower((unsigned char)c); return s; }
float WaveSeconds(const char* path, int req, bool* loop) {   // -1 = unknown (LP2 bank, not loaded yet)
    if (_strnicmp(path, "lpc\\", 4) != 0) return -1;
    std::string k = LowerS(path);
    std::lock_guard<std::mutex> l(g_waveM);
    auto it = g_waves.find(k);
    if (it == g_waves.end()) {
        if (g_waveWant.size() < 64 && std::find(g_waveWant.begin(), g_waveWant.end(), k) == g_waveWant.end()) g_waveWant.push_back(k);
        return -1;
    }
    auto r = it->second.find(req);
    if (r == it->second.end()) return -1;
    if (loop) *loop = r->second.second;
    return r->second.first;
}

// ---------------------------------------------------------------- panel rows (built at the safe point)
struct Row { uint8_t kind; int idx; char path[64]; int req, owner; double age; LONG seq; float wave; bool loop; DWORD res; };
struct FxRow { DWORD addr; char efl[96]; double age; LONG seq; bool live; };
std::mutex g_rowM;
std::vector<Row> g_rows;
std::vector<FxRow> g_fxRows;
double g_rowsAt;
void BuildRows() {
    double now = Now();
    std::vector<Row> rows;
    for (int k = 0; k < 2; k++) {
        VoiceT* V = k == 0 ? g_se : g_st;
        int n = k == 0 ? (int)kSeVoiceN : (int)kStVoiceN;
        for (int i = 0; i < n; i++) {
            if (!V[i].on) continue;
            Row r{};
            r.kind = k == 0 ? kSe : kStream;
            r.idx = i; r.req = V[i].req; r.owner = V[i].owner; r.age = now - V[i].t0; r.seq = V[i].seq; r.res = V[i].res;
            RdPath((void*)(uintptr_t)V[i].res, r.path, sizeof r.path);
            r.wave = WaveSeconds(r.path, r.req, &r.loop);
            rows.push_back(r);
        }
    }
    std::sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) { return a.age < b.age; });
    std::vector<FxRow> fx;
    std::unordered_set<DWORD> live;
    u8* su = nullptr;
    if (Rd((void*)0x018D0CD0, &su) && su)
        for (int line = 0; line < 64; line++) {
            u8* u = nullptr;
            Rd(su + 0x20 + line * 0x18 + 0xC, &u);
            for (int n = 0; u && n < 8192; n++) { live.insert((DWORD)(uintptr_t)u); if (!Rd(u + 0xC, &u)) break; }
        }
    LONG head = g_fx.head;
    std::unordered_set<DWORD> seen;
    for (LONG i = head - 1; i >= 0 && i >= head - 400 && fx.size() < 40; i--) {
        Rec x;
        if (!Get(g_fx, i, &x) || x.t < now - 120) continue;
        if (!seen.insert(x.obj).second) continue;   // pooled: only the newest effect at an address
        FxRow f{};
        f.addr = x.obj; f.age = now - x.t; f.seq = i + 1; f.live = live.count(x.obj) != 0;
        const Side* s = SideOf(g_fx, i);
        strncpy_s(f.efl, s ? s->efl : "", _TRUNCATE);
        fx.push_back(f);
    }
    std::lock_guard<std::mutex> l(g_rowM);
    g_rows.swap(rows);
    g_fxRows.swap(fx);
    g_rowsAt = now;
}

// ---------------------------------------------------------------- helper thread: starters, EFL paths, events, sweeps
LONG g_doneSnd, g_doneFx;
long g_evSent, g_evDropped;
std::unordered_map<std::string, double> g_evLast;
double g_evWindow;
int g_evInWindow;
bool EvAllowed(const std::string& key, double now) {
    if (now - g_evWindow >= 1.0) { g_evWindow = now; g_evInWindow = 0; }
    if (g_evInWindow >= 30) { g_evDropped++; return false; }
    double& t = g_evLast[key];
    if (now - t < 0.25) return false;
    t = now;
    g_evInWindow++;
    if (g_evLast.size() > 20000) g_evLast.clear();
    return true;
}
std::string OwnerText(int owner) { return owner == -1 ? "-1" : Hex((DWORD)owner); }
void FillSide(Ring& ring, LONG i, const Rec& x) {
    Side* s = &ring.side[i & (ring.n - 1)];
    std::string by = ByOf(x);
    strncpy_s(s->by, by.c_str(), _TRUNCATE);
    if (x.kind == kFx) {
        DWORD vt = 0;
        std::string c = door::ProbeClassName((const void*)(uintptr_t)x.obj);
        strncpy_s(s->cls, c.c_str(), _TRUNCATE);
        s->gone = c == "MtObject" || !FxName(x.obj, s->efl, sizeof s->efl);
        if (s->gone) s->efl[0] = 0;
        Rd((void*)(uintptr_t)x.obj, &vt);
        s->vt = vt;
    }
    MemoryBarrier();
    s->seq = i + 1;
}
void ProcessRing(Ring& ring, LONG* done, double minAge) {
    double now = Now();
    LONG head = ring.head;
    if (head - *done > ring.n) *done = head - ring.n;
    for (; *done < head; (*done)++) {
        LONG i = *done;
        Rec x;
        if (!Get(ring, i, &x)) {
            if (ring.rec[i & (ring.n - 1)].seq == 0) break;   // still being written: next time
            continue;
        }
        if (now - x.t < minAge) break;
        Side* s = &ring.side[i & (ring.n - 1)];
        if (s->seq != i + 1) { LONG keep = s->boundSeq == i + 1 ? i + 1 : 0; memset(s, 0, sizeof *s); s->boundSeq = keep; }
        FillSide(ring, i, x);
        if (!g_events) continue;
        if (x.kind == kFx) {
            if (!EvAllowed(std::string("fx#") + s->efl + "#" + s->by, now)) continue;
            Json j = Json::Object();
            j["efl"] = Clean(s->efl);
            if (s->gone) j["gone"] = true;   // freed before its name could be read
            j["addr"] = Hex(x.obj);
            j["by"] = Clean(s->by);
            j["origin"] = (double)(i + 1);   // `who` seq of this start
            if (s->cls[0]) j["class"] = s->cls;
            door::ProbeEvent("effect_spawned", j);
        } else {
            char k[256];
            _snprintf_s(k, _TRUNCATE, "%s#%d#%s", x.path, x.req, s->by);
            if (!EvAllowed(k, now)) continue;
            Json j = Json::Object();
            j["path"] = Clean(x.path);
            j["bank"] = Clean(Bank(x.path));
            j["request"] = x.req;
            j["owner"] = OwnerText(x.owner);
            j["sub"] = SubName(x);
            j["stream"] = x.kind == kStream;
            j["by"] = Clean(s->by);
            j["origin"] = (double)(i + 1);
            door::ProbeEvent("sound_started", j);
        }
        g_evSent++;
    }
}
void LoadWaves() {
    std::vector<std::string> want;
    { std::lock_guard<std::mutex> l(g_waveM); want.swap(g_waveWant); }
    for (auto& p : want) {
        std::map<int, std::pair<float, bool>> m;
        Lp1SoundLoopBankLengths(p.c_str(), &m);
        std::lock_guard<std::mutex> l(g_waveM);
        g_waves[p] = m;
    }
}

// ---------------------------------------------------------------- stale-pointer sweep
struct SweepHit { DWORD holder, value; int block; std::string where; bool liveUnit; };
std::mutex g_sweepM;
Json g_lastSweep = Json::Object();
std::vector<Json> g_recent;   // the last 8 sweeps (`quarantine sweep recent`)
long g_sweeps, g_sweepHits;
bool g_sweepHeap;
bool g_sweepAll;   // LiveUnit 2026-11-30: automatic sweeps also list words into a freed unit's middle ([Dev] StaleSweepAll, door `quarantine sweep auto all`)

struct Region { DWORD lo, hi; const char* what; };
void ModuleRegions(DWORD base, std::vector<Region>* out) {
    if (!base) return;
    auto* nt = (IMAGE_NT_HEADERS*)((BYTE*)(uintptr_t)base + ((IMAGE_DOS_HEADER*)(uintptr_t)base)->e_lfanew);
    IMAGE_SECTION_HEADER* s = IMAGE_FIRST_SECTION(nt);
    for (int i = 0; i < nt->FileHeader.NumberOfSections; i++, s++) {
        if (!(s->Characteristics & IMAGE_SCN_MEM_WRITE)) continue;
        static char names[16][9];
        int k = i < 16 ? i : 15;
        memcpy(names[k], s->Name, 8);
        names[k][8] = 0;
        out->push_back({base + s->VirtualAddress, base + s->VirtualAddress + s->Misc.VirtualSize, names[k]});
    }
}
int FindBlock(const QuarantineBlock* b, int n, DWORD v) {   // b sorted by lo
    int lo = 0, hi = n - 1;
    while (lo <= hi) {
        int m = (lo + hi) / 2;
        if (v < b[m].lo) hi = m - 1;
        else if (v >= b[m].hi) lo = m + 1;
        else return m;
    }
    return -1;
}
void ScanRange(DWORD lo, DWORD hi, const QuarantineBlock* b, int n, DWORD minLo, DWORD maxHi, std::vector<std::pair<DWORD, int>>* hits, size_t cap) {
    __try {
        for (DWORD a = (lo + 3) & ~3u; a + 4 <= hi; a += 4) {
            DWORD v = *(const DWORD*)(uintptr_t)a;
            if (v < minLo || v >= maxHi) continue;
            int k = FindBlock(b, n, v);
            if (k >= 0 && hits->size() < cap) hits->push_back({a, k});
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}
struct HeapBlk { DWORD lo, hi; };
int WalkHeap(HeapBlk* out, int max) {   // no allocation while the heap is locked
    HANDLE h = GetProcessHeap();
    if (!HeapLock(h)) return 0;
    PROCESS_HEAP_ENTRY e = {};
    int n = 0;
    while (n < max && HeapWalk(h, &e))
        if (e.wFlags & PROCESS_HEAP_ENTRY_BUSY) { out[n].lo = (DWORD)(uintptr_t)e.lpData; out[n].hi = out[n].lo + e.cbData; n++; }
    HeapUnlock(h);
    return n;
}

std::unordered_set<std::string> g_loggedHolders;   // (under g_sweepRun)
std::mutex g_sweepRun;   // one sweep at a time (door thread / helper thread share the buffers)
Json Sweep(bool heap, const std::string& why, bool log, bool heapAll = false) {
    std::lock_guard<std::mutex> run(g_sweepRun);
    static QuarantineBlock* blocks = (QuarantineBlock*)VirtualAlloc(nullptr, sizeof(QuarantineBlock) * 32768, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    Json j = Json::Object();
    j["ok"] = true;
    bool on = false;
    long total = 0;
    int n = blocks ? QuarantineSnapshot(blocks, 32768, &on, &total) : 0;
    j["quarantine_on"] = on;
    j["held"] = n;
    j["why"] = why;
    if (!on) { j["note"] = "the quarantine is off (door quarantine on): nothing is held, nothing to sweep against"; return j; }
    double t0 = Now();
    std::sort(blocks, blocks + n, [](const QuarantineBlock& a, const QuarantineBlock& b) { return a.lo < b.lo; });
    DWORD minLo = n ? blocks[0].lo : 0, maxHi = 0;
    for (int i = 0; i < n; i++) maxHi = (std::max)(maxHi, blocks[i].hi);
    RefreshModules();
    std::vector<Region> regs;
    ModuleRegions(g_hostLo, &regs);
    ModuleRegions(g_modLo, &regs);
    std::vector<std::pair<DWORD, int>> hits;
    DWORD scanned = 0;
    for (auto& r : regs) { ScanRange(r.lo, r.hi, blocks, n, minLo, maxHi, &hits, 512); scanned += r.hi - r.lo; }
    size_t modHits = hits.size();
    int heapBlocks = 0;
    if (heap) {
        static HeapBlk* hb = (HeapBlk*)VirtualAlloc(nullptr, sizeof(HeapBlk) * (1 << 20), MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        heapBlocks = hb ? WalkHeap(hb, 1 << 20) : 0;
        for (int i = 0; i < heapBlocks; i++) { ScanRange(hb[i].lo, hb[i].hi, blocks, n, minLo, maxHi, &hits, 1024); scanned += hb[i].hi - hb[i].lo; }
        j["heap_blocks"] = heapBlocks;
    }
    j["scanned_bytes"] = (double)scanned;
    Json list = Json::Array();
    int shown = 0, logged = 0, evs = 0;
    bool autoSweep = why.rfind("stage change", 0) == 0;
    size_t heapNoise = 0, ownSkipped = 0;
    auto Own = [](DWORD a) {
        return (a >= (DWORD)(uintptr_t)&g_se[0] && a < (DWORD)(uintptr_t)&g_se[kSeVoiceN]) ||
               (a >= (DWORD)(uintptr_t)&g_st[0] && a < (DWORD)(uintptr_t)&g_st[kStVoiceN]);
    };
    auto Ignored = [](DWORD a) {
        for (LONG i = 0; i < g_sweepIgnoreN && i < 32; i++)
            if (a >= g_sweepIgnore[i].lo && a < g_sweepIgnore[i].hi) return true;
        return false;
    };
    size_t ignored = 0;
    struct Group { std::string first; int n = 0; std::map<std::string, int> cls; std::string offs; bool lu = false; };
    std::vector<std::pair<std::string, Group>> groups;   // by holder symbol, in scan order
    size_t inner = 0, liveUnits = 0;
    for (size_t h = 0; h < hits.size(); h++) {
        DWORD holder = hits[h].first;
        const QuarantineBlock& B = blocks[hits[h].second];
        DWORD v = 0, magic = 0;
        Rd((void*)(uintptr_t)holder, &v);
        // a word into the middle of a freed unit is mostly data that happens to look like one (seen: ui_music's
        // mt19937 state); a cached unit pointer points at the unit: only those, unless `all`
        if (v != B.lo && !heapAll) { if (h >= modHits) heapNoise++; else inner++; continue; }
        if (Own(holder)) { ownSkipped++; continue; }   // our own voice table (owners are units)
        if (h < modHits && Ignored(holder)) { ignored++; continue; }   // LiveUnit 2026-11-30: TracerSweepIgnore data
        bool lu = Rd((void*)(uintptr_t)(holder + 12), &magic) && magic == LiveUnit::kMagic;
        if (lu) liveUnits++;
        std::string where, key;
        if (h < modHits) {
            const char* sec = ".data";
            for (auto& r : regs) if (holder >= r.lo && holder < r.hi) sec = r.what;
            where = DataName(holder, sec, &key);
        } else {
            char b[96];
            _snprintf_s(b, _TRUNCATE, "process heap block at 0x%08X", (unsigned)holder);
            where = key = b;
        }
        char line[640];
        _snprintf_s(line, _TRUNCATE, "%s -> freed %s 0x%08X +0x%X (freed %.2f s ago)%s", where.c_str(), B.cls, (unsigned)B.lo,
                    (unsigned)(v - B.lo), B.freedAgo, lu ? " [LiveUnit: safe, get() is null]" : "");
        size_t g = 0;
        while (g < groups.size() && groups[g].first != key) g++;
        if (g == groups.size()) { groups.push_back({key, Group()}); groups[g].second.first = line; }
        Group& G = groups[g].second;
        G.n++;
        G.cls[B.cls]++;
        G.lu |= lu;
        size_t pp = where.rfind("+0x", where.find(" ("));
        if (G.n <= 6 && pp != std::string::npos) G.offs += (G.offs.empty() ? "" : ", ") + where.substr(pp + 1, where.find(' ', pp) - pp - 1);
        Json e = Json::Object();
        e["holder"] = Hex(holder);
        e["where"] = where;
        e["value"] = Hex(v);
        e["class"] = B.cls;
        e["offset"] = (double)(v - B.lo);
        e["freed_ago_s"] = B.freedAgo;
        e["liveunit"] = lu;
        e["heap"] = h >= modHits;
        e["text"] = line;
        if (shown < 200) list.push(e);
        shown++;
    }
    for (auto& kv : groups) {   // one line per holder symbol; automatic sweeps log a symbol once per session
        const Group& G = kv.second;
        bool fresh = g_loggedHolders.insert(kv.first).second;
        if (g_loggedHolders.size() > 4000) g_loggedHolders.clear();
        if (!log || (!fresh && autoSweep) || logged >= 40) continue;
        if (G.n == 1) Log("stale sweep: %s", G.first.c_str());
        else {
            std::string c;
            for (auto& x : G.cls) c += (c.empty() ? "" : ", ") + x.first + (x.second > 1 ? " x" + std::to_string(x.second) : "");
            Log("stale sweep: %s (%d pointers at %s%s) -> freed %s%s", kv.first.c_str(), G.n, G.offs.c_str(), G.n > 6 ? ", ..." : "",
                c.c_str(), G.lu ? " [LiveUnit: safe]" : "");
        }
        logged++;
        if (evs++ < 32) {
            Json ev = Json::Object();
            ev["where"] = kv.first; ev["pointers"] = G.n; ev["class"] = G.cls.begin()->first; ev["liveunit"] = G.lu;
            door::ProbeEvent("stale_pointer", ev);
        }
    }
    if (inner) j["inner_skipped"] = (double)inner;   // words into the middle of a freed unit (`quarantine sweep all` lists them)
    j["hits"] = (double)(hits.size() - heapNoise - ownSkipped - inner - ignored);
    if (ignored) j["ignored"] = (double)ignored;
    // LiveUnit 2026-11-30: raw = holders that are NOT a LiveUnit (the ones that matter; crash_warploop wants 0)
    j["liveunits"] = (double)liveUnits;
    j["raw"] = (double)(hits.size() - heapNoise - ownSkipped - inner - ignored - liveUnits);
    j["all"] = heapAll;
    if (heap) j["heap_inner_skipped"] = (double)heapNoise;   // `quarantine sweep heap all` lists them too
    j["holders"] = list;
    j["ms"] = (Now() - t0) * 1000.0;
    if (log) Log("stale sweep (%s): %d held blocks, %.0f KB scanned%s in %.1f ms: %u pointer(s) into freed units%s", why.c_str(), n,
                 scanned / 1024.0, heap ? " (with the heap)" : "", (Now() - t0) * 1000.0, (unsigned)(hits.size() - heapNoise - ownSkipped - inner - ignored),
                 autoSweep && (int)groups.size() > logged ? " (holders logged before not repeated: door quarantine sweep last)" : "");
    Json planted = Json::Object();
    planted["addr"] = Hex(g_tracerPlanted);
    unsigned char* g = g_tracerPlantedLive.get();
    planted["liveunit_get"] = g ? Json(Hex((DWORD)(uintptr_t)g)) : Json();
    j["planted"] = planted;
    {
        std::lock_guard<std::mutex> l(g_sweepM);
        g_sweeps++;
        g_sweepHits += (long)(hits.size() - heapNoise - ownSkipped - inner - ignored);
        j["id"] = (double)g_sweeps;
        g_lastSweep = j;
        g_recent.push_back(j);
        while (g_recent.size() > 8) g_recent.erase(g_recent.begin());
    }
    return j;
}

// a stage change: AreaExitCount / scene switches moved. Sweep once the quarantine's frees have settled (no new held
// block for 0.3 s, at least 0.3 s after the change, at most 4 s), i.e. long before the new stage's onUnload hooks run.
unsigned g_lastExits;
long g_lastScenes;
double g_pendingAt;
long g_pendingHeld;
double g_pendingHeldAt;
long g_heldAtTrigger;
void SweepTick() {
    unsigned ex = AreaExitCount();
    long sc = SceneSwitchCount();
    double now = Now();
    bool on = false;
    long held = 0;
    QuarantineBlock dummy;
    QuarantineSnapshot(&dummy, 0, &on, &held);
    if (ex != g_lastExits || sc != g_lastScenes) {   // a stage change: armed for 15 s (it frees in bursts: UI, area, ...)
        g_lastExits = ex; g_lastScenes = sc;
        if (!g_pendingAt) g_heldAtTrigger = held;
        g_pendingAt = now;
        g_pendingHeld = -1;
    }
    if (!g_pendingAt) return;
    if (!on || now - g_pendingAt > 15.0) { g_pendingAt = 0; return; }
    if (held != g_pendingHeld) { g_pendingHeld = held; g_pendingHeldAt = now; }
    // each burst of frees (8+ units held since the last sweep), once quiet for 0.3 s: sweep (new holders are logged)
    if (held - g_heldAtTrigger >= 8 && now - g_pendingHeldAt >= 0.3) {
        g_heldAtTrigger = held;
        char why[96];
        _snprintf_s(why, _TRUNCATE, "stage change: %s", CurrentArea());
        Sweep(g_sweepHeap, why, true, g_sweepAll);
    }
}

DWORD WINAPI Helper(void*) {
    double nextMods = 0;
    while (true) {
        double now = Now();
        if (now >= nextMods) { RefreshModules(); nextMods = now + 1.0; if (g_modLo) { std::lock_guard<std::mutex> l(g_symM); SymEnsure(); } }
        ProcessRing(g_snd, &g_doneSnd, 0.0);
        ProcessRing(g_fx, &g_doneFx, 0.1);
        LoadWaves();
        SweepTick();
        Sleep(50);
    }
    return 0;
}

// ---------------------------------------------------------------- door: who
Json RecJson(const Ring& ring, LONG i, const Rec& x, bool chain = true) {
    Json j = Json::Object();
    double now = Now();
    j["seq"] = (double)(i + 1);
    j["kind"] = x.kind == kFx ? "effect" : x.kind == kStream ? "stream" : "se";
    j["ago_s"] = (double)(int)((now - x.t) * 1000.0) / 1000.0;
    j["frame"] = (double)x.frame;
    j["thread"] = ThreadName(x.tid);
    const Side* s = SideOf(ring, i);
    if (x.kind == kFx) {
        j["addr"] = Hex(x.obj);
        std::string efl = s ? s->efl : "";
        if (!s) {   // not processed yet
            char b[96] = "";
            FxName(x.obj, b, sizeof b);
            efl = b;
        }
        j["efl"] = Clean(efl);
        if (s && s->cls[0]) j["class"] = s->cls;   // at 0.1 s; MtObject = destroyed by then
        std::string now2 = door::ProbeClassName((const void*)(uintptr_t)x.obj);
        if (!now2.empty()) j["class_now"] = now2 == "MtObject" ? std::string("(destroyed)") : now2;
    } else {
        j["path"] = Clean(x.path);
        j["request"] = x.req;
        j["owner"] = OwnerText(x.owner);
        j["sub"] = SubName(x);
        j["res"] = Hex(x.obj);
        if (x.kind == kSe && x.sub == 1) { float p[3]; memcpy(p, x.pos, 12); Json v = Json::Array(); for (float f : p) v.push((double)(int)f); j["pos"] = v; }
        if (x.kind == kSe && x.sub == 2) j["attached_unit"] = Hex(x.pos[0]);
        if (s && s->boundSeq == i + 1) j["voice_bound"] = true;
    }
    j["by"] = Clean(s && s->by[0] ? std::string(s->by) : ByOf(x));
    if (chain) {
        Json c = Json::Array();
        bool valid[kChain] = {};
        Validate(x, valid);
        for (int k = 0; k < x.n; k++) c.push(FrameName(x.chain[k]) + (valid[k] ? "" : " [stale?]"));
        j["chain"] = c;
    }
    return j;
}
bool Find(const Ring& ring, LONG seq, Rec* out) { return seq > 0 && Get(ring, seq - 1, out); }

// matches newest first: f(rec) -> true = take
template <class F> Json Matches(const Ring& ring, int limit, F f, int* count) {
    Json a = Json::Array();
    int n = 0;
    LONG head = ring.head;
    for (LONG i = head - 1; i >= 0 && i >= head - ring.n && n < limit; i--) {
        Rec x;
        if (!Get(ring, i, &x) || !f(x, i)) continue;
        a.push(RecJson(ring, i, x, n < 3));
        n++;
    }
    *count = n;
    return a;
}

Json VoiceJson(int kind, int idx) {   // a voice slot now, with its starter
    VoiceT T = kind == kSe ? g_se[idx] : g_st[idx];
    Json j = Json::Object();
    j["voice"] = (kind == kSe ? "se " : "stream ") + std::to_string(idx);
    j["playing"] = T.on;
    if (!T.on) return j;
    char p[64] = "";
    RdPath((void*)(uintptr_t)T.res, p, sizeof p);
    j["path"] = Clean(p);
    j["request"] = T.req;
    j["owner"] = OwnerText(T.owner);
    j["age_s"] = (double)(int)((Now() - T.t0) * 100.0) / 100.0;
    bool loop = false;
    float w = WaveSeconds(p, T.req, &loop);
    if (w >= 0) { j["wave_s"] = (double)(int)(w * 100.f) / 100.0; j["wave_loops"] = loop; }
    Rec x;
    if (Find(g_snd, T.seq, &x)) j["started"] = RecJson(g_snd, T.seq - 1, x);
    else j["started"] = "not seen (started before the tracer, or the request left the ring)";
    return j;
}

Json WhoStats() {
    Json j = Json::Object();
    j["ok"] = true;
    j["on"] = g_on;
    j["events"] = g_events;
    double f = (double)g_qpf.QuadPart;
    auto ring = [&](const Ring& r) {
        Json k = Json::Object();
        k["recorded"] = (double)r.head;
        k["us_per_call"] = r.calls ? (double)r.ticks / f * 1e6 / r.calls : 0.0;
        k["ms_total"] = (double)r.ticks / f * 1000.0;
        return k;
    };
    j["sounds"] = ring(g_snd);
    j["effects"] = ring(g_fx);
    j["safe_point_us_avg"] = g_spN ? g_spUs / g_spN : 0.0;   // game thread: voice poll + binding (+ panel rows 1/s)
    j["safe_point_us_max"] = g_spMaxUs;
    j["voices_bound"] = (double)g_voicesBound;
    j["voices_unbound"] = (double)g_voicesUnbound;
    j["events_sent"] = (double)g_evSent;
    j["events_dropped_rate"] = (double)g_evDropped;
    std::lock_guard<std::mutex> l(g_sweepM);
    j["sweeps"] = (double)g_sweeps;
    j["sweep_hits"] = (double)g_sweepHits;
    return j;
}

bool ParseAddr(const std::string& s, DWORD* a) {
    if (s.size() > 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) { *a = strtoul(s.c_str(), nullptr, 16); return *a != 0; }
    return false;
}

}  // namespace

// ---------------------------------------------------------------- exports
void TracerNoteCaller(void* retSlot) {   // first line of our SE / stream wrapper detours: TracerNoteCaller(_AddressOfReturnAddress())
    t_note.slot = (DWORD*)retSlot;
    t_note.ret = *(DWORD*)retSlot;
}
int TracerScanStack(const DWORD* sp, DWORD first, DWORD* out, int max) {   // door\watch.cpp --stack
    if (!g_hostLo) RefreshModules();
    return ScanStackRaw(sp, first, out, max, 1024);
}
std::string TracerFrameName(DWORD a) { return FrameName(a); }

void TracerSafePoint() {   // door safe point (game thread)
    if (!g_on) return;
    double t0 = Now();
    g_gameTid = GetCurrentThreadId();
    PollVoices();
    RunStops();
    double now = Now();
    if (OverlayOpen() && now - g_rowsAt > 0.1) BuildRows();   // the F11 panel's rows (door `who voices` reads the slots itself)
    double us = (Now() - t0) * 1e6;
    g_spN++;
    g_spUs += us;
    if (us > g_spMaxUs) g_spMaxUs = us;
}

namespace door {
Json WhoCommand(const std::vector<std::string>& args) {
    auto arg = [&](size_t i) { return i < args.size() ? args[i] : std::string(); };
    Json j = Json::Object();
    j["ok"] = true;
    std::string a0 = arg(0), l0 = Lower(a0);
    if (!g_on) {
        j["ok"] = false;
        j["error"] = "the tracer is off in this copy ([Dev] Tracer=1, or a test copy: [Dev] Door=1 + NoActivate=1; restart)";
        return j;
    }
    if (a0.empty() || l0 == "help") {
        j["usage"] = "who <0xaddr (voice / request / effect / unit)> | u<ref> | BANK:REQ (or BANK:*) | efl <text> | <efl text> | "
                     "last [n] [se|stream|fx] | voices | stats | events on|off | panel [off]";
        return j;
    }
    if (l0 == "stats") return WhoStats();
    if (l0 == "panel") {   // opens the F11 overlay with this panel unfolded (for a door `shot`); `who panel off` closes it
        bool on = Lower(arg(1)) != "off";
        g_panelUnfold = on;
        OverlaySetOpen(on);
        j["panel"] = on;
        return j;
    }
    if (l0 == "events") {
        if (Lower(arg(1)) == "on") g_events = true;
        else if (Lower(arg(1)) == "off") g_events = false;
        j["events"] = g_events;
        return j;
    }
    if (l0 == "voices") {
        Json v = Json::Array();
        for (int i = 0; i < (int)kSeVoiceN; i++) if (g_se[i].on) v.push(VoiceJson(kSe, i));
        for (int i = 0; i < (int)kStVoiceN; i++) if (g_st[i].on) v.push(VoiceJson(kStream, i));
        j["voices"] = v;
        return j;
    }
    int count = 0;
    if (l0 == "last") {
        int n = atoi(arg(1).c_str());
        std::string k = Lower(arg(1).empty() || isdigit((unsigned char)arg(1)[0]) ? arg(2) : arg(1));
        if (n <= 0) n = 10;
        if (n > 100) n = 100;
        if (k == "fx" || k == "effect" || k == "effects") j["matches"] = Matches(g_fx, n, [](const Rec&, LONG) { return true; }, &count);
        else j["matches"] = Matches(g_snd, n, [&](const Rec& x, LONG) { return k.empty() || (k == "stream") == (x.kind == kStream); }, &count);
        j["count"] = count;
        return j;
    }
    DWORD addr = 0;
    std::string cls;
    if (!a0.empty() && (a0[0] == 'u' || a0[0] == 'U') && a0.size() > 1 && isdigit((unsigned char)a0[1])) {
        uint8_t* u = nullptr;
        std::string why;
        if (!ProbeUnitRef(a0, &u, &cls, &why)) { j["ok"] = false; j["error"] = why; return j; }
        addr = (DWORD)(uintptr_t)u;
        j["unit"] = Hex(addr);
        j["class"] = cls;
    }
    if (addr || ParseAddr(a0, &addr)) {
        j["query"] = Hex(addr);
        BYTE* snd = nullptr;
        Rd(kSound, &snd);
        DWORD s = (DWORD)(uintptr_t)snd;
        if (s && addr >= s + kSeVoices && addr < s + kSeVoices + kSeVoiceN * kSeVoiceSize) {
            j["what"] = "SE voice";
            j["voice"] = VoiceJson(kSe, (int)((addr - s - kSeVoices) / kSeVoiceSize));
            return j;
        }
        if (s && addr >= s + kStVoices && addr < s + kStVoices + kStVoiceN * kStVoiceSize) {
            j["what"] = "stream voice";
            j["voice"] = VoiceJson(kStream, (int)((addr - s - kStVoices) / kStVoiceSize));
            return j;
        }
        Json fx = Matches(g_fx, 5, [&](const Rec& x, LONG) { return x.obj == addr; }, &count);
        if (count) {
            j["what"] = "effect";
            j["matches"] = fx;
            j["count"] = count;
            j["note"] = "effects are pooled: the newest start at this address is first";
            return j;
        }
        Json req = Matches(g_snd, 10, [&](const Rec& x, LONG) { return x.obj == addr; }, &count);
        if (count) { j["what"] = "sound request resource"; j["matches"] = req; j["count"] = count; return j; }
        Json own = Matches(g_snd, 10, [&](const Rec& x, LONG) { return (DWORD)x.owner == addr || x.unit == addr || (x.sub == 2 && x.pos[0] == addr); }, &count);
        j["what"] = cls.empty() ? "address" : "unit";
        if (cls.empty()) { std::string c = ProbeClassName((const void*)(uintptr_t)addr); if (!c.empty()) j["class"] = c; }
        j["matches"] = own;
        j["count"] = count;
        if (!count) j["note"] = "no sound / effect start recorded for this address (sounds with it as owner or unit: none either)";
        else j["note"] = "sounds started with this unit as owner / unit";
        return j;
    }
    // BANK:REQ / efl text
    size_t colon = a0.rfind(':');
    if (l0 == "efl" || l0 == "fx" || colon == std::string::npos) {
        std::string text = Lower(l0 == "efl" || l0 == "fx" ? arg(1) : a0);
        if (text.empty()) { j["ok"] = false; j["error"] = "who efl <text>"; return j; }
        j["query"] = "effect " + text;
        j["matches"] = Matches(g_fx, 10, [&](const Rec&, LONG i) {
            const Side* s = SideOf(g_fx, i);
            return s && LowerS(s->efl).find(text) != std::string::npos;
        }, &count);
        j["count"] = count;
        if (!count) {   // maybe a sound bank without a request number
            Json snd = Matches(g_snd, 10, [&](const Rec& x, LONG) { return LowerS(x.path).find(text) != std::string::npos; }, &count);
            if (count) { j["query"] = "sound path " + text; j["matches"] = snd; j["count"] = count; }
        }
        return j;
    }
    std::string bank = Lower(a0.substr(0, colon)), rq = a0.substr(colon + 1);
    bool any = rq.empty() || rq == "*";
    int req = atoi(rq.c_str());
    auto match = [&](const char* path) {
        std::string p = LowerS(path), b = LowerS(Bank(path));
        return b == bank || (bank.find('\\') != std::string::npos && p.find(bank) != std::string::npos);
    };
    j["query"] = bank + ":" + (any ? "*" : std::to_string(req));
    j["matches"] = Matches(g_snd, 10, [&](const Rec& x, LONG) { return match(x.path) && (any || x.req == req); }, &count);
    j["count"] = count;
    Json v = Json::Array();   // voices of it playing now (a random set's member numbers differ from the request)
    for (int i = 0; i < (int)kSeVoiceN; i++) {
        if (!g_se[i].on) continue;
        char p[64] = "";
        RdPath((void*)(uintptr_t)g_se[i].res, p, sizeof p);
        if (match(p)) v.push(VoiceJson(kSe, i));
    }
    j["playing"] = v;
    return j;
}

Json StaleSweepCommand(const std::vector<std::string>& args) {   // args[0] == "sweep"
    auto arg = [&](size_t i) { return i < args.size() ? args[i] : std::string(); };
    std::string a1 = Lower(arg(1));
    if (a1 == "last") { std::lock_guard<std::mutex> l(g_sweepM); Json j = g_lastSweep; j["ok"] = true; return j; }
    if (a1 == "recent") {   // the last 8 sweeps, oldest first; each has "id"
        std::lock_guard<std::mutex> l(g_sweepM);
        Json j = Json::Object(), a = Json::Array();
        for (auto& r : g_recent) a.push(r);
        j["ok"] = true;
        j["sweeps"] = a;
        j["count"] = (double)g_sweeps;
        return j;
    }
    if (a1 == "auto") {   // LiveUnit 2026-11-30: `quarantine sweep auto all|plain`: whether automatic sweeps list inner words too
        std::string a2 = Lower(arg(2));
        if (a2 == "all") g_sweepAll = true;
        else if (a2 == "plain" || a2 == "off") g_sweepAll = false;
        Json j = Json::Object();
        j["ok"] = true;
        j["all"] = g_sweepAll;
        return j;
    }
    if (a1 == "unplant") { g_tracerPlanted = 0; g_tracerPlantedLive.clear(); Json j = Json::Object(); j["ok"] = true; return j; }
    if (a1 == "plant") {
        Json j = Json::Object();
        std::string t = arg(2);
        uint8_t* u = nullptr;
        std::string cls, why;
        DWORD a = 0;
        if (t.empty() || Lower(t) == "player") u = (uint8_t*)PlayerUnit();
        else if (ParseAddr(t, &a)) u = (uint8_t*)(uintptr_t)a;
        else if (!ProbeUnitRef(t, &u, &cls, &why)) { j["ok"] = false; j["error"] = why; return j; }
        if (!u) { j["ok"] = false; j["error"] = "no unit"; return j; }
        if (cls.empty()) cls = ProbeClassName(u);
        g_tracerPlanted = (DWORD)(uintptr_t)u;   // a raw cached pointer, as the VsMove2 bug had it
        g_tracerPlantedLive.set(u);               // and the same in a LiveUnit
        Log("stale sweep: planted %s %s in g_tracerPlanted (dinput8.dll .data) and g_tracerPlantedLive (a LiveUnit)", Hex((DWORD)(uintptr_t)u).c_str(), cls.c_str());
        j["ok"] = true;
        j["planted"] = Hex((DWORD)(uintptr_t)u);
        j["class"] = cls;
        j["holder"] = Hex((DWORD)(uintptr_t)&g_tracerPlanted);
        return j;
    }
    bool heap = a1 == "heap" || a1 == "--heap";
    bool all = a1 == "all" || Lower(arg(2)) == "all";   // also words pointing into the middle of a freed unit
    return Sweep(heap, "door", true, all);
}
}  // namespace door

// ---------------------------------------------------------------- F11 panel
void TracerPanel() {
    if (!g_on) return;
    bool unfold = g_panelUnfold;
    if (unfold) { ImGui::SetNextItemOpen(true, ImGuiCond_Always); g_panelUnfold = false; }
    if (!ImGui::CollapsingHeader("Sounds & effects (who started them)")) return;
    if (unfold) ImGui::SetScrollHereY(0.0f);   // `who panel`: the panel at the top of the overlay window
    std::vector<Row> rows;
    std::vector<FxRow> fx;
    {
        std::lock_guard<std::mutex> l(g_rowM);
        rows = g_rows;
        fx = g_fxRows;
    }
    ImGui::Text("%d voice(s) playing, %ld sound starts / %ld effects recorded", (int)rows.size(), (long)g_snd.head, (long)g_fx.head);
    if (ImGui::BeginTable("trv", 6, ImGuiTableFlags_RowBg | ImGuiTableFlags_Borders | ImGuiTableFlags_ScrollY | ImGuiTableFlags_SizingFixedFit, ImVec2(0, 260))) {
        ImGui::TableSetupColumn("bank");
        ImGui::TableSetupColumn("req");
        ImGui::TableSetupColumn("age / wave");
        ImGui::TableSetupColumn("owner");
        ImGui::TableSetupColumn("started by", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("##act");
        ImGui::TableHeadersRow();
        for (auto& r : rows) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted((r.kind == kStream ? "[st] " + Bank(r.path) : Bank(r.path)).c_str());
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", r.path);
            ImGui::TableNextColumn();
            ImGui::Text("%d", r.req);
            ImGui::TableNextColumn();
            bool over = r.wave >= 0 && !r.loop && r.age > r.wave + 0.5;
            if (r.wave >= 0) ImGui::TextColored(over ? ImVec4(1, 0.4f, 0.3f, 1) : ImVec4(0.8f, 0.9f, 1, 1), "%.1f / %.1f%s", r.age, r.wave, r.loop ? " loop" : "");
            else ImGui::Text("%.1f", r.age);
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(OwnerText(r.owner).c_str());
            ImGui::TableNextColumn();
            const Side* s = r.seq ? SideOf(g_snd, r.seq - 1) : nullptr;
            ImGui::TextUnformatted(s && s->by[0] ? s->by : r.seq ? "..." : "(not seen)");
            ImGui::TableNextColumn();
            ImGui::PushID(r.kind * 1000 + r.idx);
            if (r.kind == kSe && ImGui::SmallButton("Stop")) { std::lock_guard<std::mutex> l(g_stopM); g_stops.push_back({r.res, r.req, r.owner}); }
            ImGui::SameLine();
            if (ImGui::SmallButton("Log")) {
                Rec x;
                if (Find(g_snd, r.seq, &x)) {
                    Log("tracer: voice %s %d started %.1f s ago by %s; chain:", r.path, r.req, r.age, s ? s->by : "?");
                    for (int k = 0; k < x.n; k++) Log("tracer:   %s", FrameName(x.chain[k]).c_str());
                }
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    ImGui::SeparatorText("Effects (newest start per address)");
    if (ImGui::BeginTable("trf", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_Borders | ImGuiTableFlags_ScrollY | ImGuiTableFlags_SizingFixedFit, ImVec2(0, 200))) {
        ImGui::TableSetupColumn("efl");
        ImGui::TableSetupColumn("age");
        ImGui::TableSetupColumn("live");
        ImGui::TableSetupColumn("started by", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableHeadersRow();
        for (auto& f : fx) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(f.efl[0] ? Bank(f.efl).c_str() : "?");
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s  (0x%08X)", f.efl, (unsigned)f.addr);
            ImGui::TableNextColumn();
            ImGui::Text("%.1f", f.age);
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(f.live ? "yes" : "-");
            ImGui::TableNextColumn();
            const Side* s = SideOf(g_fx, f.seq - 1);
            ImGui::TextUnformatted(s && s->by[0] ? s->by : "...");
        }
        ImGui::EndTable();
    }
}

void TracerInstall() {
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    int force = GetPrivateProfileIntW(L"Dev", L"Tracer", -1, ini.c_str());
    bool test = DoorEnabled() && GetPrivateProfileIntW(L"Dev", L"NoActivate", 0, ini.c_str()) != 0;
    if (!(force == 1 || (force == -1 && test))) return;   // Chris's copy: nothing hooked
    QueryPerformanceFrequency(&g_qpf);
    RingInit(g_snd, 8192);
    RingInit(g_fx, 4096);
    if (!g_snd.rec || !g_snd.side || !g_fx.rec || !g_fx.side) { Log("tracer: ERROR: out of memory"); return; }
    g_events = GetPrivateProfileIntW(L"Dev", L"TracerEvents", 0, ini.c_str()) != 0;
    g_sweepHeap = GetPrivateProfileIntW(L"Dev", L"StaleSweepHeap", 0, ini.c_str()) != 0;
    g_sweepAll = GetPrivateProfileIntW(L"Dev", L"StaleSweepAll", 0, ini.c_str()) != 0;
    RefreshModules();
    g_lastExits = AreaExitCount();
    g_lastScenes = SceneSwitchCount();
    // queueSe / the stream queue: EAX = request, 9 stack args, RET 0x24 (naked pass-through); uEffect ctor: thiscall, RET
    bool a = HookCode((void*)0x0057D670, (void*)hkQueueSe, &oQueueSe, "sSound::queueSe 0x0057D670 (tracer: who started each SE)");
    bool b = HookCode((void*)0x0057D740, (void*)hkQueueStream, &oQueueStream, "sSound stream queue 0x0057D740 (tracer: stream starts)");
    bool c = HookCode((void*)0x005B17D0, (void*)hkFxCtor, (void**)&oFxCtor, "uEffect::uEffect 0x005B17D0 (tracer: who spawned each effect)");
    g_on = a || b || c;
    CloseHandle(CreateThread(nullptr, 0, Helper, nullptr, 0, nullptr));
    Log("tracer: %s: SE %s, streams %s, effects %s; door who / quarantine sweep, events %s ([Dev] TracerEvents / who events on)",
        g_on ? "on" : "NOT HOOKED", a ? "hooked" : "FAILED", b ? "hooked" : "FAILED", c ? "hooked" : "FAILED", g_events ? "on" : "off");
}
