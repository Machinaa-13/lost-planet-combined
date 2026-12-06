// LostPlanetCombined.exe: the shell (job 08 track B, phase 1). Starts our game copy with our DLLs, after checking that
// everything the game needs is there. If something is missing it shows one window that names exactly what is missing
// and how to fix it, instead of letting the game crash. Notes: notes\shell.md.
//
// Settings: LostPlanetCombined.ini next to this exe
//   [Shell]
//   GameDir=..\..\game\LP2   ; the game folder (relative to this exe, or a full path)
//   LP1=1                    ; 1 = Lost Planet 1 content (nativePC\lpc) is wanted and checked
//   Args=                    ; extra command-line arguments for LP2DX11.exe
// Command line: --game <folder>   use this game folder instead of GameDir
//               --check           check only: print the report to the console (or LostPlanetCombined.log), exit code =
//                                 number of problems, never starts the game
// Optional required.txt next to this exe (written by build_manifest.py from the file-use manifest) lists the folders
// and files to check; without it a built-in list is used. Lines: "dir <path>" / "file <path>", prefixed with "lp1 "
// when only needed for LP1 content, '#' comments. Paths are relative to the game folder.
//
// Only system DLLs (kernel32, user32, gdi32, shell32, advapi32); no installer, no runtime.
#define WIN32_LEAN_AND_MEAN
#define UNICODE
#define _UNICODE
#include <windows.h>
#include <shellapi.h>
#include <tlhelp32.h>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include <string>
#include <vector>

namespace {

constexpr DWORD kTimestamp = 0x4C57AB89;    // LP2DX11.exe built 2010-08-03 (the Steam exe has the same timestamp)
constexpr DWORD kSizeUnwrapped = 0x01623000;  // SizeOfImage after Steamless (no .bind section)
constexpr DWORD kSizeSteam = 0x01651000;      // SizeOfImage of the Steam exe (SteamStub .bind section still there)

struct Problem {
    std::wstring what, fix;
    bool blocking = true;
};

std::wstring g_exeDir, g_iniPath, g_gameDir, g_args, g_logText;
bool g_lp1 = true;
std::vector<Problem> g_problems;

void Add(const std::wstring& what, const std::wstring& fix, bool blocking = true) { g_problems.push_back({what, fix, blocking}); }

std::wstring Dir(const std::wstring& p) { return p.substr(0, p.find_last_of(L"\\/")); }
bool Exists(const std::wstring& p) { return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES; }
bool IsDir(const std::wstring& p) {
    DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}
std::wstring Full(const std::wstring& p) {
    wchar_t buf[MAX_PATH * 2];
    DWORD n = GetFullPathNameW(p.c_str(), MAX_PATH * 2, buf, nullptr);
    std::wstring s = n ? buf : p;
    while (s.size() > 3 && (s.back() == L'\\' || s.back() == L'/')) s.pop_back();
    return s;
}
std::wstring Ini(const wchar_t* sec, const wchar_t* key, const wchar_t* def, const std::wstring& file) {
    wchar_t buf[2048];
    GetPrivateProfileStringW(sec, key, def, buf, 2048, file.c_str());
    return buf;
}
std::wstring Lower(std::wstring s) {
    for (auto& c : s) c = (wchar_t)towlower(c);
    return s;
}

// Does the file contain this ASCII marker? (Tells our DLLs from someone else's with the same name.)
bool FileHas(const std::wstring& path, const char* marker) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                           OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    std::vector<char> buf(1 << 20);
    size_t m = strlen(marker), keep = 0;
    bool found = false;
    DWORD got = 0;
    while (!found && ReadFile(h, buf.data() + keep, (DWORD)(buf.size() - keep), &got, nullptr) && got) {
        size_t n = keep + got;
        for (size_t i = 0; i + m <= n && !found; i++) found = !memcmp(buf.data() + i, marker, m);
        keep = n >= m ? m - 1 : n;
        memmove(buf.data(), buf.data() + n - keep, keep);
    }
    CloseHandle(h);
    return found;
}

// ---------------------------------------------------------------------------------------------------- the checks
void CheckExe() {
    std::wstring exe = g_gameDir + L"\\LP2DX11.exe";
    if (!Exists(exe)) {
        Add(L"LP2DX11.exe is not in the game folder.",
            L"Copy your whole Lost Planet 2 folder there (see README-friends.md), then unwrap LP2DX11.exe with Steamless.");
        return;
    }
    HANDLE h = CreateFileW(exe.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    BYTE hdr[4096] = {};
    DWORD got = 0;
    if (h != INVALID_HANDLE_VALUE) { ReadFile(h, hdr, sizeof(hdr), &got, nullptr); CloseHandle(h); }
    DWORD pe = got >= 0x40 ? *(DWORD*)(hdr + 0x3C) : 0;
    if (pe == 0 || pe + 0x100 > got || memcmp(hdr + pe, "PE\0\0", 4)) {
        Add(L"LP2DX11.exe can't be read or is not a program.", L"Copy LP2DX11.exe again from your Lost Planet 2 folder.");
        return;
    }
    DWORD ts = *(DWORD*)(hdr + pe + 8), size = *(DWORD*)(hdr + pe + 0x50);
    WORD machine = *(WORD*)(hdr + pe + 4);
    wchar_t msg[512];
    if (machine != IMAGE_FILE_MACHINE_I386 || ts != kTimestamp) {
        swprintf_s(msg, L"LP2DX11.exe is a different version of Lost Planet 2 (build stamp 0x%08lX, we need 0x%08lX, "
                        L"the Steam version from 2010-08-03).", ts, kTimestamp);
        Add(msg, L"Use the Steam version of Lost Planet 2 (DX11 exe). Other versions (retail disc, other stores, "
                 L"cracked or patched exes) are not supported yet.");
    } else if (size == kSizeSteam) {
        swprintf_s(msg, L"LP2DX11.exe is still the original Steam exe (build stamp 0x%08lX is right, but it still has "
                        L"Steam's copy protection wrapper; size in memory 0x%08lX, unwrapped is 0x%08lX).", ts, size, kSizeUnwrapped);
        Add(msg, L"Unwrap it once with Steamless (tools\\Steamless): drop LP2DX11.exe on Steamless, then rename "
                 L"LP2DX11.exe to LP2DX11.original.exe and LP2DX11.exe.unpacked.exe to LP2DX11.exe.");
    } else if (size != kSizeUnwrapped) {
        swprintf_s(msg, L"LP2DX11.exe has the right build stamp but an unexpected size in memory (0x%08lX, expected "
                        L"0x%08lX). It may have been patched by another tool.", size, kSizeUnwrapped);
        Add(msg, L"Copy the original LP2DX11.exe from your Lost Planet 2 folder again and unwrap it with Steamless.");
    }
}

void CheckOurFiles() {
    struct F { const wchar_t* name; const char* marker; const wchar_t* fix; bool blocking; };
    const F files[] = {
        {L"dinput8.dll", "Lost Planet Combined", L"It comes with Lost Planet Combined: copy dinput8.dll from the shell's files "
                                                 L"(dev PC: powershell work\\gamecopy\\install_build.ps1 -Build <build> -Copy <copy>).", true},
        {L"LPC.sym", nullptr, L"It comes with dinput8.dll (function names for crash reports; dev PC: work\\dll\\install.bat).", false},
        {L"xlive.dll", "LPC xlive.dll", L"It comes with Lost Planet Combined (our network layer; dev PC: work\\xlive\\install.bat).", true},
        // Kit 2026-12-04: no xlive_dummy.dll check any more: our xlive.dll answers offline by itself without it
    };
    for (auto& f : files) {
        std::wstring p = g_gameDir + L"\\" + f.name;
        if (!Exists(p)) {
            Add(std::wstring(f.name) + L" is missing from the game folder.", f.fix, f.blocking);
        } else if (f.marker && !FileHas(p, f.marker)) {
            Add(std::wstring(f.name) + L" in the game folder is not ours (another mod or the original file).",
                std::wstring(L"Move it somewhere safe, then put ours in its place. ") + f.fix);
        }
    }
    // Settings files: our DLLs write them with defaults when missing, so missing is fine.
    if (!Exists(g_gameDir + L"\\LPC.ini")) Add(L"LPC.ini is not there yet.", L"Nothing to do: it is created with default settings at the first start.", false);
    std::wstring net = g_gameDir + L"\\LPCNet.ini";
    if (!Lower(Ini(L"Net", L"Backend", L"Dummy", net)).compare(0, 5, L"steam") && !Exists(g_gameDir + L"\\steam_api.dll"))
        Add(L"steam_api.dll is missing, and LPCNet.ini says Backend=Steam.",
            L"Copy steam_api.dll from the shell's files (dev PC: work\\xlive\\install.bat), or set Backend=Dummy in LPCNet.ini.");
}

// DirectX 9/10 runtime pieces LP2DX11.exe imports that a fresh Windows doesn't have, and Windows Media (N editions).
void CheckSystem() {
    struct D { const wchar_t* dll; const wchar_t* fix; };
    std::wstring dx = L"Install the DirectX June 2010 runtime: run DXSETUP.exe in the game folder's directx_Jun2010 folder "
                      L"(it comes with Lost Planet 2), or Microsoft's \"DirectX End-User Runtimes (June 2010)\".";
    const D dlls[] = {
        {L"D3DCompiler_42.dll", nullptr}, {L"XINPUT1_3.dll", nullptr},
        {L"WMVCore.dll", L"Windows N/KN edition: install the Media Feature Pack (Settings > Apps > Optional features)."},
    };
    for (auto& d : dlls) {
        HMODULE m = LoadLibraryExW(d.dll, nullptr, LOAD_LIBRARY_AS_DATAFILE);  // this exe is 32-bit like the game: finds SysWOW64's
        if (m) { FreeLibrary(m); continue; }
        Add(std::wstring(d.dll) + L" is not installed on this PC (the game needs it to start).", d.fix ? d.fix : dx);
    }
}

// Required folders/files: required.txt next to this exe (from the manifest), else the built-in list.
struct Need { bool dir, lp1; std::wstring path; };
std::vector<Need> RequiredList() {
    std::vector<Need> list;
    FILE* f = _wfopen((g_exeDir + L"\\required.txt").c_str(), L"rt, ccs=UTF-8");
    if (f) {
        wchar_t line[1024];
        while (fgetws(line, 1024, f)) {
            std::wstring s(line);
            while (!s.empty() && (s.back() == L'\n' || s.back() == L'\r' || s.back() == L' ')) s.pop_back();
            if (s.empty() || s[0] == L'#') continue;
            Need n{false, false, L""};
            if (!s.compare(0, 4, L"lp1 ")) { n.lp1 = true; s = s.substr(4); }
            if (!s.compare(0, 4, L"dir ")) { n.dir = true; n.path = s.substr(4); }
            else if (!s.compare(0, 5, L"file ")) n.path = s.substr(5);
            else continue;
            list.push_back(n);
        }
        fclose(f);
        if (!list.empty()) return list;
    }
    // built-in (2026-11-02 first sample; build_manifest.py writes the real list into required.txt)
    for (const wchar_t* d : {L"nativePC", L"nativePC\\arcXmlTmpPC", L"nativePC\\arcLp2Xml", L"nativePC\\effect", L"nativePC\\etc",
                             L"nativePC\\flash", L"nativePC\\KazShader11", L"nativePC\\Model", L"nativePC\\movie",
                             L"nativePC\\sound", L"nativePC\\system"})
        list.push_back({true, false, d});
    list.push_back({false, true, L"nativePC\\lpc\\stages.txt"});
    return list;
}

void CheckFolders() {
    if (!IsDir(g_gameDir + L"\\nativePC")) {
        Add(L"The game's data folder nativePC is missing.",
            L"Copy the whole nativePC folder from your Lost Planet 2 folder into the game folder (copy, don't move).");
        return;
    }
    std::vector<std::wstring> lp2Missing, lp1Missing;
    for (auto& n : RequiredList()) {
        if (n.lp1 && !g_lp1) continue;
        std::wstring p = g_gameDir + L"\\" + n.path;
        if (n.dir ? IsDir(p) : Exists(p)) continue;
        (n.lp1 ? lp1Missing : lp2Missing).push_back(n.path);
    }
    auto join = [](const std::vector<std::wstring>& v) {
        std::wstring s;
        for (size_t i = 0; i < v.size() && i < 12; i++) s += L"\r\n      " + v[i];
        if (v.size() > 12) s += L"\r\n      ... and " + std::to_wstring(v.size() - 12) + L" more";
        return s;
    };
    if (!lp2Missing.empty())
        Add(L"Lost Planet 2 files are missing (" + std::to_wstring(lp2Missing.size()) + L"):" + join(lp2Missing),
            L"Copy the whole nativePC folder from your Lost Planet 2 folder again (Steam: right-click Lost Planet 2 > "
            L"Manage > Browse local files) and let it merge into the game folder's nativePC.");
    if (!lp1Missing.empty())
        Add(L"Lost Planet 1 content is missing (" + std::to_wstring(lp1Missing.size()) + L"):" + join(lp1Missing),
            L"This part is made from your own Lost Planet: Extreme Condition files by the first-launch setup, which isn't "
            L"in this version yet (dev PC: the converters in work\\lp1-port write nativePC\\lpc). To play only Lost Planet 2 "
            L"for now, set LP1=0 in LostPlanetCombined.ini.");
    // the LP1 stage list names its tables: check them too (a half-converted lpc folder)
    if (g_lp1 && lp1Missing.empty()) {
        // Kit 2026-12-04: the kit's setup lets people play while the LP1 build goes on; build_all keeps
        // nativePC\lpc\ready.txt ("# building" / "# done", then one sNNN per finished stage). Stages not listed there
        // yet are skipped here (the game greys them out); no ready.txt = check every row, as before.
        std::vector<int> ready;
        bool haveReady = false, building = false;
        if (FILE* r = _wfopen((g_gameDir + L"\\nativePC\\lpc\\ready.txt").c_str(), L"rb")) {
            haveReady = true;
            char l[256];
            while (fgets(l, sizeof(l), r)) {
                if (l[0] == '#') { if (strstr(l, "building")) building = true; continue; }
                if ((l[0] == 's' || l[0] == 'S') && isdigit((unsigned char)l[1])) ready.push_back(atoi(l + 1));
            }
            fclose(r);
        }
        auto stageOf = [](const char* s) {  // "(s104)" in the label, else "_s104" in a table name
            const char* p = strstr(s, "(s");
            if (p && isdigit((unsigned char)p[2])) return atoi(p + 2);
            for (p = strstr(s, "_s"); p; p = strstr(p + 1, "_s"))
                if (isdigit((unsigned char)p[2])) return atoi(p + 2);
            return 0;
        };
        FILE* f = _wfopen((g_gameDir + L"\\nativePC\\lpc\\stages.txt").c_str(), L"rb");
        std::vector<std::wstring> tables;
        int waiting = 0;
        if (f) {
            char line[2048];
            while (fgets(line, sizeof(line), f)) {
                char* tab = strchr(line, '\t');
                if (!tab) continue;
                if (haveReady) {
                    int st = stageOf(line);
                    bool ok = st == 0;
                    for (int x : ready) if (x == st) ok = true;
                    if (!ok) { waiting++; continue; }
                }
                char* end = strchr(tab + 1, '\t');
                std::string set(tab + 1, end ? end : tab + 1 + strlen(tab + 1));
                for (size_t a = 0, b; a < set.size(); a = b + 1) {
                    b = set.find(';', a);
                    if (b == std::string::npos) b = set.size();
                    std::string t = set.substr(a, b - a);
                    while (!t.empty() && strchr(" \r\n", t.back())) t.pop_back();
                    if (t.empty()) continue;
                    std::wstring wt(t.begin(), t.end());
                    if (!Exists(g_gameDir + L"\\nativePC\\" + wt)) tables.push_back(L"nativePC\\" + wt);
                }
            }
            fclose(f);
        }
        if (!tables.empty())
            Add(L"Some Lost Planet 1 stages are only half set up (" + std::to_wstring(tables.size()) + L" tables missing):" + join(tables),
                L"Those stages won't load; the others work. Dev PC: run the stage converters in work\\lp1-port again.", false);
        if (waiting && building)
            Add(L"Setup is still converting " + std::to_wstring(waiting) + L" Lost Planet 1 stage(s).",
                L"Nothing to do: they become playable by themselves when setup's window says it is done (or run Setup.bat "
                L"again to finish).", false);
        else if (waiting)
            Add(L"" + std::to_wstring(waiting) + L" Lost Planet 1 stage(s) weren't converted.",
                L"Run Setup.bat again: it builds only what is missing (its setup.log names what failed).", false);
    }
}

void CheckPlace() {
    std::wstring low = Lower(g_gameDir);
    if (low.find(L"\\steamapps\\") != std::wstring::npos)
        Add(L"The game folder is inside a Steam library (" + g_gameDir + L").",
            L"Lost Planet Combined runs from its own copy so Steam's files stay untouched. Point GameDir in "
            L"LostPlanetCombined.ini at the copy (see README-friends.md).");
    if (low.find(L"\\onedrive") != std::wstring::npos)
        Add(L"The game folder is inside OneDrive.", L"OneDrive may keep files online-only, which makes loading fail or "
            L"stutter. A folder like C:\\Games\\LostPlanetCombined is better.", false);
}

bool RunningFrom(const std::wstring& dir) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W pe{sizeof(pe)};
    bool found = false;
    for (BOOL ok = Process32FirstW(snap, &pe); ok && !found; ok = Process32NextW(snap, &pe)) {
        if (_wcsicmp(pe.szExeFile, L"LP2DX11.exe")) continue;
        HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pe.th32ProcessID);
        if (!p) continue;
        wchar_t path[MAX_PATH * 2];
        DWORD n = MAX_PATH * 2;
        if (QueryFullProcessImageNameW(p, 0, path, &n)) found = !_wcsicmp(Dir(path).c_str(), dir.c_str());
        CloseHandle(p);
    }
    CloseHandle(snap);
    return found;
}

void RunChecks() {
    g_problems.clear();
    if (!IsDir(g_gameDir)) {
        Add(L"The game folder doesn't exist: " + g_gameDir,
            L"Make the folder and copy your Lost Planet 2 files into it (README-friends.md), or set GameDir= in "
            L"LostPlanetCombined.ini to where your copy is.");
        return;
    }
    CheckPlace();
    CheckExe();
    CheckOurFiles();
    CheckFolders();
    CheckSystem();
    if (RunningFrom(g_gameDir)) Add(L"The game is already running from this folder.", L"Switch to it (Alt+Tab), or close it first.");
}

int Blocking() {
    int n = 0;
    for (auto& p : g_problems) n += p.blocking;
    return n;
}

std::wstring Report() {
    std::wstring s = L"Game folder: " + g_gameDir + L"\r\n";
    s += L"Lost Planet 1 content: " + std::wstring(g_lp1 ? L"wanted (LP1=1)" : L"not checked (LP1=0)") + L"\r\n\r\n";
    int b = Blocking();
    if (!b) s += L"Everything the game needs is there.\r\n";
    else s += std::to_wstring(b) + (b == 1 ? L" thing needs" : L" things need") + L" fixing before the game can start:\r\n";
    int i = 0;
    for (int pass = 0; pass < 2; pass++) {
        if (pass == 1 && (int)g_problems.size() > b) s += L"\r\nGood to know (the game starts anyway):\r\n";
        for (auto& p : g_problems) {
            if (p.blocking != (pass == 0)) continue;
            s += L"\r\n" + std::to_wstring(++i) + L". " + p.what + L"\r\n   Fix: " + p.fix + L"\r\n";
        }
    }
    return s;
}

void WriteLog(const std::wstring& text) {
    FILE* f = _wfopen((g_exeDir + L"\\LostPlanetCombined.log").c_str(), L"wt, ccs=UTF-8");
    if (!f) return;
    SYSTEMTIME st;
    GetLocalTime(&st);
    fwprintf(f, L"Lost Planet Combined shell, %04d-%02d-%02d %02d:%02d:%02d\n", st.wYear, st.wMonth, st.wDay, st.wHour,
             st.wMinute, st.wSecond);
    std::wstring t = text;
    for (size_t p; (p = t.find(L"\r\n")) != std::wstring::npos;) t.replace(p, 2, L"\n");
    fputws(t.c_str(), f);
    if (!g_logText.empty()) fputws((L"\n" + g_logText).c_str(), f);
    fclose(f);
}

// ------------------------------------------------------------------------------------------------- start the game
std::wstring LogTail(const std::wstring& file, int lines) {
    FILE* f = _wfopen(file.c_str(), L"rb");
    if (!f) return L"";
    fseek(f, 0, SEEK_END);
    long size = ftell(f), from = size > 4096 ? size - 4096 : 0;
    fseek(f, from, SEEK_SET);
    std::string s(size - from, 0);
    s.resize(fread(&s[0], 1, s.size(), f));
    fclose(f);
    std::vector<std::string> v;
    for (size_t a = 0, b; a < s.size(); a = b + 1) {
        b = s.find('\n', a);
        if (b == std::string::npos) b = s.size();
        v.push_back(s.substr(a, b - a));
    }
    std::wstring out;
    for (size_t i = v.size() > (size_t)lines ? v.size() - lines : 0; i < v.size(); i++) {
        std::string l = v[i];
        while (!l.empty() && l.back() == '\r') l.pop_back();
        out += std::wstring(l.begin(), l.end()) + L"\r\n";
    }
    return out;
}

// Starts LP2DX11.exe in the game folder. Returns an empty string on success, else what went wrong.
std::wstring Launch() {
    std::wstring exe = g_gameDir + L"\\LP2DX11.exe";
    std::wstring cmd = L"\"" + exe + L"\"" + (g_args.empty() ? L"" : L" " + g_args);
    STARTUPINFOW si{sizeof(si)};
    PROCESS_INFORMATION pi{};
    std::vector<wchar_t> buf(cmd.begin(), cmd.end());
    buf.push_back(0);
    if (!CreateProcessW(exe.c_str(), buf.data(), nullptr, nullptr, FALSE, 0, nullptr, g_gameDir.c_str(), &si, &pi)) {
        DWORD e = GetLastError();
        wchar_t m[256];
        swprintf_s(m, L"Windows couldn't start LP2DX11.exe (error %lu).", e);
        std::wstring s = m;
        if (e == ERROR_ACCESS_DENIED || e == ERROR_VIRUS_INFECTED || e == 225 /*ERROR_VIRUS_DELETED*/)
            s += L" Your antivirus may be blocking it: allow the game folder in its settings.";
        return s;
    }
    CloseHandle(pi.hThread);
    g_logText += L"started " + cmd + L" (process " + std::to_wstring(pi.dwProcessId) + L")\n";
    // A start-up failure (missing DLL, crash in the first seconds) ends the process quickly: report it.
    DWORD w = WaitForSingleObject(pi.hProcess, 12000);
    std::wstring err;
    if (w == WAIT_OBJECT_0) {
        DWORD code = 0;
        GetExitCodeProcess(pi.hProcess, &code);
        wchar_t m[256];
        swprintf_s(m, L"The game closed right after starting (exit code 0x%08lX).", code);
        err = m;
        if (code == 0xC0000135) err += L" A DLL it needs is missing (see the DirectX runtime above).";
        std::wstring tail = LogTail(g_gameDir + L"\\LPC.log", 12);
        if (!tail.empty()) err += L"\r\n\r\nLast lines of LPC.log:\r\n" + tail;
        if (IsDir(g_gameDir + L"\\crash")) err += L"\r\nCrash reports, if any, are in the crash folder of the game folder.";
    }
    CloseHandle(pi.hProcess);
    return err;
}

// ------------------------------------------------------------------------------------------------------- the window
enum { kIdText = 100, kIdRetry, kIdOpen, kIdClose };
HFONT g_font, g_bold;
HWND g_text;
std::wstring g_heading;

void Layout(HWND w) {
    RECT r;
    GetClientRect(w, &r);
    UINT dpi = 96;
    if (auto f = (UINT(WINAPI*)(HWND))GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForWindow")) dpi = f(w);
    auto S = [&](int v) { return MulDiv(v, dpi, 96); };
    MoveWindow(GetDlgItem(w, kIdText), S(16), S(48), r.right - S(32), r.bottom - S(112), TRUE);
    int y = r.bottom - S(48), bw = S(150), bh = S(32);
    MoveWindow(GetDlgItem(w, kIdRetry), S(16), y, bw, bh, TRUE);
    MoveWindow(GetDlgItem(w, kIdOpen), S(16) + bw + S(8), y, bw, bh, TRUE);
    MoveWindow(GetDlgItem(w, kIdClose), r.right - S(16) - bw, y, bw, bh, TRUE);
}

void Refresh(HWND w) {
    std::wstring rep = Report();
    SetWindowTextW(g_text, rep.c_str());
    g_heading = Blocking() ? L"Lost Planet Combined can't start yet" : L"Ready";
    InvalidateRect(w, nullptr, TRUE);
}

LRESULT CALLBACK WndProc(HWND w, UINT m, WPARAM wp, LPARAM lp) {
    switch (m) {
    case WM_CREATE: {
        g_text = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL,
                                 0, 0, 0, 0, w, (HMENU)kIdText, nullptr, nullptr);
        CreateWindowW(L"BUTTON", L"Check again", WS_CHILD | WS_VISIBLE | BS_DEFPUSHBUTTON, 0, 0, 0, 0, w, (HMENU)kIdRetry, nullptr, nullptr);
        CreateWindowW(L"BUTTON", L"Open game folder", WS_CHILD | WS_VISIBLE, 0, 0, 0, 0, w, (HMENU)kIdOpen, nullptr, nullptr);
        CreateWindowW(L"BUTTON", L"Close", WS_CHILD | WS_VISIBLE, 0, 0, 0, 0, w, (HMENU)kIdClose, nullptr, nullptr);
        for (int id : {kIdText, kIdRetry, kIdOpen, kIdClose}) SendDlgItemMessageW(w, id, WM_SETFONT, (WPARAM)g_font, TRUE);
        Refresh(w);
        Layout(w);
        return 0;
    }
    case WM_SIZE: Layout(w); return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(w, &ps);
        SelectObject(dc, g_bold);
        SetBkMode(dc, TRANSPARENT);
        UINT dpi = 96;
        if (auto f = (UINT(WINAPI*)(HWND))GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForWindow")) dpi = f(w);
        TextOutW(dc, MulDiv(16, dpi, 96), MulDiv(14, dpi, 96), g_heading.c_str(), (int)g_heading.size());
        EndPaint(w, &ps);
        return 0;
    }
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case kIdRetry:
            RunChecks();
            WriteLog(Report());
            if (!Blocking()) {
                std::wstring err = Launch();
                WriteLog(Report() + (err.empty() ? L"" : L"\r\n" + err));
                if (err.empty()) { DestroyWindow(w); return 0; }
                SetWindowTextW(g_text, (Report() + L"\r\n" + err).c_str());
                g_heading = L"The game didn't start";
                InvalidateRect(w, nullptr, TRUE);
                return 0;
            }
            Refresh(w);
            return 0;
        case kIdOpen:
            ShellExecuteW(w, L"open", IsDir(g_gameDir) ? g_gameDir.c_str() : g_exeDir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            return 0;
        case kIdClose: DestroyWindow(w); return 0;
        }
        break;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(w, m, wp, lp);
}

int ShowWindowWith(const std::wstring& heading, const std::wstring& text) {
    if (auto f = (BOOL(WINAPI*)(DPI_AWARENESS_CONTEXT))GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetProcessDpiAwarenessContext"))
        f(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    else SetProcessDPIAware();
    HDC sdc = GetDC(nullptr);
    int dpi = GetDeviceCaps(sdc, LOGPIXELSY);
    ReleaseDC(nullptr, sdc);
    g_font = CreateFontW(-MulDiv(10, dpi, 72), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    g_bold = CreateFontW(-MulDiv(13, dpi, 72), 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    WNDCLASSW wc{};
    wc.lpfnWndProc = WndProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.hIcon = LoadIcon(nullptr, IDI_WARNING);
    wc.lpszClassName = L"LostPlanetCombinedShell";
    RegisterClassW(&wc);
    g_heading = heading;
    HWND w = CreateWindowW(wc.lpszClassName, L"Lost Planet Combined", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
                           MulDiv(820, dpi, 96), MulDiv(560, dpi, 96), nullptr, nullptr, wc.hInstance, nullptr);
    if (!text.empty()) SetWindowTextW(g_text, text.c_str());
    g_heading = heading;
    ShowWindow(w, SW_SHOWNORMAL);
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0)) {
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE) { DestroyWindow(w); continue; }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return 0;
}

}  // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, LPWSTR, int) {
    wchar_t self[MAX_PATH * 2];
    GetModuleFileNameW(nullptr, self, MAX_PATH * 2);
    g_exeDir = Dir(self);
    g_iniPath = g_exeDir + L"\\LostPlanetCombined.ini";
    if (!Exists(g_iniPath)) {
        if (FILE* f = _wfopen(g_iniPath.c_str(), L"wb")) {
            fputs("; Lost Planet Combined shell settings\r\n[Shell]\r\n"
                  "; The game folder: relative to this file, or a full path like C:\\Games\\LostPlanetCombined\\game\r\n"
                  "GameDir=..\\..\\game\\LP2\r\n"
                  "; 1 = check the Lost Planet 1 content too (nativePC\\lpc), 0 = Lost Planet 2 only\r\nLP1=1\r\n"
                  "; extra command-line arguments for LP2DX11.exe\r\nArgs=\r\n", f);
            fclose(f);
        }
    }
    std::wstring game = Ini(L"Shell", L"GameDir", L"..\\..\\game\\LP2", g_iniPath);
    g_lp1 = Ini(L"Shell", L"LP1", L"1", g_iniPath) != L"0";
    g_args = Ini(L"Shell", L"Args", L"", g_iniPath);
    bool checkOnly = false;
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    for (int i = 1; argv && i < argc; i++) {
        if (!_wcsicmp(argv[i], L"--check")) checkOnly = true;
        else if (!_wcsicmp(argv[i], L"--game") && i + 1 < argc) game = argv[++i];
        else if (!_wcsicmp(argv[i], L"--lp1") && i + 1 < argc) g_lp1 = wcscmp(argv[++i], L"0") != 0;
    }
    if (argv) LocalFree(argv);
    bool relative = !(game.size() > 1 && game[1] == L':') && game.compare(0, 2, L"\\\\");
    g_gameDir = Full(relative ? g_exeDir + L"\\" + game : game);

    RunChecks();
    std::wstring rep = Report();
    WriteLog(rep);
    if (checkOnly) {
        if (AttachConsole(ATTACH_PARENT_PROCESS)) {
            HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
            std::string u(WideCharToMultiByte(CP_UTF8, 0, rep.c_str(), -1, nullptr, 0, nullptr, nullptr), 0);
            WideCharToMultiByte(CP_UTF8, 0, rep.c_str(), -1, &u[0], (int)u.size(), nullptr, nullptr);
            DWORD w;
            WriteFile(out, u.c_str(), (DWORD)strlen(u.c_str()), &w, nullptr);
        }
        return Blocking();
    }
    if (Blocking()) return ShowWindowWith(L"Lost Planet Combined can't start yet", L"");
    std::wstring err = Launch();
    WriteLog(rep + (err.empty() ? L"" : L"\r\n" + err));
    if (!err.empty()) return ShowWindowWith(L"The game didn't start", rep + L"\r\n" + err);
    return 0;
}
