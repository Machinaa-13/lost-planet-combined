// Use-after-free finder for units (Crash, 2026-11-28). [Dev] FreeQuarantine=1 (default 0; dev copies only).
//
// Every block the unit / object allocator (*(MtHeapAllocator**)0x0184FBDC, the one units are deleted through) frees is
// held back for [Dev] FreeQuarantineSeconds (default 8) instead of going back to the heap, filled with 0xFEEEFEEE.
// A helper thread checks the pattern twice a second; the first change in a held block is logged with the class that
// lived there (from a scan of the sPlanetUnit lines every 0.25 s), the offset and the value written:
//   "quarantine: write into freed uVs05 0x12179920 +0x30 (block 0x2680 bytes, freed 1.2 s ago): 44E76314"
// and a hardware watchpoint (door memwatch) goes on that address, so the next stale write names its writer (eip +
// callers) in LPC.log. Stale writes land in held memory, so nothing else gets corrupted while it is on.
// Door: `quarantine` (status, hits), `quarantine off|on`. Hook: MtHeapAllocator::vfunc_06 0x007B2AC0 (free;
// thiscall(ptr), RET 4). Header of a block (0x20 bytes): ptr-0x1C = next block's header (the data ends there).
#include "../lpc.h"
#include "../door/door_internal.h"
#include "../door/door.h"
#include "warp.h"   // Crash4: WarpStatus
#include <cstdio>
#include <deque>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace door { Json MemWatchCommand(const std::vector<std::string>& args); }

namespace {

typedef unsigned char u8;
constexpr DWORD kObjAlloc = 0x0184FBDC;     // MtHeapAllocator* the units' deleting dtors free through
constexpr DWORD kPlanetUnit = 0x018D0CD0;   // sPlanetUnit*: lines at +0x20, 0x18 each, head +0xC, next +0xC
constexpr DWORD kPattern = 0xFEEEFEEE;
constexpr size_t kMaxBytes = 48u << 20;     // held at most (older blocks are given back early)
constexpr size_t kMaxBytesAll = 24u << 20;  // Crash4: with every block held (quarantine on all). LP2's object heap is a fixed arena: 160 MB held starved it (setModel got a null block at a Retry, LP2w 14:39:54)

using Free_t = void(__fastcall*)(void* self, void* edx, void* ptr);
Free_t oFree;
bool g_on;
volatile bool g_loading;      // Crash4: a warp / stage load is running (WarpStatus), polled by the helper
volatile double g_exitAt;     // Crash4: when the last area change was seen
bool g_all;   // Crash4 2026-12-03: hold every freed block (door `quarantine on all`, [Dev] FreeQuarantineAll=1), not only units
double g_hold = 8.0;

struct Held { u8* p; size_t n; double t; std::string cls; bool hit; u8* next; };   // next: the next block's header
std::mutex g_l;
std::deque<Held> g_held;
size_t g_bytes;
long g_heldN, g_released, g_hits;
std::vector<std::string> g_hitText;
std::unordered_map<DWORD, std::string> g_classAt;   // unit address -> class (last scan)
std::mutex g_cl;
std::unordered_map<DWORD, std::string> g_vt;        // class vtable -> name (dti.csv is not here: from the DTI chain)

double Now() { static LARGE_INTEGER f; LARGE_INTEGER c; if (!f.QuadPart) QueryPerformanceFrequency(&f); QueryPerformanceCounter(&c); return (double)c.QuadPart / f.QuadPart; }

template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// class name of a live unit: its getDTI (vtable slot 4) -> MtDTI name (+4)
bool DtiName(u8* u, DWORD vt, char* b, size_t n) {
    __try {
        typedef void*(__fastcall * GetDti_t)(void*, void*);
        GetDti_t f = ((GetDti_t*)vt)[4];
        u8* dti = (u8*)f(u, nullptr);
        const char* s = dti ? *(const char**)(dti + 4) : nullptr;
        if (!s) return false;
        strncpy_s(b, n, s, _TRUNCATE);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
std::string ClassOf(u8* u) {
    DWORD vt = 0;
    if (!Rd(u, &vt) || !vt) return "?";
    auto it = g_vt.find(vt);
    if (it != g_vt.end()) return it->second;
    char b[64];
    std::string name = DtiName(u, vt, b, sizeof b) ? b : "?";
    g_vt[vt] = name;
    return name;
}
bool Fill(u8* p, size_t n) {
    __try { for (size_t i = 0; i < n / 4; i++) ((DWORD*)p)[i] = kPattern; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
void ScanUnits() {
    u8* su = nullptr;
    if (!Rd((void*)kPlanetUnit, &su) || !su) return;
    std::unordered_map<DWORD, std::string> m;
    for (int line = 0; line < 64; line++) {
        u8* u = nullptr;
        Rd(su + 0x20 + line * 0x18 + 0xC, &u);
        for (int n = 0; u && n < 4096; n++) {
            m[(DWORD)(uintptr_t)u] = ClassOf(u);
            u8* next = nullptr;
            if (!Rd(u + 0xC, &next)) break;
            u = next;
        }
    }
    std::lock_guard<std::mutex> l(g_cl);
    for (auto& kv : m) g_classAt[kv.first] = kv.second;   // keep dead ones: a freed unit's class is what we want
    if (g_classAt.size() > 200000) g_classAt = m;
}

// the allocator links blocks inside freed space too (seen: the own header address, the next header's address at
// +0xC4 of a 0xF0 block): a word that holds one of those two is its bookkeeping, not a stale write
bool Bookkeeping(const Held& h, DWORD v) { return v == (DWORD)(uintptr_t)(h.p - 0x20) || v == (DWORD)(uintptr_t)h.next; }
void ReleaseOne(Held& h) {   // under g_l
    if (!h.hit) {
        const DWORD* w = (const DWORD*)h.p;
        for (size_t i = 0; i < h.n / 4; i++) {
            if (w[i] != kPattern && !Bookkeeping(h, w[i])) {
                char b[256];
                snprintf(b, sizeof b, "quarantine: write into freed %s %p +0x%X (block 0x%X bytes) seen at its release: %08X",
                         h.cls.c_str(), h.p, (unsigned)(i * 4), (unsigned)h.n, (unsigned)w[i]);
                Log("%s", b);
                g_hits++;
                if (g_hitText.size() < 64) g_hitText.push_back(b);
                break;
            }
        }
    }
    g_bytes -= h.n;
    g_released++;
    oFree(*(void**)kObjAlloc, nullptr, h.p);
}

void __fastcall hkFree(void* self, void* edx, void* ptr) {
    void* objAlloc = nullptr;
    if (!g_on && !g_held.empty() && Rd((void*)kObjAlloc, &objAlloc) && self == objAlloc) {   // switched off: give all back
        std::lock_guard<std::mutex> l(g_l);
        while (!g_held.empty()) { ReleaseOne(g_held.front()); g_held.pop_front(); }
    }
    if (!g_on || !ptr || !Rd((void*)kObjAlloc, &objAlloc) || self != objAlloc) { oFree(self, edx, ptr); return; }
    u8* p = (u8*)ptr;
    // header (0x20 bytes before the data): +0 previous block's header, +4 next block's header (the physical
    // neighbours), +0x10 size in 16-byte units. The size word can be larger than the block (a split block: seen
    // 9 units where the next header was 8 units on), so the data ends at the next header.
    DWORD units = 0;
    u8* nextHdr = nullptr;
    if (!Rd(p - 0x10, &units) || units < 3 || units > 0x4000 || !Rd(p - 0x1C, &nextHdr) || nextHdr <= p ||
        (size_t)(nextHdr - p) > (size_t)units * 16) { oFree(self, edx, ptr); return; }
    // the end of a block is the allocator's boundary tag (its header address, free-list links: written when the
    // NEXT block is freed / split; seen at 0x10..0x2C before the next header): the last 0x40 bytes are not checked
    if ((size_t)(nextHdr - p) < 0x60) { oFree(self, edx, ptr); return; }
    size_t n = ((size_t)(nextHdr - p) - 0x40) & ~(size_t)3;
    std::string cls;
    {
        std::lock_guard<std::mutex> l(g_cl);
        auto it = g_classAt.find((DWORD)(uintptr_t)p);
        if (it != g_classAt.end()) { cls = it->second; g_classAt.erase(it); }
    }
    if (cls.empty()) {
        // Crash4 2026-12-03: `quarantine on all` holds every block of this allocator, not only units: joint arrays,
        // motion / effect buffers, cEfcMotSync ... (the 0x80808080 crashes were writes into such blocks). Named by the
        // vtable words at +0 / +0x10 (an MtObject, or a new[] array with its count first), resolved offline
        // (function-map dti_vtables.csv); never by calling into the freed object.
        // all: blocks up to 64 KB, and none from 2 s before to 6 s after an area change (LP2's object heap is a fixed
        // arena: held blocks during a load starved it, setModel got a null block at an LP1 Retry, LP2w 14:39 / 14:46)
        if (!g_all || (size_t)(nextHdr - p) > 0x10000 || g_loading || Now() - g_exitAt < 6.0) { oFree(self, edx, ptr); return; }
        DWORD v0 = 0, v1 = 0;
        Rd(p, &v0); Rd(p + 0x10, &v1);
        char b[64];
        if (v0 >= 0x01300000 && v0 < 0x01800000) snprintf(b, sizeof b, "block vt %08X", (unsigned)v0);
        else if (v1 >= 0x01300000 && v1 < 0x01800000) snprintf(b, sizeof b, "array vt %08X x%u", (unsigned)v1, (unsigned)v0);
        else snprintf(b, sizeof b, "data");
        cls = b;
    }
    if (!Fill(p, n)) { oFree(self, edx, ptr); return; }
    std::lock_guard<std::mutex> l(g_l);
    double now = Now();
    g_held.push_back({p, n, now, cls, false, nextHdr});
    g_bytes += n;
    g_heldN++;
    while (!g_held.empty() && (now - g_held.front().t > g_hold || g_bytes > (g_all ? kMaxBytesAll : kMaxBytes))) {
        ReleaseOne(g_held.front());
        g_held.pop_front();
    }
}

DWORD WINAPI Helper(void*) {
    double nextScan = 0;
    unsigned exits = AreaExitCount();
    while (true) {
        double now = Now();
        unsigned ex = AreaExitCount();   // Crash4: area changes / loads (no non-unit blocks held around them)
        if (ex != exits) { exits = ex; g_exitAt = now; }
        g_loading = WarpStatus() == WarpState::Loading;
        if (g_on && now >= nextScan) { ScanUnits(); nextScan = now + 0.25; }
        std::vector<std::pair<u8*, std::string>> arm;
        if (g_on) {
            std::lock_guard<std::mutex> l(g_l);
            for (Held& h : g_held) {
                if (h.hit) continue;
                const DWORD* w = (const DWORD*)h.p;
                for (size_t i = 0; i < h.n / 4; i++) {
                    if (w[i] == kPattern || Bookkeeping(h, w[i])) continue;
                    h.hit = true;
                    char b[256];
                    snprintf(b, sizeof b, "quarantine: write into freed %s %p +0x%X (block 0x%X bytes, freed %.2f s ago): %08X",
                             h.cls.c_str(), h.p, (unsigned)(i * 4), (unsigned)h.n, now - h.t, (unsigned)w[i]);
                    Log("%s", b);
                    g_hits++;
                    if (g_hitText.size() < 64) g_hitText.push_back(b);
                    arm.push_back({h.p + i * 4, h.cls});
                    break;
                }
            }
        }
        for (auto& a : arm) {   // the next write there names its writer (memwatch logs eip + callers)
            char b[32];
            snprintf(b, sizeof b, "0x%X", (unsigned)(uintptr_t)a.first);
            door::MemWatchCommand({b, "4", "w", "20"});
        }
        Sleep(g_all ? 250 : 100);   // Crash4: every block held = up to 160 MB to look at (the release check sees the rest)
    }
    return 0;
}

}  // namespace

void QuarantineInstall() {
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    g_on = GetPrivateProfileIntW(L"Dev", L"FreeQuarantine", 0, ini.c_str()) != 0;
    g_all = GetPrivateProfileIntW(L"Dev", L"FreeQuarantineAll", 0, ini.c_str()) != 0;   // Crash4
    wchar_t b[32];
    GetPrivateProfileStringW(L"Dev", L"FreeQuarantineSeconds", L"8", b, 32, ini.c_str());
    g_hold = _wtof(b) > 0.5 ? _wtof(b) : 8.0;
    // test copies (door on, [Dev] NoActivate=1 as make_game_copy.ps1 sets it): hooked, idle until `quarantine on`
    // (scenario crash_warploop). Chris's copy (no NoActivate) gets no hook unless FreeQuarantine=1.
    if (!g_on && !(DoorEnabled() && GetPrivateProfileIntW(L"Dev", L"NoActivate", 0, ini.c_str()) != 0)) return;
    bool ok = HookCode((void*)0x007B2AC0, (void*)hkFree, (void**)&oFree, "MtHeapAllocator::vfunc_06 0x007B2AC0 (free; [Dev] FreeQuarantine)");
    CloseHandle(CreateThread(nullptr, 0, Helper, nullptr, 0, nullptr));
    Log("quarantine: %s: freed units held %.1f s, filled with %08X, checked for stale writes ([Dev] FreeQuarantine / door quarantine on)",
        !ok ? "NOT HOOKED" : g_on ? "on" : "hooked, off",
        g_hold, (unsigned)kPattern);
}

// Tracer 2026-11-29: the blocks held now, for the stale-pointer sweep (dev\tracer.cpp): data [lo, hi) (up to the next
// block's header), the class that lived there, seconds since its free. Returns the count (at most max).
struct QuarantineBlock { DWORD lo, hi; double freedAgo; char cls[48]; };
int QuarantineSnapshot(QuarantineBlock* out, int max, bool* on, long* heldTotal) {
    if (on) *on = g_on && oFree;
    std::lock_guard<std::mutex> l(g_l);
    if (heldTotal) *heldTotal = g_heldN;
    int n = 0;
    double now = Now();
    for (const Held& h : g_held) {
        if (n >= max) break;
        QuarantineBlock& q = out[n++];
        q.lo = (DWORD)(uintptr_t)h.p; q.hi = (DWORD)(uintptr_t)h.next; q.freedAgo = now - h.t;
        strncpy_s(q.cls, h.cls.c_str(), _TRUNCATE);
    }
    return n;
}

namespace door {
Json StaleSweepCommand(const std::vector<std::string>& args);   // Tracer 2026-11-29: dev\tracer.cpp ("quarantine sweep")
Json QuarantineCommand(const std::vector<std::string>& args) {
    door::Json j = door::Json::Object();
    std::string a = args.empty() ? "" : door::Lower(args[0]);
    if (a == "sweep") return StaleSweepCommand(args);   // Tracer 2026-11-29
    if (a == "off") g_on = false;
    else if (a == "on" && oFree) { g_on = true; if (args.size() > 1) g_all = door::Lower(args[1]) == "all"; }   // Crash4: on all = every block, on units = units only, plain on keeps the mode ([Dev] FreeQuarantineAll)
    j["ok"] = true;
    j["on"] = g_on;
    j["hooked"] = oFree != nullptr;
    j["all"] = g_all;
    std::lock_guard<std::mutex> l(g_l);
    j["held_now"] = (double)g_held.size();
    j["held_bytes"] = (double)g_bytes;
    j["held_total"] = (double)g_heldN;
    j["released"] = (double)g_released;
    j["hits"] = (double)g_hits;
    door::Json h = door::Json::Array();
    for (auto& s : g_hitText) h.push(door::Json(s));
    j["hit_lines"] = h;
    return j;
}
}  // namespace door
