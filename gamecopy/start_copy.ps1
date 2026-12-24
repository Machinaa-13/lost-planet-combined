# Gate 2026-11-06: THE way agents start a game copy (game\LP2b..LP2z) without ever taking Chris's focus.
#   powershell -File work\gamecopy\start_copy.ps1 -Copy LP2h [-Warp "direct 1 8"] [-GuardSeconds 30] [-Guard]
# - refuses game\LP2 (Chris's copy) and a copy whose LP2DX11.exe already runs (one game per folder)
# - makes sure the copy's LPC.ini has [Dev] BackgroundInput=0 and NoActivate=1 (only those keys; the DLL then reads no
#   keyboard / mouse / pad in the background and refuses the game's own focus grabs, dev\bgcopy.cpp)
# - starts LP2DX11.exe with STARTF_USESHOWWINDOW + SW_SHOWNOACTIVATE
# - watches the foreground for -GuardSeconds (default 30): if the copy's window comes to the front by itself, it goes
#   to the bottom of the z-order and the foreground goes back to the window that had it
# - -Guard: keeps that watch running for the whole session in a hidden background process (ends with the game)
# - -Warp "<text>": after -WarpDelay s (default 10) writes <text> into the copy's LPC.warp (e.g. "direct 1 8")
# Output: one line per event and a last line "result: ..."; also appended to game\<copy>\focus-guard.log.
# Exit codes: 0 ok (never in front, or pushed back), 1 refused, 3 the copy still holds the foreground at the end,
# 4 the game exited during the start (the line says how: "exited: fatal <LP2's box text>" for a silent fatal),
# 5 Chris's game ran and 2 test copies were still running after -MaxWait s (Pipeline 2026-11-29, see CopyState below:
#   while Chris plays, test copies run at BelowNormal priority and no 3rd one starts).
# - a -Warp "direct ..." clears a stale [LP1Test] Redirect first (backup in LPC.redirect.bak; -KeepRedirect keeps it)
# The user's own ways in are allowed (a click on the copy's window, Alt+Tab / Task View / taskbar): Chris can look at a
# copy. While the copy is in the background it is kept below the window in front (never next in Alt+Tab's list).
param([Parameter(Mandatory)][ValidatePattern('^LP2[b-z]$')][string]$Copy,
      [int]$GuardSeconds = 30, [switch]$Guard, [string]$Warp = '', [int]$WarpDelay = 10, [switch]$KeepRedirect,
      [int]$WatchPid = 0,   # internal: -WatchPid <pid> = only the watch loop (the -Guard background process)
      [int]$MaxWait = 3600, # Pipeline 2026-11-29: s to wait while Chris plays and 2 test copies run (then exit 5)
      # Pipeline2 2026-12-02: the machine-wide copy budget (gamecopy\pool.py slot; notes\tools\copy-slots.md).
      # auto = train when the copy's CLAIM.txt is merge-train's (or $env:LPC_SLOT_PRIO=train), else team
      [ValidateSet('auto', 'team', 'train')][string]$Priority = 'auto')
$ErrorActionPreference = "Stop"
$root = (Resolve-Path "$PSScriptRoot\..\..").Path
$g = Join-Path $root "game\$Copy"
$exe = Join-Path $g 'LP2DX11.exe'
$logFile = Join-Path $g 'focus-guard.log'
# (Write-Host: Say inside Watch must not become part of Watch's return value)
function Say([string]$s) { $l = "[{0}] {1}: {2}" -f (Get-Date -Format 'HH:mm:ss.fff'), $Copy, $s; Write-Host $l; Add-Content $logFile $l -Encoding ascii }

Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
using System.Text;
public static class GateWin {
    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    public struct STARTUPINFO { public int cb; public string lpReserved, lpDesktop, lpTitle; public int dwX, dwY, dwXSize, dwYSize,
        dwXCountChars, dwYCountChars, dwFillAttribute, dwFlags; public short wShowWindow, cbReserved2; public IntPtr lpReserved2,
        hStdInput, hStdOutput, hStdError; }
    [StructLayout(LayoutKind.Sequential)]
    public struct PROCESS_INFORMATION { public IntPtr hProcess, hThread; public int dwProcessId, dwThreadId; }
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
    [StructLayout(LayoutKind.Sequential)] public struct POINT { public int X, Y; }
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    static extern bool CreateProcessW(string app, StringBuilder cmd, IntPtr pa, IntPtr ta, bool inherit, int flags, IntPtr env,
        string cwd, ref STARTUPINFO si, out PROCESS_INFORMATION pi);
    [DllImport("kernel32.dll")] static extern bool CloseHandle(IntPtr h);
    [DllImport("kernel32.dll")] public static extern int GetCurrentThreadId();
    [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] public static extern int GetWindowThreadProcessId(IntPtr h, out int pid);
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
    [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr after, int x, int y, int cx, int cy, uint f);
    [DllImport("user32.dll")] public static extern bool AttachThreadInput(int a, int b, bool on);
    [DllImport("user32.dll")] public static extern bool IsWindow(IntPtr h);
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
    [DllImport("user32.dll")] public static extern bool GetCursorPos(out POINT p);
    [DllImport("user32.dll")] public static extern short GetAsyncKeyState(int vk);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern int GetWindowTextW(IntPtr h, StringBuilder s, int n);
    public static string Title(IntPtr h) { var s = new StringBuilder(256); GetWindowTextW(h, s, 256); return s.ToString(); }
    public static int Pid(IntPtr h) { int p; GetWindowThreadProcessId(h, out p); return p; }
    public static int Start(string exe, string cwd) {
        var si = new STARTUPINFO(); si.cb = Marshal.SizeOf(typeof(STARTUPINFO));
        si.dwFlags = 0x1; si.wShowWindow = 4;  // STARTF_USESHOWWINDOW, SW_SHOWNOACTIVATE
        PROCESS_INFORMATION pi;
        var cmd = new StringBuilder("\"" + exe + "\"");
        if (!CreateProcessW(exe, cmd, IntPtr.Zero, IntPtr.Zero, false, 0, IntPtr.Zero, cwd, ref si, out pi))
            throw new System.ComponentModel.Win32Exception(Marshal.GetLastWin32Error());
        CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
        return pi.dwProcessId;
    }
    // the copy's window is in front: to the bottom (no activation), then the foreground back to prev
    public static bool PushBack(IntPtr h, IntPtr prev) {
        SetWindowPos(h, new IntPtr(1), 0, 0, 0, 0, 0x1 | 0x2 | 0x10);  // HWND_BOTTOM, NOSIZE | NOMOVE | NOACTIVATE
        if (prev == IntPtr.Zero || !IsWindow(prev)) return false;
        if (SetForegroundWindow(prev) && GetForegroundWindow() == prev) return true;
        // refused by the focus rules: borrow the copy's input queue for one call (gives Chris's window its focus back)
        int pid; int fgThread = GetWindowThreadProcessId(h, out pid), me = GetCurrentThreadId();
        bool att = AttachThreadInput(me, fgThread, true);
        SetForegroundWindow(prev);
        if (att) AttachThreadInput(me, fgThread, false);
        return GetForegroundWindow() == prev;
    }
    [DllImport("user32.dll")] static extern IntPtr WindowFromPoint(POINT p);
    [DllImport("user32.dll")] static extern IntPtr GetAncestor(IntPtr h, uint flags);
    public static bool CursorOver(IntPtr h) {  // the visible window under the mouse is the copy's
        POINT p;
        return GetCursorPos(out p) && GetAncestor(WindowFromPoint(p), 2) == h;  // GA_ROOT
    }
    public static bool ButtonDown() { return (GetAsyncKeyState(1) & 0x8000) != 0 || (GetAsyncKeyState(2) & 0x8000) != 0; }
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern int GetClassNameW(IntPtr h, StringBuilder s, int n);
    [DllImport("user32.dll")] static extern IntPtr GetTopWindow(IntPtr h);
    [DllImport("user32.dll")] static extern IntPtr GetWindow(IntPtr h, uint cmd);
    [DllImport("user32.dll")] static extern bool IsWindowVisible(IntPtr h);
    [DllImport("user32.dll")] static extern bool IsIconic(IntPtr h);
    [DllImport("user32.dll")] static extern int GetWindowLongW(IntPtr h, int i);
    public static string Class(IntPtr h) { var s = new StringBuilder(256); GetClassNameW(h, s, 256); return s.ToString(); }
    // Windows' own switching UI (Alt+Tab, Task View, taskbar): coming from there = the user picked the window
    public static bool ShellUi(IntPtr h) {
        if (h == IntPtr.Zero || !IsWindow(h)) return false;
        string c = Class(h), t = Title(h);
        // Guard2 2026-11-24: ForegroundStaging = explorer's hidden window that Windows 11's Alt+Tab hands the foreground through
        foreach (var k in new[] { "XamlExplorerHostIslandWindow", "MultitaskingViewFrame", "TaskSwitcherWnd", "TaskSwitcherOverlayWnd",
                                  "Shell_TrayWnd", "Shell_SecondaryTrayWnd", "TaskListThumbnailWnd", "ForegroundStaging" })
            if (string.Equals(c, k, StringComparison.OrdinalIgnoreCase)) return true;
        return t == "Task Switching" || t == "Task View";
    }
    public static bool RealApp(IntPtr h) {
        if (h == IntPtr.Zero || !IsWindow(h) || !IsWindowVisible(h) || IsIconic(h) || Title(h).Length == 0) return false;
        if ((GetWindowLongW(h, -20) & 0x80) != 0) return false;  // WS_EX_TOOLWINDOW
        return !ShellUi(h);
    }
    // the copy's window is above the window in front (would be next in Alt+Tab)
    public static bool AboveForeground(IntPtr self) {
        IntPtr fg = GetForegroundWindow();
        if (!RealApp(fg) || !IsWindowVisible(self)) return false;
        for (IntPtr w = GetTopWindow(IntPtr.Zero); w != IntPtr.Zero; w = GetWindow(w, 2)) {
            if (w == fg) return false;
            if (w == self) return true;
        }
        return false;
    }
    // Guard2 2026-11-24: the DLL made the window a tool window that never activates ([Dev] HideWindow=1): not in Alt+Tab
    public static bool Hidden(IntPtr h) { return h != IntPtr.Zero && (GetWindowLongW(h, -20) & 0x08000080) == 0x08000080; }
    // HWND_BOTTOM; NOSIZE | NOMOVE | NOACTIVATE | NOOWNERZORDER | ASYNCWINDOWPOS
    public static void Sink(IntPtr h) { SetWindowPos(h, new IntPtr(1), 0, 0, 0, 0, 0x1 | 0x2 | 0x10 | 0x200 | 0x4000); }
}
'@

# Hush 2026-11-08: how the game ended. A copy's DLL never shows LP2's "Fatal error." box (crash.cpp, [Dev] SilentFatal):
# it writes crash\last-fatal.txt ("<time> pid <pid> code 0x.. fatal|exception: <text>") and exits with 0x4C504601 / 02.
$script:proc = $null
function HoldProcess([int]$p) { try { $script:proc = [Diagnostics.Process]::GetProcessById($p); $null = $script:proc.Handle } catch { $script:proc = $null } }
function ExitText([int]$p) {
    $code = $null
    if ($script:proc -and $script:proc.Id -eq $p) { try { $null = $script:proc.WaitForExit(2000); $code = $script:proc.ExitCode } catch {} }
    $lf = Join-Path $g 'crash\last-fatal.txt'
    if (Test-Path $lf) {
        $l = (Get-Content $lf -TotalCount 1)
        if ($l -match "^\S+ \S+ pid $p code (\S+) (\w+): (.*)$") { return "exited: $($Matches[2]) $($Matches[3]) (exit code $($Matches[1]))" }
    }
    if ($null -eq $code) { return "exited (exit code unknown)" }
    "exited (exit code 0x{0:X8})" -f $code
}

function CopyPids { @(Get-CimInstance Win32_Process -Filter "Name='LP2DX11.exe'" | Where-Object { $_.ExecutablePath -ieq $exe } | ForEach-Object { [int]$_.ProcessId }) }

# Pipeline 2026-11-29 (DebugKit: test-copy frame spikes were CPU starvation, PC 83-100 % busy; Chris's own 150-554 ms
# stutters may come from our copies). While Chris's game\LP2\LP2DX11.exe runs:
#  - every test copy (game\LP2b..LP2z LP2DX11.exe, game\LP1* LostPlanetDX10.exe) runs at $YieldPriority (BelowNormal:
#    Chris's Normal threads always win the CPU) and goes back to Normal when he closes it: the -Guard watcher of every
#    copy checks every 3 s (all copies, also ones started before this change; idempotent across watchers)
#  - a 3rd test copy doesn't start: start_copy waits (at most -MaxWait s, then exit 5) while 2 already run
# (The DLL also caps a copy to [Dev] YieldFps = 60 fps while Chris plays: bgcopy.cpp.) Logged in focus-guard.log.
$YieldPriority = 'BelowNormal'
$MaxCopiesWhileChris = if ($env:LPC_YIELD_TEST_MAX) { [int]$env:LPC_YIELD_TEST_MAX } else { 2 }
$yieldOnly = @(if ($env:LPC_YIELD_TEST_ONLY) { $env:LPC_YIELD_TEST_ONLY -split ',' })   # tests only: touch / count just these copies
$chrisName = if ($env:LPC_YIELD_TEST_CHRIS) { $env:LPC_YIELD_TEST_CHRIS } else { 'LP2' }   # tests only: another copy plays 'Chris'
$gameRoot = [IO.Path]::GetFullPath((Join-Path $root 'game'))
function CopyState {
    $chris = @(); $tests = @()
    foreach ($p in @(Get-Process -Name LP2DX11, LostPlanetDX10 -ErrorAction SilentlyContinue)) {
        $path = $null; try { $path = $p.Path } catch {}
        if (-not $path) { continue }
        $dir = Split-Path $path -Parent
        if ((Split-Path $dir -Parent) -ine $gameRoot) { continue }
        $n = Split-Path $dir -Leaf
        if ($yieldOnly.Count -and $n -ine $chrisName -and $yieldOnly -notcontains $n) { continue }
        if ($n -ieq $chrisName -and $p.ProcessName -ieq 'LP2DX11') { $chris += $p }
        elseif ($n -match '^LP2[b-z]$' -or $n -match '^LP1') { $tests += [pscustomobject]@{ P = $p; Name = $n } }
    }
    [pscustomobject]@{ Chris = $chris; Tests = $tests }
}
$script:yieldNext = [datetime]::MinValue; $script:yieldOn = $null
function YieldCheck {
    if ((Get-Date) -lt $script:yieldNext) { return }
    $script:yieldNext = (Get-Date).AddSeconds(3)
    try {
        $s = CopyState
        $on = $s.Chris.Count -gt 0
        $want = if ($on) { $YieldPriority } else { 'Normal' }
        $changed = @()
        foreach ($t in $s.Tests) {
            $cur = $null; try { $cur = [string]$t.P.PriorityClass } catch { continue }
            # back to Normal only from the yield priority (never undo someone's own High / Idle)
            if ($on -and $cur -eq 'Normal') { try { $t.P.PriorityClass = $want; $changed += "$($t.Name) $($t.P.Id)" } catch {} }
            elseif (-not $on -and $cur -eq $YieldPriority) { try { $t.P.PriorityClass = 'Normal'; $changed += "$($t.Name) $($t.P.Id)" } catch {} }
        }
        if ($changed.Count -or $script:yieldOn -ne $on) {
            if ($on) { Say ("Chris's game runs (pid {0}): test copies at {1}{2}" -f ($s.Chris.Id -join ','), $YieldPriority, $(if ($changed.Count) { ': ' + ($changed -join ', ') } else { ' (already)' })) }
            elseif ($null -ne $script:yieldOn) { Say ("Chris's game closed: test copies back to Normal{0}" -f $(if ($changed.Count) { ': ' + ($changed -join ', ') } else { '' })) }
        }
        $script:yieldOn = $on
    } catch { }
}
function Fg { $h = [GateWin]::GetForegroundWindow(); [pscustomobject]@{ H = $h; Pid = [GateWin]::Pid($h); Title = [GateWin]::Title($h) } }

# the watch: returns the number of push-backs; $until = seconds (-1 = while the game runs). One decision per time the
# copy holds the foreground: the user's own way in (a click on it, Alt+Tab / Task View / taskbar) is allowed; anything
# else is pushed back once (never a fight with the user). In the background the copy is kept below the window in front.
# $strict (the first -GuardSeconds after the start): only a click counts as the user's; an Alt+Tab landing is pushed
# back too (one Alt+Tab lands in a new window: the shell puts it right after the window in front).
function Watch([int]$gamePid, [int]$until, $prev, [bool]$strict = $true) {
    $t0 = Get-Date; $pushes = 0; $clickMs = [datetime]::MinValue; $episode = [IntPtr]::Zero
    $prevAny = $prev; $nextSink = Get-Date; $sinkSaid = 0
    while ($true) {
        if ($until -ge 0 -and ((Get-Date) - $t0).TotalSeconds -ge $until) { break }
        $gp = Get-Process -Id $gamePid -ErrorAction SilentlyContinue
        if (-not $gp) { Say "game pid $gamePid ended: $(ExitText $gamePid)"; break }
        YieldCheck
        $f = Fg
        if ($f.Pid -eq $gamePid) {
            if ($episode -ne $f.H) {
                $episode = $f.H
                $clicked = ((Get-Date) - $clickMs).TotalMilliseconds -lt 1500
                $shell = [GateWin]::ShellUi($prevAny.H)
                # Guard2 2026-11-24: a copy hidden from Alt+Tab / taskbar can't be the user's pick there: always strict
                if ($clicked -or ($shell -and -not $strict -and -not [GateWin]::Hidden($f.H))) {
                    Say ("copy window in front by the user ({0}): allowed (the DLL reads input only after a click into it)" -f $(if ($clicked) { 'click on it' } else { "from '$($prevAny.Title)'" }))
                } else {
                    $ok = [GateWin]::PushBack($f.H, $prev.H); $pushes++
                    $now = Fg
                    Say ("copy window came to the front {0}(from '{1}'): pushed back ({2}); foreground now pid {3} '{4}'" -f $(if ($shell) { 'by Alt+Tab / taskbar during the start ' } else { 'by itself ' }), $prevAny.Title, $(if ($ok) { 'ok' } else { 'foreground NOT restored' }), $now.Pid, $now.Title)
                }
            }
        } else {
            $episode = [IntPtr]::Zero
            if ($f.H -ne [IntPtr]::Zero) { $prevAny = $f; if ([GateWin]::RealApp($f.H)) { $prev = $f } }
            $w = $gp.MainWindowHandle
            # remember a click that lands on the copy's window (it is about to come to the front by the user's hand)
            if ($w -ne [IntPtr]::Zero -and [GateWin]::ButtonDown() -and [GateWin]::CursorOver($w)) { $clickMs = Get-Date }
            if ($w -ne [IntPtr]::Zero -and (Get-Date) -ge $nextSink) {
                $nextSink = (Get-Date).AddSeconds(1)
                if ([GateWin]::AboveForeground($w)) {
                    [GateWin]::Sink($w)
                    if ($sinkSaid++ -lt 3) { Say "copy window was above '$($f.Title)' (next in Alt+Tab): sent to the bottom of the z-order" }
                }
            }
        }
        Start-Sleep -Milliseconds 100
    }
    $pushes
}

if ($WatchPid) {  # the -Guard background process
    HoldProcess $WatchPid
    Say "guard: watching pid $WatchPid for the whole session"
    $n = Watch $WatchPid -1 (Fg) $false
    Say "guard: done, $n push-back(s)"
    exit 0
}

if (-not (Test-Path $exe)) { Say "refused: $exe not found"; exit 1 }
$running = CopyPids
if ($running.Count) { Say "refused: game\$Copy\LP2DX11.exe already runs (pid $($running -join ', '))"; exit 1 }

# the copy's own LPC.ini must be a real file (never a hard link into Chris's game\LP2)
$ini = Join-Path $g 'LPC.ini'
if ((fsutil hardlink list $ini | Measure-Object).Count -gt 1) { Say "refused: $ini is a hard link (shared with another copy)"; exit 1 }
. "$root\work\xlive\tools\ini.ps1"
foreach ($kv in @(@('BackgroundInput', '0'), @('NoActivate', '1'))) {
    $cur = $null
    $inDev = $false
    foreach ($l in [IO.File]::ReadAllLines($ini)) {
        $t = $l.Trim()
        if ($t -match '^\[(.+)\]$') { $inDev = $Matches[1] -ieq 'Dev'; continue }
        if ($inDev -and $t -match "^$($kv[0])\s*=\s*([^;\s]*)") { $cur = $Matches[1] }
    }
    if ($cur -ne $kv[1]) { Set-IniValue $ini 'Dev' $kv[0] $kv[1]; Say "LPC.ini [Dev] $($kv[0])=$($kv[1]) (was $(if ($null -eq $cur) { 'missing' } else { $cur }))" }
}

# Hush 2026-11-08: a "direct" start means plain aArea_1_08. An LP1 table set left in [LP1Test] Redirect by an earlier
# warp (warp.cpp writes what it loaded) would make it that old LP1 stage instead, and loads all its tables at DLL start
# (a slower boot). Cleared here; the old line goes to game\<copy>\LPC.redirect.bak. -KeepRedirect keeps it.
if ($Warp -match '^\s*direct\b' -and -not $KeepRedirect) {
    $sec = ''; $old = $null
    foreach ($l in [IO.File]::ReadAllLines($ini)) {
        $t = $l.Trim()
        if ($t -match '^\[(.+)\]$') { $sec = $Matches[1]; continue }
        if ($sec -ieq 'LP1Test' -and $t -match '^Redirect\s*=\s*(.*)$') { $old = $Matches[1].Trim() }
    }
    if ($old) {
        Add-Content (Join-Path $g 'LPC.redirect.bak') ("[{0}] [LP1Test] Redirect={1}" -f (Get-Date -Format 'yyyy-MM-dd HH:mm:ss'), $old) -Encoding ascii
        Set-IniValue $ini 'LP1Test' 'Redirect' ''
        Say "LPC.ini [LP1Test] Redirect cleared for '$Warp' (was '$old'; saved in LPC.redirect.bak; -KeepRedirect keeps it)"
    }
}

# XliveSetup 2026-12-24: a copy never touches the player's own save or config.ini (Documents\CAPCOM\LOST PLANET 2):
# its own folder through LPCNet.ini [Net] SaveRoot + ProfileName and an xlive.dll that knows them. saveguard.py ensure
# sets that up (seeds the folder once from a copy of Player1's); a copy it can't set up does not start.
$sg = & python (Join-Path $PSScriptRoot 'saveguard.py') ensure $Copy 2>&1
$sgRc = $LASTEXITCODE
foreach ($l in $sg) { Say "$l" }
if ($sgRc -ne 0) { Say "refused: game\$Copy is not set up with its own save folder (see the saveguard line above)"; exit 1 }

# Pipeline2 2026-12-02: the machine-wide copy budget. pool.py slot wait blocks until this copy may start: at most
# SLOT_CAP (10) test copies at once (LP2 + LP1; 2 while Chris plays, as before), merge-train starts first, slots a
# running train still needs are held for it. Prints its own "slot: ..." lines; exit 0 = go, 5 = no slot after -MaxWait.
# Never closes anything. When Python can't run, the old wait below (only the while-Chris-plays cap) is used.
$slotTicket = $false
$slotRc = $null
try {
    $pyArgs = @((Join-Path $PSScriptRoot 'pool.py'), 'slot', 'wait', $Copy, '--max-wait', $MaxWait, '--owner', $PID)
    if ($Priority -ne 'auto') { $pyArgs += @('--prio', $Priority) }
    & python @pyArgs | ForEach-Object { Say "$_" }
    $slotRc = $LASTEXITCODE
} catch { $slotRc = $null; Say "slot: pool.py slot wait couldn't run ($($_.Exception.Message)): only the while-Chris-plays cap applies" }
if ($slotRc -eq 5) { Say "refused: no copy slot after $MaxWait s (pool.py list shows the queue)"; exit 5 }
if ($slotRc -eq 1) { Say "refused: the copy slot queue refused this start (see the slot line above)"; exit 1 }
if ($slotRc -eq 0) { $slotTicket = $true }
elseif ($null -ne $slotRc) { Say "slot: pool.py slot wait exit ${slotRc}: only the while-Chris-plays cap applies" }

# Pipeline 2026-11-29: while Chris plays, at most $MaxCopiesWhileChris test copies run: wait for one to end
# (Pipeline2: pool.py's slot wait already holds this cap; this loop is the fallback when it couldn't run)
$waitT0 = Get-Date; $waitSaid = $false
while (-not $slotTicket) {
    $s = CopyState
    if (-not $s.Chris.Count -or $s.Tests.Count -lt $MaxCopiesWhileChris) { break }
    $waited = [int]((Get-Date) - $waitT0).TotalSeconds
    if (-not $waitSaid) {
        Say ("Chris's game runs (pid {0}) and {1} test copies already run ({2}): waiting (at most {3} s) instead of starting another" -f ($s.Chris.Id -join ','), $s.Tests.Count, (($s.Tests | ForEach-Object { $_.Name }) -join ', '), $MaxWait)
        $waitSaid = $true
    }
    if ($waited -ge $MaxWait) { Say "refused: still $($s.Tests.Count) test copies running while Chris plays after $waited s"; exit 5 }
    Start-Sleep -Seconds 10
}
if ($waitSaid) { Say ("waited {0} s: starting now" -f [int]((Get-Date) - $waitT0).TotalSeconds) }

$before = Fg
try { $gamePid = [GateWin]::Start($exe, $g) }
finally { if ($slotTicket) { try { & python (Join-Path $PSScriptRoot 'pool.py') slot done $Copy | Out-Null } catch {} } }  # Pipeline2: the running game counts from here on
HoldProcess $gamePid
Say ("started pid {0} (SW_SHOWNOACTIVATE); foreground before: pid {1} '{2}'" -f $gamePid, $before.Pid, $before.Title)

if ($Warp) {
    $warpFile = Join-Path $g 'LPC.warp'
    if ((Test-Path $warpFile) -and (fsutil hardlink list $warpFile | Measure-Object).Count -gt 1) { Say "LPC.warp is a hard link: not written"; $Warp = '' }
}
$watchFor = [Math]::Max($GuardSeconds, 0)
$pushes = 0
if ($Warp -and $WarpDelay -lt $watchFor) {
    $pushes += Watch $gamePid $WarpDelay $before
    Set-Content (Join-Path $g 'LPC.warp') $Warp -Encoding ascii -NoNewline; Say "LPC.warp <- '$Warp'"
    $pushes += Watch $gamePid ($watchFor - $WarpDelay) (Fg)
} else {
    $pushes += Watch $gamePid $watchFor $before
    if ($Warp) {
        if ($WarpDelay -gt $watchFor) { Start-Sleep -Seconds ($WarpDelay - $watchFor) }
        Set-Content (Join-Path $g 'LPC.warp') $Warp -Encoding ascii -NoNewline; Say "LPC.warp <- '$Warp'"
    }
}
if ($Guard) {
    $argList = "-NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -File `"$PSCommandPath`" -Copy $Copy -WatchPid $gamePid"
    $gp = Start-Process powershell -ArgumentList $argList -WindowStyle Hidden -PassThru
    Say "guard: background watcher pid $($gp.Id) for the whole session"
}
if (-not (Get-Process -Id $gamePid -ErrorAction SilentlyContinue)) {  # Hush 2026-11-08: died during the start
    Say ("result: pid {0} {1}" -f $gamePid, (ExitText $gamePid))
    exit 4
}
$after = Fg
$front = $after.Pid -eq $gamePid
# Guard2 2026-11-24: is the copy's window out of Alt+Tab and the taskbar (a DLL build with [Dev] HideWindow)?
try { $mw = (Get-Process -Id $gamePid -ErrorAction Stop).MainWindowHandle } catch { $mw = [IntPtr]::Zero }
if ($mw -ne [IntPtr]::Zero) {
    if ([GateWin]::Hidden($mw)) { Say "window $mw is hidden from Alt+Tab and the taskbar (tool window, never activates)" }
    else { Say "WARNING: window $mw is IN Alt+Tab and on the taskbar (DLL build without Guard2's HideWindow, or [Dev] HideWindow=0): install a current build" }
}
Say ("result: pid {0}, {1} push-back(s) in {2} s, foreground now pid {3} '{4}' ({5})" -f $gamePid, $pushes, $watchFor, $after.Pid, $after.Title, $(if ($front) { 'THIS COPY' } else { 'not this copy' }))
if ($front) { exit 3 } else { exit 0 }
