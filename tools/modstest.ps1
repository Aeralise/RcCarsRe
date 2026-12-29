# The main menu's Mods screen (src\game\menumods.c): opens it (Up, Up, Enter from the main menu's first button),
# switches the first mod off (Right), goes to the second (Down), to Move up (Down x3) and presses it, then Apply
# (Up x2, Enter) and the message box (Enter), and quits. -Steps 0 only opens the screen and waits. -Dir picks the
# install, -Dump saves frames (RCCARSRE_FRAMEDUMP with -Every / -Start / -Max). The game starts with -novid and opens
# full screen: input meanwhile counts. It writes RcCarsRe.ini [Modern] ModOrder / ModsDisabled through Apply: back the
# ini up first.
param([string]$Exe = 'D:\Games\RcCars\_re\rebuild\out\RcCarsRe.exe', [string]$Dir = 'D:\Games\RcCars', [string]$Dump = '',
      [int]$Every = 30, [int]$Start = 0, [int]$Max = 40, [int]$Steps = 1, [int]$Wait = 6)
Add-Type @'
using System;
using System.Runtime.InteropServices;
public static class W9 {
  [DllImport("user32.dll", CharSet = CharSet.Ansi)] public static extern IntPtr FindWindow(string cls, string title);
  [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
}
'@
function Key($h, $vk, $scan, $ext, $name) {
  "key $name"
  $l = 1 -bor ($scan -shl 16); if ($ext) { $l = $l -bor (1 -shl 24) }
  [void][W9]::PostMessage($h, 0x100, [IntPtr]$vk, [IntPtr]$l)
  Start-Sleep -Milliseconds 80
  [void][W9]::PostMessage($h, 0x101, [IntPtr]$vk, [IntPtr]([int64]($l -bor (3 -shl 30)) -band 0xffffffff))
  Start-Sleep -Milliseconds 1200
}
function Up($h) { Key $h 0x26 0x48 $true 'Up' }
function Down($h) { Key $h 0x28 0x50 $true 'Down' }
function Right($h) { Key $h 0x27 0x4d $true 'Right' }
function Enter($h) { Key $h 0x0d 0x1c $false 'Enter' }
if (Get-Process RCCARS, RcCarsRe -ErrorAction SilentlyContinue) { "a game is running, not starting"; exit 1 }
if ($Dump) {
  New-Item -ItemType Directory -Force $Dump | Out-Null
  $env:RCCARSRE_FRAMEDUMP = $Dump; $env:RCCARSRE_FRAMEDUMP_EVERY = "$Every"
  $env:RCCARSRE_FRAMEDUMP_START = "$Start"; $env:RCCARSRE_FRAMEDUMP_MAX = "$Max"
}
$proc = Start-Process -FilePath $Exe -ArgumentList '-novid' -WorkingDirectory $Dir -PassThru
$h = [IntPtr]::Zero
for ($i = 0; $i -lt 50 -and $h -eq [IntPtr]::Zero; $i++) { Start-Sleep -Milliseconds 100; $h = [W9]::FindWindow('CRS_GAMES_MAINHWND', [NullString]::Value) }
if ($h -eq [IntPtr]::Zero) { "no window"; exit 1 }
Start-Sleep -Seconds $Wait
Up $h; Up $h; Enter $h                      # the main menu: Race -> Credits -> Mods, pressed
Start-Sleep -Seconds 2
if ($Steps -gt 0) {
  Right $h                                  # the first mod off
  Down $h                                   # the second mod
  Down $h; Down $h; Down $h                 # Apply, Main menu, Move up
  Enter $h                                  # Move up: the second mod on top
  Start-Sleep -Seconds 1
  Up $h; Up $h                              # Main menu, Apply (Move up is not selectable at the top)
  Enter $h                                  # Apply: RcCarsRe.ini, the message box
  Start-Sleep -Seconds 1
  Enter $h                                  # OK: back to the main menu
}
Start-Sleep -Seconds 3
[void][W9]::PostMessage($h, 0x10, [IntPtr]::Zero, [IntPtr]::Zero)
if (-not $proc.WaitForExit(10000)) { "did not exit, killing"; Stop-Process $proc } else { "exit code $($proc.ExitCode)" }
if ($Dump) { 'RCCARSRE_FRAMEDUMP', 'RCCARSRE_FRAMEDUMP_EVERY', 'RCCARSRE_FRAMEDUMP_START', 'RCCARSRE_FRAMEDUMP_MAX' | ForEach-Object { Remove-Item "Env:$_" } }
