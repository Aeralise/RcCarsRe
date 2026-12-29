# Starts the rebuilt game (-novid), waits for the main menu, then plays a key script and quits. -Keys is a comma
# list of steps: a key name (down, up, left, right, enter, esc, tab, bksp, home, end) optionally with *N, "wait<s>" to
# wait, "text:<chars>" to type characters (WM_CHAR, as the edit fields take them), "click:<fx>:<fy>" a left click at
# that fraction of the screen (moves the mouse cursor), "hold:<key>:<s>" a key held (an injected key event). -Dump saves frames
# (RCCARSRE_FRAMEDUMP with -Every / -Start / -Max). Like menutest.ps1 it opens the game full screen.
param([string]$Exe = 'D:\Games\RcCars\_re\rebuild\out\RcCarsRe.exe', [string]$Dir = 'D:\Games\RcCars', [string]$Dump = '',
      [int]$Every = 60, [int]$Start = 0, [int]$Max = 40, [int]$MenuWait = 4, [string]$Keys = '', [int]$EndWait = 2,
      [switch]$ParkMouse)
# -ParkMouse: the mouse cursor to the middle of the screen's bottom edge first, where the menus have no widget (the
# menus give the focus to the widget under the cursor, which makes the key scripts depend on where the mouse rests)
Add-Type @'
using System;
using System.Runtime.InteropServices;
public static class W9 {
  [DllImport("user32.dll", CharSet = CharSet.Ansi)] public static extern IntPtr FindWindow(string cls, string title);
  [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
  [DllImport("user32.dll")] public static extern int GetSystemMetrics(int i);
  [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
  [StructLayout(LayoutKind.Sequential)] public struct RC { public int l, t, r, b; }
  [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RC r);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RC r);
  [DllImport("user32.dll")] public static extern void keybd_event(byte vk, byte scan, uint flags, UIntPtr extra);
}
'@
[void][W9]::SetProcessDPIAware()   # the screen's real pixels (click positions are posted in client pixels)
$vk = @{ down = @(0x28, 0x50, 1); up = @(0x26, 0x48, 1); left = @(0x25, 0x4b, 1); right = @(0x27, 0x4d, 1);
         enter = @(0x0d, 0x1c, 0); esc = @(0x1b, 0x01, 0); tab = @(0x09, 0x0f, 0); bksp = @(0x08, 0x0e, 0);
         home = @(0x24, 0x47, 1); end = @(0x23, 0x4f, 1) }
function Key($h, $k) {
  $v = $vk[$k]; $l = 1 -bor ($v[1] -shl 16); if ($v[2]) { $l = $l -bor (1 -shl 24) }
  [void][W9]::PostMessage($h, 0x100, [IntPtr]$v[0], [IntPtr]$l)
  Start-Sleep -Milliseconds 90
  [void][W9]::PostMessage($h, 0x101, [IntPtr]$v[0], [IntPtr]([int64]($l -bor (3 -shl 30)) -band 0xffffffff))
  Start-Sleep -Milliseconds 250
}
if (Get-Process RCCARS -ErrorAction SilentlyContinue) { "the original RCCARS.exe is running, not starting"; exit 1 }
# the game is single-instance and the keys go to the window found by its class: never start beside another copy
if (Get-Process RcCarsRe -ErrorAction SilentlyContinue) { "another RcCarsRe.exe is running, not starting"; exit 1 }
if ($Dump) {
  New-Item -ItemType Directory -Force $Dump | Out-Null
  $env:RCCARSRE_FRAMEDUMP = $Dump; $env:RCCARSRE_FRAMEDUMP_EVERY = "$Every"
  $env:RCCARSRE_FRAMEDUMP_START = "$Start"; $env:RCCARSRE_FRAMEDUMP_MAX = "$Max"
}
if ($ParkMouse) { [void][W9]::SetCursorPos([W9]::GetSystemMetrics(0) / 2, [W9]::GetSystemMetrics(1) - 1) }
$proc = Start-Process -FilePath $Exe -ArgumentList '-novid' -WorkingDirectory $Dir -PassThru
$h = [IntPtr]::Zero
for ($i = 0; $i -lt 50 -and $h -eq [IntPtr]::Zero; $i++) { Start-Sleep -Milliseconds 100; $h = [W9]::FindWindow('CRS_GAMES_MAINHWND', [NullString]::Value) }
if ($h -eq [IntPtr]::Zero) { "no window"; exit 1 }
Start-Sleep -Seconds (3 + $MenuWait)
foreach ($step in ($Keys -split ',')) {
  $step = $step.Trim(); if (-not $step) { continue }
  if ($step -like 'wait*') { Start-Sleep -Milliseconds ([int]([double]$step.Substring(4) * 1000)); continue }
  if ($step -like 'text:*') {
    foreach ($c in $step.Substring(5).ToCharArray()) { [void][W9]::PostMessage($h, 0x102, [IntPtr][int]$c, [IntPtr]1); Start-Sleep -Milliseconds 120 }
    continue
  }
  if ($step -match '^click:([\d.]+):([\d.]+)$') {
    # click:<fx>:<fy> - that fraction of the window's client area (the game takes client pixels / its resolution):
    # the cursor there (clamped to the screen by Windows), then a left click posted there (moves the user's mouse:
    # only when no game of the user's runs)
    $cr = New-Object W9+RC; $wr = New-Object W9+RC
    [void][W9]::GetClientRect($h, [ref]$cr); [void][W9]::GetWindowRect($h, [ref]$wr)
    $x = [int]([double]$Matches[1] * $cr.r); $y = [int]([double]$Matches[2] * $cr.b)
    "click $x $y (client $($cr.r) x $($cr.b))"; [void][W9]::SetCursorPos($wr.l + $x, $wr.t + $y); Start-Sleep -Milliseconds 400
    $l = [IntPtr](($y -shl 16) -bor $x)
    [void][W9]::PostMessage($h, 0x201, [IntPtr]1, $l); Start-Sleep -Milliseconds 90
    [void][W9]::PostMessage($h, 0x202, [IntPtr]::Zero, $l); Start-Sleep -Milliseconds 250
    continue
  }
  if ($step -match '^hold:(\w+):([\d.]+)$') {
    # hold:<key>:<s> - the key held down that long as a real (injected) key event, so GetAsyncKeyState sees it too
    # (the race's controls); goes to the foreground window: only when no game of the user's runs
    $v = $vk[$Matches[1]]; $f = [uint32]$v[2]
    "hold $($Matches[1]) $($Matches[2]) s"
    [W9]::keybd_event([byte]$v[0], [byte]$v[1], $f, [UIntPtr]::Zero)
    Start-Sleep -Milliseconds ([int]([double]$Matches[2] * 1000))
    [W9]::keybd_event([byte]$v[0], [byte]$v[1], $f -bor 2, [UIntPtr]::Zero)
    continue
  }
  $n = 1; $k = $step; if ($step -match '^(\w+)\*(\d+)$') { $k = $Matches[1]; $n = [int]$Matches[2] }
  for ($i = 0; $i -lt $n; $i++) { "key $k"; Key $h $k }
}
Start-Sleep -Seconds $EndWait
[void][W9]::PostMessage($h, 0x10, [IntPtr]::Zero, [IntPtr]::Zero)
if (-not $proc.WaitForExit(10000)) { "did not exit, killing"; Stop-Process $proc } else { "exit code $($proc.ExitCode)" }
if ($Dump) { 'RCCARSRE_FRAMEDUMP', 'RCCARSRE_FRAMEDUMP_EVERY', 'RCCARSRE_FRAMEDUMP_START', 'RCCARSRE_FRAMEDUMP_MAX' | ForEach-Object { Remove-Item "Env:$_" } }
