# Makes (or refreshes) a separate game copy game\<Name> (LP2b, LP2c, ...) for agents doing risky work, so they don't
# touch the copy Chris plays (game\LP2). Job 08 track C. Built on xlive\tools\make_second_instance.ps1:
#  - game data are NTFS hard links to game\LP2 (no extra disk space); our small per-instance files are real copies
#    (LPC.ini, LPCNet.ini, dinput8.dll, xlive.dll, LPC.sym, ...), so each copy has its own settings, log, crash folder
#    and door pipe (\\.\pipe\lpc-door-<Name>)
#  - multi-instance on (renamed single-instance mutex), windowed at a small size, the network backend of your choice
# Run again after converters add new files to game\LP2 (new files get linked; existing links already see rewrites).
# Install a DLL build into a copy with install_build.ps1. Remove a copy with: Remove-Item -Recurse game\<Name>
# (deleting hard links never touches game\LP2's files). Never writes under D:\Steam.
param([Parameter(Mandatory)][ValidatePattern('^LP2[b-z]$')][string]$Name,
      [int]$Slot = 0, [ValidateSet('Dummy','Local','Steam')][string]$Backend = 'Dummy',
      [string]$Resolution = '1600x900')
$ErrorActionPreference = "Stop"
$root = (Resolve-Path "$PSScriptRoot\..\..").Path
$dst = Join-Path $root "game\$Name"
& "$root\work\xlive\tools\make_second_instance.ps1" -Dst $dst | Out-Host
. "$root\work\xlive\tools\ini.ps1"
if (-not $Slot) { $Slot = [int][char]$Name[3] - [int][char]'a' }   # LP2b -> 1, LP2c -> 2, ...
$net = Join-Path $dst 'LPCNet.ini'
Set-IniValue $net 'Net' 'Backend' $Backend; Set-IniValue $net 'Net' 'MultiInstance' '1'; Set-IniValue $net 'Net' 'LocalSlot' "$Slot"
$lpc = Join-Path $dst 'LPC.ini'
Set-IniValue $lpc 'Display' 'Mode' 'Windowed'; Set-IniValue $lpc 'Display' 'Resolution' $Resolution
Set-IniValue $lpc 'Dev' 'Door' '1'
# Gate 2026-11-06: a copy in the background reads no keyboard / mouse / pad and never grabs the focus or the cursor
# (dev\bgcopy.cpp; notes\door.md "Background copies: input and focus"). Start copies with start_copy.ps1.
Set-IniValue $lpc 'Dev' 'BackgroundInput' '0'; Set-IniValue $lpc 'Dev' 'NoActivate' '1'
"game\$Name ready: backend $Backend, slot $Slot, windowed $Resolution, door on (pipe lpc-door-$Name), background input off, no focus grabs"
