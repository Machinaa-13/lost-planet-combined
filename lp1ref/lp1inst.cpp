// Mirror 2026-11-07: LP1 copies (game\LP1run, game\LP1b, game\LP1c, ...; make_lp1_copy.ps1) run side by side.
// Each copy is its own instance, named after its folder:
//  - the door pipe: \\.\pipe\lp1-door for LP1run (as before), \\.\pipe\lp1-door-<name> for the others (lp1door.cpp);
//  - LP1's single-instance mutex (CreateMutexA in 0x00427E10; a second LP1 only brings the first window forward and
//    quits) gets the instance in its name, so copies don't see each other. It also stops LP1 from owning the name
//    "sPlanetMain", which LP2 copies use to detect Chris's game (bgcopy.cpp).
//  - LP1's save / config folder (SHGetFolderPathA(CSIDL_LOCAL_APPDATA) + "\capcom\lostplanet" in 0x00652DE0) moves
//    into the copy: <copy>\appdata\capcom\lostplanet. No copy touches %LOCALAPPDATA%\capcom\lostplanet any more.
// Both by patching the exe's import table (safe inside DllMain, before LP1's code runs).
#include <windows.h>
#include <shlobj.h>
#include <stdio.h>
#include <string.h>

void RefLog(const char *f, ...);
static char g_inst[64] = "LP1run";
static char g_appdata[MAX_PATH];

const char *InstanceName() { return g_inst; }

typedef HANDLE(WINAPI *CreateMutexA_t)(LPSECURITY_ATTRIBUTES, BOOL, LPCSTR);
static CreateMutexA_t oCreateMutexA;
static HANDLE WINAPI hkCreateMutexA(LPSECURITY_ATTRIBUTES sa, BOOL own, LPCSTR name)
{
    if (!name || !*name) return oCreateMutexA(sa, own, name);
    char n[256]; _snprintf(n, sizeof n, "lp1copy-%s-%s", g_inst, name); n[sizeof n - 1] = 0;
    RefLog("instance: mutex '%s' -> '%s'", name, n);
    return oCreateMutexA(sa, own, n);
}
typedef HRESULT(WINAPI *SHGetFolderPathA_t)(HWND, int, HANDLE, DWORD, LPSTR);
static SHGetFolderPathA_t oSHGetFolderPathA;
static HRESULT WINAPI hkSHGetFolderPathA(HWND w, int csidl, HANDLE tok, DWORD fl, LPSTR out)
{
    if ((csidl & 0xFF) == CSIDL_LOCAL_APPDATA && out) {
        strncpy(out, g_appdata, MAX_PATH - 1); out[MAX_PATH - 1] = 0;
        RefLog("instance: local app data -> %s", out);
        return S_OK;
    }
    return oSHGetFolderPathA(w, csidl, tok, fl, out);
}

static bool PatchIat(HMODULE m, const char *dll, const char *fn, void *hook, void **orig)
{
    BYTE *b = (BYTE *)m;
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(b + ((IMAGE_DOS_HEADER *)b)->e_lfanew);
    IMAGE_DATA_DIRECTORY &d = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!d.VirtualAddress) return false;
    for (IMAGE_IMPORT_DESCRIPTOR *imp = (IMAGE_IMPORT_DESCRIPTOR *)(b + d.VirtualAddress); imp->Name; imp++) {
        if (_stricmp((char *)(b + imp->Name), dll)) continue;
        IMAGE_THUNK_DATA *names = (IMAGE_THUNK_DATA *)(b + (imp->OriginalFirstThunk ? imp->OriginalFirstThunk : imp->FirstThunk));
        IMAGE_THUNK_DATA *addrs = (IMAGE_THUNK_DATA *)(b + imp->FirstThunk);
        for (; names->u1.AddressOfData; names++, addrs++) {
            if (IMAGE_SNAP_BY_ORDINAL(names->u1.Ordinal)) continue;
            IMAGE_IMPORT_BY_NAME *ibn = (IMAGE_IMPORT_BY_NAME *)(b + names->u1.AddressOfData);
            if (strcmp((char *)ibn->Name, fn)) continue;
            DWORD old;
            if (!VirtualProtect(&addrs->u1.Function, 4, PAGE_READWRITE, &old)) return false;
            *orig = (void *)(UINT_PTR)addrs->u1.Function;
            addrs->u1.Function = (DWORD)(UINT_PTR)hook;
            VirtualProtect(&addrs->u1.Function, 4, old, &old);
            return true;
        }
    }
    return false;
}

void InstanceInstall(const char *dir)
{
    // instance = the run folder's name (dir ends with '\')
    char t[MAX_PATH]; strncpy(t, dir, MAX_PATH - 1); t[MAX_PATH - 1] = 0;
    size_t n = strlen(t); if (n && t[n - 1] == '\\') t[n - 1] = 0;
    const char *b = strrchr(t, '\\');
    strncpy(g_inst, b ? b + 1 : t, sizeof g_inst - 1);
    _snprintf(g_appdata, MAX_PATH, "%sappdata", dir);
    char sub[MAX_PATH];
    CreateDirectoryA(g_appdata, 0);
    _snprintf(sub, MAX_PATH, "%s\\capcom", g_appdata); CreateDirectoryA(sub, 0);
    _snprintf(sub, MAX_PATH, "%s\\capcom\\lostplanet", g_appdata); CreateDirectoryA(sub, 0);
    HMODULE exe = GetModuleHandleA(0);
    bool a = PatchIat(exe, "KERNEL32.dll", "CreateMutexA", (void *)hkCreateMutexA, (void **)&oCreateMutexA);
    bool s = PatchIat(exe, "SHELL32.dll", "SHGetFolderPathA", (void *)hkSHGetFolderPathA, (void **)&oSHGetFolderPathA);
    RefLog("instance %s: mutex rename %s, save folder %s -> %s\\capcom\\lostplanet", g_inst, a ? "on" : "NOT PATCHED",
           s ? "redirected" : "NOT PATCHED", g_appdata);
}
