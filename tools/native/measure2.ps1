# fps / CPU / GPU of RcCarsRe.exe and RcCarsRe.exe in the private runner (same ini: the original's settings,
# FpsLimit=off, VSync=off), the same scene, alternating runs.
param([string]$Scene = 'beach_1', [int]$Wait = 25, [int]$Rounds = 2, [string]$Extra = '', [string]$Tag = '')
$S = Join-Path $env:TEMP 'rccarsre_measure'
$W = "$S\testapp_run"
$res = @()
for ($i = 0; $i -lt $Rounds; $i++) {
    foreach ($e in 'RcCarsRe_vulkan', 'RcCarsRe') {
        while (Get-Process RCCARS,RcCarsRe_vulkan,RcCarsRe -ErrorAction SilentlyContinue) { Start-Sleep 5 }
        $env:RCCARSRE_FIXEDDT = '60'; $env:RCCARSRE_SRAND = '1'; $env:RCCARSRE_DEVCMDS = "wait $Wait;quit"
        $env:RCCARSRE_RENDERER = 'd3d11'; $env:RCCARSRE_SAVES = "$W\saves"; $env:RCCARSRE_GPUTIME = '1'
        if ($Extra) { foreach ($kv in $Extra.Split(',')) { $q = $kv.Split('='); Set-Item "Env:$($q[0])" $q[1] } }
        $argl = if ($Scene -eq 'menu') { '-novid -dev' } else { "-novid -dev -tracks $Scene" }
        $p = Start-Process -FilePath "$W\$e.exe" -ArgumentList $argl -WorkingDirectory 'D:\Games\RcCars' -PassThru
        $h = $p.Handle
        if (-not $p.WaitForExit(240000)) { Stop-Process $p -Force; 'killed'; continue }
        $cpu = $p.TotalProcessorTime.TotalSeconds
        'RCCARSRE_FIXEDDT', 'RCCARSRE_SRAND', 'RCCARSRE_DEVCMDS', 'RCCARSRE_RENDERER', 'RCCARSRE_SAVES', 'RCCARSRE_GPUTIME' |
            ForEach-Object { Remove-Item "Env:$_" -ErrorAction SilentlyContinue }
        if ($Extra) { foreach ($kv in $Extra.Split(',')) { Remove-Item "Env:$($kv.Split('=')[0])" -ErrorAction SilentlyContinue } }
        $log = Get-Content "$W\game_dbg.log"
        Copy-Item "$W\game_dbg.log" "$S\logs\meas_${Scene}${Tag}_${e}_$i.log" -Force
        $all = $log | Select-String '_gmMainLoop: (\d+) frames in ([\d.]+) s = ([\d.]+) fps' | Select-Object -Last 1
        $f4 = $log | Select-String 'from 4 s on: (\d+) frames in ([\d.]+) s = ([\d.]+) fps' | Select-Object -Last 1
        $gpu = @($log | Select-String 'GPU time \(120 frames\): frame ([\d.]+) ms' | ForEach-Object { [double]$_.Matches[0].Groups[1].Value })
        $cpuSub = @($log | Select-String 'CPU ([\d.]+) ms \(render submission ([\d.]+), Present ([\d.]+)\)' | ForEach-Object { [double]$_.Matches[0].Groups[2].Value })
        $draws = @($log | Select-String 'per frame ([\d.]+) draws \(([\d.]+) 2D batches\), ([\d.]+) pass binds' | ForEach-Object { $_.Matches[0].Groups[1].Value + '/' + $_.Matches[0].Groups[2].Value + '/' + $_.Matches[0].Groups[3].Value })
        if (-not $all) { "$e round ${i}: no frame line (another instance?)"; continue }
        $frames = [int]$all.Matches[0].Groups[1].Value
        $g = if ($gpu.Count -gt 4) { ($gpu[3..($gpu.Count - 1)] | Measure-Object -Average).Average } else { 0 }
        $cs = if ($cpuSub.Count -gt 4) { ($cpuSub[3..($cpuSub.Count - 1)] | Measure-Object -Average).Average } else { 0 }
        $res += [pscustomobject]@{
            exe = $e; round = $i; scene = $Scene; frames = $frames; fpsAll = [double]$all.Matches[0].Groups[3].Value
            fps4 = [double]$f4.Matches[0].Groups[3].Value; msFrame4 = [math]::Round(1000.0 / [double]$f4.Matches[0].Groups[3].Value, 3)
            cpuMsPerFrame = [math]::Round($cpu * 1000.0 / $frames, 3); gpuMs = [math]::Round($g, 3); submitMs = [math]::Round($cs, 3)
            draws = if ($draws.Count) { $draws[-1] } else { '' }
        }
    }
}
$res | Format-Table -AutoSize | Out-String -Width 200
$res | Export-Csv -NoTypeInformation "$S\meas_$Scene$Tag.csv"
