// LP2 lock guard (Hang, 2026-11-25): see lp2_locks.h.
#include "lp2_locks.h"
#include "lpc.h"
#include <atomic>
#include <cstdio>
#include <cstring>

namespace {
BYTE** const kSound = (BYTE**)0x018DE7F8;      // g_sSound (sPlanet2Sound, same object as 0x0185289C)
BYTE** const kResource = (BYTE**)0x018D0CCC;   // g_sPlanetResource
constexpr DWORD kOffs[3] = {0x3CEF0, 0x4, 0x4};
const char* const kNames[3] = {"sSound queue +0x3CEF0", "sSound system +0x4", "sResource +0x4"};
std::atomic<long> g_healed{0}, g_faults{0}, g_heldIdle{0};
DWORD g_lastCode = 0;
bool g_idleWarned[3] = {};

CRITICAL_SECTION* Cs(int i) {
    BYTE* base = nullptr;
    __try { base = *(i < 2 ? kSound : kResource); } __except (EXCEPTION_EXECUTE_HANDLER) { return nullptr; }
    return base ? (CRITICAL_SECTION*)(base + kOffs[i]) : nullptr;
}
LONG Depth(int i) {
    CRITICAL_SECTION* cs = Cs(i);
    if (!cs) return 0;
    __try {
        if ((DWORD)(uintptr_t)cs->OwningThread != GetCurrentThreadId()) return 0;
        return cs->RecursionCount;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
}
}  // namespace

Lp2LockSnap::Lp2LockSnap() { for (int i = 0; i < 3; i++) depth[i] = Depth(i); }

int Lp2LockFilter(DWORD code) {
    g_faults++;
    g_lastCode = code;
    return EXCEPTION_EXECUTE_HANDLER;
}
DWORD Lp2LockLastCode() { return g_lastCode; }

int Lp2LockHeal(const Lp2LockSnap& snap, const char* what, DWORD code) {
    if (!code) code = g_lastCode;
    int n = 0;
    char held[160] = "";
    for (int i = 0; i < 3; i++) {
        CRITICAL_SECTION* cs = Cs(i);
        if (!cs) continue;
        int k = 0;
        for (LONG d = Depth(i); d > snap.depth[i] && k < 16; d = Depth(i), k++) LeaveCriticalSection(cs);
        if (k) {
            n += k;
            if (*held) strncat_s(held, ", ", _TRUNCATE);
            strncat_s(held, kNames[i], _TRUNCATE);
        }
    }
    g_healed += n;
    Log("lp2 locks: exception %08X in %s: %s%s", code, what ? what : "?",
        n ? "released the LP2 lock(s) it left held: " : "no LP2 lock left held", held);
    return n;
}

int Lp2LockFault(DWORD code, const Lp2LockSnap& snap, const char* what) {
    Lp2LockFilter(code);
    static std::atomic<long> logged{0};
    // heal quietly after the first 20 faults (a call that faults every frame would flood LPC.log)
    if (logged++ < 20) Lp2LockHeal(snap, what, code);
    else {
        int n = 0;
        for (int i = 0; i < 3; i++) {
            CRITICAL_SECTION* cs = Cs(i);
            for (int k = 0; cs && Depth(i) > snap.depth[i] && k < 16; k++) { LeaveCriticalSection(cs); n++; }
        }
        g_healed += n;
        if (n) Log("lp2 locks: exception %08X in %s: released %d LP2 lock(s) it left held", code, what ? what : "?", n);
    }
    return EXCEPTION_EXECUTE_HANDLER;
}

int Lp2LockSettle(const Lp2LockSnap& snap, const char* where) {
    int n = 0;
    char held[160] = "";
    for (int i = 0; i < 3; i++) {
        CRITICAL_SECTION* cs = Cs(i);
        int k = 0;
        for (; cs && Depth(i) > snap.depth[i] && k < 16; k++) LeaveCriticalSection(cs);
        if (k) { n += k; if (*held) strncat_s(held, ", ", _TRUNCATE); strncat_s(held, kNames[i], _TRUNCATE); }
    }
    if (n) {
        g_healed += n;
        g_heldIdle++;
        Log("lp2 locks: WARNING: %s left %d LP2 lock(s) held (%s): released before LP2's update (a fault in a call "
            "without its own guard; the next sound job would have frozen the game)", where ? where : "?", n, held);
    }
    return n;
}

int Lp2LockCheckIdle(const char* where) {
    int n = 0;
    for (int i = 0; i < 3; i++) {
        if (!Depth(i)) continue;
        n++;
        if (!g_idleWarned[i]) {
            g_idleWarned[i] = true;
            g_heldIdle++;
            Log("lp2 locks: WARNING: the game thread still owns %s at %s (a leaked lock: the next sound job will hang)",
                kNames[i], where ? where : "?");
        }
    }
    return n;
}

void Lp2LockOwners(char* out, size_t n) {
    if (!n) return;
    *out = 0;
    for (int i = 0; i < 3; i++) {
        CRITICAL_SECTION* cs = Cs(i);
        if (!cs) continue;
        DWORD owner = 0; LONG depth = 0;
        __try { owner = (DWORD)(uintptr_t)cs->OwningThread; depth = cs->RecursionCount; } __except (EXCEPTION_EXECUTE_HANDLER) { continue; }
        if (!owner) continue;
        char one[96];
        _snprintf_s(one, _TRUNCATE, "%s%s owner %lu depth %ld", *out ? ", " : "", kNames[i], owner, depth);
        strncat_s(out, n, one, _TRUNCATE);
    }
    if (!*out) strncpy_s(out, n, "none held", _TRUNCATE);
}

bool Lp2LockDoorGet(const char* name, double* v) {
    if (!strcmp(name, "healed")) *v = (double)g_healed;
    else if (!strcmp(name, "faults")) *v = (double)g_faults;
    else if (!strcmp(name, "heldIdle")) *v = (double)g_heldIdle;
    else return false;
    return true;
}
