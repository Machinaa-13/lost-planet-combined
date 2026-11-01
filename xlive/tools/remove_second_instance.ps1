# Deletes game\LP2b (the second-instance folder) and nothing else. Hard links in it point at game\LP2's data, which
# stays intact: deleting a hard link only removes that name.
param([string]$Dir = "$PSScriptRoot\..\..\..\game\LP2b")
$ErrorActionPreference = "Stop"
if (-not (Test-Path $Dir)) { "nothing to remove: $Dir"; exit 0 }
$Dir = (Resolve-Path $Dir).Path
if ((Split-Path -Leaf $Dir) -ne 'LP2b') { throw "refusing: $Dir is not an LP2b folder" }
if ($Dir -match '\\Steam\\') { throw "refusing to touch a Steam folder" }
if (Get-Process LP2DX11 -EA 0 | Where-Object { $_.Path -like "$Dir\*" }) { throw "LP2 is running from $Dir. Quit it first." }
Remove-Item -Recurse -Force -LiteralPath $Dir
"removed $Dir"
