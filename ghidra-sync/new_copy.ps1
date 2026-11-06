# Makes a teammate's own Ghidra project copy from the up-to-date MAIN project:
#   ghirdra-projects\LP1|LP2  ->  ghidra-copies\<name>-lp1|-lp2
# and records which main version it was made from (harvest.py --register), so sync.ps1 later harvests only what the
# teammate added. Refuses if the main project is open in Ghidra or the copy already exists.
# Usage: powershell -ExecutionPolicy Bypass -File work\ghidra-sync\new_copy.ps1 -Name clock -Game LP2
param([Parameter(Mandatory)][string]$Name, [Parameter(Mandatory)][ValidateSet("LP1", "LP2")][string]$Game)
$ErrorActionPreference = "Stop"
$root = "D:\Lost Planet Combined"
$src = "$root\ghirdra-projects"
$dst = "$root\ghidra-copies\$($Name.ToLower())-$($Game.ToLower())"
if (Test-Path "$src\$Game.lock") { throw "main project $Game is open in Ghidra ($src\$Game.lock): wait for it" }
if (Test-Path $dst) { throw "$dst already exists (use it, or ask the lead before replacing it)" }
New-Item -ItemType Directory -Path $dst | Out-Null
Copy-Item "$src\$Game.gpr" "$dst\$Game.gpr"
# robocopy keeps timestamps; /NJH /NJS /NFL /NDL = quiet
robocopy "$src\$Game.rep" "$dst\$Game.rep" /E /COPY:DAT /DCOPY:T /NJH /NJS /NFL /NDL /NP | Out-Null
if ($LASTEXITCODE -ge 8) { throw "robocopy failed ($LASTEXITCODE)" }
Remove-Item "$dst\$Game.lock*" -ErrorAction SilentlyContinue
& python "$root\work\ghidra-sync\harvest.py" --register "$($Name.ToLower())-$($Game.ToLower())"
Write-Host "made $dst  (open it headless with: analyzeHeadless `"$dst`" $Game -process -noanalysis ...)"
