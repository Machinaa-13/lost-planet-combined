# Installs a DLL build (dinput8.dll + LPC.sym from a build folder) into one game copy. If the copy's game is running,
# its loaded dinput8.dll can't be overwritten: it's renamed to dinput8.dll.oldN first (recorded in LPC.installed),
# and the new build takes effect at that copy's next start.
# Example: install_build.ps1 -Build work\scratch\keel\build -Copy LP2c
# Lead 2026-11-26: refuses a copy whose game is running (twice today a teammate installed into another teammate's running
# copy). -Running installs anyway (only into YOUR OWN running copy, e.g. before a restart); the rename path below then applies.
# Lead 2026-11-28 (third collision): a copy with a CLAIM.txt is refused unless -Claimant <YourName> appears in it.
param([Parameter(Mandatory)][string]$Build, [ValidatePattern('^LP2[a-z]?$')][string]$Copy = 'LP2', [switch]$Running, [string]$Claimant = '')
$ErrorActionPreference = "Stop"
$root = (Resolve-Path "$PSScriptRoot\..\..").Path
if (-not [IO.Path]::IsPathRooted($Build)) { $Build = Join-Path $root $Build }
$g = Join-Path $root "game\$Copy"
if (-not (Test-Path "$Build\dinput8.dll")) { throw "$Build\dinput8.dll not found" }
if (-not (Test-Path "$g\LP2DX11.exe")) { throw "game\$Copy not found" }
$live = @(Get-CimInstance Win32_Process -Filter "Name='LP2DX11.exe'" -ErrorAction SilentlyContinue |
    Where-Object { $_.ExecutablePath -and ((Split-Path $_.ExecutablePath -Parent) -ieq (Resolve-Path $g).Path) })
$claimFile = Join-Path $g "CLAIM.txt"
if (Test-Path $claimFile) {
    $claim = (Get-Content $claimFile -Raw -ErrorAction SilentlyContinue)
    if (-not $Claimant -or $claim -notmatch [regex]::Escape($Claimant)) {
        throw "game\$Copy is claimed: $($claim.Trim()). Pick another copy, or pass -Claimant <YourName> if the claim is yours."
    }
}
if ($live.Count -and -not $Running) {
    throw "game\$Copy is running (pid $($live[0].ProcessId)): someone is using it. Pick a copy nobody runs, or pass -Running if it is your own."
}
try { Copy-Item "$Build\dinput8.dll" "$g\dinput8.dll" -ErrorAction Stop; $how = "copied" }
catch {
    $n = 1; while (Test-Path "$g\dinput8.dll.old$n") { $n++ }
    Rename-Item "$g\dinput8.dll" "dinput8.dll.old$n"
    Copy-Item "$Build\dinput8.dll" "$g\dinput8.dll"
    Add-Content "$g\LPC.installed" "dinput8.dll.old$n" -Encoding ascii
    $how = "previous one in use, renamed to dinput8.dll.old$n"
}
if (Test-Path "$Build\LPC.sym") { Copy-Item "$Build\LPC.sym" "$g\LPC.sym" -ErrorAction SilentlyContinue }
# Smooth 2026-11-06: LPC.types used to be a hard link into game\LP2 in every copy (make_second_instance.ps1 didn't list it), so
# this Copy-Item wrote through into Chris's file: drop the copy's name first (deleting a link never touches the other names)
if ($Copy -ne 'LP2' -and (Test-Path "$Build\LPC.types") -and (Test-Path "$g\LPC.types")) { Remove-Item "$g\LPC.types" -Force -ErrorAction SilentlyContinue }  # Smooth 2026-11-06
if (Test-Path "$Build\LPC.types") { Copy-Item "$Build\LPC.types" "$g\LPC.types" -ErrorAction SilentlyContinue }  # Probe 2026-11-06
foreach ($m in Get-ChildItem "$Build\lpc_*.dll" -ErrorAction SilentlyContinue) { Copy-Item $m.FullName (Join-Path $g $m.Name) -ErrorAction SilentlyContinue }
# Tracer 2026-11-29: our PDBs next to the DLLs, so door `who` / `quarantine sweep` / watch --stack name our own frames and
# globals (dev\tracer.cpp loads them from the game folder, never from the build folder: a PDB held open there would
# make the next build fail). The module's PDB has a per-build name (mod\lpc_game_HHMMSS.pdb): the newest one.
if (Test-Path "$Build\dinput8.pdb") { Copy-Item "$Build\dinput8.pdb" "$g\dinput8.pdb" -ErrorAction SilentlyContinue }
$modPdb = Get-ChildItem "$Build\mod\lpc_game_*.pdb" -ErrorAction SilentlyContinue | Sort-Object LastWriteTime | Select-Object -Last 1
if ($modPdb) { Copy-Item $modPdb.FullName (Join-Path $g $modPdb.Name) -ErrorAction SilentlyContinue }
"installed $Build into game\$Copy ($how)"
