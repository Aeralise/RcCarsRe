# Drives out\RcCarsRe.exe through the race start: intro Esc, main menu Race, Quick race Race, the race screen Esc,
# back to the main menu, quit. -Dir picks the install (DVD or Steam), -Dump saves frames (RCCARSRE_FRAMEDUMP),
# -ExeArgs "-debug 6" logs the sounds, clicks and presses. The game starts with -novid (no intro); -Intro plays it
# (one Esc: the DVD install's first part). It opens the game full screen: input meanwhile counts.
param([string]$Exe = 'D:\Games\RcCars\_re\rebuild\out\RcCarsRe.exe', [string]$Dir = 'D:\Games\RcCars', [string]$Dump = '',
      [int]$Every = 20, [int]$LoadWait = 12, [switch]$NoBack, [int]$MenuWait = 6, [string]$ExeArgs = '', [switch]$Intro, [int]$Start = 0, [int]$Max = 40)
Add-Type @'
using System;
using System.Runtime.InteropServices;
public static class W5 {
  [DllImport("user32.dll", CharSet = CharSet.Ansi)] public static extern IntPtr FindWindow(string cls, string title);
  [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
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
if (-not $Intro) { $ExeArgs = "$ExeArgs -novid".Trim() }   # -novid: straight to the main menu
if (Get-Process RCCARS -ErrorAction SilentlyContinue) { "the original RCCARS.exe is running, not starting"; exit 1 }
if ($Dump) { New-Item -ItemType Directory -Force $Dump | Out-Null; $env:RCCARSRE_FRAMEDUMP = $Dump; $env:RCCARSRE_FRAMEDUMP_EVERY = "$Every"; $env:RCCARSRE_FRAMEDUMP_START = "$Start"; $env:RCCARSRE_FRAMEDUMP_MAX = "$Max" }
$proc = if ($ExeArgs) { Start-Process -FilePath $Exe -ArgumentList $ExeArgs -WorkingDirectory $Dir -PassThru } else { Start-Process -FilePath $Exe -WorkingDirectory $Dir -PassThru }
$h = [IntPtr]::Zero
for ($i = 0; $i -lt 200 -and $h -eq [IntPtr]::Zero; $i++) { Start-Sleep -Milliseconds 100; $h = [W5]::FindWindow('CRS_GAMES_MAINHWND', [NullString]::Value) }
if ($h -eq [IntPtr]::Zero) { "no window"; exit 1 }
Start-Sleep -Seconds 3
if ($Intro) { "intro: Esc"; Key $h 0x1b 1 $false }
Start-Sleep -Seconds $MenuWait
"main menu: click Race"; Click $h 0.11 0.93; Start-Sleep -Milliseconds 2500
"quick race: click Race"; Click $h 0.11 0.93
Start-Sleep -Seconds $LoadWait
"race screen: Esc"; Key $h 0x1b 1 $false
Start-Sleep -Seconds $MenuWait
if (-not $NoBack) { "quick race again: Esc (back)"; Key $h 0x1b 1 $false; Start-Sleep -Milliseconds 2500 }
[void][W5]::PostMessage($h, 0x10, [IntPtr]::Zero, [IntPtr]::Zero)
if (-not $proc.WaitForExit(10000)) { "did not exit, killing"; Stop-Process $proc } else { "exit code $($proc.ExitCode)" }
if ($Dump) { 'RCCARSRE_FRAMEDUMP', 'RCCARSRE_FRAMEDUMP_EVERY', 'RCCARSRE_FRAMEDUMP_START', 'RCCARSRE_FRAMEDUMP_MAX' | ForEach-Object { Remove-Item "Env:$_" } }
