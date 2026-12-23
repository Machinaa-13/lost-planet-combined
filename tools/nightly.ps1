# Starts the idle-time test runner (work\tools\nightly.py run) detached, hidden and at BELOW_NORMAL priority, and
# returns at once (Nightly, 2026-11-29). The lead starts it after an install; it works in the gaps while Chris's
# game\LP2 isn't running, pauses within ~15 s when he starts it, carries on 5 min after he closes it, and ends when
# the cycle on main's tip is complete (a PC switched off = the next start resumes it).
#   powershell -ExecutionPolicy Bypass -File "D:\Lost Planet Combined\work\tools\nightly.ps1"
#   ... -Copies 1 -Extra "--reps 1"          (defaults: 2 games at most, LP1 included)
#   ... -Until 18:00                          no new jobs after 18:00
#   ... -Dry                                  the short test (s223, one tour per side, a few scenarios)
#   ... -Status                               where the current cycle stands (no start)
# Output: work\scratch\nightly\latest.md (rolling, after every job), work\scratch\nightly\daily\<date>.md,
# work\scratch\nightly\<cycle>\report.md. Stop it: create work\STOP (it stops between jobs and closes its copies).
# Never creates a scheduled task or changes a system setting.
[CmdletBinding()]
param([string]$Until = '', [int]$Copies = 2, [switch]$Dry, [switch]$Status, [string]$Extra = '', [switch]$New)
$ErrorActionPreference = 'Stop'
$work = (Resolve-Path "$PSScriptRoot\..").Path
$tool = Join-Path $work 'tools\nightly.py'
$py = (Get-Command python -ErrorAction Stop).Source
if ($Status) { & $py $tool status; exit $LASTEXITCODE }
$running = @(Get-CimInstance Win32_Process -Filter "Name='python.exe'" -ErrorAction SilentlyContinue |
    Where-Object { $_.CommandLine -match 'nightly\.py"?\s+run' })
if ($running.Count) { throw "nightly.py already runs (pid $($running[0].ProcessId)): $($running[0].CommandLine)" }
$args_ = @("`"$tool`"", 'run')
if ($Until) { $args_ += @('--until', $Until) }
if ($PSBoundParameters.ContainsKey('Copies')) { $args_ += @('--copies', "$Copies") }
if ($Dry) { $args_ += '--dry' }
if ($New) { $args_ += '--new' }
if ($Extra) { $args_ += $Extra }
# the logs live with the cycles' files in the MAIN checkout's scratch (also when this runs from a worktree)
$common = (& git -C $work rev-parse --path-format=absolute --git-common-dir 2>$null)
$main = if ($common) { Split-Path ($common -replace '/', '\') -Parent } else { $work }
$logDir = Join-Path $main 'scratch\nightly'
New-Item -ItemType Directory -Force $logDir | Out-Null
$out = Join-Path $logDir 'nightly-stdout.log'
$p = Start-Process -FilePath $py -ArgumentList $args_ -WindowStyle Hidden -PassThru `
    -RedirectStandardOutput $out -RedirectStandardError (Join-Path $logDir 'nightly-stderr.log')
try { $p.PriorityClass = 'BelowNormal' } catch {}
"nightly.py (idle-time runner) started: pid $($p.Id)$(if ($Dry) {' (dry run)'}). Log: $out; rolling report: $logDir\latest.md"
