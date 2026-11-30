# Starts the overnight run (work\tools\nightly.py run) detached, hidden and at BELOW_NORMAL priority, and returns at once
# (Nightly, 2026-11-29). The lead starts it at night; it needs nothing from this window.
#   powershell -ExecutionPolicy Bypass -File "D:\Lost Planet Combined\work\tools\nightly.ps1"
#   ... -Until 07:30 -Copies 3 -Extra "--reps 2"      (defaults: until 07:30, 3 copies, waits out Chris's game)
#   ... -Dry                                           the short test (one stage, one tour per side, a few scenarios)
#   ... -Status                                        what the current night has done (no start)
# Output: work\scratch\nightly\<date>\nightly.log, report.md; work\scratch\nightly\latest.md. Stop it: create work\STOP
# (it stops between jobs and closes its copies), or it stops by itself at -Until / when Chris starts game\LP2
# (then it waits until his game has been closed for 15 min and resumes, until -Until).
# Never creates a scheduled task or changes a system setting (Task Scheduler entry: notes\nightly.md, Chris's OK first).
param([string]$Until = '07:30', [int]$Copies = 3, [switch]$Dry, [switch]$Status, [string]$Extra = '',
      [switch]$NoWaitChris)
$ErrorActionPreference = 'Stop'
$work = (Resolve-Path "$PSScriptRoot\..").Path
$tool = Join-Path $work 'tools\nightly.py'
$py = (Get-Command python -ErrorAction Stop).Source
if ($Status) { & $py $tool status; exit $LASTEXITCODE }
$running = @(Get-CimInstance Win32_Process -Filter "Name='python.exe'" -ErrorAction SilentlyContinue |
    Where-Object { $_.CommandLine -match 'nightly\.py"?\s+run' })
if ($running.Count) { throw "nightly.py already runs (pid $($running[0].ProcessId)): $($running[0].CommandLine)" }
$args_ = @("`"$tool`"", 'run', '--until', $Until)
if ($PSBoundParameters.ContainsKey('Copies')) { $args_ += @('--copies', "$Copies") }
if (-not $NoWaitChris) { $args_ += '--wait-chris' }
if ($Dry) { $args_ += '--dry' }
if ($Extra) { $args_ += $Extra }
# the logs live with the night's files in the MAIN checkout's scratch (also when this runs from a worktree)
$common = (& git -C $work rev-parse --path-format=absolute --git-common-dir 2>$null)
$main = if ($common) { Split-Path ($common -replace '/', '\') -Parent } else { $work }
$logDir = Join-Path $main 'scratch\nightly'
New-Item -ItemType Directory -Force $logDir | Out-Null
$out = Join-Path $logDir 'nightly-stdout.log'
$p = Start-Process -FilePath $py -ArgumentList $args_ -WindowStyle Hidden -PassThru `
    -RedirectStandardOutput $out -RedirectStandardError (Join-Path $logDir 'nightly-stderr.log')
try { $p.PriorityClass = 'BelowNormal' } catch {}
"nightly.py started: pid $($p.Id), until $Until$(if ($Dry) {' (dry run)'}). Log: $out; report: $logDir\latest.md"
