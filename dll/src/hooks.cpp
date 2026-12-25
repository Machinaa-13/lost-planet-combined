// Hook helpers: import-table patches (only the game's own calls are affected) and MinHook inline hooks
// (for functions inside the game).
#include "lpc.h"
#include "MinHook.h"
#include <cstdio>  // Smooth 2026-11-06
#include <cctype>  // Smooth 2026-11-06

bool HookIat(HMODULE mod, const char* dll, const char* func, void* replacement, void** original) {
    auto base = (BYTE*)mod;
    auto nt = (IMAGE_NT_HEADERS32*)(base + ((IMAGE_DOS_HEADER*)base)->e_lfanew);
    auto& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    for (auto imp = (IMAGE_IMPORT_DESCRIPTOR*)(base + dir.VirtualAddress); imp->Name; imp++) {
        if (_stricmp((char*)(base + imp->Name), dll)) continue;
        auto names = (IMAGE_THUNK_DATA32*)(base + imp->OriginalFirstThunk);
        auto slots = (IMAGE_THUNK_DATA32*)(base + imp->FirstThunk);
        for (; names->u1.AddressOfData; names++, slots++) {
            if (IMAGE_SNAP_BY_ORDINAL32(names->u1.Ordinal)) continue;
            auto ibn = (IMAGE_IMPORT_BY_NAME*)(base + names->u1.AddressOfData);
            if (strcmp((char*)ibn->Name, func)) continue;
            DWORD old;
            VirtualProtect(&slots->u1.Function, 4, PAGE_READWRITE, &old);
            if (original) *original = (void*)slots->u1.Function;
            slots->u1.Function = (DWORD)replacement;
            VirtualProtect(&slots->u1.Function, 4, old, &old);
            Log("hooked import %s!%s", dll, func);
            return true;
        }
    }
    Log("WARNING: import %s!%s not found", dll, func);
    return false;
}

// Smooth 2026-11-06 bisect switch (stutter hunts, notes\engine\game-state.md "Frame times"): LPC.ini [Smooth]
// SkipHooks=0x00901C60,0x00C635A0,... refuses those hooks. Safe only for hooks whose original pointer is used nowhere but in their own detour
// (not e.g. first person's 0x008E8A60, which firstperson.cpp also calls directly).
static bool SmoothSkipped(void* target) {
    static std::string list;
    static bool read;
    if (!read) {
        read = true;
        char b[1024] = "";
        GetPrivateProfileStringA("Smooth", "SkipHooks", "", b, sizeof(b),
                                 (std::string(g_gameDir.begin(), g_gameDir.end()) + "\\LPC.ini").c_str());
        list = b;
        for (auto& c : list) c = (char)tolower((unsigned char)c);
    }
    if (list.empty()) return false;
    char a[16];
    _snprintf_s(a, _TRUNCATE, "0x%08x", (unsigned)(uintptr_t)target);
    return list.find(a) != std::string::npos;
}

// Squad7 2026-12-24 (team/locks): [Dev] HookThreads=1 (measurement only) puts a small stub in front of every HookCode
// detour that counts which threads call it (the game thread vs. others, up to 6 thread ids per hook) and writes
// hook_threads.txt in the game folder every 20 s. Shows which of our hooks LP2 runs on several threads.
namespace door { DWORD GameThreadId(); }
namespace {
struct HookTh {
    void* target;
    const char* what;
    volatile LONG calls;
    volatile LONG tid[6];
    volatile LONG tidN[6];
    volatile LONG more;   // calls from a 7th or later thread
    volatile LONG during; // calls off the game thread while it runs our frame work + the area update (warp.cpp hkAreaMove)
};
HookTh g_hth[640];
volatile LONG g_hthN;
int g_hthOn = -1;
}  // namespace
volatile LONG g_lpcAreaMoveOn;   // set by warp.cpp hkAreaMove (game thread)
extern "C" void __stdcall HookThNote(int i) {
    HookTh& h = g_hth[i];
    InterlockedIncrement(&h.calls);
    LONG tid = (LONG)GetCurrentThreadId();
    if (g_lpcAreaMoveOn && (DWORD)tid != door::GameThreadId()) InterlockedIncrement(&h.during);
    for (int k = 0; k < 6; k++) {
        LONG v = h.tid[k];
        if (v == 0) v = InterlockedCompareExchange(&h.tid[k], tid, 0);
        if (v == 0 || v == tid) { InterlockedIncrement(&h.tidN[k]); return; }
    }
    InterlockedIncrement(&h.more);
}
static __declspec(naked) void HookThStub() {
    __asm {
        pushad
        pushfd
        push dword ptr [esp + 40]
        call HookThNote
        popfd
        popad
        ret 4
    }
}
static DWORD WINAPI HookThWriter(void*) {
    for (;;) {
        Sleep(20000);
        std::wstring path = g_gameDir + L"\\hook_threads.txt";
        FILE* f = _wfopen(path.c_str(), L"w");
        if (!f) continue;
        DWORD game = door::GameThreadId();
        fprintf(f, "game thread %lu; hooks %ld\n", game, g_hthN);
        LONG n = g_hthN;
        for (LONG i = 0; i < n && i < 640; i++) {
            const HookTh& h = g_hth[i];
            if (!h.calls) continue;
            int threads = 0, other = 0;
            for (int k = 0; k < 6; k++) if (h.tid[k]) { threads++; if ((DWORD)h.tid[k] != game) other++; }
            fprintf(f, "%08X %s | calls %ld threads %d (not game %d)%s during-area-update %ld |", (unsigned)(uintptr_t)h.target, h.what,
                    h.calls, threads, other, h.more ? " +more" : "", h.during);
            for (int k = 0; k < 6; k++) if (h.tid[k]) fprintf(f, " %lu%s:%ld", (unsigned long)h.tid[k], (DWORD)h.tid[k] == game ? "(game)" : "", h.tidN[k]);
            fprintf(f, "\n");
        }
        fclose(f);
    }
}
static void* HookThWrap(void* target, void* detour, const char* what) {
    if (g_hthOn < 0) {
        g_hthOn = GetPrivateProfileIntA("Dev", "HookThreads", 0, (std::string(g_gameDir.begin(), g_gameDir.end()) + "\\LPC.ini").c_str()) > 0;
        if (g_hthOn) CreateThread(nullptr, 0, HookThWriter, nullptr, 0, nullptr);
    }
    if (!g_hthOn) return detour;
    LONG i = InterlockedIncrement(&g_hthN) - 1;
    if (i >= 640) return detour;
    static BYTE* pool = (BYTE*)VirtualAlloc(nullptr, 640 * 16, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);   // one block
    if (!pool) return detour;
    BYTE* th = pool + i * 16;
    g_hth[i].target = target;
    g_hth[i].what = _strdup(what ? what : "");   // some callers build the name in a stack buffer (lp1_match.cpp)
    th[0] = 0x68; *(LONG*)(th + 1) = i;                                                      // push i
    th[5] = 0xE8; *(LONG*)(th + 6) = (LONG)((BYTE*)&HookThStub - (th + 10));                // call HookThStub
    th[10] = 0xE9; *(LONG*)(th + 11) = (LONG)((BYTE*)detour - (th + 15));                   // jmp detour
    FlushInstructionCache(GetCurrentProcess(), th, 16);
    return th;
}

bool HookCode(void* target, void* detour, void** original, const char* what) {
    if (SmoothSkipped(target)) { Log("smooth: hook %s at %p SKIPPED ([Smooth] SkipHooks, bisect)", what, target); return false; }  // Smooth 2026-11-06
    detour = HookThWrap(target, detour, what);   // Squad7 2026-12-24: [Dev] HookThreads (measurement only)
    MH_STATUS s = MH_CreateHook(target, detour, original);
    if (s == MH_OK) s = MH_EnableHook(target);
    if (s != MH_OK) {
        Log("ERROR: hook %s at %p failed: %s", what, target, MH_StatusToString(s));
        return false;
    }
    Log("hooked %s at %p", what, target);
    return true;
}
