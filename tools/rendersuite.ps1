# The renderer comparison suite: the same scenes through tools\rendertest.ps1 into <Out>\<Tag>_<scene>, e.g.
#   rendersuite.ps1 -Exe ...\base\RcCarsRe.exe -Tag base            (the D3D11 path before a change)
#   rendersuite.ps1 -Exe ...\run\RcCarsRe.exe -Tag vk -Renderer vulkan
# then tools\imgdiff.py <Out>\base_menu <Out>\vk_menu. The exe's own RcCarsRe.ini (a scratch copy next to it) gives
# the base settings; the variants switch keys through RCCARSRE_INI.
param([string]$Exe, [string]$Tag, [string]$Renderer = '', [string]$Out = 'D:\Games\RcCars\_re\research\vulkan\dumps',
      [string]$Only = '')
$t = 'D:\Games\RcCars\_re\rebuild\tools\rendertest.ps1'
$scenes = @(
  @{n = 'menu';      s = 'menu';    st = 100;  ev = 100;  mx = 4; sec = 12; ini = '' },
  @{n = 'quick';     s = 'quick';   st = 200;  ev = 100;  mx = 3; sec = 12; ini = '' },
  @{n = 'beach1';    s = 'beach1';  st = 100; ev = 300; mx = 4; sec = 25; ini = '' },
  @{n = 'country';   s = 'country'; st = 100; ev = 300; mx = 4; sec = 25; ini = '' },
  @{n = 'beach1min'; s = 'beach1';  st = 100; ev = 300; mx = 2; sec = 20; ini = 'AntiAlias=off;SSAO=0;PointLights=0;AlphaCutout=0;Anisotropy=0' },
  @{n = 'menufxaa';  s = 'menu';    st = 300;  ev = 100;  mx = 1; sec = 10; ini = 'AntiAlias=fxaa' },
  @{n = 'beach1rt';  s = 'beach1';  st = 100; ev = 300; mx = 3; sec = 25; ini = 'Shadows=realtime;Reflections=realtime;WaterFx=1' },
  @{n = 'countryrt'; s = 'country'; st = 100; ev = 300; mx = 2; sec = 25; ini = 'Shadows=realtime;Reflections=realtime;WaterFx=1' },
  @{n = 'beach4';    s = 'beach_4'; st = 100; ev = 300; mx = 2; sec = 25; ini = 'Shadows=realtime;Reflections=realtime;WaterFx=1' }
)
foreach ($c in $scenes) {
  if ($Only -and ($Only.Split(',') -notcontains $c.n)) { continue }
  "== $Tag $($c.n)"
  & $t -Exe $Exe -Scene $c.s -Renderer $Renderer -Dump "$Out\$($Tag)_$($c.n)" -Start $c.st -Every $c.ev -Max $c.mx `
       -Seconds $c.sec -Ini $c.ini
  $log = Join-Path (Split-Path $Exe) 'game_dbg.log'
  Copy-Item $log "$Out\$($Tag)_$($c.n)\game_dbg.log" -ErrorAction SilentlyContinue
}
