# Materials for mods (`materials.ini`)

A mod can tell the renderer what its textures are made of: sand, gravel, rock, wood, metal, a tyre, straw ... The
renderer then gives them relief, gloss, close-up detail, 3D wheel tracks, 3D grass, wetness in rain and lamp light.

This is read by the exe with the native Direct3D 11 renderer (`RcCarsRe.exe` since 0.4.0). The Vulkan / VR build ignores the file. Nothing
changes unless the player switches the features on in `RcCarsRe.ini` (`[Surfaces]`, `[Cars]`, `[Nature]`, `[Weather]`, `[Lighting]`; all are 0 by default):

| ini key | what it takes from a material |
|---|---|
| `Materials` | the relief (with `NormalMaps`, `Parallax`), the gloss (with `Specular`). All keys below except `LampLights`, `DepthGrids` and `Subsurface` need it |
| `DetailLayers` | `detail`, `detailStrength`, `detailScale` |
| `DepthTracks` | `deform` |
| `Grass`, `Foliage` | `grass`, `grassHeight`; `foliage`, `wind` |
| `Rain3D` | `roughness`, `ground` (rain and storm only) |
| `Fur3D` | `fur`, `furDensity`, `furMask` (works without `Materials` too) |
| `Subsurface` | `scatter`, `scatterKind`, `scatterColour`, `scatterArea` (works without `Materials` too) |
| `LampLights` | `lamp`, `lampLight`, `lampDay`, `lampRange`, `lampColour`, `lampGlass`, `lampGlow`; `windows` and the other `window...` keys |
| `DepthDirt` | `dirtGlass` (works without `Materials` too) |
| `DepthGrids` | `grid`, `gridThickness`, `gridMask`, `gridLevel` |

## The file

Put `materials.ini` in the mod's top folder (beside `mod.ini`), or in the root of its zip.

```ini
; comments start with ; or #
[my_track_sand*]
kind = sand
deform = 0.016

[my_track_wall_?]
kind = concrete
normal = 0.8

[my_track_lantern_glass]
none = 1
lamp = 1

[my_track_*]
kind = none
```

- A section is a texture's name without folder and extension. `*` is any run of characters, `?` is one character; upper
  and lower case are the same.
- **The first section that fits counts.** Put exact names first, broad patterns last.
- The mods' files are read in the Mods screen's order, the top mod first, and all of them before the game's own table.
  So a mod can also change the materials of the original textures.
- Write `kind` first: it sets every value, the keys after it change single values. Without `kind` a section has a
  plain relief (`normal` 1, no parallax, no detail).
- A texture named nowhere gets the game's own table; if that does not know it either, ground textures get a gentle
  relief by their surface bits and everything else stays flat. To keep signs, windows and painted props flat, end the
  file with a broad `kind = none`.
- Changes are read again when the Mods screen's Apply is used. Textures already made keep their relief until the level
  is loaded again.

## Kinds

| kind | relief | parallax depth (m) | roughness | detail | tracks (m) |
|---|---|---|---|---|---|
| `sand` | 0.8 | 0.012 | 0.92 | sand | 0.013 |
| `wetsand` | 0.6 | 0.008 | 0.32 | wetsand | 0.011 |
| `dunesand` | 0.9 | 0.020 | 0.95 | sand | 0.018 |
| `mud` | 1.1 | 0.020 | 0.85 | mud | 0.024 |
| `hay` | 0.12 (the detail draws the stalks) | 0.003 | 1.00 | straw | 0.012, straw pressed flat; grass 25 |
| `gravel` | 1.1 | 0.015 | 0.88 | gravel | - |
| `pebbles` | 1.3 | 0.030 | 0.85 | gravel | - |
| `stonewall` | 1.2 | 0.020 | 0.80 | rock | - |
| `flagstone` | 1.1 | 0.012 | 0.75 | rock | - |
| `rock` | 0.7 | - | 0.85 | rock | - |
| `hill` | 0.6 | - | 0.90 | rock | - |
| `concrete` | 0.12 (its stains are no bumps) | - | 0.85 | concrete | - |
| `asphalt` | 0.3 | - | 0.80 | asphalt | - |
| `planks` | 1.0 | 0.006 | 0.75 | - | - |
| `shingles` | 1.1 | 0.010 | 0.80 | - | - |
| `posts` | 1.0 | - | 0.80 | - | - |
| `rust` | 0.8 | - | 0.70, metalness 0.5 | - | - |
| `metal` | 0.5 | - | 0.55, metalness 0.7 | - | - |
| `tyre` | 1.0 | - | 0.75 | - | - |
| `grass` | 0.6 | - | 0.95 | - | -; grass 40 |
| `foliage` | - | - | 0.70 | - | leaves (the `Foliage` pass) |
| `cutout` | - | - | - | - | fences, nets: keep their holes far away |
| `flat` | - | - | - | - | stays as it is |
| `none` | - | - | - | - | stays as it is |

## Keys

| key | range | meaning |
|---|---|---|
| `none` | 0 / 1 | 1: no relief (a `lamp = 1` stays) |
| `normal` | 0 .. 4 | the strength of the relief in the light |
| `depth` | 0 .. 0.1 | the parallax depth in metres; needs `parallax = 1` |
| `parallax` | 0 / 1 | the 3D depth close to the camera. Not for large vertical faces: it swims there |
| `roughness` | 0.02 .. 1 | 0.02 a mirror, 1 matte |
| `metalness` | 0 .. 1 | 1 bare metal |
| `wet` | 0 / 1 | the surface is always wet (a shore): tracks in it are dark and glossy |
| `ground` | 0 / 1 | ground: puddles in the rain; with `grass`, blades everywhere instead of on the green texels only |
| `tyre` | 0 / 1 | a car's tyre |
| `heightInvert` | 0 / 1 | 1: the dark parts of the picture stand out instead of the bright ones |
| `detail` | none, gravel, sand, wetsand, asphalt, rock, mud, concrete, straw | the close-up detail |
| `detailStrength` | 0 .. 1 | its strength |
| `detailScale` | 0.25 .. 64 | how many times it repeats |
| `deform` | 0 .. 0.08 | the depth of the wheel tracks in metres, 0 = none |
| `grass` | 0 .. 200 | grass clumps on a square metre |
| `grassHeight` | 0.02 .. 1 | their height in metres |
| `foliage` | 0 / 1 | leaves |
| `wind` | 0 .. 4 | how much they sway |
| `lamp` | 0 / 1 | a lamp's glass or bulb: a light at every place with this texture. Faces closer than 40 cm are one lamp, 64 lamps a level at most |
| `lampLight` | 0 / 1 | with `lamp = 1`; 0: the glass only shines itself and lights nothing round it (a control panel's small bulbs, a lamp of many faces); 1 without it |
| `lampDay` | 0 / 1 | with `lamp = 1`; 0: the lamp is out by day, it shines at night and in a storm only; 1 without it |
| `lampRange` | 0 .. 40 | how far the lamp's light reaches (m); 0: the default, 4.5 |
| `lampColour` | r g b, or `texture` | the light's colour, each 0 .. 2 (1 0.84 0.6 without it); `texture`: the picture's own colour at the lamp's faces, for a texture with several coloured bulbs |
| `lampGlass` | u0 v0 u1 v1 | where the glass or paper is in the picture (0 .. 1, v downwards). At night the lamp shines there itself, in its own colours tinted by `lampColour`; the housing in the same picture stays dark. Without it the picture's bright parts shine |
| `lampGlow` | 0 .. 1 | with `lamp = 1`: how much the glass itself shines (1 without it; by day 0.22 of it); small values for something that only glows faintly |
| `fur` | 0 .. 0.2 (m) | hair of this length on an animal's (an instance's) opaque body (`Fur3D`): the longest hair, 0: none. The game's dog has 0.04 |
| `furDensity` | 0.3 .. 3 | finer (more) or coarser hair (1 without it) |
| `furMask` | a picture's name | where the hair is long: white the longest, black none; laid out as the animal's own picture. Paint eyes, nose, mouth and claws black. Without it: `fur` everywhere |
| `dirtGlass` | u0 v0 u1 v1 | on a car's skin: where a window or a lamp is painted (0 .. 1, v downwards). With `DepthDirt = 1` it gets only a thin film of dust, no clods. One line for each place, 8 a section at most. The game's own cars need none; without it the whole skin of a mod's car gets dirty. A car with a single skin may also name one machine texture (a canopy on it) |
| `scatter` | 0 .. 1 | light goes into and through it (`Subsurface`); 0: none |
| `scatterKind` | sheet, canopy, skin, fur, solid | `sheet` (the default): thin cloth or paper that glows with the light behind it; `canopy`: the same, but not where the surface stands upright (a parasol with its pole in the same picture); `skin`: only the texels of a skin colour, with a soft red edge of light; `fur`: a bright rim; `solid`: a ball, thin plastic, a plant |
| `scatterColour` | r g b | the colour of the light that comes through, times the picture's own (1 1 1 without it) |
| `scatterArea` | u0 v0 u1 v1 | only this part of the picture (a lantern's paper, not its fitting). In a new section that has only `scatter` keys add `none = 1`, else the texture gets a relief too |

## Lit windows

With `LampLights = 1` the windows of a house shine at night as if people were at home, and weaker in a storm; never by
day. Name the places of the panes in the wall's picture (0 .. 1, v downwards):

```ini
[my_house_wall]
kind = concrete
windows = 0.10 0.20 0.35 0.60 2 2, 0.55 0.20 0.80 0.60 2 2
windowGlass = 0.45

[my_painted_skyline]
kind = none
windowLights = 0.10 0.30 0.25 0.80 8 20
windowLit = 0.35
```

| key | range | meaning |
|---|---|---|
| `windows` | `u0 v0 u1 v1 [columns rows]`, commas between | one window per entry; columns and rows of panes: the bars between them stay dark. A `+` before an entry: it belongs to the window before it (both are lit or dark together) |
| `windowLights` | the same | a painted town: every cell of the columns x rows is a small window of its own (up to 250 x 250) |
| `windowLit` | 0 .. 1 | the share of lit windows, 0.66 without it. Some houses get more, some fewer; half of the others glow dimly |
| `windowGain` | 0 .. 2 | the brightness, 1 without it (0.5: a store or hangar) |
| `windowGlass` | 0 .. 1 | only texels darker than this are glass, a bright frame or curtain stays dark; without it the whole rectangle shines |

- The picture may repeat on the wall as often as it likes: which window is lit depends on its place in the world, so the
  pattern does not repeat, and it is the same in every race.
- A line of the file holds 255 characters: write `windows` (or `windowLights`) again to add more, 40 entries a texture at
  most. Do not use both keys for one texture.
- The windows light nothing around them and are not among the 64 lamps. If one must light the street, give it a
  texture of its own with `lamp = 1`.
- They need no `Materials = 1`. Only the level's own meshes have them, not cars and other moving things.

## Lattices, fences, grates

With `DepthGrids = 1` a flat picture with holes gets real thickness close to the camera (up to about 9 m): slats have sides,
wires are round and glint. The holes are the picture's own; the face, its collision and its shadow stay as they are.

```ini
[my_garden_lattice]
kind = none
grid = slats
gridThickness = 0.012

[my_yard_wire]
kind = none
grid = wire
```

| key | range | meaning |
|---|---|---|
| `grid` | `slats`, `wire`, `bars`, `none` | `slats`: flat laths, half as thick as wide; `wire`: round wires, ropes, pipes; `bars`: square bars, as thick as wide |
| `gridThickness` | 0 .. 0.2 | the thickness in metres (a car is about 0.4 m long); 0 or absent: from the width of the slats or wires in the picture |
| `gridMask` | `alpha`, `light`, `dark` | what is solid: the opaque texels, or, for a lattice painted on a wall, the bright or the dark ones (the wall then lies behind the lattice) |
| `gridLevel` | 0 .. 1 | the threshold of that mask, 0.5 without it |

- Without `grid` a texture stays flat. The game's own lattices and fences have it built in; a section of a mod for the same
  texture replaces that (`grid = none` turns it off).
- They need no `Materials = 1`.
- The picture must repeat without a seam, and the alpha should cross from solid to clear in a texel or two.
- Do not use it on a sheet that also holds other things (a fan, letters): they would get thickness too.

## Your own height and normal pictures

The relief is derived from the picture's brightness. If that is wrong (a dark stone that should stand out, printed
letters that get edges), use `heightInvert = 1`, `none = 1`, or ship a picture beside the texture:

- `<name>_h` - a height map (grey, bright = high). It may be larger than the texture.
- `<name>_n` - a normal map (red = right, green = down in the picture, the DirectX way).

## Tyres and their tracks

With `DepthTracks = 1` a car's tracks come from its own wheels; a car mod has nothing to set.

- The width is measured on the wheel's 3D model: the faces that lie within 15 % of the largest radius.
- The print is the tyre texture's own tread, taken along the model's texture coordinates and pressed in negative; its
  length on the ground is the tyre's real circumference.
- The height is the one the material gives the tyre (or its `_h` picture). What stands out on the tyre is pressed in.
- The wheels must be named `WHEEL_FRONT_LEFT`, `WHEEL_FRONT_RIGHT`, `WHEEL_REAR_LEFT`, `WHEEL_REAR_RIGHT`, as for the
  original cars. If no tyre is found, a plain groove with fine blocks is drawn. A three-wheeler's missing wheel leaves
  no track.

## Checking your file

Look into `game_dbg.log` beside the exe:

- `materials: <mod>: materials.ini, <n> section(s)` - the file was read;
- `materials: <mod>: [<texture>] unknown key ...` or `... is not a kind` - a typing mistake;
- `texdepth: <texture> ... material (mod) normal ... depth ... rough ...` - what the texture got;
- `DepthTracks: tyre ... the tread of <texture>, radius, width, <n>% of it found`;
- `ptlight: <n> lamp(s) by their texture`;
- `DepthGrids: <texture>: slats, field ... half width ...`;
- `windows: <level>: <n> window(s), <n> lit, <n> dim ...` (at night, when the race starts).
