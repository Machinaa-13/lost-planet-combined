# Prepares YOUR OWN copy of Lost Planet 2's LP2DX11.exe for the dev door DLL:
#   1. checks it is the Steam DX11 build (2010-08-03) that our DLL's addresses are for
#   2. removes the SteamStub wrapper with Steamless (download it yourself: github.com/atom0s/Steamless/releases)
#   3. sets the 4 GB (Large Address Aware) flag
# The original is kept next to it as LP2DX11.original.exe. Run it on a COPY of your game folder, never on the Steam install.
#
# Example:
#   powershell -ExecutionPolicy Bypass -File prepare_exe.ps1 -GameDir "D:\LP2-modding" -Steamless "C:\Tools\Steamless\Steamless.CLI.exe"
param(
    [Parameter(Mandatory)][string]$GameDir,
    [Parameter(Mandatory)][string]$Steamless
)
$ErrorActionPreference = "Stop"
$exe = Join-Path $GameDir "LP2DX11.exe"
$orig = Join-Path $GameDir "LP2DX11.original.exe"
if (-not (Test-Path $exe)) { throw "$exe not found" }
if (-not (Test-Path $Steamless)) { throw "Steamless.CLI.exe not found at $Steamless" }
if ($GameDir -match '\\steamapps\\common\\') { throw "This looks like your Steam install. Copy the whole game folder somewhere else and run this on the copy." }

function Read-Header($path) {
    $b = [IO.File]::ReadAllBytes($path)
    $pe = [BitConverter]::ToInt32($b, 0x3C)
    [pscustomobject]@{
        Timestamp   = [BitConverter]::ToUInt32($b, $pe + 8)
        Flags       = [BitConverter]::ToUInt16($b, $pe + 22)
        SizeOfImage = [BitConverter]::ToUInt32($b, $pe + 24 + 56)
        Bytes       = $b
        Pe          = $pe
    }
}
$kTimestamp = [uint32]0x4C57AB89     # Steam DX11 build, 2010-08-03
$kWrapped = [uint32]0x01651000       # SizeOfImage with the SteamStub .bind section
$kUnwrapped = [uint32]0x01623000     # SizeOfImage after Steamless (what our DLL checks for)

$h = Read-Header $exe
if ($h.Timestamp -ne $kTimestamp) {
    throw ("LP2DX11.exe has timestamp 0x{0:X8}, not the Steam DX11 build 0x{1:X8}. Our DLL only supports that build (DX9 and disc exes have other timestamps)." -f $h.Timestamp, $kTimestamp)
}
if ($h.SizeOfImage -eq $kWrapped) {
    "Steam-wrapped exe found: running Steamless..."
    & $Steamless $exe | Out-Host
    $unpacked = "$exe.unpacked.exe"
    if (-not (Test-Path $unpacked)) { throw "Steamless did not write $unpacked (see its output above)" }
    if (-not (Test-Path $orig)) { Move-Item $exe $orig } else { Remove-Item $exe }
    Move-Item $unpacked $exe
    $h = Read-Header $exe
} elseif ($h.SizeOfImage -eq $kUnwrapped) {
    "Already unwrapped."
} else {
    throw ("Unexpected SizeOfImage 0x{0:X8} (wrapped 0x{1:X8} / unwrapped 0x{2:X8})." -f $h.SizeOfImage, $kWrapped, $kUnwrapped)
}
if ($h.SizeOfImage -ne $kUnwrapped) { throw ("After Steamless, SizeOfImage is 0x{0:X8}, expected 0x{1:X8}." -f $h.SizeOfImage, $kUnwrapped) }

# 4 GB flag: IMAGE_FILE_LARGE_ADDRESS_AWARE (0x0020) in the PE Characteristics, then fix the PE checksum.
if ($h.Flags -band 0x20) { "4 GB flag already on." }
else {
    $b = $h.Bytes; $pe = $h.Pe
    $flags = [uint16]($h.Flags -bor 0x20)
    [BitConverter]::GetBytes($flags).CopyTo($b, $pe + 22)
    $cs = $pe + 24 + 64
    [BitConverter]::GetBytes([uint32]0).CopyTo($b, $cs)
    Add-Type -TypeDefinition @'
public static class PeSum {
    public static uint Compute(byte[] d) {
        ulong s = 0; int n = d.Length & ~1;
        for (int i = 0; i < n; i += 2) { s += (ulong)(d[i] | (d[i + 1] << 8)); s = (s & 0xFFFF) + (s >> 16); }
        if ((d.Length & 1) != 0) { s += d[d.Length - 1]; s = (s & 0xFFFF) + (s >> 16); }
        s = (s & 0xFFFF) + (s >> 16);
        return (uint)((s + (ulong)d.Length) & 0xFFFFFFFF);
    }
}
'@
    [BitConverter]::GetBytes([PeSum]::Compute($b)).CopyTo($b, $cs)
    [IO.File]::WriteAllBytes($exe, $b)
    "4 GB flag set."
}
$h = Read-Header $exe
"Done: LP2DX11.exe timestamp 0x{0:X8}, SizeOfImage 0x{1:X8}, 4 GB flag {2}. Original kept as LP2DX11.original.exe." -f $h.Timestamp, $h.SizeOfImage, $(if ($h.Flags -band 0x20) { 'on' } else { 'off' })
