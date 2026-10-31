// Hook helpers: import-table patches (only the game's own calls are affected) and MinHook inline hooks
// (for functions inside the game).
#include "lpc.h"
#include "MinHook.h"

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

bool HookCode(void* target, void* detour, void** original, const char* what) {
    MH_STATUS s = MH_CreateHook(target, detour, original);
    if (s == MH_OK) s = MH_EnableHook(target);
    if (s != MH_OK) {
        Log("ERROR: hook %s at %p failed: %s", what, target, MH_StatusToString(s));
        return false;
    }
    Log("hooked %s at %p", what, target);
    return true;
}
