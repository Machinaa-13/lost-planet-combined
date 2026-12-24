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
# Turbo3 2026-12-24: never write into the file that is there. It can be one file with game\LP2's (a hard link): the plain
# Copy-Item here put Squad7's test build into Chris's game through LP2f\dinput8.dll. The new file is written next to it,
# the old NAME is moved away (that works for a loaded DLL too, and never touches the other names) and the new one takes its place.
function SharedWith([string]$File) {
    $me = (Resolve-Path $File).Path
    @(fsutil hardlink list $me 2>$null | Where-Object { $_ -and -not $me.EndsWith($_, [StringComparison]::OrdinalIgnoreCase) })
}
function Put([string]$Src, [string]$Name, [string]$Aside) {   # "" or the name the old file, still in use, has now
    $dst = Join-Path $g $Name
    Copy-Item $Src "$dst.new" -Force -ErrorAction Stop
    if ((Get-Item "$dst.new").Length -ne (Get-Item $Src).Length) { Remove-Item "$dst.new" -Force; throw "$dst.new is not whole: $Name left as it was" }
    if (-not (Test-Path $dst)) { Move-Item "$dst.new" $dst -ErrorAction Stop; return "" }
    $other = @(SharedWith $dst)
    if ($other.Count) {
        $chris = @($other | Where-Object { $_ -match '\\game\\LP2\\' }).Count
        Write-Host ("NOTE: game\$Copy\$Name was the same file as " + ($other[0..2] -join ', ') + $(if ($other.Count -gt 3) { ", ... ($($other.Count) in all)" }) +
            $(if ($chris -and $Copy -ne 'LP2') { ": CHRIS'S GAME. Not written through; this copy has its own file now. Tell the lead how the link got there." }
              else { ": not written through, this one has its own file now." }))
    }
    Rename-Item $dst $Aside -ErrorAction Stop
    try { Move-Item "$dst.new" $dst -ErrorAction Stop }
    catch { Rename-Item (Join-Path $g $Aside) $Name; Remove-Item "$dst.new" -Force -ErrorAction SilentlyContinue; throw }
    try { Remove-Item (Join-Path $g $Aside) -Force -ErrorAction Stop; return "" } catch { return $Aside }
}
function PutOther([string]$Src, [string]$Name) {   # the files beside the DLL: a failure is said, the install goes on
    try {
        $n = 0; while (Test-Path (Join-Path $g "$Name.swap$n")) { Remove-Item (Join-Path $g "$Name.swap$n") -Force -ErrorAction SilentlyContinue; $n++ }
        [void](Put $Src $Name "$Name.swap$n")
    } catch { Write-Host "WARN: $Name not installed: $($_.Exception.Message)" }
}
$n = 1; while (Test-Path "$g\dinput8.dll.old$n") { $n++ }
$inUse = Put "$Build\dinput8.dll" "dinput8.dll" "dinput8.dll.old$n"
if ($inUse) {
    Add-Content "$g\LPC.installed" $inUse -Encoding ascii
    $how = "previous one in use, renamed to $inUse"
} else { $how = "swapped in" }
if (Test-Path "$Build\LPC.sym") { PutOther "$Build\LPC.sym" "LPC.sym" }
if (Test-Path "$Build\LPC.types") { PutOther "$Build\LPC.types" "LPC.types" }  # Probe 2026-11-06
foreach ($m in Get-ChildItem "$Build\lpc_*.dll" -ErrorAction SilentlyContinue) { PutOther $m.FullName $m.Name }
# Tracer 2026-11-29: our PDBs next to the DLLs, so door `who` / `quarantine sweep` / watch --stack name our own frames and
# globals (dev\tracer.cpp loads them from the game folder, never from the build folder: a PDB held open there would
# make the next build fail). The module's PDB has a per-build name (mod\lpc_game_HHMMSS.pdb): the newest one.
if (Test-Path "$Build\dinput8.pdb") { PutOther "$Build\dinput8.pdb" "dinput8.pdb" }
$modPdb = Get-ChildItem "$Build\mod\lpc_game_*.pdb" -ErrorAction SilentlyContinue | Sort-Object LastWriteTime | Select-Object -Last 1
if ($modPdb) { PutOther $modPdb.FullName $modPdb.Name }
"installed $Build into game\$Copy ($how)"
