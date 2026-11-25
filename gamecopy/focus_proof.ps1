# focus_proof.ps1 (Guard2 2026-11-24): starts several game copies in a row the normal way (start_copy.ps1 -Guard) while a
# passive foreground logger (fgwatch.exe) runs, then checks that none of them ever became the foreground window, was
# activated or handed anything back, and that none is in Alt+Tab / on the taskbar. Never activates, moves or sends input
# to any window; the window in front is whatever the user has in front.
#   powershell -File work\gamecopy\focus_proof.ps1 -Copies LP2b,LP2d,LP2h [-Warp "direct 1 8"] [-GuardSeconds 15] [-Settle 20]
# Output: per-copy lines, then "PROOF PASS" / "PROOF FAIL ..."; exit 0 = pass. The fgwatch log is kept (path printed).
# Copies must be yours and not running; the script refuses game\LP2 (start_copy.ps1 does).
param([Parameter(Mandatory)][string[]]$Copies, [string]$Warp = '', [int]$GuardSeconds = 15, [int]$Settle = 20,
      [string]$Agent = 'focus-proof')
$ErrorActionPreference = 'Stop'
$Copies = @($Copies | ForEach-Object { $_ -split '[,\s]+' } | Where-Object { $_ })  # -File passes 'a,b,c' as one string
$here = $PSScriptRoot
$root = (Resolve-Path "$here\..\..").Path
$work = Split-Path $here -Parent
$fgwatch = Join-Path $here 'fgwatch\build\fgwatch.exe'
if (-not (Test-Path $fgwatch)) { & cmd /c "`"$here\fgwatch\build.bat`"" | Out-Null }
$out = Join-Path $root 'work\scratch\focus-proof'
New-Item -ItemType Directory -Force $out | Out-Null
$stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
$log = Join-Path $out "fg-$stamp.log"
$stop = Join-Path $out "fg-$stamp.STOP"
$w = Start-Process $fgwatch -ArgumentList "`"$log`"", '0', "`"$stop`"" -PassThru
Start-Sleep -Milliseconds 500
"fgwatch pid $($w.Id) -> $log"

$started = @{}
foreach ($c in $Copies) {
    if (Test-Path (Join-Path $root 'work\STOP')) { "work\STOP found: no more starts"; break }
    $a = @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', (Join-Path $here 'start_copy.ps1'), '-Copy', $c, '-Guard', '-GuardSeconds', $GuardSeconds)
    if ($Warp) { $a += @('-Warp', $Warp) }
    $res = & powershell @a
    $code = $LASTEXITCODE
    $res | ForEach-Object { "  $_" }
    $m = $res | Select-String -Pattern 'started pid (\d+)' | Select-Object -First 1
    if ($m) { $started[$c] = [int]$m.Matches[0].Groups[1].Value }
    "$c start exit $code"
}
"settling $Settle s"
Start-Sleep -Seconds $Settle
New-Item -ItemType File $stop -Force | Out-Null
Start-Sleep -Milliseconds 800

$fail = @()
$pids = @($started.Values)
$fgLines = @(Get-Content $log | Where-Object { $_ -match ' FOREGROUND ' })
$ours = @($fgLines | Where-Object { $_ -match ' pid (\d+) ' -and $pids -contains [int]$Matches[1] })
"foreground changes during the test: $($fgLines.Count) (by anyone), onto these copies: $($ours.Count)"
$ours | ForEach-Object { "  FG: $_" }
if ($ours.Count) { $fail += "a copy became the foreground window $($ours.Count)x" }
$staging = @($fgLines | Where-Object { $_ -match 'ForegroundStaging' }).Count
if ($fgLines.Count) { "  (other foreground changes are the user's own; ForegroundStaging steps: $staging)" }

$door = Join-Path $work 'door\door.py'
foreach ($c in $started.Keys | Sort-Object) {
    $p = $started[$c]
    $lpc = Join-Path $root "game\$c\LPC.log"
    $act = @(Select-String $lpc -Pattern 'bgcopy: (window activated|foreground handed back)' -ErrorAction SilentlyContinue).Count
    $vals = @{}
    foreach ($f in 'input.hidden', 'input.activations', 'input.handBacks', 'input.front', 'input.gated') {
        try { $vals[$f] = ((& python $door --instance $c --agent $Agent read $f 2>$null) -join '' | ConvertFrom-Json).value } catch { $vals[$f] = '?' }
    }
    $alive = [bool](Get-Process -Id $p -ErrorAction SilentlyContinue)
    "{0}: pid {1} {2}; LPC.log activation lines {3}; door hidden {4} activations {5} handBacks {6} front {7} gated {8}" -f $c, $p,
        $(if ($alive) { 'running' } else { 'EXITED' }), $act, $vals['input.hidden'], $vals['input.activations'], $vals['input.handBacks'],
        $vals['input.front'], $vals['input.gated']
    if ($act) { $fail += "$c LPC.log has $act activation line(s)" }
    if ($vals['input.activations'] -ne 0) { $fail += "$c input.activations=$($vals['input.activations'])" }
    if ($vals['input.handBacks'] -ne 0) { $fail += "$c input.handBacks=$($vals['input.handBacks'])" }
    if ($vals['input.hidden'] -ne 1) { $fail += "$c input.hidden=$($vals['input.hidden'])" }
    if (-not $alive) { $fail += "$c exited" }
}
$alt = & powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $here 'alttab.ps1') -Games
$alt | ForEach-Object { "  $_" }
foreach ($l in $alt) { if ($l -match '^IN .* pid (\d+) ' -and $pids -contains [int]$Matches[1]) { $fail += "pid $($Matches[1]) is in Alt+Tab" } }
if (-not $started.Count) { $fail += 'no copy started' }
if ($fail.Count) { "PROOF FAIL: " + ($fail -join '; '); exit 1 }
"PROOF PASS: $($started.Count) copies started in a row, 0 foreground changes onto them, 0 activations, 0 hand-backs, none in Alt+Tab"
exit 0
