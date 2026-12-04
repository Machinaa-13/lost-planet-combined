// Heap guard (Crash4, 2026-12-03): a live check for the "0x80808080" corruption behind three crashes, so the next one
// is caught when it happens, not frames later inside LP2's joint / effect code. Notes: notes\engine\units-and-characters.md
// "0x80808080 in live objects (Crash4)", notes\door.md "Heap guard".
//
// The crashes (game\LP2x 20261203-134106: uPlanetModel::vfunc_15+0x222F via uHuman::vfunc_15_jointMatrices, joint 7 of
// a s223 uHm41; game\LP2h 20261202-162524: FUN_00f67c40+0xAB via uCharacterBase::vfunc_216_motionAttackShapes, the
// cEfcMotSync of a uWp0A; game\LP2r 20261108-155912: uModel::vfunc_15+0x21BA, a demo actor's joint) all read a live
// object whose words had been overwritten with 0x80808080 (a joint's vtable / constraint pointer, a cEfcMotSync's
// vtables and count). Neither LP2's code nor ours has that constant: it is data copied over a freed-and-reused block by
// whoever still held the old pointer.
//
// Every 0.5 s (its own thread, reads only, SEH-guarded) it walks sPlanetUnit's move lines and checks, for each unit:
//   - the joint array (uModel +0x250 count byte, +0x254 array of 0x90-byte uModel::Joint): every joint's vtable is
//     uModel::Joint's (0x016E2E94) once the array's first joint has it;
//   - uCharacterBase +0x1D08 (cEfcMotSync, 0x18 bytes from the object allocator: FUN_009b7b80): its vtable 0x01642198 and
//     its MtArray's 0x016E2360 once seen good for that unit.
// A mismatch seen in two scans in a row (same unit, same array) is logged once per object with the words around it:
//   "heapguard: uHm41 0x12C85D40 joint 7 of 41 (array 0x12DC0230): vtable 80808080 (+0x00: 80808080 ...), 133.2 s after
//    the last area change"
// door event heap_corrupt {what, unit, class, at, value}, a 20 s write watch on that word (door memwatch: a writer that
// comes back is named with its callers). Door: `heapguard` (status, hits, lines), `heapguard on|off`.
// On in test copies (door on + [Dev] NoActivate=1, as quarantine); [Dev] HeapGuard=0 / 1 forces it.
#include "../lpc.h"
#include "../door/door_internal.h"
#include "../door/door.h"
#include <cstdio>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace door {
Json MemWatchCommand(const std::vector<std::string>& args);   // dev\memwatch (DebugKit)
void ProbeEvent(const char* kind, const Json& data);           // door\probe.cpp
}

namespace {

typedef unsigned char u8;
constexpr DWORD kPlanetUnit = 0x018D0CD0;   // sPlanetUnit*: move lines at +0x20, 0x18 each, first unit +0xC, next +0xC
constexpr DWORD kJointVt = 0x016E2E94;      // uModel::Joint::vftable
constexpr DWORD kEfcVt = 0x01642198;        // cEfcMotSync::vftable (ctor FUN_00f67b20)
constexpr DWORD kArrVt = 0x016E2360;        // MtArray::vftable (cEfcMotSync +4)

volatile bool g_on;
long g_scans, g_hits, g_units, g_arrays;
double g_lastAreaChange;
unsigned g_lastExits;
std::mutex g_l;
std::vector<std::string> g_lines;

double Now() { return GetTickCount64() / 1000.0; }
template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

struct Seen { DWORD obj = 0; bool good = false; };        // learned good per (unit, kind)
std::unordered_map<DWORD, Seen> g_joints, g_efc;         // unit -> its joint array / cEfcMotSync
struct Suspect { DWORD unit, obj; int idx; DWORD val; };
std::vector<Suspect> g_prev, g_now;
std::unordered_map<unsigned long long, bool> g_reported; // (obj, idx) reported once

void DtiName(u8* u, DWORD vt, char* b, size_t n) {   // the unit's getDTI (vtable slot 4) -> MtDTI name; a live unit on a move line
    __try {
        typedef void*(__fastcall * GetDti_t)(void*, void*);
        GetDti_t f = ((GetDti_t*)vt)[4];
        u8* dti = (u8*)f(u, nullptr);
        const char* s = dti ? *(const char**)(dti + 4) : nullptr;
        if (s) strncpy_s(b, n, s, _TRUNCATE);
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}
std::string ClassName(u8* u, DWORD vt) {
    char b[64] = "?";
    DtiName(u, vt, b, sizeof b);
    return b;
}

void Report(const Suspect& s, const char* what) {
    unsigned long long key = ((unsigned long long)s.obj << 16) ^ (unsigned)s.idx;
    if (g_reported[key]) return;
    g_reported[key] = true;
    u8* u = (u8*)(uintptr_t)s.unit;
    DWORD vt = 0;
    Rd(u, &vt);
    std::string cls = ClassName(u, vt);
    DWORD at = s.obj + (s.idx >= 0 ? (DWORD)s.idx * 0x90 : 0);
    char words[200] = "";
    size_t o = 0;
    for (int i = 0; i < 8; i++) {
        DWORD w = 0;
        bool ok = Rd((void*)(uintptr_t)(at + i * 4), &w);
        o += _snprintf_s(words + o, sizeof words - o, _TRUNCATE, ok ? " %08X" : " ????????", (unsigned)w);
    }
    char b[512];
    if (s.idx >= 0) {
        uint8_t n = 0;
        Rd(u + 0x250, &n);
        _snprintf_s(b, _TRUNCATE, "heapguard: %s %p joint %d of %u (array %08X): vtable %08X (+0x00:%s), %.1f s after the last area change",
                    cls.c_str(), u, s.idx, (unsigned)n, (unsigned)s.obj, (unsigned)s.val, words, Now() - g_lastAreaChange);
    } else {
        _snprintf_s(b, _TRUNCATE, "heapguard: %s %p %s %08X overwritten: vtable %08X (+0x00:%s), %.1f s after the last area change",
                    cls.c_str(), u, what, (unsigned)s.obj, (unsigned)s.val, words, Now() - g_lastAreaChange);
    }
    Log("%s", b);
    {
        std::lock_guard<std::mutex> l(g_l);
        g_hits++;
        if (g_lines.size() < 32) g_lines.push_back(b);
    }
    door::Json j = door::Json::Object();
    j["what"] = std::string(s.idx >= 0 ? "joint" : what);
    j["class"] = cls;
    char a[16];
    _snprintf_s(a, _TRUNCATE, "0x%08X", (unsigned)s.unit); j["unit"] = std::string(a);
    _snprintf_s(a, _TRUNCATE, "0x%08X", (unsigned)at); j["at"] = std::string(a);
    _snprintf_s(a, _TRUNCATE, "0x%08X", (unsigned)s.val); j["value"] = std::string(a);
    j["index"] = s.idx;
    door::ProbeEvent("heap_corrupt", j);
    _snprintf_s(a, _TRUNCATE, "0x%X", (unsigned)at);
    door::MemWatchCommand({a, "4", "w", "20"});   // a writer that comes back names itself (eip + callers in LPC.log)
}

void CheckUnit(u8* u) {
    DWORD key = (DWORD)(uintptr_t)u;
    uint8_t n = 0;
    DWORD J = 0;
    if (Rd(u + 0x250, &n) && n && Rd(u + 0x254, &J) && J >= 0x10000) {
        Seen& s = g_joints[key];
        if (s.obj != J) { s.obj = J; DWORD v = 0; s.good = Rd((void*)(uintptr_t)J, &v) && v == kJointVt; }
        if (s.good) {
            g_arrays++;
            for (int i = 0; i < n; i++) {
                DWORD v = 0;
                if (!Rd((void*)(uintptr_t)(J + i * 0x90), &v)) break;
                if (v != kJointVt) { g_now.push_back({key, J, i, v}); break; }
            }
        }
    }
    DWORD ty = 0, e = 0;
    if (Rd(u + 0x1C, &ty) && (ty >> 24) >= 1 && (ty >> 24) <= 4 && Rd(u + 0x1D08, &e) && e >= 0x10000) {
        Seen& s = g_efc[key];
        DWORD v = 0, a = 0;
        bool okNow = Rd((void*)(uintptr_t)e, &v) && v == kEfcVt && Rd((void*)(uintptr_t)(e + 4), &a) && a == kArrVt;
        if (s.obj != e) { s.obj = e; s.good = okNow; }
        else if (s.good && !okNow) g_now.push_back({key, e, -1, v});
    }
}

void Scan() {
    unsigned ex = AreaExitCount();
    if (ex != g_lastExits) {   // a new area: everything learned is stale (units come back at the same addresses)
        g_lastExits = ex;
        g_lastAreaChange = Now();
        g_joints.clear(); g_efc.clear(); g_prev.clear(); g_reported.clear();
        return;
    }
    u8* su = nullptr;
    if (!Rd((void*)kPlanetUnit, &su) || !su) return;
    g_now.clear();
    long units = 0;
    for (int line = 0; line < 64; line++) {
        u8* u = nullptr;
        Rd(su + 0x20 + line * 0x18 + 0xC, &u);
        for (int k = 0; u && k < 4096; k++) {
            units++;
            CheckUnit(u);
            u8* next = nullptr;
            if (!Rd(u + 0xC, &next)) break;
            u = next;
        }
    }
    g_units = units;
    for (const Suspect& s : g_now)   // twice in a row: not a model being (re)built between two reads
        for (const Suspect& p : g_prev)
            if (p.unit == s.unit && p.obj == s.obj && p.idx == s.idx) { Report(s, "cEfcMotSync (+0x1D08)"); break; }
    g_prev = g_now;
    if (g_joints.size() > 20000) g_joints.clear();
    if (g_efc.size() > 20000) g_efc.clear();
    g_scans++;
}

DWORD WINAPI Thread(void*) {
    g_lastExits = AreaExitCount();
    g_lastAreaChange = Now();
    for (;;) {
        Sleep(500);
        if (g_on) Scan();
    }
}

}  // namespace

void HeapGuardInstall() {
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    int f = GetPrivateProfileIntW(L"Dev", L"HeapGuard", -1, ini.c_str());
    bool testCopy = DoorEnabled() && GetPrivateProfileIntW(L"Dev", L"NoActivate", 0, ini.c_str()) != 0;
    g_on = f >= 0 ? f != 0 : testCopy;
    if (!g_on && !DoorEnabled()) return;   // Chris's copy without the door: nothing
    CloseHandle(CreateThread(nullptr, 0, Thread, nullptr, 0, nullptr));
    Log("heapguard: %s (joint arrays and cEfcMotSync of every unit checked every 0.5 s for overwritten vtables; [Dev] HeapGuard / door heapguard)",
        g_on ? "on" : "off");
}

namespace door {
Json HeapGuardCommand(const std::vector<std::string>& args) {
    std::string a = args.empty() ? "" : Lower(args[0]);
    if (a == "on") g_on = true;
    else if (a == "off") g_on = false;
    Json j = Json::Object();
    j["ok"] = true;
    j["on"] = (bool)g_on;
    j["scans"] = (double)g_scans;
    j["units"] = (double)g_units;
    j["hits"] = (double)g_hits;
    std::lock_guard<std::mutex> l(g_l);
    Json h = Json::Array();
    for (auto& s : g_lines) h.push(Json(s));
    j["lines"] = h;
    return j;
}
}  // namespace door
