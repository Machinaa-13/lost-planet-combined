// Construct's play-test bake runner (Forge3, 2026-12-09). See construct_bake.h and notes\construct.md "Building blocks".
//
// Where things are:
//   * the script: [Construct] BakeScript, else the tester kit's <install>\lpc\work\lp1-port\construct_bake.py (the
//     game is <install>\game), else a dev tree's <project>\work\lp1-port\construct_bake.py (the game is
//     <project>\game\LP2x). The door can point it at another tree (scenarios: the tree under test).
//   * Python: [Construct] Python, else the kit's <install>\python\python.exe (run with -I: its own site-packages only),
//     else python.exe on PATH (not the WindowsApps store alias), else %LOCALAPPDATA%\Programs\Python\Python312.
// The process runs without a window, below normal priority, its output in job_<map>.log next to the job file.
#include "../lpc.h"
#include "construct_bake.h"
#include "../door/json.h"
#include <cstdio>
#include <fstream>
#include <sstream>
#include <vector>

namespace {

HANDLE g_proc;
double g_t0;
std::wstring g_job;               // the job file of the running bake
std::string g_scriptOverride;

double Now() { static LARGE_INTEGER f; LARGE_INTEGER c; if (!f.QuadPart) QueryPerformanceFrequency(&f); QueryPerformanceCounter(&c); return (double)c.QuadPart / f.QuadPart; }
bool Exists(const std::wstring& p) { DWORD a = GetFileAttributesW(p.c_str()); return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY); }
std::wstring Wide(const std::string& s) { wchar_t b[MAX_PATH * 2]; MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, b, MAX_PATH * 2); return b; }
std::string Narrow(const std::wstring& w) { char b[MAX_PATH * 4]; WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, b, sizeof(b), nullptr, nullptr); return b; }
std::wstring Full(const std::wstring& p) { wchar_t b[MAX_PATH * 2]; DWORD n = GetFullPathNameW(p.c_str(), MAX_PATH * 2, b, nullptr); return n ? b : p; }
std::wstring Ini(const wchar_t* key) {
    wchar_t b[MAX_PATH * 2] = {};
    GetPrivateProfileStringW(L"Construct", key, L"", b, MAX_PATH * 2, (g_gameDir + L"\\LPC.ini").c_str());
    return b;
}

std::wstring Script() {
    if (!g_scriptOverride.empty()) return Wide(g_scriptOverride);
    std::wstring s = Ini(L"BakeScript");
    if (!s.empty()) return s;
    std::wstring kit = Full(g_gameDir + L"\\..\\lpc\\work\\lp1-port\\construct_bake.py");
    if (Exists(kit)) return kit;
    return Full(g_gameDir + L"\\..\\..\\work\\lp1-port\\construct_bake.py");
}
// isolated: the kit's embeddable Python (its ._pth lists its own paths); a dev Python keeps its user site (numpy)
std::wstring Python(bool* isolated) {
    *isolated = false;
    std::wstring s = Ini(L"Python");
    if (!s.empty()) return s;
    std::wstring kit = Full(g_gameDir + L"\\..\\python\\python.exe");
    if (Exists(kit)) { *isolated = true; return kit; }
    wchar_t b[MAX_PATH * 2];
    if (SearchPathW(nullptr, L"python.exe", nullptr, MAX_PATH * 2, b, nullptr) && !wcsstr(b, L"WindowsApps")) return b;
    wchar_t la[MAX_PATH] = {};
    GetEnvironmentVariableW(L"LOCALAPPDATA", la, MAX_PATH);
    std::wstring p = std::wstring(la) + L"\\Programs\\Python\\Python312\\python.exe";
    return Exists(p) ? p : L"";
}

void Close() {
    if (g_proc) CloseHandle(g_proc);
    g_proc = nullptr;
}

}  // namespace

std::string BakeWhere() {
    bool iso;
    std::wstring py = Python(&iso), sc = Script();
    std::string r = "python " + (py.empty() ? std::string("(none found)") : Narrow(py)) + (iso ? " -I" : "") + "; script " + Narrow(sc);
    if (!Exists(sc)) r += " (missing)";
    return r;
}

void BakeSetScript(const std::string& path) { g_scriptOverride = path; }

bool BakeLaunch(const std::string& map, const std::string& jobJson, std::string* why) {
    if (g_proc) { *why = "a bake is already running"; return false; }
    bool iso;
    std::wstring py = Python(&iso), sc = Script();
    if (py.empty()) { *why = "no Python found ([Construct] Python=)"; return false; }
    if (!Exists(sc)) { *why = "no bake script " + Narrow(sc); return false; }
    std::wstring dir = g_gameDir + L"\\nativePC\\lpc\\construct";
    CreateDirectoryW(dir.c_str(), nullptr);
    dir += L"\\bake";
    CreateDirectoryW(dir.c_str(), nullptr);
    std::wstring job = dir + L"\\job_" + Wide(map) + L".json";
    DeleteFileW((job + L".result.json").c_str());
    {
        std::wstring tmp = job + L".tmp";
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        if (!f) { *why = "can't write " + Narrow(tmp); return false; }
        f << jobJson;
        f.close();
        if (!MoveFileExW(tmp.c_str(), job.c_str(), MOVEFILE_REPLACE_EXISTING)) { *why = "can't write the job file"; return false; }
    }
    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    std::wstring logPath = dir + L"\\job_" + Wide(map) + L".log";
    DeleteFileW(logPath.c_str());   // never written through: a new file each bake
    HANDLE log = CreateFileW(logPath.c_str(), GENERIC_WRITE, FILE_SHARE_READ, &sa, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    std::wstring cmd = L"\"" + py + L"\" " + (iso ? L"-I " : L"") + L"-u \"" + sc + L"\" --job \"" + job + L"\"";
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = si.hStdError = log != INVALID_HANDLE_VALUE ? log : nullptr;
    si.hStdInput = nullptr;
    PROCESS_INFORMATION pi{};
    std::wstring wd = sc.substr(0, sc.find_last_of(L"\\/"));
    std::vector<wchar_t> cl(cmd.begin(), cmd.end());
    cl.push_back(0);
    BOOL ok = CreateProcessW(nullptr, cl.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW | BELOW_NORMAL_PRIORITY_CLASS, nullptr,
                             wd.c_str(), &si, &pi);
    if (log != INVALID_HANDLE_VALUE) CloseHandle(log);
    if (!ok) { *why = "the bake didn't start (error " + std::to_string(GetLastError()) + ")"; return false; }
    CloseHandle(pi.hThread);
    g_proc = pi.hProcess;
    g_job = job;
    g_t0 = Now();
    Log("construct bake: started %s", Narrow(cmd).c_str());
    return true;
}

double BakeRunningSeconds() { return g_proc ? Now() - g_t0 : 0.0; }

void BakeCancel() {
    if (!g_proc) return;
    TerminateProcess(g_proc, 1);
    WaitForSingleObject(g_proc, 2000);
    Close();
    Log("construct bake: cancelled");
}

int BakePoll(BakeResult* r) {
    if (!g_proc) return 0;
    if (WaitForSingleObject(g_proc, 0) == WAIT_TIMEOUT) {
        if (Now() - g_t0 < 180.0) return 1;
        TerminateProcess(g_proc, 1);   // a stuck bake never holds play-test hostage
        WaitForSingleObject(g_proc, 2000);
        Close();
        *r = BakeResult();
        r->error = "the bake took over 3 minutes (stopped)";
        Log("construct bake: %s", r->error.c_str());
        return 2;
    }
    DWORD code = 1;
    GetExitCodeProcess(g_proc, &code);
    Close();
    *r = BakeResult();
    r->seconds = Now() - g_t0;
    std::ifstream f(g_job + L".result.json", std::ios::binary);
    if (!f) { r->error = "the bake ended (exit " + std::to_string(code) + ") without a result: see " + Narrow(g_job.substr(0, g_job.size() - 5)) + ".log"; Log("construct bake: %s", r->error.c_str()); return 2; }
    std::stringstream ss;
    ss << f.rdbuf();
    door::Json j;
    if (!door::Json::parse(ss.str(), j)) { r->error = "unreadable bake result"; return 2; }
    r->ok = j.flag("ok", false);
    r->hkx = j.flag("hkx", false);
    r->stem = j.str("stem");
    r->table = j.str("table");
    r->error = j.str("error");
    r->pieces = (int)j.num("pieces", 0);
    if (r->ok && (r->stem.empty() || r->table.empty())) { r->ok = false; r->error = "bake result without files"; }
    Log("construct bake: %s in %.1f s (%s%s)", r->ok ? "done" : "FAILED", r->seconds, r->ok ? r->stem.c_str() : r->error.c_str(), r->hkx ? ", havok" : "");
    return 2;
}
