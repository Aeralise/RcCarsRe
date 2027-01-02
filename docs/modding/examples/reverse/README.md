# Reverse mode

This standalone Lua mod registers a normal checkpoint/lap race, but changes the checkpoint order to:

`cp_1 -> cp_N -> cp_(N-1) -> ... -> cp_2 -> cp_1`.

It does not add a custom HUD and does not edit `aiLayouts.ini`. `ai = "race"` keeps the standard AI layout and racer selection. `carProfiles` redirects only this mode's path-file reads into `CarProfiles/Reverse`; normal races continue to read the game's standard `CarProfiles` data.

## Install and prepare data

Copy this folder into the game's `mods` folder and enable it in the Mods screen. The example deliberately contains no game profile files. Add the reverse `.dat` profiles under `CarProfiles/Reverse`, preserving the same relative filenames that the selected track's standard `aiLayouts.ini` references (`PlayerPath`, `AI<n>Path`, and any `_2.dat` / `_3.dat` variants). The overlay uses those relative names directly, so it also works when the game's `CarProfilesPath` points to a custom directory.

The overlay is strict: a missing reverse profile is not silently replaced by the standard forward profile. Until the required profiles are recorded and copied into place, the mode is only a registration/API example and is not a complete playable Reverse package.

Use the separate `car_profile_recorder` example to record participants. Its output files are saved in `Saves/Mods` with the timestamp, track, driver and car names and can be renamed/copied into this mode's CarProfiles folder.
