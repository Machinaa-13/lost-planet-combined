// File-use log (job 08 track B, Hearth). Records every file the game uses, once per (kind, path, stage), into
// <game folder>\files-used.csv. work\shell\build_manifest.py merges these files from all game copies into
// work\shell\manifest.csv, the list the shell's README and first-launch setup are built from (notes\shell.md).
//
// Switch: LPC.ini [Dev] FileUseLog=1 (default = [Dev] Enabled, i.e. on in dev setups, off in the shell friends get).
//
// What is recorded (column `kind`):
//   file      the exe opened a file for reading (files.cpp CreateFileA/W hooks; archives, loose files, movies, ...)
//   write     the exe opened/created a file for writing (config, saves)
//   find      FindFirstFileA pattern (folder scans)            } own import hooks here; only the exe's calls
//   probe     GetFileAttributesA (existence checks)            }
//   module    a DLL loaded from the game folder (listed at each flush)
//   res       a resource request to sResource::getResource 0x0049FE10 (class + path without extension; also cache hits)
//   redirect  the LP1 / lpc path a request was redirected to (lp1_redirect.cpp)
// `status`: ok / missing (file, write, probe), req (res, redirect, find), loaded (module).
// `stage`: lp1:s104 while an LP1 table is active in its scene scope ([LP1Test] Redirect / Warp), lp2:aArea_2_01 in an
// LP2 area, front for everything else (start-up, title, menus). `scene` = CurrentScene() at first use.
// Paths under the game folder are stored relative to it; paths outside it are kept absolute (the user profile folder
// is written as %USERPROFILE%).
//
// Cost: each call normalizes the path into a stack buffer and looks a 64-bit hash up in a set (shared lock). Only new
// entries allocate. Rows are appended to the CSV by a small thread: on an area change, every 20 s while there is
// something new, and at exit. The CSV is loaded at start, so each session only appends what is new (append-merge).
#include "../lpc.h"
#include "fileuse.h"
#include <psapi.h>
#include <cstdio>
#include <cstring>
#include <string>
#include <unordered_set>
#include <vector>

namespace {

bool g_on;
SRWLOCK g_lock = SRWLOCK_INIT;
std::unordered_set<uint64_t> g_seen;  // keys already in the CSV or pending
std::vector<std::string> g_pending;   // CSV rows not yet written
std::wstring g_csv;
char g_gameLower[MAX_PATH];           // game folder, lower case, '\' separators, no trailing '\'
size_t g_gameLen;
char g_profileLower[MAX_PATH];        // %USERPROFILE%, same form
size_t g_profileLen;
char g_session[32];                   // "2026-11-02 10:20"
std::vector<std::string> g_lp1Scenes;  // [LP1Test] RedirectScene, lower case (empty = every scene)

// ---- stage: cached, recomputed when the area changes or every 200 ms (Warp switches tables before the area reload)
SRWLOCK g_stageLock = SRWLOCK_INIT;
char g_stage[96] = "front";
char g_stageArea[64];
ULONGLONG g_stageTick;

uint64_t Fnv(uint64_t h, const char* s) {
    for (; *s; s++) { h ^= (unsigned char)*s; h *= 0x100000001B3ull; }
    return h;
}
uint64_t Fnv(uint64_t h, char c) { h ^= (unsigned char)c; return h * 0x100000001B3ull; }
constexpr uint64_t kFnvBasis = 0xCBF29CE484222325ull;

void LowerSlash(const char* in, char* out, size_t cap) {
    size_t n = 0;
    for (; *in && n + 1 < cap; in++) {
        char c = *in;
        if (c == '/') c = '\\';
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
        if (c == '\\' && n && out[n - 1] == '\\') continue;  // collapse "\\"
        out[n++] = c;
    }
    out[n] = 0;
}

bool IsLp1Scene(const char* areaLower) {
    if (g_lp1Scenes.empty()) return true;
    for (auto& s : g_lp1Scenes) if (s == areaLower) return true;
    return false;
}

void ComputeStage(const char* area, char* out, size_t cap) {
    char a[64];
    LowerSlash(area ? area : "", a, sizeof(a));
    std::string table = Lp1CurrentTable();  // "lpc\\redirect_env_full_s104.txt;lpc\\redirect_sound_s104.txt" or ""
    if (!table.empty() && IsLp1Scene(a)) {
        char t[512];
        LowerSlash(table.c_str(), t, sizeof(t));
        const char* p = t;
        while ((p = strstr(p, "_s")) != nullptr) {  // stage number: "_s104." / "_s104;" / "_s104_"
            if (p[2] >= '0' && p[2] <= '9') {
                int n = atoi(p + 2);
                snprintf(out, cap, "lp1:s%d", n);
                return;
            }
            p += 2;
        }
        const char* stem = strrchr(t, '\\');  // no stage number: the first table's file name
        std::string s = stem ? stem + 1 : t;
        s = s.substr(0, s.find(';'));
        snprintf(out, cap, "lp1:%s", s.c_str());
        return;
    }
    if (!_strnicmp(area ? area : "", "aArea_", 6)) snprintf(out, cap, "lp2:%s", area);
    else snprintf(out, cap, "front");
}

void StageNow(char* out, size_t cap) {
    const char* area = CurrentArea();
    ULONGLONG now = GetTickCount64();
    AcquireSRWLockShared(&g_stageLock);
    bool fresh = now - g_stageTick < 200 && !strncmp(area, g_stageArea, sizeof(g_stageArea));
    if (fresh) strncpy_s(out, cap, g_stage, _TRUNCATE);
    ReleaseSRWLockShared(&g_stageLock);
    if (fresh) return;
    char s[96];
    ComputeStage(area, s, sizeof(s));
    AcquireSRWLockExclusive(&g_stageLock);
    strncpy_s(g_stage, s, _TRUNCATE);
    strncpy_s(g_stageArea, area, _TRUNCATE);
    g_stageTick = now;
    ReleaseSRWLockExclusive(&g_stageLock);
    strncpy_s(out, cap, s, _TRUNCATE);
}

std::string CsvField(const char* s) {
    if (!strpbrk(s, ",\"\r\n")) return s;
    std::string r = "\"";
    for (; *s; s++) { if (*s == '"') r += '"'; r += *s; }
    return r + "\"";
}

// Key and row for one use. pathOut: the path as stored (relative to the game folder when under it).
void Record(const char* kind, const char* cls, const char* pathStored, const char* pathLower, const char* status) {
    char stage[96];
    StageNow(stage, sizeof(stage));
    uint64_t k = Fnv(Fnv(Fnv(Fnv(Fnv(Fnv(kFnvBasis, kind), '|'), cls), '|'), pathLower), '|');
    k = Fnv(k, stage);
    AcquireSRWLockShared(&g_lock);
    bool known = g_seen.count(k) != 0;
    ReleaseSRWLockShared(&g_lock);
    if (known) return;
    std::string row = std::string(kind) + "," + CsvField(pathStored) + "," + CsvField(cls) + "," + CsvField(stage) + "," +
                      CsvField(CurrentScene()) + "," + status + "," + g_session + "\r\n";
    AcquireSRWLockExclusive(&g_lock);
    if (g_seen.insert(k).second) g_pending.push_back(std::move(row));
    ReleaseSRWLockExclusive(&g_lock);
}

// Normalize a file path: under the game folder -> relative; %USERPROFILE% -> literal; '/' -> '\'.
// Returns false for devices and pipes. stored keeps the original case; lower is the dedupe form.
bool NormalizePath(const char* in, char* stored, char* lower, size_t cap) {
    if (!in || !*in) return false;
    if (!strncmp(in, "\\\\.\\", 4) || !strncmp(in, "\\\\?\\pipe", 8) || !_stricmp(in, "CONIN$") || !_stricmp(in, "CONOUT$")) return false;
    if (!strncmp(in, "\\\\?\\", 4)) in += 4;
    char full[MAX_PATH * 2];
    // relative paths are relative to the current directory, which is the game folder when started normally
    if (!(in[0] && in[1] == ':') && !(in[0] == '\\' && in[1] == '\\')) {
        if (!GetFullPathNameA(in, sizeof(full), full, nullptr)) strncpy_s(full, in, _TRUNCATE);
    } else {
        strncpy_s(full, in, _TRUNCATE);
    }
    char low[MAX_PATH * 2];
    LowerSlash(full, low, sizeof(low));
    // same transform on the original-case copy (slashes + collapsed "\\")
    char orig[MAX_PATH * 2];
    size_t n = 0;
    for (const char* p = full; *p && n + 1 < sizeof(orig); p++) {
        char c = *p == '/' ? '\\' : *p;
        if (c == '\\' && n && orig[n - 1] == '\\') continue;
        orig[n++] = c;
    }
    orig[n] = 0;
    size_t skip = 0;
    const char* prefix = "";
    if (g_gameLen && !strncmp(low, g_gameLower, g_gameLen) && low[g_gameLen] == '\\') skip = g_gameLen + 1;
    else if (g_profileLen && !strncmp(low, g_profileLower, g_profileLen) && low[g_profileLen] == '\\') { skip = g_profileLen; prefix = "%USERPROFILE%"; }
    snprintf(stored, cap, "%s%s", prefix, orig + skip);
    snprintf(lower, cap, "%s%s", prefix, low + skip);
    return true;
}

// ---- own import hooks (the exe's folder scans and existence checks)
using FindFirstFileA_t = HANDLE(WINAPI*)(LPCSTR, LPWIN32_FIND_DATAA);
using GetFileAttributesA_t = DWORD(WINAPI*)(LPCSTR);
FindFirstFileA_t oFindFirstFileA;
GetFileAttributesA_t oGetFileAttributesA;

void PathUse(const char* kind, const char* path, const char* status) {
    char stored[MAX_PATH * 2], lower[MAX_PATH * 2];
    if (NormalizePath(path, stored, lower, sizeof(stored))) Record(kind, "", stored, lower, status);
}

HANDLE WINAPI hkFindFirstFileA(LPCSTR name, LPWIN32_FIND_DATAA data) {
    HANDLE h = oFindFirstFileA(name, data);
    DWORD e = GetLastError();
    if (g_on && name) PathUse("find", name, h != INVALID_HANDLE_VALUE ? "ok" : "missing");
    SetLastError(e);
    return h;
}

DWORD WINAPI hkGetFileAttributesA(LPCSTR name) {
    DWORD a = oGetFileAttributesA(name);
    DWORD e = GetLastError();
    if (g_on && name) PathUse("probe", name, a != INVALID_FILE_ATTRIBUTES ? "ok" : "missing");
    SetLastError(e);
    return a;
}

// DLLs loaded from the game folder (dinput8, xlive, xlive_dummy, steam_api, ...)
void RecordModules() {
    HMODULE mods[512];
    DWORD need = 0;
    if (!K32EnumProcessModules(GetCurrentProcess(), mods, sizeof(mods), &need)) return;
    for (DWORD i = 0; i < need / sizeof(HMODULE) && i < 512; i++) {
        char p[MAX_PATH];
        if (!GetModuleFileNameA(mods[i], p, MAX_PATH)) continue;
        char low[MAX_PATH];
        LowerSlash(p, low, sizeof(low));
        if (g_gameLen && !strncmp(low, g_gameLower, g_gameLen) && low[g_gameLen] == '\\') PathUse("module", p, "loaded");
    }
}

// Append pending rows to files-used.csv. tryOnly: at exit (another thread may have been killed holding the lock).
void Flush(bool tryOnly) {
    std::vector<std::string> rows;
    if (tryOnly) {
        if (!TryAcquireSRWLockExclusive(&g_lock)) return;
    } else {
        AcquireSRWLockExclusive(&g_lock);
    }
    rows.swap(g_pending);
    ReleaseSRWLockExclusive(&g_lock);
    if (rows.empty()) return;
    HANDLE h = CreateFileW(g_csv.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD w;
    LARGE_INTEGER size{};
    if (GetFileSizeEx(h, &size) && size.QuadPart == 0) {
        const char* head = "kind,path,class,stage,scene,status,first_seen\r\n";
        WriteFile(h, head, (DWORD)strlen(head), &w, nullptr);
    }
    std::string all;
    for (auto& r : rows) all += r;
    WriteFile(h, all.data(), (DWORD)all.size(), &w, nullptr);
    CloseHandle(h);
}

DWORD WINAPI FlushThread(void*) {
    char lastArea[64] = "";
    ULONGLONG lastFlush = GetTickCount64();
    for (;;) {
        Sleep(1000);
        const char* area = CurrentArea();
        bool areaChanged = strncmp(area, lastArea, sizeof(lastArea)) != 0;
        ULONGLONG now = GetTickCount64();
        if (areaChanged || now - lastFlush >= 20000) {
            if (areaChanged) strncpy_s(lastArea, area, _TRUNCATE);
            RecordModules();
            Flush(false);
            lastFlush = now;
        }
    }
}

// Read the keys already in files-used.csv, so this session only appends new rows.
std::vector<std::string> SplitCsv(const std::string& line) {
    std::vector<std::string> f;
    std::string cur;
    bool q = false;
    for (size_t i = 0; i < line.size(); i++) {
        char c = line[i];
        if (q) {
            if (c == '"' && i + 1 < line.size() && line[i + 1] == '"') { cur += '"'; i++; }
            else if (c == '"') q = false;
            else cur += c;
        } else if (c == '"') q = true;
        else if (c == ',') { f.push_back(cur); cur.clear(); }
        else cur += c;
    }
    f.push_back(cur);
    return f;
}

size_t LoadExisting() {
    FILE* f = _wfopen(g_csv.c_str(), L"rb");
    if (!f) return 0;
    char line[2048];
    size_t n = 0;
    while (fgets(line, sizeof(line), f)) {
        std::string s(line);
        while (!s.empty() && (s.back() == '\r' || s.back() == '\n')) s.pop_back();
        auto c = SplitCsv(s);
        if (c.size() < 4 || c[0] == "kind") continue;
        char low[MAX_PATH * 2];
        LowerSlash(c[1].c_str(), low, sizeof(low));
        uint64_t k = Fnv(Fnv(Fnv(Fnv(Fnv(Fnv(kFnvBasis, c[0].c_str()), '|'), c[2].c_str()), '|'), low), '|');
        g_seen.insert(Fnv(k, c[3].c_str()));
        n++;
    }
    fclose(f);
    return n;
}

struct ExitFlush {
    ~ExitFlush() { if (g_on) Flush(true); }  // DLL detach (static destructors run at process exit); modules are listed by the thread
} g_exitFlush;

}  // namespace

bool FileUseOn() { return g_on; }

void FileUseOpen(const char* path, bool write, bool ok) {
    if (!g_on) return;
    PathUse(write ? "write" : "file", path, ok ? "ok" : "missing");
}

void FileUseResource(const char* cls, const char* path, bool redirect) {
    if (!g_on || !path || !*path) return;
    char stored[MAX_PATH * 2], lower[MAX_PATH * 2];
    strncpy_s(stored, path, _TRUNCATE);
    for (char* p = stored; *p; p++) if (*p == '/') *p = '\\';
    LowerSlash(path, lower, sizeof(lower));
    Record(redirect ? "redirect" : "res", cls ? cls : "?", stored, lower, "req");
}

void FileUseInstall() {
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    int dev = GetPrivateProfileIntW(L"Dev", L"Enabled", 0, ini.c_str());
    g_on = GetPrivateProfileIntW(L"Dev", L"FileUseLog", dev, ini.c_str()) != 0;
    if (!g_on) { Log("fileuse: off ([Dev] FileUseLog=0)"); return; }
    char game[MAX_PATH];
    WideCharToMultiByte(CP_ACP, 0, g_gameDir.c_str(), -1, game, sizeof(game), nullptr, nullptr);
    LowerSlash(game, g_gameLower, sizeof(g_gameLower));
    g_gameLen = strlen(g_gameLower);
    while (g_gameLen && g_gameLower[g_gameLen - 1] == '\\') g_gameLower[--g_gameLen] = 0;
    char prof[MAX_PATH];
    if (GetEnvironmentVariableA("USERPROFILE", prof, MAX_PATH)) {
        LowerSlash(prof, g_profileLower, sizeof(g_profileLower));
        g_profileLen = strlen(g_profileLower);
    }
    wchar_t scope[1024] = {};
    GetPrivateProfileStringW(L"LP1Test", L"RedirectScene", L"", scope, 1024, ini.c_str());
    char sc[1024];
    WideCharToMultiByte(CP_ACP, 0, scope, -1, sc, sizeof(sc), nullptr, nullptr);
    for (char* tok = strtok(sc, ","); tok; tok = strtok(nullptr, ",")) {
        while (*tok == ' ') tok++;
        char low[64];
        LowerSlash(tok, low, sizeof(low));
        size_t n = strlen(low);
        while (n && low[n - 1] == ' ') low[--n] = 0;
        if (n) g_lp1Scenes.push_back(low);
    }
    SYSTEMTIME st;
    GetLocalTime(&st);
    snprintf(g_session, sizeof(g_session), "%04d-%02d-%02d %02d:%02d", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute);
    g_csv = g_gameDir + L"\\files-used.csv";
    size_t known = LoadExisting();
    HMODULE exe = GetModuleHandleW(nullptr);
    HookIat(exe, "KERNEL32.dll", "FindFirstFileA", (void*)hkFindFirstFileA, (void**)&oFindFirstFileA);
    HookIat(exe, "KERNEL32.dll", "GetFileAttributesA", (void*)hkGetFileAttributesA, (void**)&oGetFileAttributesA);
    CloseHandle(CreateThread(nullptr, 0, FlushThread, nullptr, 0, nullptr));
    Log("fileuse: on, %zu entries already in files-used.csv", known);
}
