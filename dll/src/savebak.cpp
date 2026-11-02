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

void SaveBackupInstall() {
    wchar_t docs[MAX_PATH];
    if (FAILED(SHGetFolderPathW(nullptr, CSIDL_PERSONAL, nullptr, 0, docs))) return;
    std::wstring src = std::wstring(docs) + L"\\CAPCOM\\LOST PLANET 2";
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
