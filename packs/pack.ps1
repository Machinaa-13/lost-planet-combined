# Hands a system pack to a teammate: decompiles the pack's functions from the MAIN Ghidra project (headless,
# READ-ONLY: nothing is saved) into work\scratch\<teammate>\pack-<system>\ (gitignored scratch: decompiled Capcom code
# never goes into git or notes beyond short snippets). With this, a teammate needs no Ghidra copy of its own.
#   -System    pack slug or title (camera, effects, "Vital Suits", ...; see work\packs\index.md)
#   -For       teammate name (folder under work\scratch)
#   -Min       lowest confidence to include: high | medium | low (default low = all but shared)
#   -Max       at most this many functions (default 0 = all; biggest packs take ~1 s per function)
#   -Wait      minutes to wait while another headless job holds the main project (default 30)
# Usage: powershell -ExecutionPolicy Bypass -File work\packs\pack.ps1 -System camera -For clock
param([Parameter(Mandatory)][string]$System, [Parameter(Mandatory)][string]$For,
      [ValidateSet("high", "medium", "low")][string]$Min = "low", [int]$Max = 0, [int]$Wait = 30)
$ErrorActionPreference = "Stop"
$root = "D:\Lost Planet Combined"
$packs = "$root\work\packs"
$proj = "$root\ghirdra-projects"
$slug = $System.ToLower()
if (-not (Test-Path "$packs\$slug.csv")) {
    # match a title from index.md
    $hit = Select-String -Path "$packs\index.md" -Pattern "\| \[([a-z0-9-]+)\]\([a-z0-9-]+\.md\) \| ([^|]+) \|" -AllMatches |
        ForEach-Object { $_.Matches } | Where-Object { $_.Groups[2].Value.Trim() -like "*$System*" } | Select-Object -First 1
    if (-not $hit) { throw "no pack '$System' (see $packs\index.md)" }
    $slug = $hit.Groups[1].Value
}
$out = "$root\work\scratch\$($For.ToLower())\pack-$slug"
New-Item -ItemType Directory -Force -Path $out | Out-Null
$rank = @{ high = 0; medium = 1; low = 2 }
$rows = Import-Csv "$packs\$slug.csv" | Where-Object { $rank.ContainsKey($_.confidence) -and $rank[$_.confidence] -le $rank[$Min] }
if ($Max -gt 0) { $rows = $rows | Select-Object -First $Max }
$list = "$out\addresses.txt"
$rows | ForEach-Object { "$($_.address)`t$($_.name)" } | Set-Content -Encoding utf8 $list
Copy-Item "$packs\$slug.md" "$out\README-pack.md" -Force
Write-Host "$($rows.Count) functions of pack '$slug' -> $out"
# one headless job per project at a time: wait for the main project's lock to go away
$t0 = Get-Date
while ((Test-Path "$proj\LP2.lock") -and ((Get-Date) - $t0).TotalMinutes -lt $Wait) { Start-Sleep -Seconds 10 }
if (Test-Path "$proj\LP2.lock") { throw "main LP2 project still busy after $Wait min ($proj\LP2.lock)" }
$log = "$out\decompile.log"
& "$root\tools\ghidra_12.2_PUBLIC\support\analyzeHeadless.bat" $proj LP2 -process -noanalysis -readOnly `
    -scriptPath $packs -postScript DecompilePack.java $list $out *> $log
$done = Select-String -Path $log -Pattern "LPC_DECOMP" | Select-Object -Last 1
if (-not $done) { throw "decompile failed, see $log" }
Write-Host $done.Line.Trim()
Write-Host "index: $out\index.tsv   (scratch only: never commit, never paste whole functions into notes)"
