# Drives the player's car: main menu Race, Quick race Race, then on the race screen Up held for -Fwd seconds,
# Up + Left (Up + Right with -Right) for -Turn seconds, both let go, Esc twice, quit. The log's "CAR: player at" lines
# (every 2 s) and the frame dumps (-Dump / -Start / -Every / -Max, as racetest.ps1) show the result. The keys go to the
# window as WM_KEYDOWN / WM_KEYUP with the arrows' scan codes. It opens the game full screen: input meanwhile counts.
# -Fps <n|original|off>: [Modern] FpsLimit in RcCarsRe.ini next to the exe for this run (the previous value, or its
#   absence, is restored afterwards).
# -PhysLog <file>: RCCARSRE_PHYSLOG for this run: the player car's physics passes as CSV (carphys.c physLogLine).
# -Turn 0: no turn key at all (a straight run). -Coast <s>: the wait after the keys are let go (default 3).
# -Hold <s>: after the coast, the turn key alone (or -HoldKey Left|Right) is held for that long, then 2 s of rest:
#   exercises the roll-over recovery 0x5091f0 on a car lying on its side / roof (default 0: not done).
# -PauseAt <s>: while Up is held, after that many seconds Esc (the pause menu), Up kept held for -PauseFor seconds
#   (default 4), Esc (the menu closes: the quick pause), -PauseFor / 2 seconds, Esc (the quick pause ends), then the
#   rest of -Fwd. The car must stand during both pauses (default 0: not done; needs -Fwd > -PauseAt).
param([string]$Exe = 'D:\Games\RcCars\_re\rebuild\out\RcCarsRe.exe', [string]$Dir = 'D:\Games\RcCars', [string]$Dump = '',
      [int]$Every = 20, [int]$LoadWait = 12, [switch]$NoBack, [int]$MenuWait = 6, [string]$ExeArgs = '', [switch]$Intro, [int]$Start = 0, [int]$Max = 40, [int]$Fwd = 3, [int]$Turn = 2,
      [string]$Fps = '', [string]$PhysLog = '', [switch]$Right, [int]$Coast = 3, [int]$Hold = 0, [string]$HoldKey = '',
      [int]$PauseAt = 0, [int]$PauseFor = 4)
Add-Type @'
using System;
using System.Text;
using System.Runtime.InteropServices;
public static class W5 {
  [DllImport("user32.dll", CharSet = CharSet.Ansi)] public static extern IntPtr FindWindow(string cls, string title);
  [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
  [DllImport("kernel32.dll", CharSet = CharSet.Ansi)] public static extern int GetPrivateProfileString(string sect, string key, string def, StringBuilder buf, int size, string path);
  [DllImport("kernel32.dll", CharSet = CharSet.Ansi)] public static extern bool WritePrivateProfileString(string sect, string key, string val, string path);
}
'@
function Click($h, $fx, $fy) {
  $lp = [IntPtr]((([int]($fy * 1440)) -shl 16) -bor ([int]($fx * 2560)))
  [void][W5]::PostMessage($h, 0x200, [IntPtr]0, $lp); Start-Sleep -Milliseconds 400
  [void][W5]::PostMessage($h, 0x201, [IntPtr]1, $lp); Start-Sleep -Milliseconds 80
  [void][W5]::PostMessage($h, 0x202, [IntPtr]0, $lp)
}
function Key($h, $vk, $scan, $ext) {
  $l = 1 -bor ($scan -shl 16); if ($ext) { $l = $l -bor (1 -shl 24) }
  [void][W5]::PostMessage($h, 0x100, [IntPtr]$vk, [IntPtr]$l)
  Start-Sleep -Milliseconds 80
  $l2 = $l -bor (3 -shl 30)
  [void][W5]::PostMessage($h, 0x101, [IntPtr]$vk, [IntPtr]([int64]$l2 -band 0xffffffff))
}
function Down($h, $vk, $scan) { $l = 1 -bor ($scan -shl 16) -bor (1 -shl 24); [void][W5]::PostMessage($h, 0x100, [IntPtr]$vk, [IntPtr]$l) }
function Up($h, $vk, $scan) { $l = 1 -bor ($scan -shl 16) -bor (1 -shl 24) -bor (3 -shl 30); [void][W5]::PostMessage($h, 0x101, [IntPtr]$vk, [IntPtr]([int64]$l -band 0xffffffff)) }
if (-not $Intro) { $ExeArgs = "$ExeArgs -novid".Trim() }
if (Get-Process RCCARS -ErrorAction SilentlyContinue) { "the original RCCARS.exe is running, not starting"; exit 1 }
if (Get-Process RcCarsRe -ErrorAction SilentlyContinue) { "RcCarsRe.exe is already running, not starting"; exit 1 }
if ($Fps -and -not ($Fps -match '^\d+$' -or $Fps -eq 'original' -or $Fps -eq 'off')) { "-Fps takes a number, original or off"; exit 1 }
# the run's settings; Restore puts everything back
$ini = Join-Path (Split-Path -Parent ([IO.Path]::GetFullPath($Exe))) 'RcCarsRe.ini'
$fpsOld = $null
if ($Fps) {
  $sb = New-Object System.Text.StringBuilder 64
  [void][W5]::GetPrivateProfileString('Modern', 'FpsLimit', [NullString]::Value, $sb, 64, $ini)
  $fpsOld = if ((Test-Path $ini) -and (Select-String -Path $ini -Pattern '^\s*FpsLimit\s*=' -Quiet)) { $sb.ToString() } else { '' }
  [void][W5]::WritePrivateProfileString('Modern', 'FpsLimit', $Fps, $ini)
  "FpsLimit=$Fps for this run (was '$fpsOld')"
}
if ($PhysLog) {
  $PhysLog = [IO.Path]::GetFullPath($PhysLog)
  New-Item -ItemType Directory -Force (Split-Path -Parent $PhysLog) | Out-Null
  $env:RCCARSRE_PHYSLOG = $PhysLog
  "PHYSLOG $PhysLog"
}
function Restore {
  if ($Fps) {
    if ($fpsOld) { [void][W5]::WritePrivateProfileString('Modern', 'FpsLimit', $fpsOld, $ini) }
    else { [void][W5]::WritePrivateProfileString('Modern', 'FpsLimit', [NullString]::Value, $ini) }
    "FpsLimit restored ('$fpsOld')"
  }
  if ($PhysLog) { Remove-Item Env:RCCARSRE_PHYSLOG -ErrorAction SilentlyContinue }
  if ($Dump) { 'RCCARSRE_FRAMEDUMP', 'RCCARSRE_FRAMEDUMP_EVERY', 'RCCARSRE_FRAMEDUMP_START', 'RCCARSRE_FRAMEDUMP_MAX' | ForEach-Object { Remove-Item "Env:$_" -ErrorAction SilentlyContinue } }
}
if ($Dump) { New-Item -ItemType Directory -Force $Dump | Out-Null; $env:RCCARSRE_FRAMEDUMP = $Dump; $env:RCCARSRE_FRAMEDUMP_EVERY = "$Every"; $env:RCCARSRE_FRAMEDUMP_START = "$Start"; $env:RCCARSRE_FRAMEDUMP_MAX = "$Max" }
$proc = if ($ExeArgs) { Start-Process -FilePath $Exe -ArgumentList $ExeArgs -WorkingDirectory $Dir -PassThru } else { Start-Process -FilePath $Exe -WorkingDirectory $Dir -PassThru }
$h = [IntPtr]::Zero
for ($i = 0; $i -lt 50 -and $h -eq [IntPtr]::Zero; $i++) { Start-Sleep -Milliseconds 100; $h = [W5]::FindWindow('CRS_GAMES_MAINHWND', [NullString]::Value) }
if ($h -eq [IntPtr]::Zero) { "no window"; Restore; exit 1 }
# the turn's key: Left (VK 0x25, scan 0x4b) or Right (VK 0x27, scan 0x4d)
$turnVk = 0x25; $turnScan = 0x4b; $turnName = 'Left'
if ($Right) { $turnVk = 0x27; $turnScan = 0x4d; $turnName = 'Right' }
Start-Sleep -Seconds 3
Start-Sleep -Seconds $MenuWait
"main menu: click Race"; Click $h 0.11 0.93; Start-Sleep -Milliseconds 2500
"quick race: click Race"; Click $h 0.11 0.93
Start-Sleep -Seconds $LoadWait
"drive: Up"; Down $h 0x26 0x48
if ($PauseAt -gt 0 -and $PauseAt -lt $Fwd) {
  Start-Sleep -Seconds $PauseAt
  "pause: Esc (the pause menu), Up still held"; Key $h 0x1b 1 $false; Start-Sleep -Seconds $PauseFor
  "pause: Esc (the menu closes, the quick pause)"; Key $h 0x1b 1 $false; Start-Sleep -Milliseconds ($PauseFor * 500)
  "pause: Esc (the quick pause ends)"; Key $h 0x1b 1 $false
  Start-Sleep -Seconds ($Fwd - $PauseAt)
} else { Start-Sleep -Seconds $Fwd }
"drive: Up + $turnName"; if ($Turn -gt 0) { Down $h $turnVk $turnScan; Start-Sleep -Seconds $Turn; Up $h $turnVk $turnScan }
Up $h 0x26 0x48
"drive: released"; Start-Sleep -Seconds $Coast
if ($Hold -gt 0) {
  $hVk = $turnVk; $hScan = $turnScan; $hName = $turnName
  if ($HoldKey -eq 'Left') { $hVk = 0x25; $hScan = 0x4b; $hName = 'Left' } elseif ($HoldKey -eq 'Right') { $hVk = 0x27; $hScan = 0x4d; $hName = 'Right' }
  "recovery: hold $hName"; Down $h $hVk $hScan; Start-Sleep -Seconds $Hold; Up $h $hVk $hScan
  "recovery: released"; Start-Sleep -Seconds 2
}
"race screen: Esc"; Key $h 0x1b 1 $false
Start-Sleep -Seconds $MenuWait
"quick race again: Esc (back)"; Key $h 0x1b 1 $false; Start-Sleep -Milliseconds 2500
[void][W5]::PostMessage($h, 0x10, [IntPtr]::Zero, [IntPtr]::Zero)
if (-not $proc.WaitForExit(10000)) { "did not exit, killing"; Stop-Process $proc } else { "exit code $($proc.ExitCode)" }
Restore
