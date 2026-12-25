/* Lumen2 2026-11-03: safe launcher + watchdog for the LP1 reference copy (game\LP1run). The ONLY allowed way to run LP1.
   lp1safe.exe [seconds]   (default 300; hard limit 1800)
   1. starts its own watchdog loop first, then LostPlanetDX10.exe from game\LP1run without activation (SW_SHOWNOACTIVATE);
   2. every 100 ms checks, and kills LP1 at once (reason logged) when:
        - the cursor clip rect (GetClipCursor) is not the whole virtual screen (allowed: see ClipAllowed),
        - the foreground window belongs to LP1,
        - the cursor is hidden while it is over a window that is not LP1's,
        - the run time is over, or the file game\LP1run\STOP exists;
   3. logs clip / foreground / cursor state every 100 ms for the first 20 s (and on every change) to lp1safe.log.
   Exit code 0 = LP1 ended by itself or by time, 2 = killed for a safety reason. */
#include <windows.h>
#include <stdio.h>
#include <string.h>

static FILE *g_log;
static void Log(const char *f, ...)
{
    SYSTEMTIME t; GetLocalTime(&t);
    va_list a; va_start(a, f);
    fprintf(g_log, "[%02d:%02d:%02d.%03d] ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
    vfprintf(g_log, f, a); fputc('\n', g_log); fflush(g_log);
    va_end(a);
}

static DWORD g_pid; static HWND g_found;
/* Mirror 2026-11-06: LP1 runs only while Chris's own game (game\LP2\LP2DX11.exe) does NOT: a live process whose image is
   ...\game\LP2\LP2DX11.exe. (Not the "sPlanetMain" single-instance mutex bgcopy.cpp uses: LP1 itself creates one with
   that name, so it reads "Chris is playing" as soon as LP1 is up.) Checked before the start and once a second. */
static bool ChrisRunning()
{
    bool r = false;
    DWORD pids[4096], cb = 0;
    typedef BOOL(WINAPI *Enum_t)(DWORD *, DWORD, DWORD *);
    static Enum_t en = (Enum_t)GetProcAddress(LoadLibraryA("psapi.dll"), "EnumProcesses");
    if (!en || !en(pids, sizeof pids, &cb)) return false;
    for (DWORD i = 0; i < cb / 4 && !r; i++) {
        HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pids[i]);
        if (!h) continue;
        char n[MAX_PATH]; DWORD sz = MAX_PATH;
        if (QueryFullProcessImageNameA(h, 0, n, &sz)) { size_t l = strlen(n); const char *t = "\\game\\LP2\\LP2DX11.exe"; size_t tl = strlen(t);
            if (l >= tl && !_stricmp(n + l - tl, t)) { DWORD ec = 0; r = GetExitCodeProcess(h, &ec) && ec == STILL_ACTIVE; } }
        CloseHandle(h);
    }
    return r;
}
/* our own LP2 game copies (LP2DX11.exe) hide the cursor over their windows themselves */
static bool IsLp2Copy(DWORD pid)
{
    bool r = false;
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (h) { char n[MAX_PATH]; DWORD sz = MAX_PATH; if (QueryFullProcessImageNameA(h, 0, n, &sz)) { const char *b = strrchr(n, 0x5C); r = b && !_stricmp(b + 1, "LP2DX11.exe"); } CloseHandle(h); }
    return r;
}
/* Mirror 2026-11-06: browsers hide the cursor over a playing video by themselves (Chris watching YouTube in Chrome,
   not in front, killed an LP1 run at 20:21). The cursor shape over a window is decided by that window's own thread,
   and LP1's ShowCursor / SetCapture / ClipCursor are no-ops in its process (lp1ref.cpp), so this can't be LP1. */
static bool IsBrowser(DWORD pid)
{
    bool r = false;
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (h) { char n[MAX_PATH]; DWORD sz = MAX_PATH; if (QueryFullProcessImageNameA(h, 0, n, &sz)) { const char *b = strrchr(n, 0x5C);
        r = b && (!_stricmp(b + 1, "chrome.exe") || !_stricmp(b + 1, "msedge.exe") || !_stricmp(b + 1, "firefox.exe")
            || !_stricmp(b + 1, "Discord.exe") || !_stricmp(b + 1, "steamwebhelper.exe")); } CloseHandle(h); }   /* + Steam's browser (17:31) */   /* Mirror 2026-11-07: Discord's video / stream view killed Cine2's run at 16:43 */
    return r;
}
/* Mirror 2026-11-07: another guarded LP1 copy (LostPlanetDX10.exe under game\LP1run / LP1b..) may set its own cursor over its window */
static bool IsLp1Copy(DWORD pid)
{
    bool r = false;
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (h) { char n[MAX_PATH]; DWORD sz = MAX_PATH; if (QueryFullProcessImageNameA(h, 0, n, &sz)) { const char *b = strrchr(n, 0x5C);
        r = b && !_stricmp(b + 1, "LostPlanetDX10.exe") && strstr(n, "\\game\\LP1") && !strstr(n, "\\game\\LP1ref\\"); } CloseHandle(h); }
    return r;
}
static BOOL CALLBACK EnumCb(HWND h, LPARAM)
{
    DWORD p = 0; GetWindowThreadProcessId(h, &p);
    if (p == g_pid && IsWindowVisible(h)) { RECT r; GetClientRect(h, &r); if (r.right > 200) { g_found = h; return FALSE; } }
    return TRUE;
}
/* May the cursor clip rect be what it is? The whole screen, the baseline at the start, or the client rect of the
   foreground window of another process (that game clipping the cursor to itself).
   Lead 2026-12-24 (Chris approved): also exactly the work area (the screen without the taskbar) while a window of
   another process is in front: Windows sets that clip itself, e.g. while a window is dragged. It never counts while LP1
   is in front, with no window in front, or when it is LP1's own window. Every other kill rule is unchanged. */
static bool Same(const RECT &a, const RECT &b) { return !memcmp(&a, &b, sizeof a); }
static bool ClipAllowed(const RECT &c, const RECT &screen, const RECT &baseline, const RECT &fgClient, const RECT &work,
                        const RECT &lp1, bool haveFg, bool fgIsLp1)
{
    if (Same(c, screen) || Same(c, baseline)) return true;
    if (!fgIsLp1 && Same(c, fgClient)) return true;
    return haveFg && !fgIsLp1 && Same(c, work) && !Same(c, lp1);
}
/* lp1safe.exe selftest: the clip rule on made-up numbers (starts nothing, touches no cursor); exit code = failed cases */
static int SelfTest()
{
    const RECT scr = { 0, 0, 5120, 1440 }, wrk = { 0, 0, 5120, 1392 }, lp1 = { 100, 100, 1380, 820 }, none = { 0, 0, 0, 0 },
               app = { 50, 60, 2000, 1300 }, off = { 0, 0, 5120, 1391 };
    struct { const char *what; RECT c, base, fgc, lp; bool fg, isLp1, want; } t[] = {
        { "whole screen", scr, scr, app, lp1, true, false, true },
        { "work area, another program in front", wrk, scr, app, lp1, true, false, true },
        { "work area, LP1 in front", wrk, scr, none, lp1, true, true, false },
        { "work area, no window in front", wrk, scr, none, lp1, false, false, false },
        { "work area that is LP1's own window", wrk, scr, app, wrk, true, false, false },
        { "one pixel off the work area", off, scr, app, lp1, true, false, false },
        { "LP1's window, another program in front", lp1, scr, app, lp1, true, false, false },
        { "LP1's window, LP1 in front", lp1, scr, none, lp1, true, true, false },
        { "another game clips to itself", app, scr, app, lp1, true, false, true },
        { "baseline of the start", app, app, none, lp1, true, false, true },
    };
    int bad = 0;
    for (auto &x : t) {
        bool got = ClipAllowed(x.c, scr, x.base, x.fgc, wrk, x.lp, x.fg, x.isLp1);
        printf("%s  %s: %s\n", got == x.want ? "ok  " : "FAIL", x.what, got ? "allowed" : "kill");
        bad += got != x.want;
    }
    RECT w = { 0 }; SystemParametersInfoA(SPI_GETWORKAREA, 0, &w, 0);
    printf("this PC: screen %d x %d, work area (%ld %ld %ld %ld)\n", GetSystemMetrics(SM_CXVIRTUALSCREEN), GetSystemMetrics(SM_CYVIRTUALSCREEN), w.left, w.top, w.right, w.bottom);
    return bad;
}
int main(int argc, char **argv)
{
    if (argc > 1 && !_stricmp(argv[1], "selftest")) return SelfTest();
    char dir[MAX_PATH], exe[MAX_PATH], logp[MAX_PATH], stopp[MAX_PATH];
    GetModuleFileNameA(NULL, dir, MAX_PATH);
    char *s = strrchr(dir, '\\'); if (s) *s = 0;
    /* the launcher lives in work\lp1ref\build; the run folder is game\LP1run */
    /* Mirror 2026-11-07: argument 2 = the LP1 copy (LP1run, or LP1b .. LP1z from make_lp1_copy.ps1; never LP1ref) */
    const char *copy = argc > 2 ? argv[2] : "LP1run";
    bool okName = !_stricmp(copy, "LP1run") || (strlen(copy) == 4 && !_strnicmp(copy, "LP1", 3) && copy[3] >= 'b' && copy[3] <= 'z');
    if (!okName) return 7;
    snprintf(exe, MAX_PATH, "%s\\..\\..\\..\\game\\%s\\LostPlanetDX10.exe", dir, copy);
    char run[MAX_PATH]; snprintf(run, MAX_PATH, "%s\\..\\..\\..\\game\\%s", dir, copy);
    snprintf(logp, MAX_PATH, "%s\\lp1safe.log", run);
    snprintf(stopp, MAX_PATH, "%s\\STOP", run);
    g_log = fopen(logp, "a");
    if (!g_log) return 3;
    int secs = argc > 1 ? atoi(argv[1]) : 300;
    /* Rig 2026-11-24: argument 3 "ttd" = a Time Travel Debugging recording will attach (work/tools/ttd_record.ps1). LP1 then
       runs ~10x slower, so the time limit may go up to 2 h; LP1RIG_TTD=1 tells the guard DLL to switch off Windows' ghost
       window. Every safety kill rule stays as it is (none of them looks at speed or "not responding"). */
    bool ttd = argc > 3 && !_stricmp(argv[3], "ttd");
    if (ttd) SetEnvironmentVariableA("LP1RIG_TTD", "1");
    if (secs <= 0 || secs > (ttd ? 7200 : 1800)) secs = 300;
    DeleteFileA(stopp);

    RECT vs = { GetSystemMetrics(SM_XVIRTUALSCREEN), GetSystemMetrics(SM_YVIRTUALSCREEN), 0, 0 };
    vs.right = vs.left + GetSystemMetrics(SM_CXVIRTUALSCREEN); vs.bottom = vs.top + GetSystemMetrics(SM_CYVIRTUALSCREEN);
    RECT c0; GetClipCursor(&c0);
    if (ttd) Log("TTD mode: time limit up to 2 h, no ghost window (LP1RIG_TTD=1)");   /* Rig 2026-11-24 */
    Log("lp1safe start: %d s, virtual screen (%ld %ld %ld %ld), clip now (%ld %ld %ld %ld)", secs, vs.left, vs.top, vs.right, vs.bottom,
        c0.left, c0.top, c0.right, c0.bottom);
    /* another game window of Chris's (e.g. an LP2 copy in front) may clip the cursor to itself: that clip is the
       baseline. LP1 runs at 1280x720 (its config), so a clip to LP1's client rect can't be mistaken for it. */
    if (ChrisRunning()) { Log("refused: Chris's game (game\\LP2\\LP2DX11.exe) is running"); fclose(g_log); return 6; }   // Mirror 2026-11-06
    bool clipped0 = memcmp(&c0, &vs, sizeof vs) != 0;
    if (clipped0) Log("note: cursor already clipped by another window (baseline)");
    { RECT w = { 0 }; SystemParametersInfoA(SPI_GETWORKAREA, 0, &w, 0); Log("work area (%ld %ld %ld %ld): allowed as a clip while another program is in front", w.left, w.top, w.right, w.bottom); }
    HWND fg0 = GetForegroundWindow();

    STARTUPINFOA si = { sizeof si }; si.dwFlags = STARTF_USESHOWWINDOW; si.wShowWindow = SW_SHOWNOACTIVATE;
    PROCESS_INFORMATION pi;
    if (!CreateProcessA(exe, NULL, NULL, NULL, FALSE, 0, NULL, run, &si, &pi)) { Log("CreateProcess failed %lu (%s)", GetLastError(), exe); return 5; }
    Log("LP1 started, pid %lu", pi.dwProcessId);
    DWORD t0 = GetTickCount();
    int code = 0;
    char last[256] = "";
    for (;;) {
        if (WaitForSingleObject(pi.hProcess, 100) == WAIT_OBJECT_0) { DWORD ec; GetExitCodeProcess(pi.hProcess, &ec); Log("LP1 ended by itself (exit %lu)", ec); break; }
        DWORD el = GetTickCount() - t0;
        RECT c; GetClipCursor(&c);
        HWND fg = GetForegroundWindow(); DWORD fgpid = 0; if (fg) GetWindowThreadProcessId(fg, &fgpid);
        CURSORINFO ci = { sizeof ci }; GetCursorInfo(&ci);
        HWND under = WindowFromPoint(ci.ptScreenPos); DWORD upid = 0; if (under) GetWindowThreadProcessId(under, &upid);
        bool shown = (ci.flags & CURSOR_SHOWING) != 0;
        char now[256];
        snprintf(now, sizeof now, "clip (%ld %ld %ld %ld) fg pid %lu%s cursor %s over pid %lu", c.left, c.top, c.right, c.bottom, fgpid,
                 fgpid == pi.dwProcessId ? " (LP1!)" : "", shown ? "shown" : "HIDDEN", upid);
        if (el < 20000 || strcmp(now, last)) { Log("%5lu ms  %s", el, now); strcpy(last, now); }
        const char *why = 0;
        static DWORD lastChris; bool chris = false;   /* Mirror 2026-11-06: Chris's game check once a second */
        if (el - lastChris >= 1000) { lastChris = el; chris = ChrisRunning(); }
        RECT lr = { 0 }; bool lpRect = false;
        g_pid = pi.dwProcessId; g_found = NULL; EnumWindows(EnumCb, 0);
        if (g_found) { GetClientRect(g_found, &lr); POINT o = { 0, 0 }; ClientToScreen(g_found, &o);
            OffsetRect(&lr, o.x, o.y); lpRect = true; }
        /* Guard2 2026-11-24: say once whether LP1's window is out of Alt+Tab / the taskbar (guard DLL: tool window) */
        static HWND saidFor;
        if (g_found && g_found != saidFor) {
            saidFor = g_found;
            LONG ex = GetWindowLongA(g_found, GWL_EXSTYLE);
            bool hidden = (ex & (WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE)) == (WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE) && !(ex & WS_EX_APPWINDOW);
            Log("%5lu ms  LP1 window %p ex style 0x%08lX: %s", el, g_found, (unsigned long)ex,
                hidden ? "hidden from Alt+Tab and the taskbar (tool window, never activates)" : "IN ALT+TAB / TASKBAR (old rig build?)");
        }
        /* lead 2026-11-24 (Chris: "make lp1 not focus my screen"): keep LP1's window at the bottom of the z-order every
           poll, so it never shows over Chris's game even before the guard DLL's hooks are in */
        bool aboveFg = false;   /* only when LP1 sits above the foreground window (no z-order ping-pong between copies) */
        if (g_found && fg && fgpid != pi.dwProcessId)
            for (HWND w = GetWindow(g_found, GW_HWNDNEXT); w; w = GetWindow(w, GW_HWNDNEXT)) if (w == fg) { aboveFg = true; break; }
        if (aboveFg) {
            static int pushes;
            SetWindowPos(g_found, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
            if (pushes++ < 5) Log("%5lu ms  pushed LP1's window to the bottom of the z-order", el);
        }
        RECT fr = { 0 };
        if (fg && fgpid != pi.dwProcessId) { GetClientRect(fg, &fr); POINT o = { 0, 0 }; ClientToScreen(fg, &o); OffsetRect(&fr, o.x, o.y); }
        RECT wa = { 0 }; SystemParametersInfoA(SPI_GETWORKAREA, 0, &wa, 0);
        bool clipOk = ClipAllowed(c, vs, c0, fr, wa, lr, fg != NULL, fgpid == pi.dwProcessId);
        if (!clipOk) why = "cursor clip changed (not the whole screen, not the baseline)";
        else if (lpRect && !memcmp(&c, &lr, sizeof lr) && memcmp(&c, &fr, sizeof fr)) why = "cursor clipped to LP1's window";
        else if (fgpid == pi.dwProcessId) why = "LP1 window is in the foreground";
        /* lead 2026-11-24 (Chris approved): no foreground window at all (fg pid 0: UAC secure desktop, lock screen,
           desktop switch) is not LP1's doing; the cursor-hidden rule skips that state, every other rule stays */
        else if (fgpid != 0 && !shown && upid != pi.dwProcessId && upid != fgpid && ci.flags != CURSOR_SUPPRESSED && !IsLp2Copy(upid) && !IsBrowser(upid) && !IsLp1Copy(upid)) why = "cursor hidden over another window";   /* Mirror 2026-11-06: + browsers */
        /* (a foreground game hiding the cursor over its own window is that game's doing, not LP1's) */
        else if (chris) why = "Chris's game (game\\LP2) started";   /* Mirror 2026-11-06 */
        else if (el > (DWORD)secs * 1000) why = NULL, code = -1;
        else if (GetFileAttributesA(stopp) != INVALID_FILE_ATTRIBUTES) why = NULL, code = -2;
        if (why || code < 0) {
            TerminateProcess(pi.hProcess, 1);
            WaitForSingleObject(pi.hProcess, 5000);
            if (why) { Log("KILLED: %s (%s)", why, now); code = 2; }
            else Log("stopped: %s", code == -1 ? "time limit" : "STOP file");
            if (code < 0) code = 0;
            ClipCursor(NULL);
            if (why && fg0 && IsWindow(fg0) && fgpid == pi.dwProcessId) Log("foreground was LP1; previous foreground window %p still exists", fg0);
            break;
        }
    }
    CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
    Log("lp1safe end (code %d)", code);
    fclose(g_log);
    return code;
}
