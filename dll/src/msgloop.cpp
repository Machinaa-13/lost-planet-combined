// LP2's main loop never blocks in GetMessageW (Crash4, 2026-12-03). Notes: notes\engine\game-state.md "The main loop
// and the warp hangs (Crash4)".
//
// LP2's WinMain loop (FUN_0045db50) is: PeekMessageW(PM_NOREMOVE) -> if a message is there, GetMessageW -> translate /
// dispatch; else run a frame. GetMessageW blocks until it can hand out a message. When PeekMessageW reports one that
// GetMessageW then does not hand out (it is consumed while being retrieved), GetMessageW waits for the NEXT message,
// and a hidden test copy (no input, no paint, no timers) may get none for minutes: "no frame for 20 s", the game thread
// in win32u!NtUserGetMessage under FUN_0045db50+0x65, no LP2 lock held. Seen at LP1 warps once per train round
// (LP2p 12-03 12:52 / 14:11, LP2k 12-02 17:12); the same loop runs Chris's game.
// Fix: the two call sites (0x0045DB9D `call [PeekMessageW]`, 0x0045DBAF `call [GetMessageW]`) call ours. The peek
// takes the message out (PM_REMOVE) and keeps it; the get hands that one out (WM_QUIT -> 0 as GetMessageW), so the get
// never waits. A message the peek saw but the removing peek did not return is a "phantom": counted and logged with its
// id / window (the first 20), the loop runs its frame instead of waiting. [Window] NonBlockingLoop=1 (default; 0 = LP2's).
// Door: loop.patched, loop.phantoms, loop.messages.
#include "lpc.h"
#include <cstdint>

namespace {

constexpr uintptr_t kPeekSite = 0x0045DB9D;   // FF 15 C8 E3 35 01  call [PeekMessageW]
constexpr uintptr_t kGetSite = 0x0045DBAF;    // FF 15 9C E3 35 01  call [GetMessageW]
const unsigned char kPeekBytes[6] = {0xFF, 0x15, 0xC8, 0xE3, 0x35, 0x01};
const unsigned char kGetBytes[6] = {0xFF, 0x15, 0x9C, 0xE3, 0x35, 0x01};

MSG g_kept;
bool g_have;
bool g_patched;
volatile LONG g_phantoms, g_messages, g_logged;

BOOL WINAPI OurPeek(LPMSG m, HWND h, UINT lo, UINT hi, UINT flags) {
    if (g_have) { *m = g_kept; return TRUE; }   // (not expected: LP2 gets right after a successful peek)
    if (!PeekMessageW(m, h, lo, hi, flags)) return FALSE;   // nothing waiting: LP2 runs its frame
    MSG seen = *m;
    if (PeekMessageW(&g_kept, h, lo, hi, PM_REMOVE)) {
        g_have = true;
        *m = g_kept;
        InterlockedIncrement(&g_messages);
        return TRUE;
    }
    // GetMessageW would have waited here for the next message
    LONG n = InterlockedIncrement(&g_phantoms);
    if (InterlockedIncrement(&g_logged) <= 20) {
        wchar_t cls[64] = L"";
        if (seen.hwnd) GetClassNameW(seen.hwnd, cls, 64);
        Log("msgloop: phantom message %u: peek saw 0x%04X (hwnd %p '%ls', wParam %08X, lParam %08X), the removing peek got "
            "nothing: LP2's GetMessageW would have waited for the next message; the frame runs instead",
            (unsigned)n, seen.message, seen.hwnd, cls, (unsigned)seen.wParam, (unsigned)seen.lParam);
    }
    return FALSE;
}

BOOL WINAPI OurGet(LPMSG m, HWND h, UINT lo, UINT hi) {
    if (g_have) {
        g_have = false;
        *m = g_kept;
        return m->message != WM_QUIT;
    }
    if (PeekMessageW(m, h, lo, hi, PM_REMOVE)) return m->message != WM_QUIT;
    ZeroMemory(m, sizeof *m);   // never wait: a WM_NULL for the thread is dispatched as nothing
    m->message = WM_NULL;
    return TRUE;
}

bool PatchCall(uintptr_t at, const unsigned char* expect, void* to) {
    if (memcmp((void*)at, expect, 6) != 0) return false;
    unsigned char b[6] = {0xE8, 0, 0, 0, 0, 0x90};   // call rel32; nop
    int32_t rel = (int32_t)((uintptr_t)to - (at + 5));
    memcpy(b + 1, &rel, 4);
    DWORD old = 0;
    if (!VirtualProtect((void*)at, 6, PAGE_EXECUTE_READWRITE, &old)) return false;
    memcpy((void*)at, b, 6);
    VirtualProtect((void*)at, 6, old, &old);
    FlushInstructionCache(GetCurrentProcess(), (void*)at, 6);
    return true;
}

}  // namespace

void MsgLoopInstall() {
    if (!GetPrivateProfileIntW(L"Window", L"NonBlockingLoop", 1, (g_gameDir + L"\\LPC.ini").c_str())) {
        Log("msgloop: LP2's own loop ([Window] NonBlockingLoop=0)");
        return;
    }
    bool a = PatchCall(kPeekSite, kPeekBytes, (void*)OurPeek);
    bool b = a && PatchCall(kGetSite, kGetBytes, (void*)OurGet);
    g_patched = a && b;
    Log("msgloop: main loop %s (peek 0x%08X %s, get 0x%08X %s; [Window] NonBlockingLoop)",
        g_patched ? "never waits in GetMessageW" : "NOT patched (another exe build?)", (unsigned)kPeekSite, a ? "ok" : "no",
        (unsigned)kGetSite, b ? "ok" : "no");
}

bool MsgLoopDoorGet(const char* name, double* v) {
    if (!strcmp(name, "patched")) *v = g_patched ? 1 : 0;
    else if (!strcmp(name, "phantoms")) *v = g_phantoms;
    else if (!strcmp(name, "messages")) *v = g_messages;
    else return false;
    return true;
}
