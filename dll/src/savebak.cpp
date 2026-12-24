// Rolling save backups (V1 list; lead 2026-11-02). At start, before the game reads or writes anything, copy
// Documents\CAPCOM\LOST PLANET 2\ (Player1\*.Lostplanet2Save-capcom, config.ini) to
// <game>\save-backups\<yyyymmdd-hhmmss>\ and keep the newest [General] SaveBackups (default 10). Read-only on the save.
// Skipped when the newest backup is byte-identical (no game ran in between that saved).
#include "lpc.h"
#include <shlobj.h>
#include <algorithm>
#include <string>
#include <vector>

static bool SameFile(const std::wstring& a, const std::wstring& b) {
    HANDLE ha = CreateFileW(a.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    HANDLE hb = CreateFileW(b.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    bool same = ha != INVALID_HANDLE_VALUE && hb != INVALID_HANDLE_VALUE && GetFileSize(ha, nullptr) == GetFileSize(hb, nullptr);
    if (same) {
        char x[4096], y[4096];
        DWORD nx = 0, ny = 0;
        while (same && ReadFile(ha, x, sizeof(x), &nx, nullptr) && ReadFile(hb, y, sizeof(y), &ny, nullptr) && nx)
            same = nx == ny && !memcmp(x, y, nx);
    }
    if (ha != INVALID_HANDLE_VALUE) CloseHandle(ha);
    if (hb != INVALID_HANDLE_VALUE) CloseHandle(hb);
    return same;
}

static std::vector<std::wstring> Files(const std::wstring& dir) {  // relative paths, one level of subfolders
    std::vector<std::wstring> out;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return out;
    do {
        std::wstring n = fd.cFileName;
        if (n == L"." || n == L"..") continue;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            WIN32_FIND_DATAW f2;
            HANDLE h2 = FindFirstFileW((dir + L"\\" + n + L"\\*").c_str(), &f2);
            if (h2 == INVALID_HANDLE_VALUE) continue;
            do if (!(f2.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) out.push_back(n + L"\\" + f2.cFileName);
            while (FindNextFileW(h2, &f2));
            FindClose(h2);
        } else {
            out.push_back(n);
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return out;
}

// XliveSetup 2026-12-24: LPCNet.ini [Net] SaveRoot (our xlive.dll) moves the game's Documents folder (test copies:
// their own save and config.ini); back up that one. Read from the file: xlive's DllMain may run after ours.
std::wstring SaveRootDir() {
    extern std::wstring SaveGuardRoot();
    if (!SaveGuardRoot().empty()) return SaveGuardRoot();
    wchar_t v[MAX_PATH] = {};
    GetPrivateProfileStringW(L"Net", L"SaveRoot", L"", v, MAX_PATH, (g_gameDir + L"\\LPCNet.ini").c_str());
    std::wstring s = v;
    size_t c = s.find(L';');
    if (c != std::wstring::npos) s = s.substr(0, c);
    while (!s.empty() && (s.back() == L' ' || s.back() == L'\t' || s.back() == L'\\' || s.back() == L'/')) s.pop_back();
    if (!s.empty() && (s.size() < 2 || s[1] != L':')) s = g_gameDir + L"\\" + s;
    if (!s.empty()) return s;
    wchar_t docs[MAX_PATH];
    if (FAILED(SHGetFolderPathW(nullptr, CSIDL_PERSONAL, nullptr, 0, docs))) return L"";
    return docs;
}

// XliveSetup 2026-12-24: a test copy (game\LP2b..LP2z next to game\LP2) must never open the player's own save or
// config.ini (Documents\CAPCOM\LOST PLANET 2: the copies wrote Chris's save 11-06..12-23). Our DLL isolates it by
// itself, whatever xlive.dll the copy has: the exe's SHGetFolderPathA(CSIDL_PERSONAL) answers the copy's own folder
// (LPCNet.ini [Net] SaveRoot, default <copy>\lpc-docs), seeded once from a copy of Player1's save + config.ini.
// Chris's game\LP2 and any player's folder (any name: friends) are never touched: a copy is a folder named LP2b..LP2z
// whose sibling LP2\LP2DX11.exe exists (our game\ layout). If the redirect can't be installed, the copy stops.
static std::wstring g_copyRoot;   // set in a test copy: its own "Documents"
typedef HRESULT(WINAPI* SHGetFolderPathA_t)(HWND, int, HANDLE, DWORD, LPSTR);
static SHGetFolderPathA_t oSHGetFolderPathA;
static HRESULT WINAPI hkSHGetFolderPathA(HWND w, int csidl, HANDLE tok, DWORD flags, LPSTR path) {
    if ((csidl & 0xFF) == 0x05 && path && !g_copyRoot.empty()) {   // CSIDL_PERSONAL (+ CSIDL_FLAG_CREATE)
        CreateDirectoryW(g_copyRoot.c_str(), nullptr);
        if (WideCharToMultiByte(CP_ACP, 0, g_copyRoot.c_str(), -1, path, MAX_PATH, nullptr, nullptr) > 0) return S_OK;
    }
    return oSHGetFolderPathA(w, csidl, tok, flags, path);
}

std::wstring SaveGuardRoot() { return g_copyRoot; }

static bool Exists(const std::wstring& p) { return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES; }

bool IsTestCopyDir(const std::wstring& dir) {
    std::wstring d = dir;
    while (!d.empty() && (d.back() == L'\\' || d.back() == L'/')) d.pop_back();
    size_t s = d.find_last_of(L"\\/");
    if (s == std::wstring::npos) return false;
    std::wstring leaf = d.substr(s + 1), parent = d.substr(0, s);
    bool name = leaf.size() == 4 && !_wcsnicmp(leaf.c_str(), L"LP2", 3) && towlower(leaf[3]) >= L'b' && towlower(leaf[3]) <= L'z';
    return name && Exists(parent + L"\\LP2\\LP2DX11.exe");
}

static std::wstring IniNet(const wchar_t* key) {
    wchar_t v[MAX_PATH] = {};
    GetPrivateProfileStringW(L"Net", key, L"", v, MAX_PATH, (g_gameDir + L"\\LPCNet.ini").c_str());
    std::wstring s = v;
    size_t c = s.find(L';');
    if (c != std::wstring::npos) s = s.substr(0, c);
    while (!s.empty() && (s.back() == L' ' || s.back() == L'\t' || s.back() == L'\\' || s.back() == L'/')) s.pop_back();
    return s;
}

static void MakeDirs(const std::wstring& p) {
    for (size_t i = 3; i <= p.size(); i++)
        if (i == p.size() || p[i] == L'\\') CreateDirectoryW(p.substr(0, i).c_str(), nullptr);
}

static void SaveGuard() {
    if (GetPrivateProfileIntW(L"Dev", L"SaveGuardSelfTest", 0, (g_gameDir + L"\\LPC.ini").c_str())) {
        std::wstring up = g_gameDir.substr(0, g_gameDir.find_last_of(L"\\/"));
        const std::wstring cases[] = {up + L"\\LP2", up + L"\\LP2b", up + L"\\LP2a", L"C:\\Games\\Lost Planet 2",
                                      L"C:\\Friend\\LP2b", L"D:\\Steam\\steamapps\\common\\Lost Planet 2", g_gameDir};
        for (auto& c : cases) Log("savebak: selftest: %ls -> %s", c.c_str(), IsTestCopyDir(c) ? "TEST COPY (own save folder)" : "player's game (untouched)");
    }
    if (!IsTestCopyDir(g_gameDir)) return;
    std::wstring root = IniNet(L"SaveRoot");
    if (root.empty()) root = L"lpc-docs";
    if (root.size() < 2 || root[1] != L':') root = g_gameDir + L"\\" + root;
    wchar_t docs[MAX_PATH] = {};
    SHGetFolderPathW(nullptr, CSIDL_PERSONAL, nullptr, 0, docs);
    std::wstring mine = std::wstring(docs) + L"\\CAPCOM\\LOST PLANET 2", saves = root + L"\\CAPCOM\\LOST PLANET 2";
    if (!_wcsnicmp(root.c_str(), docs, wcslen(docs)) || !docs[0]) {
        Log("FATAL: test copy refuses to start: its save folder %ls would be inside the player's Documents", root.c_str());
        TerminateProcess(GetCurrentProcess(), 0xC0000022);
    }
    // seed once (read only on the player's files): the profile names the game may use here
    std::wstring prof = IniNet(L"ProfileName");
    std::wstring names[] = {L"Player1", prof};
    int seeded = 0;
    for (auto& n : names) {
        if (n.empty()) continue;
        std::wstring dst = saves + L"\\" + n + L"\\Lostplanet2.Lostplanet2Save-capcom";
        if (Exists(dst) || !Exists(mine + L"\\Player1\\Lostplanet2.Lostplanet2Save-capcom")) continue;
        MakeDirs(saves + L"\\" + n);
        seeded += CopyFileW((mine + L"\\Player1\\Lostplanet2.Lostplanet2Save-capcom").c_str(), dst.c_str(), TRUE) != 0;
    }
    if (!Exists(saves + L"\\config.ini") && Exists(mine + L"\\config.ini")) {
        MakeDirs(saves);
        seeded += CopyFileW((mine + L"\\config.ini").c_str(), (saves + L"\\config.ini").c_str(), TRUE) != 0;
    }
    g_copyRoot = root;
    if (!HookIat(GetModuleHandleW(nullptr), "SHELL32.dll", "SHGetFolderPathA", (void*)hkSHGetFolderPathA, (void**)&oSHGetFolderPathA)) {
        Log("FATAL: test copy refuses to start: the exe's SHGetFolderPathA import wasn't found, so it would use the "
            "player's own save and config.ini in Documents");
        TerminateProcess(GetCurrentProcess(), 0xC0000022);
    }
    Log("savebak: test copy: its own save and config.ini under %ls%s", root.c_str(),
        seeded ? " (seeded from a copy of the player's)" : "");
}

void SaveBackupInstall() {
    SaveGuard();
    std::wstring docs = SaveRootDir();
    if (docs.empty()) return;
    std::wstring src = docs + L"\\CAPCOM\\LOST PLANET 2";
    std::vector<std::wstring> files = Files(src);
    if (files.empty()) { Log("savebak: no save folder yet (%ls)", src.c_str()); return; }
    int keep = GetPrivateProfileIntW(L"General", L"SaveBackups", 10, (g_gameDir + L"\\LPC.ini").c_str());
    if (keep <= 0) return;
    std::wstring root = g_gameDir + L"\\save-backups";
    CreateDirectoryW(root.c_str(), nullptr);
    std::vector<std::wstring> old;  // existing backups, oldest first (names sort by time)
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((root + L"\\2*").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) old.push_back(fd.cFileName); while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    std::sort(old.begin(), old.end());
    if (!old.empty()) {  // unchanged since the newest backup: nothing to do
        bool same = true;
        for (auto& f : files) same = same && SameFile(src + L"\\" + f, root + L"\\" + old.back() + L"\\" + f);
        if (same) { Log("savebak: save unchanged since %ls", old.back().c_str()); return; }
    }
    SYSTEMTIME t;
    GetLocalTime(&t);
    wchar_t name[32];
    swprintf_s(name, L"%04d%02d%02d-%02d%02d%02d", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    std::wstring dst = root + L"\\" + name;
    CreateDirectoryW(dst.c_str(), nullptr);
    int copied = 0;
    for (auto& f : files) {
        size_t slash = f.find(L'\\');
        if (slash != std::wstring::npos) CreateDirectoryW((dst + L"\\" + f.substr(0, slash)).c_str(), nullptr);
        if (CopyFileW((src + L"\\" + f).c_str(), (dst + L"\\" + f).c_str(), FALSE)) copied++;
    }
    Log("savebak: %d file(s) backed up to save-backups\\%ls", copied, name);
    old.push_back(name);
    while ((int)old.size() > keep) {  // drop the oldest
        std::wstring d = root + L"\\" + old.front();
        for (auto& f : Files(d)) DeleteFileW((d + L"\\" + f).c_str());
        WIN32_FIND_DATAW s;
        HANDLE hs = FindFirstFileW((d + L"\\*").c_str(), &s);
        if (hs != INVALID_HANDLE_VALUE) {
            do if ((s.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && wcscmp(s.cFileName, L".") && wcscmp(s.cFileName, L".."))
                RemoveDirectoryW((d + L"\\" + s.cFileName).c_str());
            while (FindNextFileW(hs, &s));
            FindClose(hs);
        }
        RemoveDirectoryW(d.c_str());
        old.erase(old.begin());
    }
}
