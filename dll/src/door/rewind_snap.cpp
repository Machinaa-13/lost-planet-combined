// Rewind 2026-11-30: EXPERIMENTAL full process memory snapshot / restore for short windows ([Dev] FullSnapshot=1,
// test copies only). door: snapshot take | restore | status | drop.
//
// take (game thread, door safe point): every other thread suspended; committed private read-write memory copied into
// a page-file-backed section (outside our 32-bit address space, mapped in 64 MB windows); threads resumed.
// restore: refused unless the same area instance, the same sResource state (hash of sResource's cache table area:
// nothing loaded or freed since), the same memory layout (every region still committed with the same size) and
// [Dev] FullSnapshotMaxS (default 30) not passed; then threads suspended, memory copied back, threads resumed.
// Left out on purpose: thread stacks (every thread keeps running from where it is), NT heap segments (the Win32 /
// CRT heaps: our door, std containers, D3D runtime bookkeeping), every module image except LP2DX11.exe's own
// writable sections (its globals are in), mapped files / GPU memory. What that means: notes\door.md "Rewind".
#include "door_internal.h"
#include <tlhelp32.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <set>
#include <vector>

namespace door {

namespace {

struct Region { uintptr_t base; size_t size; uint64_t off; DWORD protect; };
std::vector<Region> g_regions;
HANDLE g_section = nullptr;
uint64_t g_bytes = 0;
unsigned g_exits = 0;
uint64_t g_resHash = 0;
double g_takenAt = 0, g_takeMs = 0, g_restoreMs = 0;
int g_restores = 0;
std::string g_area;
constexpr size_t kWindow = 64u << 20;

bool Enabled() { return GetPrivateProfileIntW(L"Dev", L"FullSnapshot", 0, (g_gameDir + L"\\LPC.ini").c_str()) != 0; }
double MaxSeconds() { return GetPrivateProfileIntW(L"Dev", L"FullSnapshotMaxS", 30, (g_gameDir + L"\\LPC.ini").c_str()); }

bool Copy(void* dst, const void* src, size_t n) {
    __try { memcpy(dst, src, n); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
uint64_t HashMem(const void* p, size_t n, bool* ok) {
    uint64_t h = 1469598103934665603ull;
    __try {
        const uint32_t* w = (const uint32_t*)p;
        for (size_t i = 0; i < n / 4; i++) { h ^= w[i]; h *= 1099511628211ull; }
        *ok = true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { *ok = false; }
    return h;
}
// sResource (0x2D140 bytes at *0x018D0CCC): skip its header (vtable, lock, counters: first 0x4100 bytes incl.
// mRootDirectory +0x4024) and hash the rest = the 4096 x 4-way cache table (resources-engine notes): any load or
// free changes an entry.
uint64_t ResourceHash(bool* ok) {
    uint8_t* sr = nullptr;
    *ok = false;
    if (!Copy(&sr, (void*)0x018D0CCC, 4) || !sr) return 0;
    return HashMem(sr + 0x4100, 0x2D140 - 0x4100, ok);
}

void Threads(std::vector<HANDLE>* out) {
    out->clear();
    DWORD me = GetCurrentThreadId(), pid = GetCurrentProcessId();
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (snap == INVALID_HANDLE_VALUE) return;
    THREADENTRY32 te = {sizeof te};
    for (BOOL ok = Thread32First(snap, &te); ok; ok = Thread32Next(snap, &te)) {
        if (te.th32OwnerProcessID != pid || te.th32ThreadID == me) continue;
        HANDLE h = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, te.th32ThreadID);
        if (h) out->push_back(h);
    }
    CloseHandle(snap);
}
void StackBases(const std::vector<HANDLE>& th, std::set<uintptr_t>* bases) {
    MEMORY_BASIC_INFORMATION mbi;
    int local = 0;
    if (VirtualQuery(&local, &mbi, sizeof mbi)) bases->insert((uintptr_t)mbi.AllocationBase);
    for (HANDLE h : th) {
        CONTEXT c = {};
        c.ContextFlags = CONTEXT_CONTROL;
        if (GetThreadContext(h, &c) && VirtualQuery((void*)(uintptr_t)c.Esp, &mbi, sizeof mbi))
            bases->insert((uintptr_t)mbi.AllocationBase);
    }
}
bool IsHeapSegment(uintptr_t allocBase) {   // NT heap / heap segment: SegmentSignature 0xFFEEFFEE at +8
    uint32_t sig = 0;
    return Copy(&sig, (void*)(allocBase + 8), 4) && sig == 0xFFEEFFEE;
}
bool Writable(DWORD p) {
    if (p & (PAGE_GUARD | PAGE_NOACCESS)) return false;
    p &= 0xFF;
    return p == PAGE_READWRITE || p == PAGE_WRITECOPY || p == PAGE_EXECUTE_READWRITE || p == PAGE_EXECUTE_WRITECOPY;
}
// the regions to keep (stacks of the given threads excluded); exe = LP2DX11.exe image range
void Layout(const std::set<uintptr_t>& stacks, std::vector<Region>* out, uint64_t* total) {   // no heap use (reserve first)
    out->clear();
    *total = 0;
    HMODULE exe = GetModuleHandleW(nullptr);
    MEMORY_BASIC_INFORMATION mbi;
    uintptr_t exeLo = (uintptr_t)exe, exeHi = exeLo;
    if (VirtualQuery(exe, &mbi, sizeof mbi)) {
        auto* dos = (IMAGE_DOS_HEADER*)exe;
        auto* nt = (IMAGE_NT_HEADERS*)((uint8_t*)exe + dos->e_lfanew);
        exeHi = exeLo + nt->OptionalHeader.SizeOfImage;
    }
    uintptr_t a = 0x10000;
    while (a < 0xFFFF0000u && VirtualQuery((void*)a, &mbi, sizeof mbi)) {
        uintptr_t base = (uintptr_t)mbi.BaseAddress, next = base + mbi.RegionSize;
        if (next <= a) break;
        bool keep = mbi.State == MEM_COMMIT && Writable(mbi.Protect);
        if (keep) {
            if (mbi.Type == MEM_IMAGE) keep = base >= exeLo && base < exeHi;
            else if (mbi.Type != MEM_PRIVATE) keep = false;
            else if (stacks.count((uintptr_t)mbi.AllocationBase)) keep = false;
            else if (IsHeapSegment((uintptr_t)mbi.AllocationBase)) keep = false;
        }
        if (keep) {
            out->push_back({base, mbi.RegionSize, *total, mbi.Protect});
            *total += mbi.RegionSize;
        }
        a = next;
    }
}
// copy all regions to (save) or from (restore) the section, window by window
bool Stream(bool save, std::string* why) {
    uint8_t* view = nullptr;
    uint64_t viewOff = ~0ull;
    int faults = 0;
    for (auto& r : g_regions) {
        size_t done = 0;
        while (done < r.size) {
            uint64_t off = r.off + done;
            uint64_t win = off - off % kWindow;
            if (win != viewOff) {
                if (view) UnmapViewOfFile(view);
                size_t len = (size_t)(std::min<uint64_t>)(kWindow, g_bytes - win);
                view = (uint8_t*)MapViewOfFile(g_section, FILE_MAP_WRITE | FILE_MAP_READ, (DWORD)(win >> 32), (DWORD)win, len);
                if (!view) { *why = "MapViewOfFile failed (" + std::to_string(GetLastError()) + ")"; viewOff = ~0ull; return false; }
                viewOff = win;
            }
            size_t inWin = (size_t)(off - win);
            size_t n = (std::min)(r.size - done, kWindow - inWin);
            void* mem = (void*)(r.base + done);
            if (!(save ? Copy(view + inWin, mem, n) : Copy(mem, view + inWin, n))) faults++;
            done += n;
        }
    }
    if (view) UnmapViewOfFile(view);
    if (faults) *why = std::to_string(faults) + " region copy fault(s)";
    return true;
}
void Drop() {
    if (g_section) CloseHandle(g_section);
    g_section = nullptr;
    g_regions.clear();
    g_regions.shrink_to_fit();
    g_bytes = 0;
}
Json StatusJ() {
    Json j = Json::Object();
    j["ok"] = true;
    j["enabled"] = Enabled();
    j["taken"] = g_section != nullptr;
    if (g_section) {
        j["mb"] = (double)(g_bytes >> 20);
        j["regions"] = (unsigned)g_regions.size();
        j["age_s"] = std::floor((Now() - g_takenAt) * 10) / 10;
        j["area"] = g_area;
        bool ok = false;
        uint64_t h = ResourceHash(&ok);
        j["resources_same"] = ok && h == g_resHash;
        j["area_same"] = g_exits == AreaExitCount();
    }
    j["take_ms"] = std::floor(g_takeMs);
    j["restore_ms"] = std::floor(g_restoreMs);
    j["restores"] = g_restores;
    return j;
}

}  // namespace

bool RewindSnapCommand(const std::vector<std::string>& args, const std::string& agent, Json* out) {
    if (!Enabled()) return false;
    std::string sub = args.size() ? Lower(args[0]) : "status";
    if (sub == "status") { *out = StatusJ(); return true; }
    Job job;
    job.agent = agent; job.kind = "snapshot"; job.area = "rewind"; job.target = sub; job.timeout = 60;
    if (sub == "drop") {
        job.apply = [](Applied& ap, std::string*) -> Step { Drop(); ap.watchSeconds = 0; return Step::Done; };
        *out = Submit(job);
        return true;
    }
    if (sub == "take") {
        job.apply = [](Applied& ap, std::string* why) -> Step {
            Drop();
            double t0 = Now();
            std::vector<HANDLE> th;
            Threads(&th);
            std::set<uintptr_t> stacks;
            StackBases(th, &stacks);   // before suspending: std::set allocates
            // layout first (no thread suspended: VirtualQuery / our vector may allocate), then suspend and re-check
            Layout(stacks, &g_regions, &g_bytes);
            g_regions.reserve(g_regions.size() + 4096);
            g_section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE | SEC_COMMIT,
                                           (DWORD)((g_bytes + (64u << 20)) >> 32), (DWORD)(g_bytes + (64u << 20)), nullptr);
            if (!g_section) { *why = "CreateFileMapping failed for " + std::to_string((unsigned)(g_bytes >> 20)) + " MB"; for (HANDLE h : th) CloseHandle(h); return Step::Failed; }
            for (HANDLE h : th) SuspendThread(h);
            uint64_t again = 0;
            std::vector<Region> check;
            check.reserve(g_regions.capacity());
            Layout(stacks, &check, &again);   // reserve()d: no heap use while others are suspended (usually)
            bool same = again == g_bytes && check.size() == g_regions.size();
            std::string err;
            if (same) Stream(true, &err);
            for (HANDLE h : th) { ResumeThread(h); CloseHandle(h); }
            if (!same) { Drop(); *why = "memory layout changed while suspending (try again)"; return Step::Failed; }
            bool ok = false;
            g_resHash = ResourceHash(&ok);
            g_exits = AreaExitCount();
            g_area = CurrentArea() ? CurrentArea() : "";
            g_takenAt = Now();
            g_takeMs = (Now() - t0) * 1000;
            ap.newv = std::to_string((unsigned)(g_bytes >> 20)) + " MB";
            ap.watchSeconds = 0;
            ap.extra["snapshot"] = StatusJ();
            if (!err.empty()) ap.extra["warning"] = err;
            Log("rewind: full snapshot taken: %u MB in %u regions, %.0f ms", (unsigned)(g_bytes >> 20), (unsigned)g_regions.size(), g_takeMs);
            return Step::Done;
        };
        *out = Submit(job);
        return true;
    }
    if (sub == "restore") {
        job.apply = [](Applied& ap, std::string* why) -> Step {
            if (!g_section) { *why = "no snapshot (snapshot take)"; return Step::Failed; }
            if (g_exits != AreaExitCount()) { *why = "refused: the area changed since the snapshot"; return Step::Failed; }
            if (Now() - g_takenAt > MaxSeconds()) { *why = "refused: older than [Dev] FullSnapshotMaxS"; return Step::Failed; }
            bool ok = false;
            if (ResourceHash(&ok) != g_resHash || !ok) { *why = "refused: the resource manager loaded or freed something since the snapshot"; return Step::Failed; }
            double t0 = Now();
            std::vector<HANDLE> th;
            Threads(&th);
            std::set<uintptr_t> stacks;
            StackBases(th, &stacks);
            std::vector<Region> now;
            now.reserve(g_regions.size() + 4096);
            uint64_t total = 0;
            for (HANDLE h : th) SuspendThread(h);
            Layout(stacks, &now, &total);
            bool same = now.size() == g_regions.size();
            for (size_t i = 0; same && i < now.size(); i++)
                if (now[i].base != g_regions[i].base || now[i].size != g_regions[i].size) same = false;
            std::string err;
            if (same) Stream(false, &err);
            for (HANDLE h : th) { ResumeThread(h); CloseHandle(h); }
            if (!same) { *why = "refused: memory layout changed (allocations / frees of whole regions since)"; return Step::Failed; }
            g_restoreMs = (Now() - t0) * 1000;
            g_restores++;
            ap.newv = "restored";
            ap.watchSeconds = 5;
            ap.extra["snapshot"] = StatusJ();
            if (!err.empty()) ap.extra["warning"] = err;
            Log("rewind: full snapshot restored (%u MB, %.0f ms)%s", (unsigned)(g_bytes >> 20), g_restoreMs, err.c_str());
            return Step::Done;
        };
        *out = Submit(job);
        return true;
    }
    *out = Json::Object();
    (*out)["ok"] = false;
    (*out)["error"] = "snapshot take | restore | status | drop";
    return true;
}

}  // namespace door
