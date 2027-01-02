# Frame time of a renderer on the same frames (no key or mouse input): a rendertest.ps1 run with the fixed time step
# (so frame N shows the same game state whatever the speed), two frame dumps -Frames apart; the time between the two
# files' write times / Frames = the mean frame time of exactly those frames. Comparable between renderers and builds,
# unlike a real-time run (where every run is another race).
#   -Renderer d3d11 | vulkan   -Scene as rendertest.ps1   -Ini 'Key=value;Key=value' for the run
param([string]$Renderer = 'd3d11', [string]$Scene = 'beach1', [int]$First = 300, [int]$Frames = 6000,
      [string]$Ini = '', [string]$Env = '', [int]$Seconds = 40,
      [string]$Exe = 'D:\Games\RcCars\_re\research\vulkan\run\RcCarsRe.exe')
$dump = Join-Path $env:TEMP "rcre_frametime_$Renderer"
& "$PSScriptRoot\rendertest.ps1" -Exe $Exe -Scene $Scene -Renderer $Renderer -Dump $dump -Start $First -Every $Frames -Max 2 `
    -Seconds $Seconds -Ini $Ini -Env $Env | Out-Null
$f = Get-ChildItem $dump -Filter 'frame_*.bmp' | Sort-Object Name
if ($f.Count -lt 2) { "$Renderer ${Ini}: only $($f.Count) dump(s) - raise -Seconds"; exit 1 }
$ms = ($f[1].LastWriteTime - $f[0].LastWriteTime).TotalMilliseconds / $Frames
"{0} {1}: {2:N3} ms a frame = {3:N0} fps ({4} frames from frame {5})" -f $Renderer, $Ini, $ms, (1000 / $ms), $Frames, $First
