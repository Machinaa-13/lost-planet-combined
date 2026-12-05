<#
Lost Planet Combined - tester setup (Kit, 2026-12-04). Started by Setup.bat next to this kit.

What it does, in order (each step is remembered; run it again to resume after a stop, a crash or a closed window):
  1. find   your Steam installs of Lost Planet 2 and Lost Planet (Extreme Condition) (or the folders you pass)
  2. copy   the Lost Planet 2 folder to a NEW folder (<Target>\game). Your Steam folders are only read, never changed.
  3. unwrap the copy's LP2DX11.exe with Steamless (keeps LP2DX11.original.exe) and sets its 4 GB flag
  4. files  our DLLs and settings go into the copy
  5. lp1    builds the LP1 content from YOUR Lost Planet 1 files into the copy (long: 1-2 hours)
  6. finish launcher + desktop shortcut

  powershell -ExecutionPolicy Bypass -File setup\Setup.ps1 [-Target <folder>] [-LP2 <folder>] [-LP1 <folder>]
             [-Steamless <Steamless.CLI.exe>] [-Yes] [-NoShortcut] [-SkipLp1] [-Redo <step>]

Stop cleanly between two steps: create the file <Target>\setup\STOP (or press Ctrl+C; the step in progress resumes).
#>
param(
    [string]$Target,
    [string]$LP2,
    [string]$LP1,
    [string]$Steamless,
    [switch]$Yes,          # answer every question with the default (no prompts)
    [switch]$NoShortcut,
    [switch]$SkipLp1,
    [string]$Redo          # forget one step and do it again: copy, unwrap, files, lp1, finish
)
$ErrorActionPreference = "Stop"
$Kit = Split-Path $PSScriptRoot -Parent
$KitCfg = Get-Content (Join-Path $PSScriptRoot "kit.json") -Raw | ConvertFrom-Json
$kTimestamp = [uint32]0x4C57AB89

function Say([string]$text, [string]$color = "Gray") {
    Write-Host $text -ForegroundColor $color
    if ($script:LogFile) { Add-Content -Path $script:LogFile -Value ("[{0}] {1}" -f (Get-Date -Format "yyyy-MM-dd HH:mm:ss"), $text) }
}
function Step([string]$n, [string]$text) { Say ""; Say ("== Step {0}: {1}" -f $n, $text) "Cyan" }
function Fail([string]$what, [string]$fix) {
    Say ""; Say "SETUP STOPPED: $what" "Red"
    if ($fix) { Say "What to do: $fix" "Yellow" }
    Say "Run Setup.bat again afterwards: finished steps are skipped." "Yellow"
    if ($script:LogFile) { Say "Log: $script:LogFile" }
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

# ---------------------------------------------------------------- progress
function Load-State { if (Test-Path $script:StateFile) { return (Get-Content $script:StateFile -Raw | ConvertFrom-Json) } ; return [pscustomobject]@{} }
function Done([string]$step) { return [bool]($script:State.PSObject.Properties.Name -contains $step -and $script:State.$step) }
function Mark([string]$step) {
    $script:State | Add-Member -NotePropertyName $step -NotePropertyValue (Get-Date -Format "yyyy-MM-dd HH:mm:ss") -Force
    $script:State | ConvertTo-Json | Set-Content -Path $script:StateFile -Encoding UTF8
}
function Check-Stop([string]$before) {
    if (Test-Path $script:StopFile) { Say "STOP file found ($script:StopFile): stopping before '$before'. Delete it and run Setup.bat to go on." "Yellow"; exit 3 }
}

# ================================================================ 0. where
Write-Host ""
Write-Host "Lost Planet Combined - tester setup" -ForegroundColor White
Write-Host "Builds a separate, playable copy from YOUR OWN Steam games. Your Steam folders are never changed." -ForegroundColor Gray
if (-not $Target) {
    $def = Join-Path (Split-Path $Kit -Parent) "LostPlanetCombined-Game"
    $prev = Join-Path $Kit "setup\last-target.txt"
    if (Test-Path $prev) { $def = (Get-Content $prev -Raw).Trim() }
    if ($Yes) { $Target = $def }
    else {
        $a = Read-Host "Install folder (Enter = $def)"
        $Target = if ([string]::IsNullOrWhiteSpace($a)) { $def } else { $a }
    }
}
$Target = Full $Target
$Game = Join-Path $Target "game"
$SetupDir = Join-Path $Target "setup"
New-Item -ItemType Directory -Force $SetupDir | Out-Null
Set-Content -Path (Join-Path $Kit "setup\last-target.txt") -Value $Target -ErrorAction SilentlyContinue
$script:LogFile = Join-Path $SetupDir "setup.log"
$script:StateFile = Join-Path $SetupDir "progress.json"
$script:StopFile = Join-Path $SetupDir "STOP"
$script:State = Load-State
if ($Redo) { $script:State.PSObject.Properties.Remove($Redo.ToLower()); $script:State | ConvertTo-Json | Set-Content $script:StateFile -Encoding UTF8 }
Say "Kit: $Kit"
Say "Install folder: $Target"
if ($Target -match '\\steamapps\\') { Fail "The install folder is inside a Steam library ($Target)." "Pick a folder outside steamapps, e.g. D:\LostPlanetCombined-Game." }

# ================================================================ 1. find the games
Step 1 "find Lost Planet 2 and Lost Planet 1"
if (-not $LP2) { $LP2 = $script:State.lp2Path }
if (-not $LP1) { $LP1 = $script:State.lp1Path }
if (-not $LP2) { $LP2 = Find-Game "LP2DX11.exe" @("Lost Planet 2") }
if (-not $LP1) { $LP1 = Find-Game "LostPlanetDX10.exe" @("lost planet extreme condition", "Lost Planet Extreme Condition") }
if (-not $LP2) {
    if (-not $Yes) { $LP2 = Read-Host "Lost Planet 2 not found in your Steam libraries. Its folder (the one with LP2DX11.exe)" }
    if (-not $LP2) { Fail "Lost Planet 2 (Steam) was not found." "Install Lost Planet 2 from Steam, or run Setup.bat again and type its folder." }
}
if (-not $LP1 -and -not $SkipLp1) {
    if (-not $Yes) { $LP1 = Read-Host "Lost Planet: Extreme Condition not found in your Steam libraries. Its folder (the one with LostPlanetDX10.exe)" }
    if (-not $LP1) { Fail "Lost Planet: Extreme Condition (Steam) was not found." "Install it from Steam, or run Setup.bat again and type its folder." }
}
$LP2 = Full $LP2
if (-not (Test-Path (Join-Path $LP2 "LP2DX11.exe"))) { Fail "LP2DX11.exe is not in $LP2." "Point setup at the Lost Planet 2 folder that contains LP2DX11.exe." }
if (-not (Test-Path (Join-Path $LP2 "nativePC"))) { Fail "$LP2 has no nativePC folder (the game data)." "Verify the game files in Steam (Properties > Installed Files > Verify)." }
$st = Exe-Stamp (Join-Path $LP2 "LP2DX11.exe")
if ($st.Timestamp -ne $kTimestamp) { Fail ("Your LP2DX11.exe is another build (stamp 0x{0:X8}); we support the Steam DX11 build 0x{1:X8} (2010-08-03)." -f $st.Timestamp, $kTimestamp) "Use the Steam version of Lost Planet 2." }
if ((Inside $Target $LP2) -or (Inside $LP2 $Target)) { Fail "The install folder and the Lost Planet 2 folder overlap." "Pick an install folder outside $LP2." }
Say "Lost Planet 2: $LP2" "Green"
if (-not $SkipLp1) {
    $LP1 = Full $LP1
    if (-not (Test-Path (Join-Path $LP1 "LostPlanetDX10.exe"))) { Fail "LostPlanetDX10.exe is not in $LP1." "Point setup at the Lost Planet: Extreme Condition folder that contains LostPlanetDX10.exe." }
    if (-not (Test-Path (Join-Path $LP1 "nativePC"))) { Fail "$LP1 has no nativePC folder (the game data)." "Verify the game files in Steam." }
    Say "Lost Planet 1: $LP1" "Green"
}
$script:State | Add-Member -NotePropertyName lp2Path -NotePropertyValue $LP2 -Force
$script:State | Add-Member -NotePropertyName lp1Path -NotePropertyValue $LP1 -Force
$script:State | ConvertTo-Json | Set-Content -Path $script:StateFile -Encoding UTF8

# ================================================================ 2. copy LP2
Check-Stop "copy"
Step 2 "copy Lost Planet 2 to $Game"
if (Done "copy") { Say "already done ($($script:State.copy))" }
else {
    $need = (Get-ChildItem $LP2 -Recurse -File -ErrorAction SilentlyContinue | Measure-Object Length -Sum).Sum
    $have = 0; if (Test-Path $Game) { $have = (Get-ChildItem $Game -Recurse -File -ErrorAction SilentlyContinue | Measure-Object Length -Sum).Sum }
    $drive = (Get-Item ([IO.Path]::GetPathRoot($Target))).PSDrive
    $free = (Get-PSDrive -Name $drive.Name).Free
    $want = $need - $have + 8GB   # + LP1 content (5.7 GB) and its build folder (0.8 GB)
    Say ("Lost Planet 2 is {0:N1} GB; free on {1}: {2:N1} GB; this step and the LP1 step need about {3:N1} GB more." -f ($need / 1GB), $drive.Name, ($free / 1GB), ($want / 1GB))
    if ($free -lt $want) { Fail ("Not enough free space on drive {0}: (need {1:N1} GB, free {2:N1} GB)." -f $drive.Name, ($want / 1GB), ($free / 1GB)) "Free some space or pick another install folder (-Target)." }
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

# ================================================================ 5. LP1 content
Check-Stop "lp1"
Step 5 "build the LP1 content from your Lost Planet 1 files (1-2 hours)"
if ($SkipLp1) { Say "skipped (-SkipLp1): only Lost Planet 2 will be playable" "Yellow" }
elseif (Done "lp1") { Say "already done ($($script:State.lp1))" }
else {
    $py = Join-Path $Kit "python\python.exe"
    $tool = Join-Path $Kit ("lpc\" + $KitCfg.build.script)
    if (-not (Test-Path $py)) { Fail "The kit's Python is missing ($py)." "Unpack the whole kit zip again." }
    if (-not (Test-Path $tool)) { Fail "The kit's LP1 builder is missing ($tool)." "Unpack the whole kit zip again." }
    $out = Join-Path $Game "nativePC\lpc"
    $pyArgs = @("-I", $tool) + @($KitCfg.build.args | ForEach-Object { $_.Replace("{lp1}", $LP1).Replace("{lp2}", $Game).Replace("{out}", $out).Replace("{setup}", $SetupDir) })
    Say ("Running: python " + ($pyArgs -join " "))
    $t0 = Get-Date
    $env:PYTHONUNBUFFERED = "1"
    $ErrorActionPreference = "Continue"
    & $py @pyArgs 2>&1 | ForEach-Object { Say ("  " + $_) }
    $rc = $LASTEXITCODE
    $ErrorActionPreference = "Stop"
    if ($rc -eq 3) { Say "The LP1 builder stopped on request. Run Setup.bat again to continue." "Yellow"; exit 3 }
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
Say ""
Say "Done. Start the game with the 'Lost Planet Combined' shortcut (or $launcher)." "Green"
Say "Game folder: $Game   (README.md in the kit: how to play, dev keys, how to send feedback)"
exit 0
