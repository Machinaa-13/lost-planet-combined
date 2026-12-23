# alttab.ps1 (Guard2 2026-11-24): lists the windows Windows shows in Alt+Tab and on the taskbar, in z-order, read only.
#   powershell -File work\gamecopy\alttab.ps1 [-All] [-Games]
# The rule (Raymond Chen's "which windows appear in the Alt+Tab list", plus the Windows 10/11 cloaking test):
#   visible, not DWM-cloaked (other virtual desktops / suspended UWP), the last active popup of its root owner, and
#   WS_EX_APPWINDOW, or neither WS_EX_TOOLWINDOW nor WS_EX_NOACTIVATE.
# -All also prints the visible top-level windows that are NOT in the list (with the reason); -Games only LP2 / LP1 ones.
# Output: one line per window, then "alt+tab: N windows, of them M game copies (pids ...)". Exit code = M (0 = no copy).
[CmdletBinding()]
param([switch]$All, [switch]$Games)
Add-Type -TypeDefinition @'
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using System.Text;
public static class AltTab {
    delegate bool EnumProc(IntPtr h, IntPtr l);
    [DllImport("user32.dll")] static extern bool EnumWindows(EnumProc f, IntPtr l);
    [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
    [DllImport("user32.dll")] static extern IntPtr GetAncestor(IntPtr h, uint f);
    [DllImport("user32.dll")] static extern IntPtr GetLastActivePopup(IntPtr h);
    [DllImport("user32.dll")] public static extern int GetWindowLongW(IntPtr h, int i);
    [DllImport("user32.dll")] public static extern int GetWindowThreadProcessId(IntPtr h, out int pid);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern int GetWindowTextW(IntPtr h, StringBuilder s, int n);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern int GetClassNameW(IntPtr h, StringBuilder s, int n);
    [DllImport("dwmapi.dll")] static extern int DwmGetWindowAttribute(IntPtr h, int a, out int v, int size);
    public static string Title(IntPtr h) { var s = new StringBuilder(256); GetWindowTextW(h, s, 256); return s.ToString(); }
    public static string Class(IntPtr h) { var s = new StringBuilder(256); GetClassNameW(h, s, 256); return s.ToString(); }
    public static int Pid(IntPtr h) { int p; GetWindowThreadProcessId(h, out p); return p; }
    // "" = in the Alt+Tab list, else why not
    public static string Why(IntPtr h) {
        if (!IsWindowVisible(h)) return "hidden";
        int cloaked = 0;
        if (DwmGetWindowAttribute(h, 14, out cloaked, 4) == 0 && cloaked != 0) return "cloaked";   // DWMWA_CLOAKED
        IntPtr walk = GetAncestor(h, 3), tryw;                                                       // GA_ROOTOWNER
        while ((tryw = GetLastActivePopup(walk)) != walk) { if (IsWindowVisible(tryw)) break; walk = tryw; }
        if (walk != h && tryw != h) return "owned / not the last active popup";
        int ex = GetWindowLongW(h, -20);
        if ((ex & 0x40000) != 0) return "";                           // WS_EX_APPWINDOW: always listed
        if ((ex & 0x80) != 0) return "WS_EX_TOOLWINDOW";
        if ((ex & 0x08000000) != 0) return "WS_EX_NOACTIVATE";
        return "";
    }
    public static List<IntPtr> TopLevel() { var l = new List<IntPtr>(); EnumWindows((h, p) => { l.Add(h); return true; }, IntPtr.Zero); return l; }
}
'@
$nGame = 0; $gamePids = @(); $n = 0
$exeOf = @{}
foreach ($h in [AltTab]::TopLevel()) {
    if (-not [AltTab]::IsWindowVisible($h)) { continue }
    $procId = [AltTab]::Pid($h)
    if (-not $exeOf.ContainsKey($procId)) { $exeOf[$procId] = try { (Get-Process -Id $procId -ErrorAction Stop).ProcessName } catch { '?' } }
    $exe = $exeOf[$procId]
    $isGame = $exe -eq 'LP2DX11' -or $exe -like 'LostPlanet*'
    $why = [AltTab]::Why($h)
    $title = [AltTab]::Title($h)
    $ex = [AltTab]::GetWindowLongW($h, -20)
    if ($why -eq '') {
        $n++
        if ($isGame) { $nGame++; $gamePids += $procId }
        if (-not $Games -or $isGame) { "IN   {0,-10} pid {1,-6} {2,-16} ex {3:X8} '{4}'{5}" -f $h, $procId, $exe, $ex, $title, $(if ($isGame) { '  <-- GAME COPY' } else { '' }) }
    } elseif (($All -and $title) -or ($Games -and $isGame)) {
        "out  {0,-10} pid {1,-6} {2,-16} ex {3:X8} '{4}' ({5})" -f $h, $procId, $exe, $ex, $title, $why
    }
}
"alt+tab: $n windows, of them $nGame game copies$(if ($nGame) { ' (pids ' + (($gamePids | Sort-Object -Unique) -join ', ') + ')' })"
exit $nGame
