# Makes game\LP2b: a second LP2 folder for the two-instance co-op test on one PC (Backend=Local).
# Game data files are NTFS hard links to game\LP2 (no extra disk space; same drive required). Our own small files
# are real copies, so each instance has its own LPC.ini / LPCNet.ini / logs / crash folder.
# Run again after reinstalling our DLLs into game\LP2 to refresh the copies. Remove with: Remove-Item -Recurse game\LP2b
# (deleting hard links never touches game\LP2's files). Never writes under D:\Steam.
param([string]$Src = "$PSScriptRoot\..\..\..\game\LP2", [string]$Dst = "$PSScriptRoot\..\..\..\game\LP2b")
$ErrorActionPreference = "Stop"
$Src = (Resolve-Path $Src).Path
if ($Dst -match '\\Steam\\') { throw "refusing to write under a Steam folder" }
if (-not (Test-Path "$Src\LP2DX11.exe")) { throw "$Src\LP2DX11.exe not found" }
if ((Split-Path -Qualifier $Src) -ne (Split-Path -Qualifier ([IO.Path]::GetFullPath($Dst)))) { throw "hard links need the same drive" }
New-Item -ItemType Directory -Force $Dst | Out-Null
$Dst = (Resolve-Path $Dst).Path

$copy = @('LPC.ini','LPCNet.ini','xlive.dll','xlive_dummy.dll','dinput8.dll','LPC.sym','LPC.types','LPC.laa',  # Smooth 2026-11-06: + LPC.types (was a hard link into game\LP2)
          'LPCStats.ini','LPCUnlocks.ini','LPCChallenges.ini','files-used.csv','door-log.csv','LPC.warp')   # per instance (lead 2026-11-06: stats/unlocks/door log were hard links into Chris's copy)
$skip = '^(crash\\|shots\\|door-watch\\|.*\.log$|LPC\.log\..*|dinput8\.dll\.old$|LPC\.installed$|LPCNet\.installed$|rebuild-verify\.csv$)'
$linked = 0; $copied = 0
Get-ChildItem $Src -Recurse -File | ForEach-Object {
    $rel = $_.FullName.Substring($Src.Length + 1)
    if ($rel -match $skip) { return }
    $to = Join-Path $Dst $rel
    New-Item -ItemType Directory -Force (Split-Path $to) | Out-Null
    if ($copy -contains $rel) {
        Copy-Item $_.FullName $to -Force; $copied++
    } elseif (-not (Test-Path $to)) {
        New-Item -ItemType HardLink -Path $to -Target $_.FullName | Out-Null; $linked++
    }
}
# our install into LP2b too: build\xlive.dll + steam_api.dll (when built with the SDK), recorded in LP2b's LPCNet.installed
& cmd /c "`"$PSScriptRoot\..\install.bat`" `"$Dst`""
if ($LASTEXITCODE) { throw "install.bat into $Dst failed" }
# steam_api.dll is per instance only when it's ours (listed in LPCNet.installed); LP2's own copy stays a hard link
if ((Test-Path "$Dst\LPCNet.installed") -and (Select-String "$Dst\LPCNet.installed" -Pattern '^steam_api\.dll$' -Quiet)) { $copy += 'steam_api.dll' }
# every file that must differ per instance is a real copy (link count 1), never a hard link
foreach ($f in $copy) {
    $p = Join-Path $Dst $f
    if ((Test-Path $p) -and ((fsutil hardlink list $p | Measure-Object).Count -gt 1)) { throw "$f in $Dst is a hard link" }
}
# second instance: Local slot 1, multi-instance on, a smaller window
. "$PSScriptRoot\ini.ps1"
$net = Join-Path $Dst 'LPCNet.ini'
if (-not (Test-Path $net)) { Set-Content $net "[Net]`r`n" -NoNewline }
Set-IniValue $net 'Net' 'Backend' 'Local'; Set-IniValue $net 'Net' 'MultiInstance' '1'; Set-IniValue $net 'Net' 'LocalSlot' '1'
$lpc = Join-Path $Dst 'LPC.ini'
if (Test-Path $lpc) { Set-IniValue $lpc 'Display' 'Mode' 'Windowed'; Set-IniValue $lpc 'Display' 'Resolution' '1600x900' }
"game\LP2b ready: $linked new hard links, $copied copies (per-instance files checked: not links). B = windowed 1600x900, Local slot 1."
