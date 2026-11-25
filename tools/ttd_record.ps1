# Rig 2026-11-24: Time Travel Debugging recording of a running LP1 (or LP2) copy, by attaching to its PID.
# Needs ADMIN (TTD's rule). Chris runs it himself, once per recording, from an elevated PowerShell (UAC prompt):
#   Start-Process powershell -Verb RunAs -ArgumentList '-ExecutionPolicy Bypass -NoExit -File "D:\Lost Planet Combined\work\tools\ttd_record.ps1" -Copy LP1w -Seconds 20'
# Passing -AcceptEula is Chris accepting Microsoft's TTD licence terms (TTD.exe -accepteula); without it TTD only prints them.
# Start the copy first, the normal way (LP1: python work\lp1ref\lp1door.py --instance LP1w start 1800 ttd ...).
# Portable TTD (no install): tools\ttd\TTD\TTD.exe (from Microsoft's signed TTD.msixbundle, extracted).
# Output: work\scratch\ttd\<copy>_<yyyyMMdd-HHmmss>01.run (+ .out log). Analyse without admin: work\tools\ttd_query.py.
param([Parameter(Mandatory)][string]$Copy, [int]$Seconds = 20, [switch]$AcceptEula, [int]$MaxMB = 8192)
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path "$PSScriptRoot\..\..").Path
$ttd = Join-Path $root 'tools\ttd\TTD\TTD.exe'
if (-not (Test-Path $ttd)) { throw "TTD not found: $ttd" }
if ($Copy -ieq 'LP2' -or $Copy -ieq 'LP1ref') { throw "never game\$Copy" }
$exe = if ($Copy -like 'LP1*') { 'LostPlanetDX10.exe' } else { 'LP2DX11.exe' }
$want = (Join-Path $root "game\$Copy\$exe").ToLower()
$p = Get-CimInstance Win32_Process -Filter "Name='$exe'" | Where-Object { $_.ExecutablePath -and ([IO.Path]::GetFullPath($_.ExecutablePath)).ToLower() -eq $want } | Select-Object -First 1
if (-not $p) { throw "$Copy is not running ($want)" }
$out = Join-Path $root 'work\scratch\ttd'
New-Item -ItemType Directory -Force $out | Out-Null
$stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
$file = Join-Path $out "${Copy}_$stamp.run"
$eula = @(); if ($AcceptEula) { $eula = @('-accepteula') }
"attaching TTD to $Copy pid $($p.ProcessId) for $Seconds s -> $file (max $MaxMB MB)"
$rec = Start-Process -FilePath $ttd -ArgumentList ($eula + @('-noUI', '-maxFile', "$MaxMB", '-out', "`"$file`"", '-attach', "$($p.ProcessId)")) -NoNewWindow -PassThru
Start-Sleep -Seconds $Seconds
& $ttd -stop $p.ProcessId | Out-Host
$rec.WaitForExit(60000) | Out-Null
Get-ChildItem $out -Filter "${Copy}_$stamp*" | Select-Object Name, @{n='MB';e={[math]::Round($_.Length/1MB,1)}}
"done. The game keeps running; analyse with: python work\tools\ttd_query.py `"$file`" ..."
