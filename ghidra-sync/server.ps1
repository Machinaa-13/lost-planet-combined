# Shared Ghidra server (pyghidra-mcp) for agents. Oracle, 2026-11-06. See notes\ghidra-server.md.
#   powershell -File work\ghidra-sync\server.ps1 status [lp2|lp1]
#   powershell -File work\ghidra-sync\server.ps1 start lp2 [-Write] [-NoCodeIndex]
#   powershell -File work\ghidra-sync\server.ps1 stop lp2 [-Force]
# One instance per project (LP2 port 8001, LP1 port 8002; servers.json). Read-only unless -Write.
# Refuses to start if the project is already open (server, Ghidra GUI or analyzeHeadless).
param(
    [Parameter(Position = 0)][ValidateSet('start', 'stop', 'status', 'restart')][string]$Cmd = 'status',
    [Parameter(Position = 1)][ValidateSet('lp1', 'lp2', 'all')][string]$Proj = 'all',
    [switch]$Write,
    [switch]$NoCodeIndex,
    [switch]$Force,
    [string]$Gpr   # override servers.json for this start
)
$ErrorActionPreference = 'Stop'
$Root = 'D:\Lost Planet Combined'
$Here = Join-Path $Root 'work\ghidra-sync'
$Venv = Join-Path $Root 'tools\pyghidra-mcp\venv'
$Py = Join-Path $Venv 'Scripts\python.exe'
$StateDir = Join-Path $Root 'work\scratch\ghidra-server'
New-Item -ItemType Directory -Force $StateDir | Out-Null
$Cfg = Get-Content (Join-Path $Here 'servers.json') -Raw | ConvertFrom-Json

function Get-Cfg($p) {
    $c = $Cfg.$p
    $g = if ($Gpr) { $Gpr } else { $c.gpr }
    if (-not [IO.Path]::IsPathRooted($g)) { $g = Join-Path $Root $g }
    [pscustomobject]@{ Proj = $p; Gpr = $g; Port = [int]$c.port; Xmx = $c.xmx }
}

function Get-State($p) {
    $f = Join-Path $StateDir "$p.json"
    if (-not (Test-Path $f)) { return $null }
    try { return Get-Content $f -Raw | ConvertFrom-Json } catch { return $null }
}

function Test-PidAlive($procId) {
    if (-not $procId) { return $false }
    $pr = Get-Process -Id $procId -ErrorAction SilentlyContinue
    return ($null -ne $pr -and $pr.ProcessName -match 'python')
}

function Test-Port($port) {
    $c = Get-NetTCPConnection -LocalPort $port -State Listen -ErrorAction SilentlyContinue
    return ($null -ne $c)
}

function Test-ProjectLocked($gpr) {
    # Ghidra keeps <name>.lock next to the .gpr while a process has the project open.
    $lock = [IO.Path]::ChangeExtension($gpr, '.lock')
    if (-not (Test-Path $lock)) { return $false }
    try { $fs = [IO.File]::Open($lock, 'Open', 'ReadWrite', 'None'); $fs.Close(); return $false } catch { return $true }
}

function Ask($p, [string[]]$a) {
    & $Py (Join-Path $Here 'ask.py') $p @a
}

function Show-Status($p) {
    $c = Get-Cfg $p
    $s = Get-State $p
    $alive = $s -and (Test-PidAlive $s.pid)
    $listen = Test-Port $c.Port
    if ($alive -and $listen) {
        $j = (Ask $p @('status')) -join "`n"
        try {
            $o = $j | ConvertFrom-Json
            $pr = $o.programs[0]
            $mem = [math]::Round((Get-Process -Id $s.pid).WorkingSet64 / 1MB)
            "{0}: RUNNING pid {1} port {2} {3} uptime {4}s heap {5}/{6} MB, process {7} MB, code index {8}, strings {9}, unsaved {10}  [{11}]" -f `
                $p, $o.pid, $o.port, $(if ($o.write) { 'WRITE' } else { 'read-only' }), $o.uptime_s, $o.heap_used_mb, $o.heap_max_mb, $mem, `
                $(if (-not $o.code_index) { 'off' } elseif ($pr.code_indexed) { 'ready' } else { 'building' }), $pr.strings_indexed, $pr.changed, $o.gpr
        } catch { "{0}: RUNNING pid {1} port {2} (status call failed: {3})" -f $p, $s.pid, $c.Port, $j }
    } elseif ($alive) {
        "{0}: STARTING pid {1} (port {2} not listening yet; log {3})" -f $p, $s.pid, $c.Port, (Join-Path $StateDir "$p.log")
    } else {
        $extra = if (Test-ProjectLocked $c.Gpr) { ' (project is open in another process)' } elseif ($listen) { " (port $($c.Port) used by something else)" } else { '' }
        "{0}: stopped{1}  [{2}]" -f $p, $extra, $c.Gpr
    }
}

function Start-One($p) {
    $c = Get-Cfg $p
    $s = Get-State $p
    if ($s -and (Test-PidAlive $s.pid)) { Write-Output "$p already running (pid $($s.pid)); refusing a second instance."; return }
    if (Test-Port $c.Port) { throw "port $($c.Port) is already in use; refusing." }
    if (-not (Test-Path $c.Gpr)) { throw "no project at $($c.Gpr)" }
    if (Test-ProjectLocked $c.Gpr) { throw "project $($c.Gpr) is open in another process (Ghidra / analyzeHeadless / server); refusing." }
    if (Test-Path (Join-Path $Root 'work\STOP')) { throw "work\STOP exists; not starting." }
    $log = Join-Path $StateDir "$p.log"
    $state = Join-Path $StateDir "$p.json"
    Remove-Item $state -ErrorAction SilentlyContinue
    $env:GHIDRA_INSTALL_DIR = Join-Path $Root 'tools\ghidra_12.2_PUBLIC'
    $env:JAVA_TOOL_OPTIONS = "-Xmx$($c.Xmx)"
    $env:PYTHONUNBUFFERED = '1'
    $env:ANONYMIZED_TELEMETRY = 'False'
    $a = @("`"$(Join-Path $Here 'lpc_ghidra_server.py')`"", '--gpr', "`"$($c.Gpr)`"", '--port', $c.Port, '--state-file', "`"$state`"")
    if ($Write) { $a += '--write' }
    if ($NoCodeIndex) { $a += '--no-code-index' }
    $pr = Start-Process -FilePath $Py -ArgumentList $a -WindowStyle Hidden -PassThru `
        -RedirectStandardError $log -RedirectStandardOutput "$log.out"
    # Provisional state so status/stop work while it loads.
    @{ pid = $pr.Id; port = $c.Port; gpr = $c.Gpr; write = [bool]$Write; started = (Get-Date -Format 'yyyy-MM-dd HH:mm:ss') } |
        ConvertTo-Json | Set-Content -Encoding utf8 $state
    $t0 = Get-Date
    while (((Get-Date) - $t0).TotalSeconds -lt 300) {
        if (-not (Test-PidAlive $pr.Id)) { throw "server exited during start; see $log" }
        if (Test-Port $c.Port) { break }
        Start-Sleep -Milliseconds 500
    }
    "{0}: up in {1:N1} s, pid {2}, http://127.0.0.1:{3}/mcp, {4}" -f $p, ((Get-Date) - $t0).TotalSeconds, $pr.Id, $c.Port, $(if ($Write) { 'WRITE' } else { 'read-only' })
}

function Stop-One($p) {
    $c = Get-Cfg $p
    $s = Get-State $p
    if (-not $s -or -not (Test-PidAlive $s.pid)) { Write-Output "${p}: not running"; return }
    if (Test-Port $c.Port) { try { Ask $p @('raw', 'lpc_shutdown') | Out-Null } catch {} }
    $t0 = Get-Date
    while ((Test-PidAlive $s.pid) -and ((Get-Date) - $t0).TotalSeconds -lt 120) { Start-Sleep -Milliseconds 500 }
    if (Test-PidAlive $s.pid) {
        if ($s.write -and -not $Force) { throw "$p (WRITE mode) did not stop in 120 s; not killing it (unsaved writes). Use -Force to kill." }
        Stop-Process -Id $s.pid -Force
        "{0}: killed pid {1}" -f $p, $s.pid
    } else {
        "{0}: stopped in {1:N1} s" -f $p, ((Get-Date) - $t0).TotalSeconds
    }
    Remove-Item (Join-Path $StateDir "$p.json") -ErrorAction SilentlyContinue
}

$list = if ($Proj -eq 'all') { @('lp2', 'lp1') } else { @($Proj) }
foreach ($p in $list) {
    switch ($Cmd) {
        'status' { Show-Status $p }
        'start' { Start-One $p }
        'stop' { Stop-One $p }
        'restart' { Stop-One $p; Start-One $p }
    }
}
