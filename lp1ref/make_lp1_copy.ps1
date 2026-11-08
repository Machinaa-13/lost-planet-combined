# Mirror 2026-11-07: makes (or refreshes) an LP1 copy game\<Name> (LP1b .. LP1z) so several teammates can run real LP1
# side by side, each guarded by its own lp1safe watchdog. Chris: "make different instances of LP1 so others can use LP1".
#   powershell -ExecutionPolicy Bypass -File work\lp1ref\make_lp1_copy.ps1 -Name LP1b
# What a copy is (like game\LP1run; nothing is ever written into game\LP1ref, which stays read-only):
#  - hard links to game\LP1ref's exes and DLLs (no extra disk space; hard links on the same drive);
#  - nativePC: directory junctions to game\LP1ref\nativePC\<folder> (read only), real copies of its small root files;
#  - real per-copy files: our dinput8.dll (guard DLL + door) and Steam.dll / steam_api.dll stand-ins (from
#    work\lp1ref\build, or -Build), a README, and the save folder appdata\capcom\lostplanet (seeded from game\LP1run's
#    copy or, once, read-only from %LOCALAPPDATA%\capcom\lostplanet). The guard DLL redirects LP1's save path there,
#    renames LP1's single-instance mutex per copy and opens \\.\pipe\lp1-door-<Name>.
#  - Logs (lp1ref.log, lp1safe.log), shots\, lp1ref.cmd, STOP and OWNER are created in the copy at run time.
# Run it only through lp1door.py (--instance <Name>) / lp1safe.exe <seconds> <Name>. Remove a copy: stop it, then
# Remove-Item -Recurse game\<Name> (junctions and hard links never take LP1ref's files with them... but check first:
# PowerShell 5 Remove-Item on a junction removes the link only).
param([Parameter(Mandatory)][ValidatePattern('^LP1[b-z]$')][string]$Name, [string]$Build = '')
$ErrorActionPreference = "Stop"
$root = (Resolve-Path "$PSScriptRoot\..\..").Path
$src = Join-Path $root "game\LP1ref"
$dst = Join-Path $root "game\$Name"
if (-not $Build) { $Build = Join-Path $PSScriptRoot "build" }
if (-not (Test-Path "$src\LostPlanetDX10.exe")) { throw "game\LP1ref not found" }
$running = Get-Process LostPlanetDX10 -ErrorAction SilentlyContinue | Where-Object { $_.Path -and $_.Path.StartsWith("$dst\", [StringComparison]::OrdinalIgnoreCase) }
if ($running) { throw "LP1 runs in game\$Name (pid $($running.Id)): stop it first" }
New-Item -ItemType Directory -Force $dst | Out-Null

# 1. exes and DLLs: hard links into LP1ref
$links = 0
foreach ($f in 'LostPlanetDX10.exe', 'LostPlanetDX9.exe', 'd3dx10_33.dll', 'd3dx9_33.dll', 'xinput1_3.dll') {
    if (-not (Test-Path "$src\$f")) { continue }
    if (Test-Path "$dst\$f") { continue }
    & cmd /c "mklink /H `"$dst\$f`" `"$src\$f`"" | Out-Null
    if ($LASTEXITCODE) { throw "mklink /H $f failed" }
    $links++
}

# 2. nativePC: junctions to LP1ref's folders, copies of the root files
New-Item -ItemType Directory -Force "$dst\nativePC" | Out-Null
$junctions = 0
foreach ($d in Get-ChildItem "$src\nativePC" -Directory) {
    if (Test-Path "$dst\nativePC\$($d.Name)") { continue }
    & cmd /c "mklink /J `"$dst\nativePC\$($d.Name)`" `"$($d.FullName)`"" | Out-Null
    if ($LASTEXITCODE) { throw "mklink /J $($d.Name) failed" }
    $junctions++
}
foreach ($f in Get-ChildItem "$src\nativePC" -File) {
    if ($f.Name -eq 'shaderlog.slg') { continue }   # LP1 writes its own
    if (-not (Test-Path "$dst\nativePC\$($f.Name)")) { Copy-Item $f.FullName "$dst\nativePC\$($f.Name)" }
}

# 3. our files (real copies, per copy)
foreach ($f in 'dinput8.dll', 'Steam.dll', 'steam_api.dll') {
    if (-not (Test-Path "$Build\$f")) { throw "$Build\$f missing (build: work\lp1ref\build.bat)" }
    Copy-Item "$Build\$f" "$dst\$f" -Force
}
Set-Content -Encoding ascii "$dst\README_RUN_ONLY_WITH_LP1SAFE.txt" @"
LP1 copy $Name (make_lp1_copy.ps1). Run it ONLY through work\lp1ref\lp1door.py --instance $Name start (lp1safe watchdog
$Name), never by double-click, never with real input. Its save lives in appdata\capcom\lostplanet here. See LP1safe.md.
"@

# 4. its own save folder (the guard DLL points LP1 there)
$save = "$dst\appdata\capcom\lostplanet"
New-Item -ItemType Directory -Force $save | Out-Null
if (-not (Test-Path "$save\config.ini")) {
    $seed = Join-Path $root "game\LP1run\appdata\capcom\lostplanet"
    if (-not (Test-Path "$seed\config.ini")) { $seed = Join-Path $env:LOCALAPPDATA "capcom\lostplanet" }
    if (Test-Path "$seed\config.ini") { Copy-Item "$seed\*" $save; $seeded = $seed } else { $seeded = "(nothing: LP1 writes defaults)" }
} else { $seeded = "(kept)" }
"game\$Name ready: $links new hard links, $junctions junctions, guard DLL + Steam stand-ins from $Build, save folder $save seeded from $seeded. Pipe \\.\pipe\lp1-door-$Name."
