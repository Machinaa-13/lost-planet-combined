# Lumen2 2026-11-03: convert BMP shots to PNG (System.Drawing); -Scale <0..1> for previews
param([Parameter(Mandatory)][string]$In, [string]$Out = '', [double]$Scale = 1.0)
Add-Type -AssemblyName System.Drawing
$b = [System.Drawing.Image]::FromFile($In)
if (-not $Out) { $Out = [IO.Path]::ChangeExtension($In, '.png') }
if ($Scale -ne 1.0) { $n = New-Object System.Drawing.Bitmap $b, ([int]($b.Width * $Scale)), ([int]($b.Height * $Scale)); $n.Save($Out, [System.Drawing.Imaging.ImageFormat]::Png); $n.Dispose() }
else { $b.Save($Out, [System.Drawing.Imaging.ImageFormat]::Png) }
$b.Dispose(); $Out
