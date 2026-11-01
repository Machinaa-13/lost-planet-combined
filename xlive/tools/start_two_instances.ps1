# One-PC co-op test: starts LP2 twice with Backend=Local.
#   A = game\LP2   (borderless, as configured in its LPC.ini; Local slot 0)
#   B = game\LP2b  (windowed 1600x900; Local slot 1), made by make_second_instance.ps1
# Sets Backend=Local + MultiInstance=1 in both LPCNet.ini files first. -Off puts both back to Backend=Dummy,
# MultiInstance=0 and starts nothing.
param([switch]$Off, [int]$DelaySeconds = 4)
$ErrorActionPreference = "Stop"
. "$PSScriptRoot\ini.ps1"
$root = (Resolve-Path "$PSScriptRoot\..\..\..\game").Path
$A = Join-Path $root 'LP2'; $B = Join-Path $root 'LP2b'
if (-not (Test-Path "$B\LP2DX11.exe")) { throw "game\LP2b missing: run make_second_instance.ps1 first" }
foreach ($d in $A, $B) {
    $ours = (Test-Path "$d\xlive.dll") -and [Text.Encoding]::ASCII.GetString([IO.File]::ReadAllBytes("$d\xlive.dll")).Contains('LPC xlive.dll')
    if (-not $ours -or -not (Test-Path "$d\xlive_dummy.dll")) { throw "our xlive.dll is not installed in $d (run work\xlive\install.bat, then make_second_instance.ps1)" }
    $ini = "$d\LPCNet.ini"
    if ($Off) { Set-IniValue $ini 'Net' 'Backend' 'Dummy'; Set-IniValue $ini 'Net' 'MultiInstance' '0' }
    else { Set-IniValue $ini 'Net' 'Backend' 'Local'; Set-IniValue $ini 'Net' 'MultiInstance' '1' }
}
Set-IniValue "$A\LPCNet.ini" 'Net' 'LocalSlot' '0'
Set-IniValue "$B\LPCNet.ini" 'Net' 'LocalSlot' '1'
if ($Off) { "both folders back to Backend=Dummy, MultiInstance=0"; exit 0 }
if (Get-Process LP2DX11 -EA 0) { throw "an LP2 is already running. Quit it first." }
$pa = Start-Process "$A\LP2DX11.exe" -WorkingDirectory $A -PassThru
Start-Sleep -Seconds $DelaySeconds
$pb = Start-Process "$B\LP2DX11.exe" -WorkingDirectory $B -PassThru
Start-Sleep -Seconds 3
foreach ($p in $pa, $pb) { $p.Refresh() }
"A: pid $($pa.Id) $(if ($pa.HasExited) { 'EXITED' } else { 'running' })  log $A\xlive.log"
"B: pid $($pb.Id) $(if ($pb.HasExited) { 'EXITED (single-instance check? see xlive.1.log / LPC.log)' } else { 'running' })  log $B\xlive.1.log"
