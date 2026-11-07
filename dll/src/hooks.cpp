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

bool HookCode(void* target, void* detour, void** original, const char* what) {
    if (SmoothSkipped(target)) { Log("smooth: hook %s at %p SKIPPED ([Smooth] SkipHooks, bisect)", what, target); return false; }  // Smooth 2026-11-06
    MH_STATUS s = MH_CreateHook(target, detour, original);
    if (s == MH_OK) s = MH_EnableHook(target);
    if (s != MH_OK) {
        Log("ERROR: hook %s at %p failed: %s", what, target, MH_StatusToString(s));
        return false;
    }
    Log("hooked %s at %p", what, target);
    return true;
}
