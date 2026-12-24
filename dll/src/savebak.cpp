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

// XliveSetup 2026-12-24: a test copy (game\LP2b..LP2z) must never open the player's own save or config.ini. It runs
// only with LPCNet.ini [Net] SaveRoot set AND an xlive.dll that knows SaveRoot (tag "LPCNET_FEATURES=...saveroot");
// otherwise it stops here, before the game starts (gamecopy\saveguard.py ensure sets both up).
static bool XliveKnowsSaveRoot() {
    HANDLE h = CreateFileW((g_gameDir + L"\\xlive.dll").c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD n = GetFileSize(h, nullptr), got = 0;
    std::string b(n < (8u << 20) ? n : 0, '\0');
    bool ok = !b.empty() && ReadFile(h, &b[0], (DWORD)b.size(), &got, nullptr) && got == b.size();
    CloseHandle(h);
    return ok && b.find("LPCNET_FEATURES=") != std::string::npos && b.find("saveroot;") != std::string::npos;
}
static void SaveGuard() {
    std::wstring dir = g_gameDir;
    size_t s = dir.find_last_of(L"\\/");
    std::wstring leaf = s == std::wstring::npos ? dir : dir.substr(s + 1);
    bool copy = leaf.size() == 4 && !_wcsnicmp(leaf.c_str(), L"LP2", 3) && iswalpha(leaf[3]);
    if (!copy) return;
    wchar_t v[MAX_PATH] = {};
    GetPrivateProfileStringW(L"Net", L"SaveRoot", L"", v, MAX_PATH, (g_gameDir + L"\\LPCNet.ini").c_str());
    const char* why = !v[0] ? "LPCNet.ini has no [Net] SaveRoot" : !XliveKnowsSaveRoot() ? "its xlive.dll is too old for SaveRoot" : nullptr;
    if (!why) { Log("savebak: test copy %ls: save and config.ini under SaveRoot=%ls", leaf.c_str(), v); return; }
    Log("FATAL: test copy %ls refuses to start: %s, so it would use the player's own save and config.ini in "
        "Documents. Fix: python work\\gamecopy\\saveguard.py ensure %ls", leaf.c_str(), why, leaf.c_str());
    TerminateProcess(GetCurrentProcess(), 0xC0000022);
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
