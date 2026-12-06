<#
Lost Planet Combined - tester setup (Kit, 2026-12-04). Started by Setup.bat next to this kit.

What it does, in order (each step is remembered; run it again to resume after a stop, a crash or a closed window):
  1. find   your Steam installs of Lost Planet 2 and Lost Planet (Extreme Condition): you confirm each one or browse
            to another folder (a Windows folder window; LP1 may also be a DVD/retail install). -LP2 / -LP1 / -Target /
            -Yes skip every question and window (scripted runs).
  2. copy   the Lost Planet 2 folder to a NEW folder (<Target>\game). Your Steam folders are only read, never changed.
  3. unwrap the copy's LP2DX11.exe with Steamless (keeps LP2DX11.original.exe) and sets its 4 GB flag
  4. files  our DLLs and settings go into the copy
  5. lp1    builds the LP1 content from YOUR Lost Planet 1 files into the copy (the long step: about 15-45 min, Missions 0 and 1 after 5-10)
  6. finish launcher + desktop shortcut

  powershell -ExecutionPolicy Bypass -File setup\Setup.ps1 [-Target <folder>] [-LP2 <folder>] [-LP1 <folder>]
             [-Steamless <Steamless.CLI.exe>] [-Yes] [-NoShortcut] [-SkipLp1] [-Redo <step>]

Stop cleanly between two steps: create the file <Target>\setup\STOP (or press Ctrl+C; the step in progress resumes).
During step 5 the STOP file is passed on to the LP1 builder (<game>\lpc_build\STOP): it stops between two entries.

For the installer window (Setup.exe, shell\kit\installer\):
  -Detect   checks the three folders with the same rules as step 1 (Steam libraries, LP2 exe / version / nativePC,
            lp1_check.py, install folder, free space, what a previous run finished), prints ONE JSON object and exits 0.
            Uses -LP2 / -LP1 / -Target when given. Writes nothing, never opens a window. -NoSteam: don't look in Steam.
  status    every run writes <Target>\setup\status.json (atomically) on each step, builder progress line, stop, failure
            and the end: {v, pid, time, step, stepNo, title, state, copyTotal, build{done,total,minLeft,line}, m0m1,
            play, error{what,fix}, log, target, game}. state = running | done | partial | stopped | failed.
#>
param(
    [string]$Target,
    [string]$LP2,
    [string]$LP1,
    [string]$Steamless,
    [switch]$Yes,          # answer every question with the default (no prompts)
    [switch]$NoShortcut,
    [switch]$SkipLp1,
    [string]$Redo,         # forget one step and do it again: copy, unwrap, files, lp1, finish
    [switch]$Detect,       # print the folder checks as JSON and exit (installer window)
    [switch]$NoSteam       # -Detect / step 1: don't search the Steam libraries (tests)
)
$ErrorActionPreference = "Stop"
$Kit = Split-Path $PSScriptRoot -Parent
$KitCfg = Get-Content (Join-Path $PSScriptRoot "kit.json") -Raw | ConvertFrom-Json
$kTimestamp = [uint32]0x4C57AB89

# One log line. Opened with full sharing and retried: another program reading setup.log (the installer window, an
# editor, a virus scanner, tail) must never make a log write fail; a line that still can't be written is dropped
# (Kit 2026-12-05: Add-Content's GetContentWriterIOError ended a GUI test run at the end of the copy step).
function Write-LogLine([string]$text) {
    if (-not $script:LogFile) { return }
    $b = [Text.Encoding]::Default.GetBytes(("[{0}] {1}" -f (Get-Date -Format "yyyy-MM-dd HH:mm:ss"), $text) + "`r`n")
    for ($i = 0; $i -lt 40; $i++) {
        try {
            $fs = New-Object IO.FileStream($script:LogFile, [IO.FileMode]::Append, [IO.FileAccess]::Write, ([IO.FileShare]::ReadWrite -bor [IO.FileShare]::Delete))
            try { $fs.Write($b, 0, $b.Length) } finally { $fs.Dispose() }
            return
        } catch { Start-Sleep -Milliseconds 50 }
    }
}
function Say([string]$text, [string]$color = "Gray") {
    Write-Host $text -ForegroundColor $color
    Write-LogLine $text
}

# ---------------------------------------------------------------- status.json for the installer window
# One small JSON file, rewritten whole (tmp + replace) so a reader never sees half of it.
$script:SetupStatus = [ordered]@{ v = 1; pid = $PID; time = ""; started = (Get-Date -Format "yyyy-MM-dd HH:mm:ss"); step = "find"; stepNo = 1; title = ""; state = "running";
                         copyTotal = 0; build = [ordered]@{ done = 0; total = 0; minLeft = -1; line = "" };
                         m0m1 = $false; play = $false; error = $null; log = ""; target = ""; game = "" }
function Write-Status {
    if (-not $script:SetupDirReady) { return }
    $script:SetupStatus.time = (Get-Date -Format "yyyy-MM-dd HH:mm:ss")
    $p = Join-Path $SetupDir "status.json"; $tmp = "$p.tmp"
    $json = $script:SetupStatus | ConvertTo-Json -Depth 4 -Compress
    for ($i = 0; $i -lt 5; $i++) {
        try {
            [IO.File]::WriteAllText($tmp, $json, (New-Object Text.UTF8Encoding $false))
            if (Test-Path $p) { [IO.File]::Replace($tmp, $p, [NullString]::Value) } else { [IO.File]::Move($tmp, $p) }
            return
        } catch { Start-Sleep -Milliseconds 50 }
    }
}
$script:StepIds = @{ "1" = "find"; "2" = "copy"; "3" = "unwrap"; "4" = "files"; "5" = "lp1"; "6" = "finish" }
function Step([string]$n, [string]$text) {
    Say ""; Say ("== Step {0}: {1}" -f $n, $text) "Cyan"
    # step 6 can run in the middle of step 5 (Missions 0/1 ready): the window keeps showing step 5 then
    if (-not ($n -eq "6" -and $script:SetupStatus.step -eq "lp1")) { $script:SetupStatus.step = $script:StepIds[$n]; $script:SetupStatus.stepNo = [int]$n; $script:SetupStatus.title = $text }
    Write-Status
}
function Fail([string]$what, [string]$fix) {
    Say ""; Say "SETUP STOPPED: $what" "Red"
    if ($fix) { Say "What to do: $fix" "Yellow" }
    Say "Run Setup.bat again afterwards: finished steps are skipped." "Yellow"
    if ($script:LogFile) { Say "Log: $script:LogFile" }
    $script:SetupStatus.state = "failed"; $script:SetupStatus.error = [ordered]@{ what = $what; fix = $fix }; Write-Status
    exit 1
}
# anything unexpected (a PowerShell error) still ends with a plain-words status for the window
trap {
    if ($Detect) { [Console]::Out.WriteLine((@{ error = "$($_.Exception.Message)" } | ConvertTo-Json -Compress)); exit 0 }
    $msg = $_.Exception.Message
    Say ""; Say "SETUP STOPPED: unexpected error: $msg" "Red"
    Say ("  at " + $_.InvocationInfo.PositionMessage) "DarkGray"
    $script:SetupStatus.state = "failed"
    $script:SetupStatus.error = [ordered]@{ what = "Setup hit an unexpected error: $msg"; fix = "Run setup again (it continues where it stopped). If it happens again, send us the setup log." }
    Write-Status
    exit 1
}
function Ask([string]$q, [bool]$default = $true) {
    if ($Yes) { return $default }
    $d = if ($default) { "Y/n" } else { "y/N" }
    $a = Read-Host "$q [$d]"
    if ([string]::IsNullOrWhiteSpace($a)) { return $default }
    return $a.Trim().ToLower().StartsWith("y")
}
function Full([string]$p) { return [IO.Path]::GetFullPath($p.Trim().Trim('"')) }

# ---------------------------------------------------------------- folder picker (never with -Yes)
# Windows' own folder dialog (IFileOpenDialog, the Explorer-style one; the old FolderBrowserDialog tree as fallback),
# owned by an invisible topmost window so it opens in front of the console. Needs an STA thread: Setup.bat starts
# PowerShell with -STA; when we are not STA, the dialog runs in its own STA runspace.
$script:PickerCode = @'
using System;
using System.Runtime.InteropServices;
using System.Windows.Forms;
public static class LpcPicker {
    [ComImport, Guid("DC1C5A9C-E88A-4dde-A5A1-60F82A20AEF7")] class FileOpenDialogCo {}
    [ComImport, Guid("43826D1E-E718-42EE-BC55-A1E261C37BFE"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    interface IShellItem {
        void BindToHandler(IntPtr pbc, ref Guid bhid, ref Guid riid, out IntPtr ppv);
        void GetParent(out IShellItem ppsi);
        void GetDisplayName(uint sigdn, [MarshalAs(UnmanagedType.LPWStr)] out string name);
        void GetAttributes(uint mask, out uint attribs);
        void Compare(IShellItem psi, uint hint, out int order);
    }
    [ComImport, Guid("42f85136-db7e-439c-85f1-e4075d135fc8"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    interface IFileOpenDialog {
        [PreserveSig] int Show(IntPtr owner);
        void SetFileTypes(uint n, IntPtr specs);
        void SetFileTypeIndex(uint i);
        void GetFileTypeIndex(out uint i);
        void Advise(IntPtr sink, out uint cookie);
        void Unadvise(uint cookie);
        void SetOptions(uint fos);
        void GetOptions(out uint fos);
        void SetDefaultFolder(IShellItem psi);
        void SetFolder(IShellItem psi);
        void GetFolder(out IShellItem psi);
        void GetCurrentSelection(out IShellItem psi);
        void SetFileName([MarshalAs(UnmanagedType.LPWStr)] string name);
        void GetFileName([MarshalAs(UnmanagedType.LPWStr)] out string name);
        void SetTitle([MarshalAs(UnmanagedType.LPWStr)] string title);
        void SetOkButtonLabel([MarshalAs(UnmanagedType.LPWStr)] string label);
        void SetFileNameLabel([MarshalAs(UnmanagedType.LPWStr)] string label);
        void GetResult(out IShellItem psi);
    }
    [DllImport("shell32.dll", CharSet = CharSet.Unicode, PreserveSig = false)]
    static extern void SHCreateItemFromParsingName(string path, IntPtr pbc, ref Guid riid, out IShellItem item);
    [DllImport("user32.dll")] static extern bool SetForegroundWindow(IntPtr hwnd);

    static Form Owner() {
        Form f = new Form();
        f.TopMost = true; f.ShowInTaskbar = false; f.FormBorderStyle = FormBorderStyle.None; f.Opacity = 0;
        f.StartPosition = FormStartPosition.CenterScreen; f.Size = new System.Drawing.Size(1, 1);
        f.Show(); f.Activate(); SetForegroundWindow(f.Handle);
        return f;
    }
    // the chosen folder, "" on Cancel; throws when no dialog can be shown
    public static string Pick(string title, string start, string ok) {
        Form owner = Owner();
        try {
            try {
                IFileOpenDialog d = (IFileOpenDialog)new FileOpenDialogCo();
                d.SetOptions(0x20 | 0x40 | 0x800);            // FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST
                d.SetTitle(title);
                if (!string.IsNullOrEmpty(ok)) d.SetOkButtonLabel(ok);
                if (!string.IsNullOrEmpty(start) && System.IO.Directory.Exists(start)) {
                    Guid iid = typeof(IShellItem).GUID; IShellItem si;
                    SHCreateItemFromParsingName(start, IntPtr.Zero, ref iid, out si);
                    d.SetFolder(si);
                }
                int hr = d.Show(owner.Handle);
                if (hr == unchecked((int)0x800704C7)) return "";   // ERROR_CANCELLED
                if (hr != 0) Marshal.ThrowExceptionForHR(hr);
                IShellItem r; d.GetResult(out r);
                string path; r.GetDisplayName(0x80058000, out path); // SIGDN_FILESYSPATH
                return path;
            } catch (InvalidCastException) {
            } catch (COMException) {
            }
            using (FolderBrowserDialog fb = new FolderBrowserDialog()) {
                fb.Description = title; fb.ShowNewFolderButton = true;
                if (!string.IsNullOrEmpty(start) && System.IO.Directory.Exists(start)) fb.SelectedPath = start;
                return fb.ShowDialog(owner) == DialogResult.OK ? fb.SelectedPath : "";
            }
        } finally { owner.Close(); owner.Dispose(); }
    }
}
'@
$script:PickerReady = $false
function Pick-Folder([string]$title, [string]$start, [string]$ok = "Select folder") {
    # the chosen folder, $null on Cancel; falls back to a typed answer when no dialog can be shown
    try {
        if ([Threading.Thread]::CurrentThread.GetApartmentState() -eq "STA") {
            if (-not $script:PickerReady) {
                Add-Type -AssemblyName System.Windows.Forms, System.Drawing
                Add-Type -TypeDefinition $script:PickerCode -ReferencedAssemblies System.Windows.Forms, System.Drawing
                $script:PickerReady = $true
            }
            $r = [LpcPicker]::Pick($title, $start, $ok)
        } else {
            $ps = [PowerShell]::Create()
            $ps.Runspace = [RunspaceFactory]::CreateRunspace(); $ps.Runspace.ApartmentState = "STA"; $ps.Runspace.Open()
            [void]$ps.AddScript({ param($code, $t, $s, $o)
                Add-Type -AssemblyName System.Windows.Forms, System.Drawing
                Add-Type -TypeDefinition $code -ReferencedAssemblies System.Windows.Forms, System.Drawing
                [LpcPicker]::Pick($t, $s, $o) }).AddArgument($script:PickerCode).AddArgument($title).AddArgument($start).AddArgument($ok)
            $r = @($ps.Invoke())[0]
            if ($ps.Streams.Error.Count) { throw $ps.Streams.Error[0].Exception }
            $ps.Dispose()
        }
    } catch {
        Say "(no folder dialog here: $($_.Exception.Message); type the folder instead)" "Yellow"
        $r = Read-Host "$title (Enter = cancel)"
    }
    if ([string]::IsNullOrWhiteSpace($r)) { return $null }
    return (Full $r)
}
function Use-Or-Browse([string]$what, [string]$path) {
    # "Found X at Y. Use it? [Y]es / [B]rowse": $true = use it, $false = browse
    while ($true) {
        $a = Read-Host "$what`: $path. Use it? [Y]es / [B]rowse"
        if ([string]::IsNullOrWhiteSpace($a) -or $a.Trim().ToLower().StartsWith("y")) { return $true }
        if ($a.Trim().ToLower().StartsWith("b")) { return $false }
    }
}
function Inside([string]$child, [string]$parent) {
    $c = (Full $child).TrimEnd('\') + '\'; $p = (Full $parent).TrimEnd('\') + '\'
    return $c.StartsWith($p, [StringComparison]::OrdinalIgnoreCase)
}
function Has-Text([string]$path, [string]$text) {   # an ASCII marker anywhere in a binary file
    $b = [IO.File]::ReadAllBytes($path)
    $s = [Text.Encoding]::GetEncoding(28591).GetString($b)
    return $s.Contains($text)
}
function Exe-Stamp([string]$path) {
    $fs = [IO.File]::OpenRead($path)
    try { $b = New-Object byte[] 4096; [void]$fs.Read($b, 0, 4096) } finally { $fs.Close() }
    $pe = [BitConverter]::ToInt32($b, 0x3C)
    return [pscustomobject]@{ Timestamp = [BitConverter]::ToUInt32($b, $pe + 8); SizeOfImage = [BitConverter]::ToUInt32($b, $pe + 24 + 56);
                              Flags = [BitConverter]::ToUInt16($b, $pe + 22) }
}

# ---------------------------------------------------------------- Steam libraries
function Steam-Libraries {
    $roots = @()
    foreach ($k in "HKCU:\Software\Valve\Steam", "HKLM:\SOFTWARE\WOW6432Node\Valve\Steam", "HKLM:\SOFTWARE\Valve\Steam") {
        try {
            $p = Get-ItemProperty $k -ErrorAction Stop
            foreach ($n in "SteamPath", "InstallPath") { if ($p.$n) { $roots += ($p.$n -replace "/", "\") } }
        } catch {}
    }
    $libs = @()
    foreach ($r in ($roots | Select-Object -Unique)) {
        $libs += $r
        foreach ($vdf in @((Join-Path $r "steamapps\libraryfolders.vdf"), (Join-Path $r "config\libraryfolders.vdf"))) {
            if (-not (Test-Path $vdf)) { continue }
            foreach ($m in [regex]::Matches((Get-Content $vdf -Raw), '"path"\s+"([^"]+)"')) { $libs += ($m.Groups[1].Value -replace '\\\\', '\') }
        }
    }
    return @($libs | Where-Object { $_ -and (Test-Path (Join-Path $_ "steamapps\common")) } | ForEach-Object { Full $_ } | Select-Object -Unique)
}
function Find-Game([string]$exeName, [string[]]$preferred) {
    if ($NoSteam) { return $null }
    $hits = @()
    foreach ($lib in (Steam-Libraries)) {
        foreach ($d in (Get-ChildItem (Join-Path $lib "steamapps\common") -Directory -ErrorAction SilentlyContinue)) {
            if (Test-Path (Join-Path $d.FullName $exeName)) { $hits += $d.FullName }
        }
    }
    $best = $hits | Where-Object { $preferred -contains (Split-Path $_ -Leaf) } | Select-Object -First 1
    if (-not $best) { $best = $hits | Select-Object -First 1 }
    return $best
}

# ---------------------------------------------------------------- the rules for the three folders
# Step 1 and -Detect (the installer window) both use these: one place for every check. A problem is
# {what, fix} in plain words, $null = fine.
function Problem([string]$what, [string]$fix) { return [pscustomobject]@{ what = $what; fix = $fix } }
function Default-Target {
    $def = Join-Path (Split-Path $Kit -Parent) "LostPlanetCombined-Game"
    $prev = Join-Path $Kit "setup\last-target.txt"
    if (Test-Path $prev) { $t = (Get-Content $prev -Raw).Trim(); if ($t) { $def = $t } }
    return $def
}
function Resolve-Target([string]$p) {
    # a picked folder that already holds other things (e.g. D:\Games): the install goes into a new subfolder
    if ((Split-Path $p -Leaf) -eq "LostPlanetCombined-Game") { return $p }
    $items = @(Get-ChildItem -LiteralPath $p -Force -ErrorAction SilentlyContinue)
    # ours already: a previous run's progress, or at least its log (a first try that stopped in step 1)
    $ours = (Test-Path (Join-Path $p "setup\progress.json")) -or (Test-Path (Join-Path $p "setup\setup.log"))
    if ($items.Count -and -not $ours) { return (Join-Path $p "LostPlanetCombined-Game") }
    return $p
}
function Target-Problem([string]$t) {
    if ($t -match '\\steamapps(\\|$)') { return (Problem "This folder is inside a Steam library." "Pick a folder outside steamapps, e.g. D:\LostPlanetCombined-Game.") }
    $root = [IO.Path]::GetPathRoot($t)
    if (-not $root -or -not (Test-Path -LiteralPath $root)) { return (Problem "The drive $root doesn't exist." "Pick a folder on one of your drives.") }
    if (Test-Path -LiteralPath $t -PathType Leaf) { return (Problem "This is a file, not a folder." "Pick a folder.") }
    foreach ($sys in @($env:windir, $env:ProgramFiles, ${env:ProgramFiles(x86)})) {
        if ($sys -and (Inside $t $sys)) { return (Problem "Windows protects this folder (only admins may write there)." "Pick a folder of your own, e.g. D:\Games\LostPlanetCombined.") }
    }
    return $null
}
function Lp2-Problem([string]$p) {
    if (-not $p) { return (Problem "Lost Planet 2 was not found in your Steam libraries." "Click Browse and pick the Lost Planet 2 folder (the one with LP2DX11.exe).") }
    if (-not (Test-Path -LiteralPath $p -PathType Container)) { return (Problem "This folder doesn't exist." "Click Browse and pick the Lost Planet 2 folder.") }
    $exe = Join-Path $p "LP2DX11.exe"
    if (-not (Test-Path -LiteralPath $exe)) {
        $other = @(Get-ChildItem -LiteralPath $p -Filter "LP2*.exe" -ErrorAction SilentlyContinue | ForEach-Object { $_.Name })
        if ($other.Count) { return (Problem ("This folder has {0} but no LP2DX11.exe." -f ($other -join ", ")) "The kit needs the DX11 Steam version of Lost Planet 2.") }
        return (Problem "This folder has no LP2DX11.exe." "Pick the folder that contains LP2DX11.exe and nativePC (Steam: right-click Lost Planet 2 > Manage > Browse local files).")
    }
    $st = Exe-Stamp $exe
    if ($st.Timestamp -ne $kTimestamp) {
        $d = [DateTimeOffset]::FromUnixTimeSeconds($st.Timestamp).UtcDateTime.ToString("yyyy-MM-dd")
        return (Problem ("This Lost Planet 2 version (stamp 0x{0:X8}, {1}) isn't supported yet; the kit needs the Steam version (0x{2:X8}, 2010-08-03)." -f $st.Timestamp, $d, $kTimestamp) "Use the Steam version of Lost Planet 2. To help us support yours, send us the setup log (it has the exe's size and hash).")
    }
    if (-not (Test-Path (Join-Path $p "nativePC"))) { return (Problem "This folder has no nativePC folder (the game data)." "Verify the game files in Steam (Properties > Installed Files > Verify).") }
    return $null
}
function Overlap-Problem([string]$t, [string]$lp2) {
    if ($t -and $lp2 -and ((Inside $t $lp2) -or (Inside $lp2 $t))) { return (Problem "The install folder and the Lost Planet 2 folder overlap." "Pick an install folder outside $lp2.") }
    return $null
}
function Lp1-Check([string]$folder) {
    # the LP1 builder's own view of a folder (kit Python + setup\lp1_check.py): layout, missing files, version
    $py = Join-Path $Kit "python\python.exe"
    if (-not (Test-Path $py)) {
        if ($Detect) { return [pscustomobject]@{ error = "the kit's Python is missing ($py)"; layout = $null; missing = @() } }
        Fail "The kit's Python is missing ($py)." "Unpack the whole kit zip again."
    }
    $eap = $ErrorActionPreference; $ErrorActionPreference = "Continue"
    $out = & $py -I -B (Join-Path $PSScriptRoot "lp1_check.py") $folder 2>&1 | Out-String
    $ErrorActionPreference = $eap
    try { return ($out | ConvertFrom-Json) } catch {
        if ($Detect) { return [pscustomobject]@{ error = "checking the folder failed: $out"; layout = $null; missing = @() } }
        Fail "Checking the Lost Planet 1 folder failed: $out" "Send us $script:LogFile."
    }
}
function Lp1-Problem($c) {
    # $c = Lp1-Check's result
    if (-not $c) { return (Problem "Lost Planet: Extreme Condition was not found in your Steam libraries." "Click Browse and pick its folder (Steam, DVD or retail install; the one that contains nativePC).") }
    if (-not $c.layout) {
        if ($c.error -and $c.error -notlike "no nativePC*") { return (Problem "Checking this folder failed: $($c.error)." "Unpack the whole kit zip again; if that doesn't help, send us the setup log.") }
        return (Problem "This folder has no Lost Planet 1 game data (nativePC\ZZPack1)." "Pick the game's main folder, the one that contains nativePC.")
    }
    $miss = @($c.missing)
    if ($miss.Count) {
        $why = if (@($miss | Where-Object { $_ -like "*LostPlanetDX10.exe" }).Count) { " LostPlanetDX10.exe is needed too: the converters read LP1's tables from it (a DX9-only copy can't be converted yet)." } else { "" }
        return (Problem ("{0} Lost Planet 1 file(s) are missing, e.g. {1}." -f $miss.Count, (Split-Path $miss[0] -Leaf)) ("Repair or reinstall Lost Planet: Extreme Condition (Steam: Verify), or pick a complete copy.$why"))
    }
    return $null
}
function Space-Info([string]$t, [string]$lp2) {
    # bytes: LP2 to copy (minus what a previous run copied) + 8 GB for the LP1 content (5.7 GB) and its build folder
    $need = 0; if ($lp2 -and (Test-Path -LiteralPath $lp2)) { $need = (Get-ChildItem -LiteralPath $lp2 -Recurse -File -ErrorAction SilentlyContinue | Measure-Object Length -Sum).Sum }
    $g = Join-Path $t "game"
    $have = 0; if (Test-Path -LiteralPath $g) { $have = (Get-ChildItem -LiteralPath $g -Recurse -File -ErrorAction SilentlyContinue | Measure-Object Length -Sum).Sum }
    $free = -1; $drive = [IO.Path]::GetPathRoot($t)
    try { $free = (New-Object IO.DriveInfo $drive).AvailableFreeSpace } catch {}
    return [pscustomobject]@{ lp2 = [double]$need; have = [double]$have; want = [double]([Math]::Max([double]0, [double]$need - [double]$have) + 8GB); free = [double]$free; drive = $drive.TrimEnd('\') }
}

# ---------------------------------------------------------------- progress
function Load-State { if (Test-Path $script:StateFile) { return (Get-Content $script:StateFile -Raw | ConvertFrom-Json) } ; return [pscustomobject]@{} }
function Done([string]$step) { return [bool]($script:State.PSObject.Properties.Name -contains $step -and $script:State.$step) }
function Mark([string]$step) {
    $script:State | Add-Member -NotePropertyName $step -NotePropertyValue (Get-Date -Format "yyyy-MM-dd HH:mm:ss") -Force
    $script:State | ConvertTo-Json | Set-Content -Path $script:StateFile -Encoding UTF8
}
function Check-Stop([string]$before) {
    if (Test-Path $script:StopFile) {
        Say "STOP file found ($script:StopFile): stopping before '$before'. Delete it and run Setup.bat to go on." "Yellow"
        $script:SetupStatus.state = "stopped"; Write-Status
        exit 3
    }
}

# ================================================================ -Detect: the folder checks as JSON (installer window)
if ($Detect) {
    $t = if ($Target) { Resolve-Target (Full $Target) } else { Default-Target }
    $t = Full $t
    $prevState = $null
    $pj = Join-Path $t "setup\progress.json"
    if (Test-Path $pj) { try { $prevState = Get-Content $pj -Raw | ConvertFrom-Json } catch {} }
    $r = [ordered]@{ kit = $Kit; lp2 = $null; lp1 = $null; target = $null }
    # Lost Planet 2: -LP2, else the previous run's choice, else Steam
    $p2 = $LP2; $auto = $false
    if (-not $p2 -and $prevState -and $prevState.lp2Path) { $p2 = $prevState.lp2Path }
    if (-not $p2) { $p2 = Find-Game "LP2DX11.exe" @("Lost Planet 2"); $auto = [bool]$p2 }
    if ($p2) { $p2 = Full $p2 }
    $pr = Lp2-Problem $p2
    $r.lp2 = [ordered]@{ path = $p2; found = $auto; ok = (-not $pr); problem = $pr.what; fix = $pr.fix }
    # Lost Planet 1
    $p1 = $LP1; $auto = $false
    if (-not $p1 -and $prevState -and $prevState.lp1Path) { $p1 = $prevState.lp1Path }
    if (-not $p1) { $p1 = Find-Game "LostPlanetDX10.exe" @("lost planet extreme condition", "Lost Planet Extreme Condition"); $auto = [bool]$p1 }
    $c = $null
    if ($p1) {
        $p1 = Full $p1
        if (Test-Path -LiteralPath $p1 -PathType Container) { $c = Lp1-Check $p1 }
        else { $c = [pscustomobject]@{ layout = $null; error = "no nativePC"; missing = @() } }
    }
    $pr = Lp1-Problem $c
    $root = if ($c -and $c.root) { $c.root } else { $p1 }
    $r.lp1 = [ordered]@{ path = $root; found = $auto; ok = (-not $pr); problem = $pr.what; fix = $pr.fix;
                         version = $(if ($c) { $c.version } else { $null }); optionalMissing = @($(if ($c) { $c.optional_missing } else { @() })) }
    # install folder
    $pr = Target-Problem $t
    if (-not $pr) { $pr = Overlap-Problem $t $(if ($r.lp2.ok) { $p2 } else { $null }) }
    if (-not $pr -and $p1 -and ((Inside $t $p1) -or (Inside $p1 $t))) { $pr = Problem "The install folder and the Lost Planet 1 folder overlap." "Pick an install folder outside $p1." }
    $done = @()
    if ($prevState) { foreach ($s in "copy", "unwrap", "files", "lp1", "finish") { if ($prevState.PSObject.Properties.Name -contains $s -and $prevState.$s) { $done += $s } } }
    $sp = Space-Info $t $(if ($r.lp2.ok) { $p2 } else { $null })
    if (-not $pr -and $r.lp2.ok -and -not ($done -contains "copy") -and $sp.free -ge 0 -and $sp.free -lt $sp.want) {
        $pr = Problem ("Not enough free space on {0} (needs {1:N1} GB, {2:N1} GB free)." -f $sp.drive, ($sp.want / 1GB), ($sp.free / 1GB)) "Free some space or pick a folder on another drive."
    }
    $r.target = [ordered]@{ path = $t; ok = (-not $pr); problem = $pr.what; fix = $pr.fix; exists = (Test-Path -LiteralPath $t);
                            resume = [bool]$prevState; done = $done;
                            m0m1 = (Test-Path (Join-Path $t "game\lpc_build\m0m1.ready")); launcher = (Test-Path (Join-Path $t "LostPlanetCombined.exe"));
                            lp2Bytes = $sp.lp2; haveBytes = $sp.have; needBytes = $sp.want; freeBytes = $sp.free; drive = $sp.drive;
                            cores = [Environment]::ProcessorCount }
    # ASCII only (\uXXXX), so any console code page carries non-English folder names intact
    $j = [regex]::Replace(($r | ConvertTo-Json -Depth 5 -Compress), '[^\x00-\x7F]', { param($m) '\u{0:x4}' -f [int][char]$m.Value })
    [Console]::Out.WriteLine($j)
    exit 0
}

# ================================================================ 0. where
Write-Host ""
Write-Host "Lost Planet Combined - tester setup" -ForegroundColor White
Write-Host "Builds a separate, playable copy from YOUR OWN Steam games. Your Steam folders are never changed." -ForegroundColor Gray
if (-not $Target) {
    $def = Default-Target
    if ($Yes -or (Use-Or-Browse "Install folder (about 25 GB; a new folder is made if needed)" $def)) { $Target = $def }
    else {
        $start = Split-Path $def -Parent
        while (-not $Target) {
            $p = Pick-Folder "Select the install folder for Lost Planet Combined (new or empty, about 25 GB free)" $start
            if (-not $p) { Fail "No install folder chosen." "Run Setup.bat again and pick (or accept) an install folder." }
            $pr = Target-Problem $p
            if ($pr) { Say "$p`: $($pr.what) $($pr.fix)" "Yellow"; $start = $p; continue }
            $Target = Resolve-Target $p
        }
    }
}
$Target = Full $Target
$Game = Join-Path $Target "game"
$SetupDir = Join-Path $Target "setup"
$pr = Target-Problem $Target
if ($pr) { Fail "Install folder $Target`: $($pr.what)" $pr.fix }
New-Item -ItemType Directory -Force $SetupDir | Out-Null
$script:SetupDirReady = $true
Set-Content -Path (Join-Path $Kit "setup\last-target.txt") -Value $Target -ErrorAction SilentlyContinue
$script:LogFile = Join-Path $SetupDir "setup.log"
$script:StateFile = Join-Path $SetupDir "progress.json"
$script:StopFile = Join-Path $SetupDir "STOP"
$script:SetupStatus.log = $script:LogFile; $script:SetupStatus.target = $Target; $script:SetupStatus.game = $Game
$script:State = Load-State
if ($Redo) { $script:State.PSObject.Properties.Remove($Redo.ToLower()); $script:State | ConvertTo-Json | Set-Content $script:StateFile -Encoding UTF8 }
Say "Kit: $Kit"
Say "Install folder: $Target"

# ================================================================ 1. find the games
Step 1 "find Lost Planet 2 and Lost Planet 1"
$lp2Title = "Select your Lost Planet 2 folder (the one with LP2DX11.exe)"
$lp1Title = "Select your Lost Planet: Extreme Condition folder (LostPlanetDX10.exe)"
function Log-Only([string]$text) { Write-LogLine $text }
function Choose-LP2([string]$found) {
    if ($found) { if (Use-Or-Browse "Found Lost Planet 2 at" $found) { return $found } ; $start = $found }
    else { Say "Lost Planet 2 was not found in your Steam libraries: pick its folder in the window that opens." "Yellow"; $start = $null }
    while ($true) {
        $p = Pick-Folder $lp2Title $start
        if (-not $p) { Fail "No Lost Planet 2 folder chosen." "Install Lost Planet 2 (Steam version), or run Setup.bat again and pick its folder." }
        if (Test-Path (Join-Path $p "LP2DX11.exe")) { return $p }
        $pr = Lp2-Problem $p
        Say "$p`: $($pr.what) $($pr.fix)" "Yellow"
        $start = $p
    }
}
function Choose-LP1([string]$found) {
    if ($found) { if (Use-Or-Browse "Found Lost Planet: Extreme Condition at" $found) { return $found } ; $start = $found }
    else { Say "Lost Planet: Extreme Condition was not found in your Steam libraries: pick its folder (Steam, DVD or retail install) in the window that opens." "Yellow"; $start = $null }
    while ($true) {
        $p = Pick-Folder $lp1Title $start
        if (-not $p) { Fail "No Lost Planet 1 folder chosen." "Install Lost Planet: Extreme Condition, or run Setup.bat again and pick its folder (or use -SkipLp1)." }
        $c = Lp1-Check $p
        if ($c.layout) { return $c.root }
        $pr = Lp1-Problem $c
        Say "$p`: $($pr.what) $($pr.fix)" "Yellow"
        $start = $p
    }
}

# Lost Planet 2: -LP2, else the last run's choice, else Steam (confirm or browse), else browse
if (-not $LP2) { $LP2 = $script:State.lp2Path }
if (-not $LP2) {
    $found = Find-Game "LP2DX11.exe" @("Lost Planet 2")
    if ($Yes) { $LP2 = $found } else { $LP2 = Choose-LP2 $found }
    if (-not $LP2) { Fail "Lost Planet 2 was not found." "Install Lost Planet 2 (Steam version), or run Setup.bat -LP2 <its folder>." }
}
$LP2 = Full $LP2
$lp2Exe = Join-Path $LP2 "LP2DX11.exe"
if (Test-Path $lp2Exe) {
    $st = Exe-Stamp $lp2Exe
    $lp2Date = [DateTimeOffset]::FromUnixTimeSeconds($st.Timestamp).UtcDateTime.ToString("yyyy-MM-dd")
    Log-Only ("LP2 exe {0}: stamp 0x{1:X8} ({2}), {3} bytes, SHA-256 {4}" -f $lp2Exe, $st.Timestamp, $lp2Date, (Get-Item $lp2Exe).Length, (Get-FileHash $lp2Exe -Algorithm SHA256).Hash)
}
$pr = Lp2-Problem $LP2
if ($pr) { Fail "Lost Planet 2 folder $LP2`: $($pr.what)" $pr.fix }
$pr = Overlap-Problem $Target $LP2
if ($pr) { Fail $pr.what $pr.fix }
Say "Lost Planet 2: $LP2" "Green"

# Lost Planet 1: the same, identified by the data the LP1 builder needs (any install: Steam, DVD, retail)
if (-not $SkipLp1) {
    if (-not $LP1) { $LP1 = $script:State.lp1Path }
    if (-not $LP1) {
        $found = Find-Game "LostPlanetDX10.exe" @("lost planet extreme condition", "Lost Planet Extreme Condition")
        if ($Yes) { $LP1 = $found } else { $LP1 = Choose-LP1 $found }
        if (-not $LP1) { Fail "Lost Planet: Extreme Condition was not found." "Install it, or run Setup.bat -LP1 <its folder> (or -SkipLp1)." }
    }
    $c = Lp1-Check (Full $LP1)
    if (-not $c.layout) { $pr = Lp1-Problem $c; Fail "Lost Planet 1 folder $LP1`: $($pr.what)" $pr.fix }
    $LP1 = $c.root
    Log-Only ("LP1 {0}: layout {1}, version {2}, exes: {3}" -f $LP1, $c.layout, $c.version, ($c.exes -join ", "))
    foreach ($f in $c.files.PSObject.Properties) {
        $v = $f.Value; Log-Only ("  {0}: {1} bytes, SHA-256 {2}{3}" -f $v.path, $v.size, $v.sha256, $(if ($v.stamp) { ", stamp " + $v.stamp } else { "" }))
    }
    if ($c.missing.Count) {
        Say "Your Lost Planet 1 folder lacks files the LP1 build needs:" "Red"
        $shown = 0
        foreach ($m in $c.missing) { if ($shown -lt 12) { Say "  missing: $m" "Red"; $shown++ } else { Log-Only "  missing: $m" } }
        if ($c.missing.Count -gt 12) { Say ("  ... and {0} more (all listed in {1})" -f ($c.missing.Count - 12), $script:LogFile) "Red" }
        $why = if (@($c.missing | Where-Object { $_ -like "*LostPlanetDX10.exe" }).Count) { " LostPlanetDX10.exe is needed too: the converters read LP1's tables from it (a DX9-only copy can't be converted yet)." } else { "" }
        Fail "Lost Planet 1 files are missing ($($c.missing.Count))." ("Repair or reinstall Lost Planet: Extreme Condition (Steam: Verify), or pick a complete copy.$why Or run Setup.bat -SkipLp1 for Lost Planet 2 only.")
    }
    foreach ($m in $c.optional_missing) { Say "  note: $m is missing; the parts made from it (cut-scenes / music) will be left out" "Yellow" }
    if ($c.version -ne "steam") { Say "Lost Planet 1 version: $($c.version). Only the Steam version is tested; the build is tried anyway (please send us the setup log)." "Yellow" }
    Say "Lost Planet 1: $LP1 ($($c.version) version)" "Green"
}
$script:State | Add-Member -NotePropertyName lp2Path -NotePropertyValue $LP2 -Force
$script:State | Add-Member -NotePropertyName lp1Path -NotePropertyValue $LP1 -Force
$script:State | ConvertTo-Json | Set-Content -Path $script:StateFile -Encoding UTF8

# ================================================================ 2. copy LP2
Check-Stop "copy"
Step 2 "copy Lost Planet 2 to $Game"
if (Done "copy") { Say "already done ($($script:State.copy))" }
else {
    $sp = Space-Info $Target $LP2   # LP2 + 8 GB for the LP1 content (5.7 GB) and its build folder (0.8 GB)
    $need = $sp.lp2; $free = $sp.free; $want = $sp.want
    $script:SetupStatus.copyTotal = $need; Write-Status
    Say ("Lost Planet 2 is {0:N1} GB; free on {1}: {2:N1} GB; this step and the LP1 step need about {3:N1} GB more." -f ($need / 1GB), $sp.drive, ($free / 1GB), ($want / 1GB))
    if ($free -ge 0 -and $free -lt $want) { Fail ("Not enough free space on drive {0} (need {1:N1} GB, free {2:N1} GB)." -f $sp.drive, ($want / 1GB), ($free / 1GB)) "Free some space or pick another install folder." }
    New-Item -ItemType Directory -Force $Game | Out-Null
    Say "Copying (robocopy; your Steam folder is only read). This takes a few minutes..."
    & robocopy.exe $LP2 $Game /E /COPY:DAT /DCOPY:T /R:2 /W:2 /XJ /NFL /NDL /NP /NJH /MT:8 | ForEach-Object { if ($_.Trim()) { Say ("  " + $_.Trim()) } }
    $rc = $LASTEXITCODE
    if ($rc -ge 8) { Fail "Copying Lost Planet 2 failed (robocopy exit code $rc)." "Check the disk and that the folders are readable, then run Setup.bat again (it continues where it stopped)." }
    Mark "copy"
    Say "copied" "Green"
}

# ================================================================ 3. unwrap the copy's exe
Check-Stop "unwrap"
Step 3 "unwrap LP2DX11.exe (Steamless) and set the 4 GB flag"
if (Done "unwrap") { Say "already done ($($script:State.unwrap))" }
else {
    $cli = $null
    $cands = @()
    if ($Steamless) { $cands += $Steamless }
    $cands += (Join-Path $Kit "Steamless\Steamless.CLI.exe"), (Join-Path $SetupDir "Steamless\Steamless.CLI.exe")
    foreach ($c in $cands) { if ($c -and (Test-Path $c)) { $cli = Full $c; break } }
    if (-not $cli -and $KitCfg.steamless.download) {
        $url = $KitCfg.steamless.url
        Say "Steamless (open source, by atom0s; licence CC BY-NC-ND 4.0) removes Steam's wrapper from YOUR copy of LP2DX11.exe."
        Say "The kit's Steamless folder is missing. Setup can download the official release:"
        Say "  $url ($($KitCfg.steamless.size_kb) KB)"
        if (-not (Ask "Download Steamless now?" $true)) {
            Fail "Steamless is needed." ("Download it yourself from {0}, unzip it, then run: Setup.bat -Steamless <folder>\Steamless.CLI.exe" -f $KitCfg.steamless.page)
        }
        $dl = Join-Path $SetupDir "Steamless"
        New-Item -ItemType Directory -Force $dl | Out-Null
        $zip = Join-Path $SetupDir "steamless.zip"
        [Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
        try { Invoke-WebRequest -Uri $url -OutFile $zip -UseBasicParsing } catch { Fail "Downloading Steamless failed: $($_.Exception.Message)" ("Download it yourself from {0} and run: Setup.bat -Steamless <folder>\Steamless.CLI.exe" -f $KitCfg.steamless.page) }
        Expand-Archive -Path $zip -DestinationPath $dl -Force
        Remove-Item $zip
        $cli = Join-Path $dl "Steamless.CLI.exe"
    }
    if (-not $cli) { Fail "Steamless.CLI.exe was not found." ("Download Steamless from {0}, unzip it, then run: Setup.bat -Steamless <folder>\Steamless.CLI.exe" -f $KitCfg.steamless.page) }
    # the files we know (official v3.1.0.5): a different Steamless may unwrap differently; the exe check below catches that too
    $sdir = Split-Path $cli -Parent
    $bad = @()
    foreach ($p in $KitCfg.steamless.sha256.PSObject.Properties) {
        $f = Join-Path $sdir $p.Name
        if (-not (Test-Path $f)) { $bad += "$($p.Name) missing"; continue }
        if ((Get-FileHash $f -Algorithm SHA256).Hash -ne $p.Value) { $bad += "$($p.Name) differs" }
    }
    if ($bad.Count) {
        Say ("Steamless at {0} is not the release we tested ({1}): {2}" -f $sdir, $KitCfg.steamless.version, ($bad -join ", ")) "Yellow"
        if (-not (Ask "Use it anyway?" $false)) { Fail "Steamless check failed." ("Use the official {0} from {1}." -f $KitCfg.steamless.version, $KitCfg.steamless.page) }
    } else { Say "Steamless $($KitCfg.steamless.version): files check out (SHA-256)" "Green" }
    & powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot "prepare_exe.ps1") -GameDir $Game -Steamless $cli 2>&1 | ForEach-Object { Say ("  " + $_) }
    if ($LASTEXITCODE -ne 0) { Fail "Unwrapping LP2DX11.exe failed (see above)." "Run Setup.bat -Redo copy to copy a fresh LP2DX11.exe, then try again." }
    $st = Exe-Stamp (Join-Path $Game "LP2DX11.exe")
    if ($st.SizeOfImage -ne 0x01623000 -or -not ($st.Flags -band 0x20)) { Fail ("LP2DX11.exe is not as expected after unwrapping (size 0x{0:X8}, flags 0x{1:X4})." -f $st.SizeOfImage, $st.Flags) "Run Setup.bat -Redo copy, then again." }
    Mark "unwrap"
    Say "unwrapped, 4 GB flag on" "Green"
}

# ================================================================ 4. our files
Check-Stop "files"
Step 4 "install Lost Planet Combined's files into the copy"
if (Done "files") { Say "already done ($($script:State.files)); refreshing our DLLs only" }
$src = Join-Path $Kit "game-files"
foreach ($n in @("dinput8.dll", "xlive.dll")) {
    $p = Join-Path $Game $n
    $marker = if ($n -eq "xlive.dll") { "LPC xlive.dll" } else { "Lost Planet Combined" }
    if ((Test-Path $p) -and -not (Has-Text $p $marker)) {
        $bak = "$p.not-lpc"
        Say "  $n in the copy is not ours (another mod or GFWL file): kept as $(Split-Path $bak -Leaf)" "Yellow"
        Move-Item $p $bak -Force
    }
}
foreach ($f in (Get-ChildItem $src -File)) {
    $dst = Join-Path $Game $f.Name
    if ($f.Name -like "*.ini" -and (Test-Path $dst)) { Say "  $($f.Name): kept yours"; continue }
    Copy-Item $f.FullName $dst -Force
    Say "  $($f.Name)"
}
if (Test-Path (Join-Path $Game "xlive_dummy.dll")) { Say "  note: xlive_dummy.dll is in the copy; our xlive.dll uses it instead of its own offline layer" "Yellow" }
Mark "files"
# DirectX 9/10 pieces LP2 needs (fresh Windows installs lack them)
$sys = if ([Environment]::Is64BitOperatingSystem) { Join-Path $env:windir "SysWOW64" } else { Join-Path $env:windir "System32" }
$missing = @("D3DCompiler_42.dll", "XINPUT1_3.dll") | Where-Object { -not (Test-Path (Join-Path $sys $_)) }
if ($missing) {
    Say ("The DirectX June 2010 runtime is missing ({0})." -f ($missing -join ", ")) "Yellow"
    $dx = Join-Path $Game "directx_Jun2010\DXSETUP.exe"
    if ((Test-Path $dx) -and (Ask "Run DXSETUP from your Lost Planet 2 folder now (Windows asks for admin rights)?" $true)) {
        Start-Process -FilePath $dx -ArgumentList "/silent" -Verb RunAs -Wait
    } else { Say "Install it later: run directx_Jun2010\DXSETUP.exe in $Game." "Yellow" }
}

# ================================================================ 6 (function). launcher + shortcut
# Runs as soon as Missions 0 and 1 are converted (the rest keeps converting in this window), or after step 5.
function Do-Finish {
    Step 6 "launcher and shortcut"
    foreach ($f in (Get-ChildItem (Join-Path $Kit "launcher") -File)) {
        $dst = Join-Path $Target $f.Name
        if ($f.Name -like "*.ini" -and (Test-Path $dst)) { continue }
        Copy-Item $f.FullName $dst -Force
    }
    $launcher = Join-Path $Target "LostPlanetCombined.exe"
    $p = Start-Process -FilePath $launcher -ArgumentList @("--check", "--game", "`"$Game`"") -WorkingDirectory $Target -Wait -PassThru
    $problems = $p.ExitCode
    $llog = Join-Path $Target "LostPlanetCombined.log"
    if (Test-Path $llog) { Get-Content $llog | ForEach-Object { Say ("  " + $_) } }
    if ($problems -ne 0) { Say "The launcher's check found $problems problem(s) (above). The game may not start until they are fixed." "Yellow" }
    if (-not $NoShortcut) {
        $ws = New-Object -ComObject WScript.Shell
        foreach ($where in @([Environment]::GetFolderPath("Desktop"), $Target)) {
            $lnk = $ws.CreateShortcut((Join-Path $where "Lost Planet Combined.lnk"))
            $lnk.TargetPath = $launcher
            $lnk.WorkingDirectory = $Target
            $lnk.IconLocation = (Join-Path $Game "LP2DX11.exe") + ",0"
            $lnk.Save()
        }
        Say "shortcut 'Lost Planet Combined' on your desktop and in $Target" "Green"
    }
    Mark "finish"
    $script:SetupStatus.play = $true; Write-Status
}

# ---------------------------------------------------------------- the LP1 builder, shown live in this window
# build_all runs as a child process in this console (Ctrl+C / closing the window stop it too; Setup.bat resumes it).
# Its output goes to files that this loop prints; when <work>\m0m1.ready appears (Missions 0 and 1 done), step 6 runs
# and the user may play while the rest converts.
$script:Played = $false
function Tail-New($state) {
    # print what the builder wrote since last time (whole lines only)
    foreach ($k in "out", "err") {
        $fs = $state[$k]
        if (-not $fs) { continue }
        $buf = New-Object byte[] 65536
        $text = ""
        while (($n = $fs.Read($buf, 0, $buf.Length)) -gt 0) { $text += [Text.Encoding]::UTF8.GetString($buf, 0, $n) }
        if (-not $text) { continue }
        $text = $state[$k + "Rest"] + $text
        $lines = $text -split "`r?`n"
        $state[$k + "Rest"] = $lines[-1]
        if ($lines.Count -lt 2) { continue }
        foreach ($l in $lines[0..($lines.Count - 2)]) {
            if ($l -match '\[\s*(\d+)/(\d+)\]') {
                $state.done = [int]$Matches[1]; $state.total = [int]$Matches[2]
                # minutes left from the rate seen in THIS run (a resumed run starts at k > 0)
                if ($null -eq $state.k0) { $state.k0 = $state.done; $state.t0 = Get-Date }
                $b = $script:SetupStatus.build; $b.done = $state.done; $b.total = $state.total; $b.line = $l.Trim()
                $k = $state.done - $state.k0
                if ($k -ge 3) { $b.minLeft = [int][Math]::Ceiling(((Get-Date) - $state.t0).TotalMinutes / $k * ($state.total - $state.done)) }
                $state.dirty = $true
            }
            Say ("  " + $l)
        }
    }
    if ($state.dirty) { $state.dirty = $false; Write-Status }
}
function Run-Builder([string]$py, [string[]]$pyArgs, [string]$work) {
    $outF = Join-Path $SetupDir "build_all.out.txt"; $errF = Join-Path $SetupDir "build_all.err.txt"
    Remove-Item $outF, $errF -ErrorAction SilentlyContinue
    # a STOP left by the last stop (passed on from setup's STOP file below) would stop this run at once
    if (-not (Test-Path $script:StopFile)) { Remove-Item (Join-Path $work "STOP") -ErrorAction SilentlyContinue }
    $env:PYTHONUNBUFFERED = "1"
    $argLine = ($pyArgs | ForEach-Object { if ($_ -match '[\s"]') { '"' + ($_ -replace '"', '\"') + '"' } else { $_ } }) -join " "
    $proc = Start-Process -FilePath $py -ArgumentList $argLine -NoNewWindow -PassThru -RedirectStandardOutput $outF -RedirectStandardError $errF
    $null = $proc.Handle   # (PowerShell 5.1 forgets the exit code without this)
    $state = @{ out = $null; err = $null; outRest = ""; errRest = ""; done = 0; total = 0; k0 = $null; t0 = $null; dirty = $false }
    $t0 = Get-Date
    $marker = Join-Path $work "m0m1.ready"
    $workStop = Join-Path $work "STOP"
    while ($true) {
        # setup's STOP file stops the builder too (between two entries; it exits 3)
        if ((Test-Path $script:StopFile) -and -not (Test-Path $workStop)) {
            Say "STOP file found: the LP1 builder finishes the entries it is running, then stops." "Yellow"
            New-Item -ItemType Directory -Force $work | Out-Null
            Set-Content -Path $workStop -Value "from setup's STOP file"
        }
        foreach ($k in "out", "err") {
            $f = if ($k -eq "out") { $outF } else { $errF }
            if (-not $state[$k] -and (Test-Path $f)) { $state[$k] = [IO.File]::Open($f, "Open", "Read", "ReadWrite, Delete") }
        }
        Tail-New $state
        if (-not $script:Played -and (Test-Path $marker)) {
            $script:Played = $true
            if ($script:FinishBefore) { Say "(launcher and shortcut already set up)" } else { Do-Finish }
            $left = ""
            if ($state.done -gt 0 -and $state.total -gt $state.done) {
                $mins = [Math]::Ceiling(((Get-Date) - $t0).TotalMinutes / $state.done * ($state.total - $state.done))
                $left = " (about $mins min)"
            }
            Say ""
            Say "You can play Missions 0 and 1 now; the other stages keep converting in the background$left." "Green"
            Say "Start the game with the 'Lost Planet Combined' shortcut (or $(Join-Path $Target 'LostPlanetCombined.exe')). Stages still converting are greyed out." "Green"
            Say "Leave this window open, or close it and run Setup.bat later to finish." "Green"
            Say ""
            $script:SetupStatus.m0m1 = $true; $script:SetupStatus.play = $true; Write-Status
        }
        if ($proc.HasExited) { break }
        Start-Sleep -Milliseconds 700
    }
    $proc.WaitForExit()
    Tail-New $state
    foreach ($k in "out", "err") {
        if ($state[$k + "Rest"]) { Say ("  " + $state[$k + "Rest"]) }
        if ($state[$k]) { $state[$k].Close() }
    }
    return $proc.ExitCode
}

# ================================================================ 5. LP1 content
Check-Stop "lp1"
Step 5 "build the LP1 content from your Lost Planet 1 files (about 15-45 min; Missions 0 and 1 open as soon as they are converted, after 5-10 min)"
$script:FinishBefore = Done "finish"
if ($SkipLp1) { Say "skipped (-SkipLp1): only Lost Planet 2 will be playable" "Yellow" }
elseif (Done "lp1") { Say "already done ($($script:State.lp1))"; $script:SetupStatus.m0m1 = $true; Write-Status }
else {
    $py = Join-Path $Kit "python\python.exe"
    $tool = Join-Path $Kit ("lpc\" + $KitCfg.build.script)
    if (-not (Test-Path $py)) { Fail "The kit's Python is missing ($py)." "Unpack the whole kit zip again." }
    if (-not (Test-Path $tool)) { Fail "The kit's LP1 builder is missing ($tool)." "Unpack the whole kit zip again." }
    $out = Join-Path $Game "nativePC\lpc"
    $work = Join-Path $Game "lpc_build"
    $pyArgs = @("-I", "-u", $tool) + @($KitCfg.build.args | ForEach-Object { $_.Replace("{lp1}", $LP1).Replace("{lp2}", $Game).Replace("{out}", $out).Replace("{setup}", $SetupDir) })
    Say ("Running: python " + ($pyArgs -join " "))
    $t0 = Get-Date
    $rc = Run-Builder $py $pyArgs $work
    if ($rc -eq 3) { Say "The LP1 builder stopped on request. Run Setup.bat again to continue." "Yellow"; $script:SetupStatus.state = "stopped"; Write-Status; exit 3 }
    if ($rc -eq 1 -and (Test-Path (Join-Path $out "stages.txt"))) {
        # some steps failed (listed above), the rest is built: playable, minus what those steps make
        Say "Some LP1 build steps failed (listed above). The game is playable; those parts are missing." "Yellow"
        Say "Please send us $script:LogFile. Running Setup.bat again retries only the failed steps." "Yellow"
        $script:Lp1Partial = $true
    }
    elseif ($rc -ne 0) { Fail "Building the LP1 content failed (exit code $rc, see above and $script:LogFile)." "Send us the setup folder's setup.log. Running Setup.bat again resumes the build." }
    else {
        Mark "lp1"
        Say ("LP1 content built in {0:N0} min" -f ((Get-Date) - $t0).TotalMinutes) "Green"
    }
}

# ================================================================ 6. launcher + shortcut
Check-Stop "finish"
if ($script:Played) {
    # step 6 ran while the build went on: check again now that everything is converted (no new shortcut needed)
    $p = Start-Process -FilePath (Join-Path $Target "LostPlanetCombined.exe") -ArgumentList @("--check", "--game", "`"$Game`"") -WorkingDirectory $Target -Wait -PassThru
    if ($p.ExitCode -ne 0) { Say "The launcher's check found $($p.ExitCode) problem(s): see $(Join-Path $Target 'LostPlanetCombined.log')." "Yellow" }
} else { Do-Finish }
$launcher = Join-Path $Target "LostPlanetCombined.exe"
Say ""
Say "Done. Every stage is converted. Start the game with the 'Lost Planet Combined' shortcut (or $launcher)." "Green"
Say "Game folder: $Game   (README.md in the kit: how to play, dev keys, how to send feedback)"
$script:SetupStatus.step = "done"; $script:SetupStatus.stepNo = 7; $script:SetupStatus.play = $true
if (-not $SkipLp1) { $script:SetupStatus.m0m1 = $true }
if ($script:Lp1Partial) {
    $script:SetupStatus.state = "partial"
    $script:SetupStatus.error = [ordered]@{ what = "Some Lost Planet 1 build steps failed. The game is playable; the parts those steps make are missing."; fix = "Run setup again: it retries only the failed steps. If they fail again, send us the setup log." }
} else { $script:SetupStatus.state = "done" }
Write-Status
exit 0
