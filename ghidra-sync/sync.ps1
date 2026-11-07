# One command for the lead after each merge: harvest every teammate Ghidra copy -> merge all name sources ->
# apply to the main projects (backed up first) -> regenerate LPC.sym -> regenerate the system packs. Stops between steps when work\STOP exists.
# Usage: powershell -ExecutionPolicy Bypass -File work\ghidra-sync\sync.ps1 [-NoApply] [-Jobs 2]
#   -NoApply  harvest + merge + LPC.sym only (main projects untouched)
param([switch]$NoApply, [int]$Jobs = 2)
$ErrorActionPreference = "Stop"
$root = "D:\Lost Planet Combined"
$sync = "$root\work\ghidra-sync"
function Stop-If { if (Test-Path "$root\work\STOP") { Write-Host "STOP file: stopping before $args"; exit 0 } }

# lead 2026-11-06: the shared read-only Ghidra servers (server.ps1, Oracle) hold the project locks: stop them for the sync,
# start them again at the end
$servers = & powershell -NoProfile -ExecutionPolicy Bypass -File "$sync\server.ps1" status all 2>$null | Where-Object { $_ -match "^(lp[12]): RUNNING" } | ForEach-Object { ($_ -split ":")[0] }
foreach ($s in $servers) { & powershell -NoProfile -ExecutionPolicy Bypass -File "$sync\server.ps1" stop $s | Out-Host }

Stop-If "harvest"
& python "$sync\harvest.py" --jobs $Jobs
if ($LASTEXITCODE) { throw "harvest failed" }

Stop-If "merge"
& python "$sync\names_merge.py"
if ($LASTEXITCODE) { throw "merge failed" }

if (-not $NoApply) {
    Stop-If "apply"
    & python "$sync\apply.py" --game both
    if ($LASTEXITCODE) { throw "apply failed" }
    # the main projects changed: record their new version (copies made earlier still diff against their own origin)
    & python "$sync\harvest.py" --only __none__
}

Stop-If "LPC.sym"
Push-Location "$root\work\dll"
& python tools\gen_symbols.py
Pop-Location
if ($LASTEXITCODE) { throw "gen_symbols failed" }
Stop-If "packs"
& python "$root\work\packs\packs.py" | Select-Object -Last 1
foreach ($s in $servers) { & powershell -NoProfile -ExecutionPolicy Bypass -File "$sync\server.ps1" start $s | Out-Host }   # lead 2026-11-06
Write-Host "done. Review $sync\conflicts.csv (decide in resolved.csv), then install a build to refresh LPC.sym in game copies."
