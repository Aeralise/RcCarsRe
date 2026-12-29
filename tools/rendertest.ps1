# Renderer comparison runs (no key or mouse input): starts an exe with -novid -dev, a fixed frame time
# (RCCARSRE_FIXEDDT, so two runs show the same game state at the same frame number; RCCARSRE_SRAND: a race's
# frames are counted from its countdown, RCCARSRE_FRAMEDUMP_RACE) and frame dumps
# (RCCARSRE_FRAMEDUMP), then quits through the developer console's `quit` (RCCARSRE_DEVCMDS).
#   -Exe       the exe (a scratch copy with its own RcCarsRe.ini next to it, so the user's ini is never touched)
#   -Dir       the game folder (the working directory)
#   -Scene     menu | quick (the Quick race screen) | beach1 | country (country_1) | <a -tracks name>
#   -Renderer  d3d11 | vulkan (RCCARSRE_RENDERER, overrides [Graphics] Renderer for this run) | '' the ini's
#   -Dump      the folder for frame_NNNN.bmp
#   -Start/-Every/-Max  the frames dumped; -Seconds  the wall time before `quit`
param([string]$Exe = 'D:\Games\RcCars\_re\research\vulkan\run\RcCarsRe.exe', [string]$Dir = 'D:\Games\RcCars',
      [string]$Scene = 'menu', [string]$Renderer = '', [string]$Dump = '', [int]$Start = 200, [int]$Every = 100,
      [int]$Max = 6, [int]$Seconds = 20, [int]$Fps = 60, [string]$Extra = '', [string]$Env = '', [string]$Ini = '')
if (Get-Process RCCARS -ErrorAction SilentlyContinue) { "the original RCCARS.exe is running, not starting"; exit 1 }
if (Get-Process RcCarsRe -ErrorAction SilentlyContinue) { "RcCarsRe.exe is running, not starting"; exit 1 }
$args2 = '-novid -dev -mute'   # (-mute: the test runs are silent)
switch ($Scene) {
  'menu'    { }
  'quick'   { $env:RCCARSRE_MENU = '644' }
  'beach1'  { $args2 += ' -tracks beach_1'; $env:RCCARSRE_FRAMEDUMP_RACE = '1' }
  'country' { $args2 += ' -tracks country_1'; $env:RCCARSRE_FRAMEDUMP_RACE = '1' }
  default   { $args2 += " -tracks $Scene"; $env:RCCARSRE_FRAMEDUMP_RACE = '1' }
}
if ($Extra) { $args2 += " $Extra" }
$env:RCCARSRE_FIXEDDT = "$Fps"
$env:RCCARSRE_SRAND = "1"
$env:RCCARSRE_DEVCMDS = "wait $Seconds;quit"
if ($Renderer) { $env:RCCARSRE_RENDERER = $Renderer }
if ($Ini) { $env:RCCARSRE_INI = $Ini }   # [Modern] keys for this run, e.g. 'AntiAlias=off;SSAO=0'
$extraEnv = @()
if ($Env) { foreach ($kv in $Env.Split(';')) { $p = $kv.Split('=', 2); Set-Item "Env:$($p[0])" $p[1]; $extraEnv += $p[0] } }
if ($Dump) {
  New-Item -ItemType Directory -Force $Dump | Out-Null
  Get-ChildItem $Dump -Filter 'frame_*.bmp' -ErrorAction SilentlyContinue | Remove-Item -Force
  $env:RCCARSRE_FRAMEDUMP = $Dump; $env:RCCARSRE_FRAMEDUMP_EVERY = "$Every"
  $env:RCCARSRE_FRAMEDUMP_START = "$Start"; $env:RCCARSRE_FRAMEDUMP_MAX = "$Max"
}
$t0 = Get-Date
$proc = Start-Process -FilePath $Exe -ArgumentList $args2 -WorkingDirectory $Dir -PassThru
if (-not $proc.WaitForExit(($Seconds + 60) * 1000)) { "did not exit, killing"; Stop-Process $proc -Force } else { "exit code $($proc.ExitCode), $([int]((Get-Date) - $t0).TotalSeconds) s" }
$names = @('RCCARSRE_MENU', 'RCCARSRE_FIXEDDT', 'RCCARSRE_SRAND', 'RCCARSRE_DEVCMDS', 'RCCARSRE_RENDERER', 'RCCARSRE_FRAMEDUMP',
  'RCCARSRE_FRAMEDUMP_EVERY', 'RCCARSRE_FRAMEDUMP_START', 'RCCARSRE_FRAMEDUMP_MAX', 'RCCARSRE_INI', 'RCCARSRE_FRAMEDUMP_RACE') + $extraEnv
$names | ForEach-Object { Remove-Item "Env:$_" -ErrorAction SilentlyContinue }
