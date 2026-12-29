# Opens the main menu, waits there, then quits. -Dir picks the install, -Dump saves frames (RCCARSRE_FRAMEDUMP with
# -Every / -Start / -Max). The game starts with -novid (no intro); -Intro plays it, skipped by -IntroEsc Esc presses
# (one per part: 2 on the DVD install, 3 on Steam). It opens the game full screen: input meanwhile counts.
param([string]$Exe = 'D:\Games\RcCars\_re\rebuild\out\RcCarsRe.exe', [string]$Dir = 'D:\Games\RcCars', [string]$Dump = '',
      [int]$Every = 60, [int]$Start = 0, [int]$Max = 20, [int]$MenuWait = 6, [string]$ExeArgs = '', [int]$IntroEsc = 2, [switch]$Intro)
Add-Type @'
using System;
using System.Runtime.InteropServices;
public static class W8 {
  [DllImport("user32.dll", CharSet = CharSet.Ansi)] public static extern IntPtr FindWindow(string cls, string title);
  [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
}
'@
function Key($h, $vk, $scan, $ext) {
  $l = 1 -bor ($scan -shl 16); if ($ext) { $l = $l -bor (1 -shl 24) }
  [void][W8]::PostMessage($h, 0x100, [IntPtr]$vk, [IntPtr]$l)
  Start-Sleep -Milliseconds 80
  [void][W8]::PostMessage($h, 0x101, [IntPtr]$vk, [IntPtr]([int64]($l -bor (3 -shl 30)) -band 0xffffffff))
}
if (-not $Intro) { $ExeArgs = "$ExeArgs -novid".Trim(); $IntroEsc = 0 }   # -novid: straight to the main menu
if (Get-Process RCCARS -ErrorAction SilentlyContinue) { "the original RCCARS.exe is running, not starting"; exit 1 }
if ($Dump) {
  New-Item -ItemType Directory -Force $Dump | Out-Null
  $env:RCCARSRE_FRAMEDUMP = $Dump; $env:RCCARSRE_FRAMEDUMP_EVERY = "$Every"
  $env:RCCARSRE_FRAMEDUMP_START = "$Start"; $env:RCCARSRE_FRAMEDUMP_MAX = "$Max"
}
$proc = if ($ExeArgs) { Start-Process -FilePath $Exe -ArgumentList $ExeArgs -WorkingDirectory $Dir -PassThru } else { Start-Process -FilePath $Exe -WorkingDirectory $Dir -PassThru }
$h = [IntPtr]::Zero
for ($i = 0; $i -lt 50 -and $h -eq [IntPtr]::Zero; $i++) { Start-Sleep -Milliseconds 100; $h = [W8]::FindWindow('CRS_GAMES_MAINHWND', [NullString]::Value) }
if ($h -eq [IntPtr]::Zero) { "no window"; exit 1 }
Start-Sleep -Seconds 3
if ($IntroEsc -gt 0) { foreach ($n in 1..$IntroEsc) { "intro: Esc"; Key $h 0x1b 1 $false; Start-Sleep -Milliseconds 1500 } }
Start-Sleep -Seconds $MenuWait
[void][W8]::PostMessage($h, 0x10, [IntPtr]::Zero, [IntPtr]::Zero)
if (-not $proc.WaitForExit(10000)) { "did not exit, killing"; Stop-Process $proc } else { "exit code $($proc.ExitCode)" }
if ($Dump) { 'RCCARSRE_FRAMEDUMP', 'RCCARSRE_FRAMEDUMP_EVERY', 'RCCARSRE_FRAMEDUMP_START', 'RCCARSRE_FRAMEDUMP_MAX' | ForEach-Object { Remove-Item "Env:$_" } }
