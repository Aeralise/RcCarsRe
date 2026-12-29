# Sounds of the surroundings and the weather (optional mod files)

The exe plays the added ambience (`[Sound] Ambience`, 0 .. 1) and the weather's sounds (`[Sound] WeatherSound=1`) from the
base game's own files. A mod can give its own recording for any of them: put `sounds\<name>.wav`, `.ogg`, `.mp3` or `.au` into
the mod. Every file is optional; the highest-priority mod that has it wins.

| Name | Plays | Without the file |
|---|---|---|
| `amb_birds` | by day, dry, on a level with a ground noise other than `noise3`; from two places around the camera | the birds of the level's ground noise |
| `amb_wind` | always; louder on high and open ground, in storm and snow | the lows of the game's `noise1` |
| `amb_hum` | on levels whose ground noise is `noise3` (towns) | the lows of that file |
| `amb_gull` | by day, dry, on levels with a sea; single calls, 14 - 50 s apart, 30 - 60 m away | the game's `seagull` |
| `amb_stream` | at running water that has no sound of its own | the game's `water_stream` |
| `amb_crickets` | at night, dry, no snow; two places | silence (the game has no insects) |
| `amb_drip` | under a closed roof; played whole, 0.4 - 5 s apart (one drop, or a few) | single drops of the game's `water_stream` |
| `rain_hard`, `rain_soft`, `rain_water` | rain on hard ground, sand / earth, water near the camera | bands of the game's `water_stream` |
| `rain_car` | rain on the player's car | a band of `water_stream` |
| `rain_roof` | rain on the roof overhead | the lows of `water_fall` |
| `wheel_roll` | rain, a wheel rolling through a puddle (`Rain3D=1`); 0.7 - 1.2 of its speed | the game's `car_surf_water` |
| `wheel_splash` | a wheel going into a puddle; played whole, once each time (under 0.5 s is best) | pieces of the game's `car_hit_water` |
| `roof_drip` | drops falling from the roofs' edges near the camera; played whole, up to 5 a second (one drop) | single drops of `water_stream` |
| `snow_creak` | snow weather, the player's car moving on the ground; faster with the car (0.62 - 0.95 of its speed) | the game's `car_surf_gravel`, muffled |

- 16-bit after decoding, any rate; only the first channel is used. 10 s or more, except `amb_gull`, `amb_drip`, `wheel_splash` and `roof_drip`.
- No loop points are needed: passes of 5 - 11 s from ever new places are faded into each other.
- The exe sets the loudness (every file is brought to the same level first).
- The rain's own loop and the thunders are fields of `rc.registerWeather` (`LUA_SCRIPTING.en.md`), as before.
- A car's engine: `EngineSound=1` reads whatever motor files the car plays (the game's, a replacement in a mod, an added
  car's own), so nothing has to be prepared for it.
- Reverb and echoes (`SoundSpaces=1`) come from the level's collision geometry and surfaces on every level; no file is needed.
